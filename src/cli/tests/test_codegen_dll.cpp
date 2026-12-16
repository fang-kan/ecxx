// ecxx — test_codegen_dll.cpp DLL wire / 组件返回 ABI
// 批 51：自 src/cli/tests/test_codegen.cpp 纯移动拆分；测试名/注册顺序/full_only 不变。
#include "cli/tests/test_internal.h"

namespace ecxx::cli {
namespace detail {

// ---------- 批 3e：DLL wire 剩余 ----------


namespace {
ast::ExprId w50e_empty_literal(ast::AstBuilder& builder) {
    ast::Expr expr;
    expr.kind = ast::ExprKind::Literal;
    expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Empty);
    return builder.add_expr(expr);
}
}  // namespace




// DLL 嵌套结构成员：内部 4B 指针槽按 pack(1) 递归展平（ECL s6）。
Status test_w50e_dll_nested_struct_wire() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kByte = 0x80000101u;
    constexpr std::uint32_t kInner = 0x0A5E0001u;
    constexpr std::uint32_t kOuter = 0x0A5E0002u;
    constexpr std::uint32_t kLocal = 0x255E0001u;
    constexpr std::uint32_t kParam = 0x255E0002u;
    constexpr std::uint32_t kDllTag = 0x0A5E0010u;
    constexpr std::uint32_t kMethodTag = 0x045E0001u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    w20c1_add_type(program, builder, kInner, "内",
                   {{0x0B5E0001u, kInt, "x"}});
    w20c1_add_type(program, builder, kOuter, "外",
                   {{0x0B5E0002u, kByte, "a"},
                    {0x0B5E0003u, kInner, "q"},
                    {0x0B5E0004u, kByte, "r"}});
    program.vars.push_back(
        w17_var_decl(builder, kLocal, kOuter, "v"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    program.vars.push_back(
        w17_var_decl(builder, kParam, kOuter, "p"));
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("TakeOuter");
    dll.dll_name = builder.intern("probe.dll");
    dll.func_name = builder.intern("@take_outer");
    dll.params = ast::Range{static_cast<std::uint32_t>(program.vars.size()) - 1, 1};
    program.dlls.push_back(dll);
    ast::Method method;
    method.name = builder.intern("嵌套结构");
    method.tag = kMethodTag;
    method.locals = ast::Range{local_index, 1};
    method.body = w17_block(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Dll, kDllTag,
                        {w17_variable(builder, kLocal)})});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dlls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dlls;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) {
        return fail("w50e_dll_nested_struct_wire: " +
                    generated.status().message());
    }
    if (generated.value().dll_calls != 1) {
        return fail("w50e_dll_nested_struct_wire: DLL 调用点计数不正确");
    }
    return {};
}

// B98：DLL 结构体实参可以是结构数组元素 `arr[i]`。ECL 对
// `DLL(arr[1])` 发射“元素槽内 4B 块指针”（b98-real-project-blockers
// §4.2）；emit_struct_address 的 Index 分支早已支持同一路径，入口的
// lvalue 白名单此前漏放行（RefExpr/Member 之外）。
Status test_b98_dll_struct_array_element_arg() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kStructTag = 0x0A5E3001u;
    constexpr std::uint32_t kFieldTag = 0x0B5E3001u;
    constexpr std::uint32_t kLocal = 0x255E3001u;
    constexpr std::uint32_t kParam = 0x255E3002u;
    constexpr std::uint32_t kDllTag = 0x0A5E3002u;
    constexpr std::uint32_t kMethodTag = 0x045E3001u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    w20c1_add_type(program, builder, kStructTag, "T",
                   {{kFieldTag, kInt, "wYear"}});
    ast::VarDecl local = w17_var_decl(builder, kLocal, kStructTag, "arr");
    local.dims = 1;
    std::uint32_t lens[1] = {2};
    local.dim_lens = builder.add_dim_lens(lens);
    program.vars.push_back(local);
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    // DLL 形参：结构按值（非数组），与 p3b 的 `GetLocalTime` 声明一致。
    program.vars.push_back(
        w17_var_decl(builder, kParam, kStructTag, "p"));
    const std::uint32_t param_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("取结构参数");
    dll.dll_name = builder.intern("kernel32.dll");
    dll.func_name = builder.intern("GetLocalTime");
    dll.params = ast::Range{param_index, 1};
    program.dlls.push_back(dll);
    ast::Method method;
    method.name = builder.intern("启动方法");
    method.tag = kMethodTag;
    method.locals = ast::Range{local_index, 1};
    method.body = w17_block(
        builder,
        {w50e_call_stmt(
            builder, ast::RefKind::Dll, kDllTag,
            {w22_index_const(builder, w17_variable(builder, kLocal), 1)})});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dlls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dlls;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) {
        return fail("b98_dll_struct_array_element_arg: " +
                    generated.status().message());
    }
    if (generated.value().dll_calls != 1) {
        return fail("b98_dll_struct_array_element_arg: DLL 调用点计数不正确");
    }
    return {};
}

// DLL 参考标量传非左值：帧内 4B 临时槽 + 压槽地址（ECL OBJ 实测）。
Status test_w50e_dll_reference_temporary() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kLocal = 0x255E0011u;
    constexpr std::uint32_t kParam = 0x255E0012u;
    constexpr std::uint32_t kDllTag = 0x0A5E0011u;
    constexpr std::uint32_t kMethodTag = 0x045E0011u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, kLocal, kInt, "r"));
    program.vars.push_back(w50_param(builder, kParam, kInt, "v", 2u));
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("Inc_");
    dll.dll_name = builder.intern("kernel32");
    dll.func_name = builder.intern("InterlockedIncrement");
    dll.ret_type = kInt;
    dll.params = ast::Range{static_cast<std::uint32_t>(program.vars.size()) - 1, 1};
    program.dlls.push_back(dll);
    ast::Method method;
    method.name = builder.intern("参考临时槽");
    method.tag = kMethodTag;
    method.locals = ast::Range{0, 1};
    ast::Stmt assign;
    assign.kind = ast::StmtKind::Assign;
    assign.expr_a = w17_variable(builder, kLocal);
    assign.expr_b = w50e_call_expr(
        builder, ast::RefKind::Dll, kDllTag,
        {w17_int_literal(builder, 7)});
    method.body = w17_block(builder, {builder.add_stmt(assign)});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dlls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dlls;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) {
        return fail("w50e_dll_reference_temporary: " +
                    generated.status().message());
    }
    return {};
}

// 结构按参考传给用户方法（参考 通用型 / 参考 结构）：压 4B 槽地址。
Status test_w50e_struct_reference_argument() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kStructTag = 0x0A5E0021u;
    constexpr std::uint32_t kLocal = 0x255E0021u;
    constexpr std::uint32_t kParam = 0x255E0022u;
    constexpr std::uint32_t kOwner = 0x095E0021u;
    constexpr std::uint32_t kTarget = 0x045E0021u;
    constexpr std::uint32_t kCaller = 0x045E0022u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    w20c1_add_type(program, builder, kStructTag, "P",
                   {{0x0B5E0021u, kInt, "a"}});
    program.vars.push_back(
        w17_var_decl(builder, kLocal, kStructTag, "x"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    program.vars.push_back(
        w50_param(builder, kParam, 0x80000000u, "p", 2u));
    ast::Assembly assembly;
    assembly.name = builder.intern("结构参考");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method target;
    target.name = builder.intern("take");
    target.tag = kTarget;
    target.owner = kOwner;
    target.params = ast::Range{static_cast<std::uint32_t>(program.vars.size()) - 1, 1};
    target.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("call");
    caller.tag = kCaller;
    caller.owner = kOwner;
    caller.locals = ast::Range{local_index, 1};
    caller.body = w17_block(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Method, kTarget,
                        {w17_variable(builder, kLocal)})});
    program.methods.push_back(target);
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    auto generated = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), options);
    if (!generated.ok()) {
        return fail("w50e_struct_reference_argument: " +
                    generated.status().message());
    }
    return {};
}

// 可空结构参数显式空值：与省略同 ABI（4B 零槽地址）。
Status test_w50e_optional_struct_empty() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kStructTag = 0x0A5E0031u;
    constexpr std::uint32_t kParam = 0x255E0031u;
    constexpr std::uint32_t kOwner = 0x095E0031u;
    constexpr std::uint32_t kTarget = 0x045E0031u;
    constexpr std::uint32_t kCaller = 0x045E0032u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    w20c1_add_type(program, builder, kStructTag, "P",
                   {{0x0B5E0031u, kInt, "a"}});
    program.vars.push_back(w50_param(builder, kParam, kStructTag, "p", 6u));
    ast::Assembly assembly;
    assembly.name = builder.intern("可空结构");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method target;
    target.name = builder.intern("f");
    target.tag = kTarget;
    target.owner = kOwner;
    target.params = ast::Range{static_cast<std::uint32_t>(program.vars.size()) - 1, 1};
    target.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("call");
    caller.tag = kCaller;
    caller.owner = kOwner;
    caller.body = w17_block(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Method, kTarget,
                        {w50e_empty_literal(builder)})});
    program.methods.push_back(target);
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    auto generated = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), options);
    if (!generated.ok()) {
        return fail("w50e_optional_struct_empty: " +
                    generated.status().message());
    }
    return {};
}

// DLL 结构元素数组：展平为连续 pack(1) 元素块（ECL OBJ 实测），调用后释放。
Status test_w50e_dll_struct_array_flatten() {
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kStructTag = 0x0A5E0041u;
    constexpr std::uint32_t kLocal = 0x255E0041u;
    constexpr std::uint32_t kParam = 0x255E0042u;
    constexpr std::uint32_t kDllTag = 0x0A5E0041u;
    constexpr std::uint32_t kMethodTag = 0x045E0041u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    w20c1_add_type(program, builder, kStructTag, "H",
                   {{0x0B5E0041u, kText, "name"},
                    {0x0B5E0042u, kText, "value"}});
    ast::VarDecl local = w17_var_decl(builder, kLocal, kStructTag, "hs");
    local.dims = 1;
    std::uint32_t lens[1] = {2};
    local.dim_lens = builder.add_dim_lens(lens);
    program.vars.push_back(local);
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::VarDecl param = w17_var_decl(builder, kParam, kStructTag, "p");
    param.dims = 1;
    program.vars.push_back(param);
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("SumLen");
    dll.dll_name = builder.intern("probe.dll");
    dll.func_name = builder.intern("@sumlen");
    dll.params = ast::Range{static_cast<std::uint32_t>(program.vars.size()) - 1, 1};
    program.dlls.push_back(dll);
    ast::Method method;
    method.name = builder.intern("结构数组");
    method.tag = kMethodTag;
    method.locals = ast::Range{local_index, 1};
    method.body = w17_block(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Dll, kDllTag,
                        {w17_variable(builder, kLocal)})});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dlls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dlls;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) {
        return fail("w50e_dll_struct_array_flatten: " +
                    generated.status().message());
    }
    if (!w25_has_fixup(generated.value(), "_krnl_MMalloc") ||
        !w25_has_fixup(generated.value(), "_krnl_MFree")) {
        return fail("w50e_dll_struct_array_flatten: 缺少展平块分配/释放");
    }
    return {};
}

// R13-2c：DLL 文本型元素数组。ECL 直接压内部数组数据区指针（每元素
// char*），调用期零分配/零复制（docs/reference/dll-text-array-evidence.md
// §2）。定长与动态数组走同一发射路径。
Status test_r13_dll_text_array() {
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kFixed = 0x255E1001u;
    constexpr std::uint32_t kDyn = 0x255E1002u;
    constexpr std::uint32_t kParam = 0x255E1003u;
    constexpr std::uint32_t kDllTag = 0x0A5E1001u;
    constexpr std::uint32_t kMethodTag = 0x045E1001u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    ast::VarDecl fixed = w17_var_decl(builder, kFixed, kText, "fixed");
    fixed.dims = 1;
    std::uint32_t lens[1] = {3};
    fixed.dim_lens = builder.add_dim_lens(lens);
    ast::VarDecl dynamic = w17_var_decl(builder, kDyn, kText, "dyn");
    dynamic.dims = 1;
    program.vars.push_back(fixed);
    program.vars.push_back(dynamic);
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size()) - 2;
    ast::VarDecl param = w17_var_decl(builder, kParam, kText, "p");
    param.dims = 1;
    program.vars.push_back(param);
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("TextArray");
    dll.dll_name = builder.intern("probe.dll");
    dll.func_name = builder.intern("@text_array");
    dll.params =
        ast::Range{static_cast<std::uint32_t>(program.vars.size()) - 1, 1};
    program.dlls.push_back(dll);
    ast::Method method;
    method.name = builder.intern("文本数组");
    method.tag = kMethodTag;
    method.locals = ast::Range{local_index, 2};
    method.body = w17_block(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Dll, kDllTag,
                        {w17_variable(builder, kFixed)}),
         w50e_call_stmt(builder, ast::RefKind::Dll, kDllTag,
                        {w17_variable(builder, kDyn)})});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dlls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dlls;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) {
        return fail("r13_dll_text_array: " + generated.status().message());
    }
    if (generated.value().dll_calls != 2) {
        return fail("r13_dll_text_array: DLL 调用点计数不正确");
    }
    if (dlls.entries.size() != 1) {
        return fail("r13_dll_text_array: 同命令重复调用未去重");
    }
    // 文本数组调用点零分配：ECL 直接压内部数据区指针。局部的 MFree 来自
    // 方法尾声对文本数组元素/块的常规清理，与本次 DLL 发射无关；这里只
    // 断言调用路径没有新增 MMalloc。
    if (w25_has_fixup(generated.value(), "_krnl_MMalloc")) {
        return fail("r13_dll_text_array: 文本数组调用点不应分配临时数组");
    }
    return {};
}

// R13-2c：DLL 字节集元素数组。ECL 调用期建临时 4B 指针数组
// （元素 = 块 ? 块+8 : 0，count=0 跳过 MMalloc），调用后 MFree。
Status test_r13_dll_binary_array() {
    constexpr std::uint32_t kBinary = 0x80000005u;
    constexpr std::uint32_t kLocal = 0x255E1004u;
    constexpr std::uint32_t kParam = 0x255E1005u;
    constexpr std::uint32_t kDllTag = 0x0A5E1002u;
    constexpr std::uint32_t kMethodTag = 0x045E1002u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    ast::VarDecl local = w17_var_decl(builder, kLocal, kBinary, "bins");
    local.dims = 1;
    std::uint32_t lens[1] = {2};
    local.dim_lens = builder.add_dim_lens(lens);
    program.vars.push_back(local);
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::VarDecl param = w17_var_decl(builder, kParam, kBinary, "p");
    param.dims = 1;
    program.vars.push_back(param);
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("BinaryArray");
    dll.dll_name = builder.intern("probe.dll");
    dll.func_name = builder.intern("@binary_array");
    dll.params =
        ast::Range{static_cast<std::uint32_t>(program.vars.size()) - 1, 1};
    program.dlls.push_back(dll);
    ast::Method method;
    method.name = builder.intern("字节集数组");
    method.tag = kMethodTag;
    method.locals = ast::Range{local_index, 1};
    method.body = w17_block(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Dll, kDllTag,
                        {w17_variable(builder, kLocal)})});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dlls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dlls;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) {
        return fail("r13_dll_binary_array: " + generated.status().message());
    }
    if (generated.value().dll_calls != 1) {
        return fail("r13_dll_binary_array: DLL 调用点计数不正确");
    }
    if (!w25_has_fixup(generated.value(), "_krnl_MMalloc") ||
        !w25_has_fixup(generated.value(), "_krnl_MFree")) {
        return fail("r13_dll_binary_array: 缺少临时指针数组的分配/释放");
    }
    return {};
}

// R13-2c：元素类型不匹配仍必须报错（ECL 10044 口径）；类元素数组保留
// 明确报错，不静默按指针数组传。
Status test_r13_dll_array_element_mismatch() {
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kLocal = 0x255E1006u;
    constexpr std::uint32_t kParam = 0x255E1007u;
    constexpr std::uint32_t kDllTag = 0x0A5E1003u;
    constexpr std::uint32_t kMethodTag = 0x045E1003u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    ast::VarDecl local = w17_var_decl(builder, kLocal, kInt, "ints");
    local.dims = 1;
    std::uint32_t lens[1] = {2};
    local.dim_lens = builder.add_dim_lens(lens);
    program.vars.push_back(local);
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::VarDecl param = w17_var_decl(builder, kParam, kText, "p");
    param.dims = 1;
    program.vars.push_back(param);
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("TextArray");
    dll.dll_name = builder.intern("probe.dll");
    dll.func_name = builder.intern("@text_array");
    dll.params =
        ast::Range{static_cast<std::uint32_t>(program.vars.size()) - 1, 1};
    program.dlls.push_back(dll);
    ast::Method method;
    method.name = builder.intern("元素不匹配");
    method.tag = kMethodTag;
    method.locals = ast::Range{local_index, 1};
    method.body = w17_block(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Dll, kDllTag,
                        {w17_variable(builder, kLocal)})});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dlls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dlls;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (generated.ok()) {
        return fail(
            "r13_dll_array_element_mismatch: 文本/整数数组应报类型不匹配");
    }
    if (generated.status().message().find("element type mismatch") ==
        std::string::npos) {
        return fail("r13_dll_array_element_mismatch: 诊断文案不正确: " +
                    generated.status().message());
    }
    return {};
}

// R14-3：结构元素数组调用后逐元素写回（ECL OBJ：
// docs/reference/dll-array-writeback-evidence.md §2）。生成器必须发出
// 展平临时块、写回循环与释放；count=0 的运行时分支由探针对拍覆盖。
Status test_r14_dll_struct_array_writeback() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kBin = 0x80000005u;
    constexpr std::uint32_t kStructTag = 0x0A5E2001u;
    constexpr std::uint32_t kLocal = 0x255E2001u;
    constexpr std::uint32_t kParam = 0x255E2002u;
    constexpr std::uint32_t kDllTag = 0x0A5E2002u;
    constexpr std::uint32_t kMethodTag = 0x045E2001u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    w20c1_add_type(program, builder, kStructTag, "W",
                   {{0x0B5E2001u, kInt, "a"},
                    {0x0B5E2002u, kText, "t"},
                    {0x0B5E2003u, kBin, "b"}});
    ast::VarDecl local = w17_var_decl(builder, kLocal, kStructTag, "arr");
    local.dims = 1;
    std::uint32_t lens[1] = {2};
    local.dim_lens = builder.add_dim_lens(lens);
    program.vars.push_back(local);
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::VarDecl param = w17_var_decl(builder, kParam, kStructTag, "p");
    param.dims = 1;
    program.vars.push_back(param);
    const std::uint32_t param_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("StructArray");
    dll.dll_name = builder.intern("probe.dll");
    dll.func_name = builder.intern("@struct_array");
    dll.params = ast::Range{param_index, 1};
    program.dlls.push_back(dll);
    ast::Method method;
    method.name = builder.intern("结构数组写回");
    method.tag = kMethodTag;
    method.locals = ast::Range{local_index, 1};
    method.body = w17_block(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Dll, kDllTag,
                        {w17_variable(builder, kLocal)})});
    program.methods.push_back(method);
    // 对照方法：同一局部结构数组、不调用 DLL（无展平/写回）。
    // C24-6：必须保留一条引用（arr[1].a ＝ 0），否则发布期未引用局部裁剪
    // （A2）会把 arr 整块去掉，对照基线不再构造/析构数组，计数不可比。
    ast::Method plain;
    plain.name = builder.intern("结构数组只析构");
    plain.tag = kMethodTag + 1;
    plain.locals = ast::Range{local_index, 1};
    const ast::ExprId plain_element =
        w22_index_const(builder, w17_variable(builder, kLocal), 1);
    plain.body = w17_block(
        builder,
        {w17_assign(
            builder, w22_member_of(builder, plain_element, 0x0B5E2001u),
            w17_int_literal(builder, 0))});
    program.methods.push_back(plain);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dlls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dlls;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    auto baseline = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), codegen::MethodCodegenOptions{});
    if (!generated.ok() || !baseline.ok()) {
        return fail("r14_dll_struct_array_writeback: 生成失败");
    }
    if (generated.value().dll_calls != 1) {
        return fail("r14_dll_struct_array_writeback: DLL 调用点计数不正确");
    }
    // 比“不调用 DLL”的同一数组多 1 次展平分配（MMalloc），且多出
    // 文本写回释放旧串（计入 array_heap_frees）。
    if (generated.value().array_heap_allocs !=
            baseline.value().array_heap_allocs + 1 ||
        generated.value().array_heap_frees <
            baseline.value().array_heap_frees + 1) {
        return fail("r14_dll_struct_array_writeback: 缺少展平/写回释放"
                    " (allocs " +
                    std::to_string(generated.value().array_heap_allocs) +
                    "/" + std::to_string(baseline.value().array_heap_allocs) +
                    ", frees " +
                    std::to_string(generated.value().array_heap_frees) + "/" +
                    std::to_string(baseline.value().array_heap_frees) + ")");
    }
    // 展平 MMalloc + textcopy helper 的 MMalloc：比对照多 2 条
    // MMalloc 调用点，证明文本写回走“深拷贝”而不是原样存指针。
    std::size_t malloc_sites = 0;
    std::size_t baseline_malloc_sites = 0;
    for (const codegen::GlobalFixup& fixup : generated.value().fixups) {
        if (fixup.symbol == "_krnl_MMalloc") ++malloc_sites;
    }
    for (const codegen::GlobalFixup& fixup : baseline.value().fixups) {
        if (fixup.symbol == "_krnl_MMalloc") ++baseline_malloc_sites;
    }
    if (malloc_sites < baseline_malloc_sites + 2) {
        return fail("r14_dll_struct_array_writeback: 文本写回未走深拷贝"
                    " (MMalloc 调用点 " +
                    std::to_string(malloc_sites) + "/" +
                    std::to_string(baseline_malloc_sites) + ")");
    }
    if (!w25_has_fixup(generated.value(), "_krnl_MMalloc") ||
        !w25_has_fixup(generated.value(), "_krnl_MFree")) {
        return fail("r14_dll_struct_array_writeback: 缺少临时块分配/释放");
    }
    return {};
}

// R14-3：类元素数组 = 对象块整体展平 + 写回（ECL OBJ §3）；必须绑定
// class-model vtable（+0 是方法表，不是 runtime_id）。
Status test_r14_dll_class_array_writeback() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kClassTag = 0x495E2001u;
    constexpr std::uint32_t kFieldN = 0x0B5E2021u;
    constexpr std::uint32_t kFieldT = 0x0B5E2022u;
    constexpr std::uint32_t kLocal = 0x255E2021u;
    constexpr std::uint32_t kParam = 0x255E2022u;
    constexpr std::uint32_t kDllTag = 0x0A5E2021u;
    constexpr std::uint32_t kMethodTag = 0x045E2021u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, kFieldN, kInt, "n"));
    program.vars.push_back(w17_var_decl(builder, kFieldT, kText, "t"));
    ast::Assembly klass;
    klass.name = builder.intern("写回类");
    klass.tag = kClassTag;
    klass.members = ast::Range{0, 2};
    program.assemblies.push_back(klass);
    ast::VarDecl local = w17_var_decl(builder, kLocal, kClassTag, "arr");
    local.dims = 1;
    std::uint32_t lens[1] = {2};
    local.dim_lens = builder.add_dim_lens(lens);
    program.vars.push_back(local);
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::VarDecl param = w17_var_decl(builder, kParam, kClassTag, "p");
    param.dims = 1;
    program.vars.push_back(param);
    const std::uint32_t param_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("ClassArray");
    dll.dll_name = builder.intern("probe.dll");
    dll.func_name = builder.intern("@class_array");
    dll.params = ast::Range{param_index, 1};
    program.dlls.push_back(dll);
    ast::Method method;
    method.name = builder.intern("类数组写回");
    method.tag = kMethodTag;
    method.locals = ast::Range{local_index, 1};
    method.body = w17_block(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Dll, kDllTag,
                        {w17_variable(builder, kLocal)})});
    program.methods.push_back(method);
    // 对照方法：同一类数组局部、不调用 DLL。
    // C24-6：引用 arr[1].n 以保留该局部（否则 A2 裁剪后基线不构造/析构，
    // 与“调用 DLL 展平”一侧计数不可比）。
    ast::Method plain;
    plain.name = builder.intern("类数组只析构");
    plain.tag = kMethodTag + 1;
    plain.locals = ast::Range{local_index, 1};
    const ast::ExprId plain_element =
        w22_index_const(builder, w17_variable(builder, kLocal), 1);
    plain.body = w17_block(
        builder,
        {w17_assign(builder, w22_member_of(builder, plain_element, kFieldN),
                    w17_int_literal(builder, 0))});
    program.methods.push_back(plain);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dlls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dlls;
    options.class_model_vtable = true;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    codegen::MethodCodegenOptions plain_options;
    plain_options.class_model_vtable = true;
    auto baseline = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), plain_options);
    if (!generated.ok() || !baseline.ok()) {
        return fail("r14_dll_class_array_writeback: 生成失败");
    }
    if (generated.value().dll_calls != 1) {
        return fail("r14_dll_class_array_writeback: DLL 调用点计数不正确");
    }
    // 类元素写回：+0/标量覆盖、文本释放旧串 + 深拷贝、字节集不写回。
    if (generated.value().array_heap_allocs !=
            baseline.value().array_heap_allocs + 1 ||
        generated.value().array_heap_frees <
            baseline.value().array_heap_frees + 1) {
        return fail("r14_dll_class_array_writeback: 缺少展平/写回释放"
                    " (allocs " +
                    std::to_string(generated.value().array_heap_allocs) +
                    "/" + std::to_string(baseline.value().array_heap_allocs) +
                    ", frees " +
                    std::to_string(generated.value().array_heap_frees) + "/" +
                    std::to_string(baseline.value().array_heap_frees) + ")");
    }
    std::size_t malloc_sites = 0;
    std::size_t baseline_malloc_sites = 0;
    for (const codegen::GlobalFixup& fixup : generated.value().fixups) {
        if (fixup.symbol == "_krnl_MMalloc") ++malloc_sites;
    }
    for (const codegen::GlobalFixup& fixup : baseline.value().fixups) {
        if (fixup.symbol == "_krnl_MMalloc") ++baseline_malloc_sites;
    }
    if (malloc_sites < baseline_malloc_sites + 2) {
        return fail("r14_dll_class_array_writeback: 文本写回未走深拷贝"
                    " (MMalloc 调用点 " +
                    std::to_string(malloc_sites) + "/" +
                    std::to_string(baseline_malloc_sites) + ")");
    }
    if (!w25_has_fixup(generated.value(), "_krnl_MMalloc") ||
        !w25_has_fixup(generated.value(), "_krnl_MFree")) {
        return fail("r14_dll_class_array_writeback: 缺少临时块分配/释放");
    }
    return {};
}

// R14-3：非 vtable 模式（LinkImage/EPK 或 ECXX_CLASS_MODEL_VTABLE=0）必须
// 明确报错，绝不把 runtime_id 当对象头传给 DLL。
Status test_r14_dll_class_array_requires_vtable() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kClassTag = 0x495E2031u;
    constexpr std::uint32_t kField = 0x0B5E2031u;
    constexpr std::uint32_t kLocal = 0x255E2031u;
    constexpr std::uint32_t kParam = 0x255E2032u;
    constexpr std::uint32_t kDllTag = 0x0A5E2031u;
    constexpr std::uint32_t kMethodTag = 0x045E2031u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, kField, kInt, "n"));
    ast::Assembly klass;
    klass.name = builder.intern("无表类");
    klass.tag = kClassTag;
    klass.members = ast::Range{0, 1};
    program.assemblies.push_back(klass);
    ast::VarDecl local = w17_var_decl(builder, kLocal, kClassTag, "arr");
    local.dims = 1;
    std::uint32_t lens[1] = {1};
    local.dim_lens = builder.add_dim_lens(lens);
    program.vars.push_back(local);
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::VarDecl param = w17_var_decl(builder, kParam, kClassTag, "p");
    param.dims = 1;
    program.vars.push_back(param);
    const std::uint32_t param_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("ClassArray");
    dll.dll_name = builder.intern("probe.dll");
    dll.func_name = builder.intern("@class_array");
    dll.params = ast::Range{param_index, 1};
    program.dlls.push_back(dll);
    ast::Method method;
    method.name = builder.intern("类数组无表");
    method.tag = kMethodTag;
    method.locals = ast::Range{local_index, 1};
    method.body = w17_block(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Dll, kDllTag,
                        {w17_variable(builder, kLocal)})});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dlls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dlls;
    options.class_model_vtable = false;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (generated.ok()) {
        return fail("r14_dll_class_array_requires_vtable: 应明确报错");
    }
    if (generated.status().message().find("requires class vtable model") ==
        std::string::npos) {
        return fail("r14_dll_class_array_requires_vtable: 诊断文案不正确: " +
                    generated.status().message());
    }
    return {};
}

// B16-2：ECL `-p` EPK 金标准（tmp/r15-1/epkcls，经 el.exe 运行）确认
// LinkImage/EPK 类元素数组线格式与 COFF 同构（递归 pack(1)、+0=const vtable、
// 写回字段），故 LinkImage 不再拒绝，与 COFF 共用展平/写回路径。
Status test_r15_dll_class_array_link_image_supported() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kClassTag = 0x49D52031u;
    constexpr std::uint32_t kField = 0x03D52031u;
    constexpr std::uint32_t kLocal = 0x25D52031u;
    constexpr std::uint32_t kParam = 0x25D52032u;
    constexpr std::uint32_t kDllTag = 0x0AD52031u;
    constexpr std::uint32_t kMethodTag = 0x04D52031u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, kField, kInt, "n"));
    ast::Assembly klass;
    klass.name = builder.intern("槽类");
    klass.tag = kClassTag;
    klass.members = ast::Range{0, 1};
    program.assemblies.push_back(klass);
    ast::VarDecl local = w17_var_decl(builder, kLocal, kClassTag, "arr");
    local.dims = 1;
    std::uint32_t lens[1] = {1};
    local.dim_lens = builder.add_dim_lens(lens);
    program.vars.push_back(local);
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::VarDecl param = w17_var_decl(builder, kParam, kClassTag, "p");
    param.dims = 1;
    program.vars.push_back(param);
    const std::uint32_t param_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("ClassArray");
    dll.dll_name = builder.intern("probe.dll");
    dll.func_name = builder.intern("@class_array");
    dll.params = ast::Range{param_index, 1};
    program.dlls.push_back(dll);
    ast::Method method;
    method.name = builder.intern("类数组");
    method.tag = kMethodTag;
    method.locals = ast::Range{local_index, 1};
    method.body = w17_block(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Dll, kDllTag,
                        {w17_variable(builder, kLocal)})});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dlls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dlls;
    options.class_model_vtable = true;
    options.call_abi = codegen::CallAbi::kLinkImage;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) {
        return fail("r15_dll_class_array_link_image: 不应报错: " +
                    generated.status().message());
    }
    const codegen::GeneratedMethod& generated_method = generated.value();
    if (generated_method.dll_calls != 1) {
        return fail("r15_dll_class_array_link_image: DLL 调用数不正确: " +
                    std::to_string(generated_method.dll_calls));
    }
    // 类元素数组需展平临时块 + 调用后写回 + 释放临时块。
    if (generated_method.array_heap_allocs < 1 ||
        generated_method.array_heap_frees < 1) {
        return fail("r15_dll_class_array_link_image: 缺少展平临时块分配/释放");
    }
    return {};
}

// R14-3：文本元素数组所有权。ECL 直传内部 char* 数据区，DLL 可把元素
// 槽改成任意外部指针；ecxx 清理该数组时不得逐元素 MFree（探针 refprobe
// rc 127→0）。定长文本数组块 owned=0，因此整个方法不应出现 MFree。
Status test_r14_dll_text_array_ownership() {
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kLocal = 0x255E2041u;
    constexpr std::uint32_t kParam = 0x255E2042u;
    constexpr std::uint32_t kDllTag = 0x0A5E2041u;
    constexpr std::uint32_t kMethodTag = 0x045E2041u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    ast::VarDecl local = w17_var_decl(builder, kLocal, kText, "texts");
    local.dims = 1;
    std::uint32_t lens[1] = {2};
    local.dim_lens = builder.add_dim_lens(lens);
    program.vars.push_back(local);
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::VarDecl param = w17_var_decl(builder, kParam, kText, "p");
    param.dims = 1;
    program.vars.push_back(param);
    const std::uint32_t param_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("TextArray");
    dll.dll_name = builder.intern("probe.dll");
    dll.func_name = builder.intern("@text_array");
    dll.params = ast::Range{param_index, 1};
    program.dlls.push_back(dll);
    ast::Method method;
    method.name = builder.intern("文本数组所有权");
    method.tag = kMethodTag;
    method.locals = ast::Range{local_index, 1};
    method.body = w17_block(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Dll, kDllTag,
                        {w17_variable(builder, kLocal)})});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dlls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dlls;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) {
        return fail("r14_dll_text_array_ownership: " +
                    generated.status().message());
    }
    // 只剩方法尾声的“块 owned 释放”条件分支（1 个 MFree 调用点）；
    // DLL 实参的文本元素循环不应再发射（旧实现为元素循环 + 块 = 2）。
    if (generated.value().array_heap_frees != 1) {
        return fail("r14_dll_text_array_ownership: 文本数组元素仍被释放 (frees=" +
                    std::to_string(generated.value().array_heap_frees) + ")");
    }

    // 对照：同样的定长文本数组不传给 DLL 时，尾声仍逐元素释放
    // （元素循环 + owned 块 = 2 个 MFree 调用点），确认修复只作用于
    // “DLL 可改写元素”的数组，不是整体关闭元素清理。
    ast::Program plain;
    ast::AstBuilder plain_builder(plain.arena);
    plain.libraries.push_back(plain_builder.intern("krnln"));
    ast::VarDecl plain_local =
        w17_var_decl(plain_builder, kLocal, kText, "texts");
    plain_local.dims = 1;
    plain_local.dim_lens = plain_builder.add_dim_lens(lens);
    plain.vars.push_back(plain_local);
    ast::Method plain_method;
    plain_method.name = plain_builder.intern("无DLL文本数组");
    plain_method.tag = kMethodTag;
    plain_method.locals = ast::Range{0, 1};
    // C24-6：引用 texts[1] 以保留该局部（A2 裁剪会让未引用数组不构造/
    // 不清理，对照就失去“元素清理仍开启”的意义）。
    plain_method.body = w17_block(
        plain_builder,
        {w17_assign(
            plain_builder,
            w22_index_const(plain_builder, w17_variable(plain_builder, kLocal),
                            1),
            w25_text_literal(plain_builder, "x"))});
    plain.methods.push_back(plain_method);
    auto plain_layout = codegen::build_program_data_layout(plain);
    if (!plain_layout.ok()) return plain_layout.status();
    auto plain_generated = codegen::generate_method_ex(
        plain, plain.methods[0], plain_layout.value(),
        codegen::MethodCodegenOptions{});
    if (!plain_generated.ok()) {
        return fail("r14_dll_text_array_ownership(对照): " +
                    plain_generated.status().message());
    }
    if (plain_generated.value().array_heap_frees < 2) {
        return fail("r14_dll_text_array_ownership: 对照文本数组不应关闭元素清理"
                    " (frees=" +
                    std::to_string(plain_generated.value().array_heap_frees) +
                    ")");
    }
    return {};
}

// R15-1：结构元素数组的递归展平/写回。元素含窄标量、文本、嵌套结构、
// 整数成员数组；旧实现对这些形态报 "nested/array members"。
Status test_r15_dll_struct_array_recursive() {
    constexpr std::uint32_t kByte = 0x80000101u;
    constexpr std::uint32_t kShort = 0x80000201u;
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kInnerTag = 0x0A152001u;
    constexpr std::uint32_t kOuterTag = 0x0A152002u;
    constexpr std::uint32_t kArTag = 0x0B152010u;
    constexpr std::uint32_t kLocal = 0x25152001u;
    constexpr std::uint32_t kParam = 0x25152002u;
    constexpr std::uint32_t kDllTag = 0x0A152011u;
    constexpr std::uint32_t kMethodTag = 0x04152001u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    w20c1_add_type(program, builder, kInnerTag, "内层",
                   {{0x0B152001u, kInt, "ni"},
                    {0x0B152002u, kText, "nt"}});
    const std::uint32_t outer_begin =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, 0x0B152011u, kByte, "b"));
    program.vars.push_back(w17_var_decl(builder, 0x0B152012u, kShort, "sh"));
    program.vars.push_back(w17_var_decl(builder, 0x0B152013u, kInt, "i"));
    program.vars.push_back(w17_var_decl(builder, 0x0B152014u, kText, "t"));
    program.vars.push_back(
        w17_var_decl(builder, 0x0B152015u, kInnerTag, "inner"));
    ast::VarDecl ar = w17_var_decl(builder, kArTag, kInt, "ar");
    ar.dims = 1;
    std::uint32_t lens[1] = {3};
    ar.dim_lens = builder.add_dim_lens(lens);
    program.vars.push_back(ar);
    ast::TypeDecl outer;
    outer.tag = kOuterTag;
    outer.name = builder.intern("外层");
    outer.members = ast::Range{outer_begin, 6};
    program.types.push_back(outer);

    ast::VarDecl local = w17_var_decl(builder, kLocal, kOuterTag, "arr");
    local.dims = 1;
    std::uint32_t count_lens[1] = {1};
    local.dim_lens = builder.add_dim_lens(count_lens);
    program.vars.push_back(local);
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::VarDecl param = w17_var_decl(builder, kParam, kOuterTag, "p");
    param.dims = 1;
    program.vars.push_back(param);
    const std::uint32_t param_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("NestedStructArray");
    dll.dll_name = builder.intern("probe.dll");
    dll.func_name = builder.intern("@nest_struct_array");
    dll.params = ast::Range{param_index, 1};
    program.dlls.push_back(dll);
    ast::Method method;
    method.name = builder.intern("嵌套结构数组");
    method.tag = kMethodTag;
    method.locals = ast::Range{local_index, 1};
    method.body = w17_block(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Dll, kDllTag,
                        {w17_variable(builder, kLocal)})});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dlls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dlls;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) return generated.status();
    if (generated.value().dll_calls != 1) {
        return fail("r15_dll_struct_array_recursive: DLL 调用点计数不正确");
    }
    // 嵌套成员数组写回走 MOtherHelp(2) COW 守卫；展平/写回需要临时块。
    if (!w25_has_fixup(generated.value(), "_krnl_MOtherHelp")) {
        return fail("r15_dll_struct_array_recursive: 标量成员数组写回缺少 "
                    "MOtherHelp(2) COW");
    }
    if (!w25_has_fixup(generated.value(), "_krnl_MMalloc") ||
        !w25_has_fixup(generated.value(), "_krnl_MFree")) {
        return fail("r15_dll_struct_array_recursive: 缺少临时块分配/释放");
    }
    return {};
}

// R15-1：类元素数组线宽 = 递归 pack(1)，与 class.size 无关。窄成员类
// （b/sh/i/t，class.size=20）线宽 15B；临时块必须按 15 分配。
Status test_r15_dll_class_array_narrow_wire() {
    constexpr std::uint32_t kByte = 0x80000101u;
    constexpr std::uint32_t kShort = 0x80000201u;
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kClassTag = 0x49521001u;
    constexpr std::uint32_t kLocal = 0x25521001u;
    constexpr std::uint32_t kParam = 0x25521002u;
    constexpr std::uint32_t kDllTag = 0x0A521001u;
    constexpr std::uint32_t kMethodTag = 0x04521001u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, 0x0B521001u, kByte, "b"));
    program.vars.push_back(w17_var_decl(builder, 0x0B521002u, kShort, "sh"));
    program.vars.push_back(w17_var_decl(builder, 0x0B521003u, kInt, "i"));
    program.vars.push_back(w17_var_decl(builder, 0x0B521004u, kText, "t"));
    ast::Assembly klass;
    klass.name = builder.intern("窄类");
    klass.tag = kClassTag;
    klass.members = ast::Range{0, 4};
    program.assemblies.push_back(klass);
    ast::VarDecl local = w17_var_decl(builder, kLocal, kClassTag, "arr");
    local.dims = 1;
    std::uint32_t lens[1] = {1};
    local.dim_lens = builder.add_dim_lens(lens);
    program.vars.push_back(local);
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::VarDecl param = w17_var_decl(builder, kParam, kClassTag, "p");
    param.dims = 1;
    program.vars.push_back(param);
    const std::uint32_t param_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("NarrowClassArray");
    dll.dll_name = builder.intern("probe.dll");
    dll.func_name = builder.intern("@narrow_class_array");
    dll.params = ast::Range{param_index, 1};
    program.dlls.push_back(dll);
    ast::Method method;
    method.name = builder.intern("窄类数组");
    method.tag = kMethodTag;
    method.locals = ast::Range{local_index, 1};
    method.body = w17_block(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Dll, kDllTag,
                        {w17_variable(builder, kLocal)})});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dlls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dlls;
    options.class_model_vtable = true;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) return generated.status();
    // `imul eax,eax,0xf`（69 C0 0F 00 00 00）：临时块按 15B 元素线宽。
    static const std::uint8_t kWire15Imul[] = {0x69, 0xC0, 0x0F,
                                               0x00, 0x00, 0x00};
    if (std::search(generated.value().code.begin(),
                    generated.value().code.end(), std::begin(kWire15Imul),
                    std::end(kWire15Imul)) ==
        generated.value().code.end()) {
        return fail("r15_dll_class_array_narrow_wire: 临时块未按 15B 线宽分配");
    }
    return {};
}

// R15-1：结构里的类成员递归内联（含 +0 合成头）。旧实现报
// "DLL struct class member"。
Status test_r15_dll_nested_class_member() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kClassTag = 0x49521101u;
    constexpr std::uint32_t kStructTag = 0x0A521101u;
    constexpr std::uint32_t kLocal = 0x25521101u;
    constexpr std::uint32_t kParam = 0x25521102u;
    constexpr std::uint32_t kDllTag = 0x0A521111u;
    constexpr std::uint32_t kMethodTag = 0x04521101u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, 0x0B521101u, kInt, "z"));
    program.vars.push_back(w17_var_decl(builder, 0x0B521102u, kText, "zt"));
    ast::Assembly klass;
    klass.name = builder.intern("子类");
    klass.tag = kClassTag;
    klass.members = ast::Range{0, 2};
    program.assemblies.push_back(klass);
    w20c1_add_type(program, builder, kStructTag, "容器",
                   {{0x0B521111u, kInt, "a"},
                    {0x0B521112u, kClassTag, "sub"}});
    program.vars.push_back(
        w17_var_decl(builder, kLocal, kStructTag, "s"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    program.vars.push_back(
        w17_var_decl(builder, kParam, kStructTag, "p"));
    const std::uint32_t param_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("NestedClassMember");
    dll.dll_name = builder.intern("probe.dll");
    dll.func_name = builder.intern("@nested_class_member");
    dll.params = ast::Range{param_index, 1};
    program.dlls.push_back(dll);
    ast::Method method;
    method.name = builder.intern("嵌套类成员");
    method.tag = kMethodTag;
    method.locals = ast::Range{local_index, 1};
    method.body = w17_block(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Dll, kDllTag,
                        {w17_variable(builder, kLocal)})});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dlls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dlls;
    options.class_model_vtable = true;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) return generated.status();
    if (!w25_has_fixup(generated.value(), "_krnl_MMalloc") ||
        !w25_has_fixup(generated.value(), "_krnl_MFree")) {
        return fail("r15_dll_nested_class_member: 缺少结构临时块分配/释放");
    }
    return {};
}

// R15-1（C）：曾传给 DLL 的文本数组元素释放走 `_ecxx_safe_text_free`
// （HeapValidate 门控），不再直接逐元素 MFree。
Status test_r15_textarr_safe_free() {
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kLocal = 0x25521201u;
    constexpr std::uint32_t kParam = 0x25521202u;
    constexpr std::uint32_t kDllTag = 0x0A521201u;
    constexpr std::uint32_t kMethodTag = 0x04521201u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    ast::VarDecl local = w17_var_decl(builder, kLocal, kText, "texts");
    local.dims = 1;
    std::uint32_t lens[1] = {2};
    local.dim_lens = builder.add_dim_lens(lens);
    program.vars.push_back(local);
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::VarDecl param = w17_var_decl(builder, kParam, kText, "p");
    param.dims = 1;
    program.vars.push_back(param);
    const std::uint32_t param_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("TextArray");
    dll.dll_name = builder.intern("probe.dll");
    dll.func_name = builder.intern("@text_array");
    dll.params = ast::Range{param_index, 1};
    program.dlls.push_back(dll);
    ast::Method method;
    method.name = builder.intern("文本安全释放");
    method.tag = kMethodTag;
    method.locals = ast::Range{local_index, 1};
    method.body = w17_block(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Dll, kDllTag,
                        {w17_variable(builder, kLocal)})});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dlls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dlls;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) return generated.status();
    if (!w25_has_fixup(generated.value(), "_GetProcessHeap@0") ||
        !w25_has_fixup(generated.value(), "_HeapValidate@12")) {
        return fail("r15_textarr_safe_free: 缺少 HeapValidate 安全释放 helper");
    }
    // 元素循环走 helper，不再直接计数 MFree；仅块 owned 释放 1 个。
    if (generated.value().array_heap_frees != 1) {
        return fail("r15_textarr_safe_free: 文本元素仍直接 MFree (frees=" +
                    std::to_string(generated.value().array_heap_frees) + ")");
    }
    // R17-6：LinkImage/EPK 不再整段跳过元素释放。safe-free 退回 epk-aware
    // free（此处 epk_dispatch 为空 → `_krnl_MFree`，运行期经 help+0x20 到
    // 宿主 ecxx_epk_mfree 的进程堆门控）；元素循环 + 块释放至少 2 个引用。
    options.call_abi = codegen::CallAbi::kLinkImage;
    auto link_image = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!link_image.ok()) return link_image.status();
    const std::size_t link_frees =
        w25_count_fixups(link_image.value(), "__ecxx_help_0x20");
    if (link_frees < 2) {
        return fail("r15_textarr_safe_free: LinkImage 仍跳过文本元素释放 "
                    "(MFree refs=" + std::to_string(link_frees) + ")");
    }
    if (w25_has_fixup(link_image.value(), "_HeapValidate@12")) {
        return fail("r15_textarr_safe_free: LinkImage 不应引用 HeapValidate");
    }
    return {};
}

// R15-1（C）：成员文本数组同样登记为“DLL 可改写”，容器析构时元素走
// 安全释放。
Status test_r15_textarr_member_safe_free() {
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kTaTag = 0x0B521301u;
    constexpr std::uint32_t kStructTag = 0x0A521301u;
    constexpr std::uint32_t kLocal = 0x25521301u;
    constexpr std::uint32_t kParam = 0x25521302u;
    constexpr std::uint32_t kDllTag = 0x0A521311u;
    constexpr std::uint32_t kMethodTag = 0x04521301u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t begin =
        static_cast<std::uint32_t>(program.vars.size());
    ast::VarDecl ta = w17_var_decl(builder, kTaTag, kText, "ta");
    ta.dims = 1;
    std::uint32_t lens[1] = {2};
    ta.dim_lens = builder.add_dim_lens(lens);
    program.vars.push_back(ta);
    ast::TypeDecl st;
    st.tag = kStructTag;
    st.name = builder.intern("成员文本数组容器");
    st.members = ast::Range{begin, 1};
    program.types.push_back(st);
    program.vars.push_back(
        w17_var_decl(builder, kLocal, kStructTag, "s"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::VarDecl param = w17_var_decl(builder, kParam, kText, "p");
    param.dims = 1;
    program.vars.push_back(param);
    const std::uint32_t param_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("TextArray");
    dll.dll_name = builder.intern("probe.dll");
    dll.func_name = builder.intern("@text_array");
    dll.params = ast::Range{param_index, 1};
    program.dlls.push_back(dll);
    ast::Method method;
    method.name = builder.intern("成员文本安全释放");
    method.tag = kMethodTag;
    method.locals = ast::Range{local_index, 1};
    method.body = w17_block(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Dll, kDllTag,
                        {w20c1_member(builder, kLocal, kTaTag, "ta")})});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dlls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dlls;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) return generated.status();
    if (!w25_has_fixup(generated.value(), "_GetProcessHeap@0") ||
        !w25_has_fixup(generated.value(), "_HeapValidate@12")) {
        return fail("r15_textarr_member_safe_free: 成员文本数组未走安全释放");
    }
    // R17-6：LinkImage/EPK 成员文本数组同样登记并走 safe-free（宿主门控）。
    options.call_abi = codegen::CallAbi::kLinkImage;
    auto link_image = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!link_image.ok()) return link_image.status();
    if (w25_count_fixups(link_image.value(), "__ecxx_help_0x20") < 2) {
        return fail("r15_textarr_member_safe_free: LinkImage 成员文本数组"
                    "未走元素释放");
    }
    return {};
}

// R15-1（D）：空动态文本数组。方法序言为 `文本型,"0"` 建 [1][0] 块；
// DLL 调用点对仍为空的块压共享空数组数据区（非 NULL）。
Status test_r15_empty_text_array() {
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kLocal = 0x25521401u;
    constexpr std::uint32_t kParam = 0x25521402u;
    constexpr std::uint32_t kDllTag = 0x0A521401u;
    constexpr std::uint32_t kMethodTag = 0x04521401u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    ast::VarDecl local = w17_var_decl(builder, kLocal, kText, "texts");
    local.dims = 1;
    std::uint32_t lens[1] = {0};
    local.dim_lens = builder.add_dim_lens(lens);
    program.vars.push_back(local);
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::VarDecl param = w17_var_decl(builder, kParam, kText, "p");
    param.dims = 1;
    program.vars.push_back(param);
    const std::uint32_t param_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("TextArray");
    dll.dll_name = builder.intern("probe.dll");
    dll.func_name = builder.intern("@text_array");
    dll.params = ast::Range{param_index, 1};
    program.dlls.push_back(dll);
    ast::Method method;
    method.name = builder.intern("空文本数组");
    method.tag = kMethodTag;
    method.locals = ast::Range{local_index, 1};
    method.body = w17_block(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Dll, kDllTag,
                        {w17_variable(builder, kLocal)})});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dlls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dlls;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) return generated.status();
    // 共享空数组块 {nDims=1, dim0=0, 元素0=0}（R17-6：12B，补 0 槽）。
    const codegen::StaticBlock* empty_block = nullptr;
    for (const codegen::StaticBlock& block : generated.value().static_blocks) {
        if (block.symbol.rfind("__ecxx_bin_empty_array_m", 0) == 0) {
            empty_block = &block;
            break;
        }
    }
    if (empty_block == nullptr || empty_block->bytes.size() < 12 ||
        empty_block->bytes[0] != 1 || empty_block->bytes[4] != 0 ||
        empty_block->bytes[5] != 0 || empty_block->bytes[6] != 0 ||
        empty_block->bytes[7] != 0 || empty_block->bytes[8] != 0 ||
        empty_block->bytes[9] != 0 || empty_block->bytes[10] != 0 ||
        empty_block->bytes[11] != 0) {
        return fail("r15_empty_text_array: 缺少共享空数组块 {1,0,0}");
    }
    if (!w25_has_fixup(generated.value(), empty_block->symbol)) {
        return fail("r15_empty_text_array: DLL 调用点未引用空数组块");
    }
    // 动态文本局部数组序言 MMalloc(8) + 方法退出 owned 释放。
    if (!w25_has_fixup(generated.value(), "_krnl_MMalloc") ||
        !w25_has_fixup(generated.value(), "_krnl_MFree")) {
        return fail("r15_empty_text_array: 缺少动态文本数组序言分配/释放");
    }
    return {};
}

// R21-C1（R21-R4 §1）：空文本数组传给 DLL 必须是非 NULL 数据区指针，
// 元素是 4B char* 指针槽，没有长度前缀。用方法形参（JIT 传 0）触发
// 空块兜底，运行期在 `_krnl_MCallDllCmd` 替身里观察实际压栈指针：
//   数据区 = 块 + 4 + 4*nDims = 块 + 8
//   块头 [nDims=1][dim0=0]，元素 0 槽 = 0（4B char*），
//   因此 p[-8]=1、p[-4]=0、p[0]=0，且调用路径零 MMalloc。
Status test_r21_dll_text_array_empty_nonnull() {
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kParam = 0x255E2101u;
    constexpr std::uint32_t kDllTag = 0x0A5E2101u;
    constexpr std::uint32_t kMethodTag = 0x045E2101u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    ast::VarDecl param = w17_var_decl(builder, kParam, kText, "p");
    param.dims = 1;  // 动态文本数组：JIT 传 0 走空块兜底
    program.vars.push_back(param);
    const std::uint32_t param_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("TextArray");
    dll.dll_name = builder.intern("probe.dll");
    // 无 '@' = stdcall：调用方不额外 add esp，替身用 ret 4 清一个实参。
    dll.func_name = builder.intern("probe_text_array");
    dll.params = ast::Range{param_index, 1};
    program.dlls.push_back(dll);
    ast::Method method;
    method.name = builder.intern("空文本数组形参");
    method.tag = kMethodTag;
    method.params = ast::Range{param_index, 1};
    method.body = w17_block(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Dll, kDllTag,
                        {w17_variable(builder, kParam)})});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dlls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dlls;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) {
        return fail("r21_dll_text_array_empty_nonnull: " +
                    generated.status().message());
    }
    // 文本数组直传内部数据区：不得为调用点分配临时数组。
    if (w25_has_fixup(generated.value(), "_krnl_MMalloc")) {
        return fail("r21_dll_text_array_empty_nonnull: "
                    "空文本数组调用点不应分配临时数组");
    }
    const codegen::StaticBlock* empty_block = nullptr;
    for (const codegen::StaticBlock& block : generated.value().static_blocks) {
        if (block.symbol.rfind("__ecxx_bin_empty_array_m", 0) == 0) {
            empty_block = &block;
            break;
        }
    }
    if (empty_block == nullptr || empty_block->bytes.size() < 12) {
        return fail("r21_dll_text_array_empty_nonnull: "
                    "缺少 12B 共享空数组块");
    }
    if (empty_block->bytes[0] != 1) {
        return fail("r21_dll_text_array_empty_nonnull: "
                    "空数组头 nDims 不是 1");
    }
    for (std::size_t i = 4; i < 12; ++i) {
        if (empty_block->bytes[i] != 0) {
            return fail("r21_dll_text_array_empty_nonnull: "
                        "空数组 dim0/元素槽不是 0");
        }
    }
    if (!w25_has_fixup(generated.value(), empty_block->symbol)) {
        return fail("r21_dll_text_array_empty_nonnull: "
                    "DLL 调用点未引用空数组块");
    }

    W17JitMemory memory;
    if (auto status = w17_prepare(generated.value(), layout.value(), memory);
        !status.ok()) {
        return status;
    }
    g_r21_dll_arg = nullptr;
    g_r21_dll_calls = 0;
    ecxx_jit_invoke1(memory.code, 0);  // 形参 = NULL（未分配块）
    if (g_r21_dll_calls != 1) {
        return fail("r21_dll_text_array_empty_nonnull: DLL 调用次数=" +
                    std::to_string(g_r21_dll_calls));
    }
    if (g_r21_dll_arg == nullptr) {
        return fail("r21_dll_text_array_empty_nonnull: "
                    "空文本数组传给 DLL 的是 NULL");
    }
    const auto* words = static_cast<const std::uint32_t*>(g_r21_dll_arg);
    if (words[-2] != 1) {
        return fail("r21_dll_text_array_empty_nonnull: "
                    "块头 nDims 不是 1");
    }
    if (words[-1] != 0) {
        return fail("r21_dll_text_array_empty_nonnull: "
                    "块头 dim0 不是 0");
    }
    if (words[0] != 0) {
        return fail("r21_dll_text_array_empty_nonnull: "
                    "元素 0 不是 4B NULL char* 槽");
    }
    return {};
}

// R21-C1（R21-R4 §2）：窄成员类的双层布局。
//   内部对象块 class.size = 4B 头 + b(4B 槽) + sh(4B) + i(4B) + t(4B) = 20；
//   DLL 线格式递归 pack(1) = 4 + 1 + 2 + 4 + 4 = 15，无填充。
// codegen 临时块必须按 15B 线宽（imul ...,0xf），而不是 class.size。
Status test_r21_class_narrow_wire_layout() {
    constexpr std::uint32_t kByte = 0x80000101u;
    constexpr std::uint32_t kShort = 0x80000201u;
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kClassTag = 0x49522101u;
    constexpr std::uint32_t kLocal = 0x25522101u;
    constexpr std::uint32_t kParam = 0x25522102u;
    constexpr std::uint32_t kDllTag = 0x0A522101u;
    constexpr std::uint32_t kMethodTag = 0x04522101u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, 0x0B522101u, kByte, "b"));
    program.vars.push_back(w17_var_decl(builder, 0x0B522102u, kShort, "sh"));
    program.vars.push_back(w17_var_decl(builder, 0x0B522103u, kInt, "i"));
    program.vars.push_back(w17_var_decl(builder, 0x0B522104u, kText, "t"));
    ast::Assembly klass;
    klass.name = builder.intern("类窄");
    klass.tag = kClassTag;
    klass.members = ast::Range{0, 4};
    program.assemblies.push_back(klass);
    ast::VarDecl local = w17_var_decl(builder, kLocal, kClassTag, "arr");
    local.dims = 1;
    std::uint32_t lens[1] = {1};
    local.dim_lens = builder.add_dim_lens(lens);
    program.vars.push_back(local);
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::VarDecl param = w17_var_decl(builder, kParam, kClassTag, "p");
    param.dims = 1;
    program.vars.push_back(param);
    const std::uint32_t param_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("NarrowClassArray");
    dll.dll_name = builder.intern("probe.dll");
    dll.func_name = builder.intern("probe_cls_dump");
    dll.params = ast::Range{param_index, 1};
    program.dlls.push_back(dll);
    ast::Method method;
    method.name = builder.intern("窄类数组");
    method.tag = kMethodTag;
    method.locals = ast::Range{local_index, 1};
    method.body = w17_block(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Dll, kDllTag,
                        {w17_variable(builder, kLocal)})});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::ClassLayout* info =
        layout.value().find_class(kClassTag);
    if (info == nullptr) {
        return fail("r21_class_narrow_wire_layout: 缺少类布局");
    }
    // 内部对象块：+0 是 4B 头，b/sh/i/t 各占 4B 槽，无填充。
    if (info->size != 20) {
        return fail("r21_class_narrow_wire_layout: class.size=" +
                    std::to_string(info->size) + "（期望 20）");
    }
    if (info->fields.size() != 4) {
        return fail("r21_class_narrow_wire_layout: 字段数=" +
                    std::to_string(info->fields.size()));
    }
    const std::uint32_t kSlotOffsets[4] = {4, 8, 12, 16};
    for (std::size_t i = 0; i < info->fields.size(); ++i) {
        if (info->fields[i].offset != kSlotOffsets[i] ||
            info->fields[i].size != 4) {
            return fail("r21_class_narrow_wire_layout: 字段 " +
                        std::to_string(i) + " offset=" +
                        std::to_string(info->fields[i].offset) + " size=" +
                        std::to_string(info->fields[i].size) +
                        "（期望 4B 槽连续无填充）");
        }
    }

    codegen::DllCallTable dlls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dlls;
    options.class_model_vtable = true;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) return generated.status();
    // 临时块按 15B 元素线宽（4B +0 头 + 1B b + 2B sh + 4B i + 4B t）。
    static const std::uint8_t kWire15Imul[] = {0x69, 0xC0, 0x0F,
                                               0x00, 0x00, 0x00};
    if (std::search(generated.value().code.begin(),
                    generated.value().code.end(), std::begin(kWire15Imul),
                    std::end(kWire15Imul)) ==
        generated.value().code.end()) {
        return fail("r21_class_narrow_wire_layout: "
                    "临时块未按 15B 线宽分配");
    }
    return {};
}

// R14-3：标量结构形参写回。文本成员按 ECL“释放旧串 + 深拷贝”（不采纳
// DLL 静态指针，旧实现导致 rc=127），字节集成员不写回。
Status test_r14_dll_struct_scalar_text_deep_copy() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kBin = 0x80000005u;
    constexpr std::uint32_t kStructTag = 0x0A5E2051u;
    constexpr std::uint32_t kLocal = 0x255E2051u;
    constexpr std::uint32_t kParam = 0x255E2052u;
    constexpr std::uint32_t kDllTag = 0x0A5E2052u;
    constexpr std::uint32_t kMethodTag = 0x045E2051u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    w20c1_add_type(program, builder, kStructTag, "S",
                   {{0x0B5E2051u, kInt, "a"},
                    {0x0B5E2052u, kText, "t"},
                    {0x0B5E2053u, kBin, "b"}});
    program.vars.push_back(w17_var_decl(builder, kLocal, kStructTag, "v"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::VarDecl param = w17_var_decl(builder, kParam, kStructTag, "p");
    program.vars.push_back(param);
    const std::uint32_t param_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("StructScalar");
    dll.dll_name = builder.intern("probe.dll");
    dll.func_name = builder.intern("@struct_scalar");
    dll.params = ast::Range{param_index, 1};
    program.dlls.push_back(dll);
    ast::Method method;
    method.name = builder.intern("标量结构写回");
    method.tag = kMethodTag;
    method.locals = ast::Range{local_index, 1};
    method.body = w17_block(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Dll, kDllTag,
                        {w17_variable(builder, kLocal)})});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dlls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dlls;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) {
        return fail("r14_dll_struct_scalar_text_deep_copy: " +
                    generated.status().message());
    }
    // 文本写回先释放旧串（MFree），再深拷贝：深拷贝走 textcopy helper，
    // helper 体内的 `_krnl_MMalloc` 在方法里新增一条 MMalloc 调用
    // （结构局部序言自身 1 条；旧实现直接采纳 DLL 指针，不会多出这条）。
    std::size_t malloc_fixups = 0;
    for (const codegen::GlobalFixup& fixup : generated.value().fixups) {
        if (fixup.symbol == "_krnl_MMalloc") ++malloc_fixups;
    }
    if (!w25_has_fixup(generated.value(), "_krnl_MFree") ||
        malloc_fixups < 2) {
        return fail("r14_dll_struct_scalar_text_deep_copy: 文本写回缺少"
                    "释放旧串/深拷贝 (MMalloc=" +
                    std::to_string(malloc_fixups) + ")");
    }
    return {};
}

// 消费者 DLL 声明参数类型悬空（模块私有类型旧 TAG）时，按实参结构布局。
Status test_w50e_dll_dangling_struct_type() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kStructTag = 0x0A5E0051u;
    constexpr std::uint32_t kDangling = 0x41C61C31u;
    constexpr std::uint32_t kLocal = 0x255E0051u;
    constexpr std::uint32_t kParam = 0x255E0052u;
    constexpr std::uint32_t kDllTag = 0x0A5E0051u;
    constexpr std::uint32_t kMethodTag = 0x045E0051u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    w20c1_add_type(program, builder, kStructTag, "P",
                   {{0x0B5E0051u, kInt, "a"}});
    program.vars.push_back(
        w17_var_decl(builder, kLocal, kStructTag, "v"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    program.vars.push_back(
        w17_var_decl(builder, kParam, kDangling, "p"));
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("TakeP");
    dll.dll_name = builder.intern("probe.dll");
    dll.func_name = builder.intern("@take_p");
    dll.params = ast::Range{static_cast<std::uint32_t>(program.vars.size()) - 1, 1};
    program.dlls.push_back(dll);
    ast::Method method;
    method.name = builder.intern("悬空类型");
    method.tag = kMethodTag;
    method.locals = ast::Range{local_index, 1};
    method.body = w17_block(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Dll, kDllTag,
                        {w17_variable(builder, kLocal)})});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dlls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dlls;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) {
        return fail("w50e_dll_dangling_struct_type: " +
                    generated.status().message());
    }
    return {};
}

// 批 3e 收尾：`选择` 双精度分支栈帧必须是 20B（cond 4 + true 8 + false 8）。
// 选择结果再转整数会写 [esp]/[esp+4]；旧实现 add esp,24 使 esp 越过帧，
// 覆盖保存的 ebp/返回地址并崩溃。JIT 直接执行返回 int 的该方法。
Status test_w50e_select_double_stack_balance() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kMethodTag = 0x045E0061u;
    constexpr std::uint32_t kSelect = 201u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    ast::Method method;
    method.name = builder.intern("select_double");
    method.tag = kMethodTag;
    method.ret_type = kInt;
    method.body = w17_block(
        builder,
        {w17_return(
            builder,
            w50e_call_expr(builder, ast::RefKind::Core, kSelect,
                           {w50b_bool_literal(builder, true),
                            w17_double_literal(builder, 1.0),
                            w17_double_literal(builder, 2.0)}))});
    program.methods.push_back(method);

    int result = 0;
    if (auto status = w17_run_int(program, result); !status.ok()) {
        return status;
    }
    if (result != 1) {
        return fail("w50e_select_double_stack_balance: result=" +
                    std::to_string(result) + " expected 1");
    }
    return {};
}

// 可空结构参数 + 是否为空 + 选择（双精度分支）：JIT 直接按
// (槽地址, 标志) 调用被调方，验证 20B 栈帧与可空标志读取。
Status test_w50e_optional_struct_select_runtime() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kStructTag = 0x0A5E0062u;
    constexpr std::uint32_t kParam = 0x255E0062u;
    constexpr std::uint32_t kMethodTag = 0x045E0062u;
    constexpr std::uint32_t kSelect = 201u;
    constexpr std::uint32_t kIsMissing = 203u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    w20c1_add_type(program, builder, kStructTag, "P",
                   {{0x0B5E0062u, kInt, "a"}});
    program.vars.push_back(w50_param(builder, kParam, kStructTag, "p", 6u));
    const std::uint32_t param_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::Method method;
    method.name = builder.intern("optional_select");
    method.tag = kMethodTag;
    method.ret_type = kInt;
    method.params = ast::Range{param_index, 1};
    const ast::ExprId missing =
        w50e_call_expr(builder, ast::RefKind::Core, kIsMissing,
                       {w17_variable(builder, kParam)});
    const ast::ExprId select = w50e_call_expr(
        builder, ast::RefKind::Core, kSelect,
        {missing, w17_double_literal(builder, 1.0),
         w17_double_literal(builder, 2.0)});
    method.body = w17_block(builder, {w17_return(builder, select)});
    program.methods.push_back(method);

    codegen::GeneratedMethod generated;
    codegen::ProgramDataLayout layout;
    if (auto status = w17_generate(program, generated, layout);
        !status.ok()) {
        return status;
    }
    W17JitMemory memory;
    if (auto status = w17_prepare(generated, layout, memory);
        !status.ok()) {
        return status;
    }
    const int missing_result = ecxx_jit_invoke_ptri(memory.code, nullptr, 0);
    if (missing_result != 1) {
        return fail("w50e_optional_struct_select_runtime: 空值 result=" +
                    std::to_string(missing_result) + " expected 1");
    }
    const int present_result = ecxx_jit_invoke_ptri(memory.code, nullptr, 1);
    if (present_result != 2) {
        return fail("w50e_optional_struct_select_runtime: 非空 result=" +
                    std::to_string(present_result) + " expected 2");
    }
    return {};
}

// ---------- 批 3f：通用型文本消费点 / 1024 表项 / krnln 字体元素 ----------




// P0：通用型（0x80000000）返回值进入库命令文本实参。ECL OBJ 证据：
// probe-wild5 对 `到半角(返回通用())` 生成
// `cmp ecx,0x80000004; ...; push dt=0x80000004; push 0; push eax`。
// ecxx 第一阶段只做编译期兼容：接受 ALL 并把 4B 值按文本指针编组。
Status test_w50f_all_text_library_argument() {
    constexpr std::uint32_t kAll = 0x80000000u;
    constexpr std::uint32_t kToHalfWidth = 87u;  // krnln `到半角`
    constexpr std::uint32_t kTargetTag = 0x045F0001u;
    constexpr std::uint32_t kCallerTag = 0x045F0002u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    ast::Method target;
    target.name = builder.intern("返回通用");
    target.tag = kTargetTag;
    target.ret_type = kAll;
    target.body = w17_block(
        builder, {w17_return(builder, w25_text_literal(builder, "X"))});
    ast::Method caller;
    caller.name = builder.intern("调用方");
    caller.tag = kCallerTag;
    caller.ret_type = 0x80000004u;
    const ast::ExprId all_call =
        w50_user_call(builder, kTargetTag, 0, {});
    caller.body = w17_block(
        builder, {w50_user_call_stmt(
                     builder, kTargetTag, 0, {}),
                 w17_return(builder,
                            w50e_call_expr(builder, ast::RefKind::Core,
                                           kToHalfWidth, {all_call}))});
    program.methods.push_back(target);
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    auto generated = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), options);
    if (!generated.ok()) return generated.status();
    const codegen::GeneratedMethod& code = generated.value();
    if (code.library_calls == 0) {
        return fail("w50f_all_text_library_argument: 未发出库命令调用");
    }
    if (!w25_has_u32(code, 0x80000004u)) {
        return fail("w50f_all_text_library_argument: MDATA dt 不是文本");
    }
    return {};
}

// P0：通用型返回值进入用户方法文本形参。
Status test_w50f_all_text_parameter() {
    constexpr std::uint32_t kAll = 0x80000000u;
    constexpr std::uint32_t kTargetTag = 0x045F0010u;
    constexpr std::uint32_t kSinkTag = 0x045F0011u;
    constexpr std::uint32_t kCallerTag = 0x045F0012u;
    constexpr std::uint32_t kParamTag = 0x255F0001u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w50_param(builder, kParamTag, 0x80000004u, "text"));
    ast::Method target;
    target.name = builder.intern("返回通用");
    target.tag = kTargetTag;
    target.ret_type = kAll;
    target.body = w17_block(
        builder, {w17_return(builder, w25_text_literal(builder, "X"))});
    ast::Method sink;
    sink.name = builder.intern("接收文本");
    sink.tag = kSinkTag;
    sink.ret_type = 0x80000301u;
    sink.params = ast::Range{0, 1};
    sink.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用方");
    caller.tag = kCallerTag;
    caller.body = w17_block(
        builder, {w50_user_call_stmt(
                     builder, kSinkTag, 0,
                     {w50_user_call(builder, kTargetTag, 0, {})})});
    program.methods.push_back(target);
    program.methods.push_back(sink);
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    auto generated = codegen::generate_method_ex(
        program, program.methods[2], layout.value(), options);
    if (!generated.ok()) return generated.status();
    if (generated.value().user_calls < 2) {
        return fail("w50f_all_text_parameter: 用户方法调用点不足");
    }
    return {};
}

// P0：文本属性赋值右值是通用型（ECL probe-wild5 MWriteProperty：
// value_lo=文本指针、value_hi=0）。
Status test_w50f_all_text_property() {
    constexpr std::uint32_t kAll = 0x80000000u;
    constexpr std::uint32_t kEditType = 0x00010005u;  // krnln 编辑框
    constexpr std::uint32_t kLocalTag = 0x255F0010u;
    constexpr std::uint32_t kTargetTag = 0x045F0020u;
    constexpr std::uint32_t kMethodTag = 0x045F0021u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, kLocalTag, kEditType, "ed"));
    ast::Method target;
    target.name = builder.intern("返回通用");
    target.tag = kTargetTag;
    target.ret_type = kAll;
    target.body = w17_block(
        builder, {w17_return(builder, w25_text_literal(builder, "X"))});
    const ast::ExprId content =
        w25_member_expr(builder, w17_variable(builder, kLocalTag), 9,
                        kEditType);
    ast::Method method;
    method.name = builder.intern("_窗口1_创建完毕");
    method.tag = kMethodTag;
    method.owner = 0x195F0001u;
    method.locals = ast::Range{0, 1};
    method.body = w17_block(
        builder, {w17_assign(
                     builder, content,
                     w50_user_call(builder, kTargetTag, 0, {}))});
    program.methods.push_back(target);
    program.methods.push_back(method);
    W25WindowFixture fixture = w25_window_fixture(builder, method.owner);
    program.windows.push_back(fixture.window);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    options.windows = &fixture.refs;
    auto generated = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), options);
    if (!generated.ok()) return generated.status();
    const codegen::GeneratedMethod& code = generated.value();
    if (code.property_writes != 1) {
        return fail("w50f_all_text_property: 属性写点数不是 1");
    }
    if (!w25_has_fixup(code, "_krnl_MWriteProperty")) {
        return fail("w50f_all_text_property: 缺少 MWriteProperty");
    }
    return {};
}

// P1：UD_CUSTOMIZE(1024) 按字节集块指针写（iext ListView `表项` =
// 属性下标 37 / 1 基 tag 38；ECL OBJ 证据 probe-list1）。
Status test_w50f_customize_binary_property() {
    if (auto loaded = libmeta::load_library("iext"); !loaded.ok()) {
        return {};  // 本机缺少 iext.fne：跳过。
    }
    constexpr std::uint32_t kListViewType = 0x00020004u;
    constexpr std::uint32_t kLocalTag = 0x255F0020u;
    constexpr std::uint32_t kMethodTag = 0x045F0030u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("iext"));
    program.vars.push_back(
        w17_var_decl(builder, kLocalTag, kListViewType, "list"));
    const ast::ExprId item = w25_member_expr(
        builder, w17_variable(builder, kLocalTag), 38, kListViewType);
    ast::Method method;
    method.name = builder.intern("_窗口1_创建完毕");
    method.tag = kMethodTag;
    method.owner = 0x195F0002u;
    method.locals = ast::Range{0, 1};
    method.body = w17_block(
        builder, {w17_assign(builder, item,
                             w50f_byteset_literal(builder, {1, 2, 3}))});
    program.methods.push_back(method);
    W25WindowFixture fixture = w25_window_fixture(builder, method.owner);
    program.windows.push_back(fixture.window);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::MethodCodegenOptions options;
    options.windows = &fixture.refs;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) return generated.status();
    const codegen::GeneratedMethod& code = generated.value();
    if (code.property_writes != 1) {
        return fail("w50f_customize_binary_property: 属性写点数不是 1");
    }
    if (!w25_has_fixup(code, "_krnl_MWriteProperty")) {
        return fail("w50f_customize_binary_property: 缺少 MWriteProperty");
    }
    return {};
}

// P2：krnln `字体`（0x00010004）7×4B 元素布局（来自本机 .fne 元素表）。
Status test_w50f_font_element_layout() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机缺少 krnln.fne：跳过。
    }
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, 0x255F0030u, 0x00010004u, "font"));
    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::StructLayout* font =
        layout.value().find_struct(0x00010004u);
    if (font == nullptr) {
        return fail("w50f_font_element_layout: 字体布局缺失");
    }
    if (!font->from_support_element || font->size != 28) {
        return fail("w50f_font_element_layout: 字体块不是 7×4B");
    }
    const codegen::StructField* size = font->field_by_tag(6);
    const codegen::StructField* name = font->field_by_tag(7);
    if (size == nullptr || size->offset != 20 ||
        size->type != codegen::ValueType::Int) {
        return fail("w50f_font_element_layout: 字号字段偏移/类型不符");
    }
    if (name == nullptr || name->offset != 24 ||
        name->type != codegen::ValueType::Text) {
        return fail("w50f_font_element_layout: 字体名称字段偏移/类型不符");
    }
    // ECL OBJ：FontName 的默认值是 "宋体"（发射时编码为 GBK CB CE CC E5），
    // 在块清零后立即 MMalloc(5)+复制，不是引用支持库内部指针。元数据层
    // 文本是 UTF-8（libmeta 已把原生 GBK 转换）。
    std::string default_hex;
    for (const codegen::StructTextDefault& item : font->text_defaults) {
        default_hex += "off=" + std::to_string(item.offset) + " len=" +
                       std::to_string(item.text.size()) + " bytes=";
        for (const unsigned char byte : item.text) {
            static const char kHex[] = "0123456789ABCDEF";
            default_hex.push_back(kHex[byte >> 4]);
            default_hex.push_back(kHex[byte & 0x0F]);
        }
        default_hex += "; ";
    }
    if (font->text_defaults.size() != 1 ||
        font->text_defaults[0].offset != 24 ||
        font->text_defaults[0].text != "宋体") {
        return fail("w50f_font_element_layout: 字体名称默认值不是宋体 [" +
                    default_hex + "]");
    }
    return {};
}

// P2：krnln 字体默认值（ECL OBJ：tmp/evid-font/p_font 的
// `MMalloc(28)` → 清零 → +20=9 → `MMalloc(5)` 复制 GBK "宋体" 写入 +24）：
// 布局的文本默认值必须是块内 24 偏移的 GBK "宋体"，JIT 运行返回默认字号 9，
// 且方法尾声释放 FontName + 父块（free 计数 +2）。
Status test_w50f_font_default_initialization() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};
    }
    constexpr std::uint32_t kFontTag = 0x255F0031u;
    constexpr std::uint32_t kMethodTag = 0x045F0031u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, kFontTag, 0x00010004u, "f"));
    ast::Method method;
    method.name = builder.intern("main");
    method.tag = kMethodTag;
    method.ret_type = 0x80000301u;
    method.locals = ast::Range{0, 1};
    method.body = w17_block(
        builder, {w17_return(
                     builder,
                     w25_member_expr(
                         builder, w17_variable(builder, kFontTag), 6,
                         0x00010004u))});
    program.methods.push_back(method);

    const std::int32_t frees_before = g_w17_free_count;
    int result = -1;
    if (auto status = w17_run_int(program, result); !status.ok()) {
        return status;
    }
    if (result != 9) {
        return fail("w50f_font_default_initialization: 默认字号 " +
                    std::to_string(result) + " 不是 9");
    }
    if (g_w17_free_count - frees_before != 2) {
        return fail("w50f_font_default_initialization: 尾声释放次数 " +
                    std::to_string(g_w17_free_count - frees_before) +
                    " 不是 2（FontName + 块）");
    }
    return {};
}

// P2：嵌套 `编辑框.字体.字号/.字体名称` 直接走
// MWriteProperty(obj,unit,propIdx=12,subIdx=5/6, value_lo, value_hi=0)，
// 不再“整块读出后改偏移”（ECL OBJ：tmp/evid-font/p_winfont）。
Status test_w50f_nested_font_property() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};
    }
    constexpr std::uint32_t kEditType = 0x00010005u;
    constexpr std::uint32_t kLocalTag = 0x255F0040u;
    constexpr std::uint32_t kMethodTag = 0x045F0040u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, kLocalTag, kEditType, "ed"));
    const ast::ExprId font = w25_member_expr(
        builder, w17_variable(builder, kLocalTag), 13, kEditType);
    const ast::ExprId size_field =
        w25_member_expr(builder, font, 6, 0x00010004u);
    const ast::ExprId name_field =
        w25_member_expr(builder, font, 7, 0x00010004u);
    ast::Method method;
    method.name = builder.intern("_窗口1_创建完毕");
    method.tag = kMethodTag;
    method.owner = 0x195F0003u;
    method.locals = ast::Range{0, 1};
    method.body = w17_block(
        builder, {w17_assign(builder, size_field,
                             w17_int_literal(builder, 13)),
                  w17_assign(builder, name_field,
                             w25_text_literal(builder, "宋体"))});
    program.methods.push_back(method);
    W25WindowFixture fixture = w25_window_fixture(builder, method.owner);
    program.windows.push_back(fixture.window);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::MethodCodegenOptions options;
    options.windows = &fixture.refs;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) return generated.status();
    const codegen::GeneratedMethod& code = generated.value();
    if (code.property_writes != 2) {
        return fail("w50f_nested_font_property: 应发 2 次 MWriteProperty");
    }
    if (code.property_reads != 0) {
        return fail("w50f_nested_font_property: 嵌套字段写不应先读整块");
    }
    if (!w25_has_fixup(code, "_krnl_MWriteProperty")) {
        return fail("w50f_nested_font_property: 缺少 MWriteProperty");
    }

    // JIT 运行，核对 propIdx=12、subIdx=字号5/名称6、value_hi=0、
    // 字号值 13、名称指针是 GBK "宋体"。
    g_w22_prop_write_count = 0;
    W17JitMemory memory;
    if (auto status = w17_prepare(generated.value(), layout.value(), memory);
        !status.ok()) {
        return status;
    }
    ecxx_jit_invoke0(memory.code);
    if (g_w22_prop_write_count != 2 ||
        g_w22_prop_write_index != 12 || g_w22_prop_write_flag != 6) {
        return fail("w50f_nested_font_property: 属性下标/subIdx 不符");
    }
    if (g_w22_prop_write_hi != 0) {
        return fail("w50f_nested_font_property: value_hi 不是 0");
    }
    if (g_w22_prop_write_lo == 0 ||
        std::memcmp(reinterpret_cast<const void*>(
                        static_cast<std::uintptr_t>(g_w22_prop_write_lo)),
                    "\xcb\xce\xcc\xe5", 4) != 0) {
        return fail("w50f_nested_font_property: 字体名称不是 GBK 宋体指针");
    }
    return {};
}

// P2：嵌套字体字段读走 MReadProperty(...,subIdx=5/6)；字号在 eax、名称
// 返回借用文本指针（赋值路径深拷贝）。
Status test_w50f_nested_font_read() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};
    }
    constexpr std::uint32_t kEditType = 0x00010005u;
    constexpr std::uint32_t kLocalTag = 0x255F0041u;
    constexpr std::uint32_t kNumTag = 0x255F0042u;
    constexpr std::uint32_t kTextTag = 0x255F0043u;
    constexpr std::uint32_t kMethodTag = 0x045F0041u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, kLocalTag, kEditType, "ed"));
    program.vars.push_back(
        w17_var_decl(builder, kNumTag, 0x80000301u, "n"));
    program.vars.push_back(
        w17_var_decl(builder, kTextTag, 0x80000004u, "s"));
    const ast::ExprId font = w25_member_expr(
        builder, w17_variable(builder, kLocalTag), 13, kEditType);
    const ast::ExprId size_field =
        w25_member_expr(builder, font, 6, 0x00010004u);
    const ast::ExprId name_field =
        w25_member_expr(builder, font, 7, 0x00010004u);
    ast::Method method;
    method.name = builder.intern("_窗口1_创建完毕");
    method.tag = kMethodTag;
    method.owner = 0x195F0004u;
    method.locals = ast::Range{0, 3};
    method.body = w17_block(
        builder, {w17_assign(builder, w17_variable(builder, kNumTag),
                             size_field),
                  w17_assign(builder, w17_variable(builder, kTextTag),
                             name_field)});
    program.methods.push_back(method);
    W25WindowFixture fixture = w25_window_fixture(builder, method.owner);
    program.windows.push_back(fixture.window);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::MethodCodegenOptions options;
    options.windows = &fixture.refs;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) return generated.status();
    const codegen::GeneratedMethod& code = generated.value();
    if (code.property_reads != 2 ||
        !w25_has_fixup(code, "_krnl_MReadProperty")) {
        return fail("w50f_nested_font_read: 缺少 2 次 MReadProperty");
    }
    g_w22_prop_read_count = 0;
    g_w22_prop_read_flag = -1;
    W17JitMemory memory;
    if (auto status = w17_prepare(generated.value(), layout.value(), memory);
        !status.ok()) {
        return status;
    }
    ecxx_jit_invoke0(memory.code);
    if (g_w22_prop_read_count != 2 || g_w22_prop_read_index != 12 ||
        g_w22_prop_read_flag != 6) {
        return fail("w50f_nested_font_read: 属性下标/subIdx 不符");
    }
    return {};
}

// P2：整体字体属性 ABI（ECL OBJ：tmp/evid-font/p_winfont）：
//   `编辑框.字体 = f` → MWriteProperty(obj,unit,12,subIdx=-1, f, 0)，
//       不转移 f 所有权；
//   `g = 编辑框.字体` → MReadProperty(...,12,-1) 返回调用方拥有的新块，
//       直接安装到 g（不 clone-new）。
Status test_w50f_font_whole_property() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};
    }
    constexpr std::uint32_t kEditType = 0x00010005u;
    constexpr std::uint32_t kEditTag = 0x255F0060u;
    constexpr std::uint32_t kFontTag = 0x255F0061u;
    constexpr std::uint32_t kOtherFontTag = 0x255F0062u;
    constexpr std::uint32_t kMethodTag = 0x045F0060u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, kEditTag, kEditType, "ed"));
    program.vars.push_back(
        w17_var_decl(builder, kFontTag, 0x00010004u, "f"));
    program.vars.push_back(
        w17_var_decl(builder, kOtherFontTag, 0x00010004u, "g"));
    const ast::ExprId font = w25_member_expr(
        builder, w17_variable(builder, kEditTag), 13, kEditType);
    ast::Method method;
    method.name = builder.intern("_窗口1_创建完毕");
    method.tag = kMethodTag;
    method.owner = 0x195F0006u;
    method.locals = ast::Range{0, 3};
    method.body = w17_block(
        builder, {w17_assign(builder, font, w17_variable(builder, kFontTag)),
                  w17_assign(builder, w17_variable(builder, kOtherFontTag),
                             font)});
    program.methods.push_back(method);
    W25WindowFixture fixture = w25_window_fixture(builder, method.owner);
    program.windows.push_back(fixture.window);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::MethodCodegenOptions options;
    options.windows = &fixture.refs;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) return generated.status();
    const codegen::GeneratedMethod& code = generated.value();
    if (code.property_writes != 1 || code.property_reads != 1) {
        return fail("w50f_font_whole_property: 整体字体读写点数不符");
    }
    if (!w25_has_fixup(code, "_krnl_MWriteProperty") ||
        !w25_has_fixup(code, "_krnl_MReadProperty")) {
        return fail("w50f_font_whole_property: 缺少属性读写调用");
    }
    // 整体读已返回 owned 新块，赋值应走所有权转移路径（struct_copies 计 1，
    // 与 batchA_egrid_struct_return 的转移语义一致），不得再走 clone-new。
    // struct_transfers 只统计 owned 源块直接安装，clone-new 不计。
    if (code.struct_copies != 1 || code.struct_transfers != 1) {
        return fail("w50f_font_whole_property: 整体读应走结构赋值所有权转移路径");
    }
    return {};
}

// P2：UD_MUSIC(1012) 是字节集（ECL 实测 iext2 超级按钮提示音拒绝文本、
// 接受字节集）。读取返回新块、调用方拥有（赋值时深拷贝后释放源块）。
Status test_w50f_music_binary_owned() {
    auto loaded = libmeta::load_library("iext2");
    if (!loaded.ok()) return {};
    constexpr std::uint32_t kSuperButtonType = 0x00020001u;  // iext2 type[0]
    constexpr std::uint32_t kLocalTag = 0x255F0050u;
    constexpr std::uint32_t kBinTag = 0x255F0051u;
    constexpr std::uint32_t kMethodTag = 0x045F0050u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("iext2"));
    program.vars.push_back(
        w17_var_decl(builder, kLocalTag, kSuperButtonType, "btn"));
    program.vars.push_back(
        w17_var_decl(builder, kBinTag, 0x80000005u, "b"));
    const ast::ExprId sound =
        w25_member_expr(builder, w17_variable(builder, kLocalTag), 0x20,
                        kSuperButtonType);
    ast::Method method;
    method.name = builder.intern("_窗口1_创建完毕");
    method.tag = kMethodTag;
    method.owner = 0x195F0005u;
    method.locals = ast::Range{0, 2};
    method.body = w17_block(
        builder, {w17_assign(builder, w17_variable(builder, kBinTag), sound)});
    program.methods.push_back(method);
    W25WindowFixture fixture = w25_window_fixture(builder, method.owner);
    program.windows.push_back(fixture.window);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::MethodCodegenOptions options;
    options.windows = &fixture.refs;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) return generated.status();
    const codegen::GeneratedMethod& code = generated.value();
    if (code.property_reads != 1 ||
        !w25_has_fixup(code, "_krnl_MReadProperty")) {
        return fail("w50f_music_binary_owned: 未读取字节集属性");
    }
    std::size_t mfree_count = 0;
    for (const codegen::GlobalFixup& fixup : code.fixups) {
        if (fixup.type == 0x0014 && fixup.symbol == "_krnl_MFree") {
            ++mfree_count;
        }
    }
    // 源块（MReadProperty 返回值，Owned）深拷贝后释放 + 局部 b 尾声释放。
    if (mfree_count < 2) {
        return fail("w50f_music_binary_owned: 未释放 MReadProperty 返回块");
    }
    return {};
}

// 批 3g：模块全局 `窗口` 变量必须是 8B {obj@+0,unit@+4} 数据槽
// （p_winglob2 ECL OBJ）；此前 0x00010001 被跳过，按 4B 标量放置。
Status test_w50g_window_global_component_layout() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};
    }
    constexpr std::uint32_t kGlobalTag = 0x05500001u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, kGlobalTag, 0x00010001u, "全局窗口"));
    const std::uint32_t global_index = 0;
    program.globals = ast::Range{global_index, 1};
    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::DataVariable* variable =
        layout.value().find(kGlobalTag);
    if (variable == nullptr) {
        return fail("w50g_window_global_component_layout: 全局窗口未放置");
    }
    if (!variable->is_component || variable->size != 8) {
        return fail("w50g_window_global_component_layout: "
                    "窗口全局不是 8B 组件槽");
    }
    return {};
}

// 批 3g：组件引用 `a = b` 按 8B {obj,unit} 逐 dword 比较。两个零初始化
// 组件局部相等（运行期返回 1），不必依赖外部库调用。
Status test_w50g_component_reference_equality() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};
    }
    constexpr std::uint32_t kEditType = 0x00010005u;
    constexpr std::uint32_t kDefaultTag = 0x25500001u;
    constexpr std::uint32_t kOtherTag = 0x25500002u;
    constexpr std::uint32_t kMethodTag = 0x04500001u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, kDefaultTag, kEditType, "a"));
    program.vars.push_back(
        w17_var_decl(builder, kOtherTag, kEditType, "b"));
    const ast::ExprId equal = w17_binary(
        builder, 38, w17_variable(builder, kDefaultTag),
        w17_variable(builder, kOtherTag));
    ast::Method method;
    method.name = builder.intern("组件相等");
    method.tag = kMethodTag;
    method.ret_type = 0x80000002u;  // 逻辑型
    method.locals = ast::Range{0, 2};
    method.body = w17_block(builder, {w17_return(builder, equal)});
    program.methods.push_back(method);

    int result = -1;
    if (auto status = w17_run_int(program, result); !status.ok()) {
        return status;
    }
    if (result != 1) {
        return fail("w50g_component_reference_equality: "
                    "零初始化组件变量应相等");
    }
    return {};
}

// 批 3g：krnln Variant 数组元素是 4B 指针 + 独立 16B VARIANT 块；
// `加入成员` 用 VariantCopy，退出逐元素 VariantClear + MFree。
Status test_w50g_variant_array_lifecycle() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};
    }
    constexpr std::uint32_t kArrayTag = 0x25500011u;
    constexpr std::uint32_t kValueTag = 0x25500012u;
    constexpr std::uint32_t kMethodTag = 0x04500011u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    ast::VarDecl array = w17_var_decl(builder, kArrayTag, 0x00010031u, "参数");
    array.dims = 1;
    std::uint32_t lens[1] = {0};
    array.dim_lens = builder.add_dim_lens(lens);
    program.vars.push_back(array);
    program.vars.push_back(
        w17_var_decl(builder, kValueTag, 0x00010031u, "v"));
    const ast::StmtId append = w50e_call_stmt(
        builder, ast::RefKind::Core, 59,
        {w17_variable(builder, kArrayTag), w17_variable(builder, kValueTag)});
    ast::Method method;
    method.name = builder.intern("变体数组");
    method.tag = kMethodTag;
    method.ret_type = 0x80000001u;
    method.locals = ast::Range{0, 2};
    method.body = w17_block(builder, {append});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), {});
    if (!generated.ok()) {
        return fail("w50g_variant_array_lifecycle: " +
                    generated.status().message());
    }
    // 加入成员（VariantCopy）+ 标量/数组元素清理（VariantClear）都经
    // _krnl_MCallKrnlLibCmd。
    if (!w25_has_fixup(generated.value(), "_krnln_fnVariantCopy") ||
        !w25_has_fixup(generated.value(), "_krnln_fnVariantClear")) {
        return fail("w50g_variant_array_lifecycle: "
                    "缺少 VariantCopy/VariantClear 调用");
    }
    const codegen::VariableSlot* slot = nullptr;
    for (const codegen::VariableSlot& candidate :
         generated.value().layout.variables) {
        if (candidate.tag == kArrayTag) slot = &candidate;
    }
    if (slot == nullptr || !slot->is_array || !slot->is_dynamic ||
        slot->type != codegen::ValueType::Variant) {
        return fail("w50g_variant_array_lifecycle: "
                    "Variant 数组布局不是 4B 指针动态数组");
    }
    return {};
}

// 批 3g：Variant 数组运行期：加入成员后取数组成员数为 1；方法退出时
// 逐元素 VariantClear+MFree（JIT 用替身实现 608/609，验证栈/生命周期）。
Status test_w50g_variant_array_runtime() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};
    }
    constexpr std::uint32_t kArrayTag = 0x25500013u;
    constexpr std::uint32_t kValueTag = 0x25500014u;
    constexpr std::uint32_t kMethodTag = 0x04500012u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    ast::VarDecl array = w17_var_decl(builder, kArrayTag, 0x00010031u, "参数");
    array.dims = 1;
    std::uint32_t lens[1] = {0};
    array.dim_lens = builder.add_dim_lens(lens);
    program.vars.push_back(array);
    program.vars.push_back(
        w17_var_decl(builder, kValueTag, 0x00010031u, "v"));
    const ast::StmtId append = w50e_call_stmt(
        builder, ast::RefKind::Core, 59,
        {w17_variable(builder, kArrayTag), w17_variable(builder, kValueTag)});
    const ast::ExprId count = w50d_core_call(
        builder, 56, 0, {w17_variable(builder, kArrayTag)});
    ast::Method method;
    method.name = builder.intern("变体数组运行");
    method.tag = kMethodTag;
    method.ret_type = 0x80000001u;
    method.locals = ast::Range{0, 2};
    method.body = w17_block(builder, {append, w17_return(builder, count)});
    program.methods.push_back(method);

    int result = -1;
    if (auto status = w17_run_int(program, result); !status.ok()) {
        return status;
    }
    if (result != 1) {
        return fail("w50g_variant_array_runtime: 加入成员后元素数不是 1");
    }
    return {};
}

// 批 3g：元素型支持库对象（rocket_support 火箭_JSON_对象）局部变量：
// MMalloc(4) → 清零 → 构造命令；退出析构命令 → MFree。模块库类型码
// 0x4000xx 的 MDATA dt 映射到运行期库序号（此例 0x00020001）。
Status test_w50g_rocket_element_lifecycle() {
    if (auto loaded = libmeta::load_library("rocket_support"); !loaded.ok()) {
        return {};
    }
    constexpr std::uint32_t kObjectType = 0x40000001u;
    constexpr std::uint32_t kObjectTag = 0x25500021u;
    constexpr std::uint32_t kAddrTag = 0x25500022u;
    constexpr std::uint32_t kMethodTag = 0x04500021u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    // spec 只作为模块库登记：不改变“consumer 非空库数”，运行期 dt 映射
    // 断言（0x00020001）保持原口径。
    program.module_libraries.push_back(builder.intern("rocket_support"));
    program.module_libraries.push_back(builder.intern("spec"));
    program.vars.push_back(
        w17_var_decl(builder, kObjectTag, kObjectType, "json"));
    program.vars.push_back(
        w17_var_decl(builder, kAddrTag, 0x80000301u, "addr"));
    // C24-6：`取变量地址 (json)` 使该局部被引用（A2 裁剪感知扫描），
    // 序言构造/尾声析构仍会发射，本用例继续验证元素型生命周期命令。
    ast::Ref address_ref;
    address_ref.kind = ast::RefKind::Lib;
    address_ref.lib = 0;
    address_ref.module_lib = 1;  // module_libraries[1] = spec
    address_ref.tag = 1;
    address_ref.name = builder.intern("取变量地址");
    address_ref.bound = 1;
    ast::Expr address_call;
    address_call.kind = ast::ExprKind::CallExpr;
    address_call.ref = builder.add_ref(address_ref);
    const std::vector<ast::ExprId> address_args{
        w17_variable(builder, kObjectTag)};
    address_call.kids = builder.add_expr_children(address_args);
    const ast::ExprId address_expr = builder.add_expr(address_call);
    ast::Method method;
    method.name = builder.intern("元素对象");
    method.tag = kMethodTag;
    method.ret_type = 0x80000001u;
    method.locals = ast::Range{0, 2};
    method.body = w17_block(
        builder,
        {w17_assign(builder, w17_variable(builder, kAddrTag), address_expr)});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::StructLayout* object =
        layout.value().find_struct(kObjectType);
    if (object == nullptr || !object->from_support_element ||
        object->lifecycle_ctor == codegen::kNoLifecycleCommand ||
        object->lifecycle_dtor == codegen::kNoLifecycleCommand) {
        return fail("w50g_rocket_element_lifecycle: "
                    "未识别元素对象构造/析构命令");
    }
    std::vector<codegen::DynamicCallLibrary> dynamic_libraries;
    codegen::DynamicCallLibrary rocket;
    rocket.short_name = "rocket_support";
    rocket.lib_id = 0;
    dynamic_libraries.push_back(rocket);
    codegen::MethodCodegenOptions options;
    options.dynamic_libraries = &dynamic_libraries;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) {
        return fail("w50g_rocket_element_lifecycle: " +
                    generated.status().message());
    }
    if (!w25_has_fixup(generated.value(), "_ecxx_dyn_call")) {
        return fail("w50g_rocket_element_lifecycle: "
                    "缺少构造/析构动态库调用");
    }
    // 运行期 dt = consumer 非空库数(1) + 模块库下标(0) + 1 = 2。
    const std::vector<std::uint8_t>& code = generated.value().code;
    bool mapped = false;
    for (std::size_t i = 0; i + 4 <= code.size(); ++i) {
        if (code[i] == 0x01 && code[i + 1] == 0x00 &&
            code[i + 2] == 0x02 && code[i + 3] == 0x00) {
            mapped = true;
            break;
        }
    }
    if (!mapped) {
        return fail("w50g_rocket_element_lifecycle: "
                    "模块库类型码未映射到运行期库序号 0x00020001");
    }
    return {};
}

// B135：独立/动态 exe（CallAbi::kLinkImage）里，元素型支持库对象的
// 构造/析构/复制等 help 调用必须走 `MCallLibCmd`（ebx=命令*4、eax=库
// 下标、`__ecxx_reloc1_libindex`），不能发 COFF `_ecxx_dyn_call`——独立
// exe 没有该符号，LinkImage 链接期会报“无法解析 REL32 符号”。与
// emit_library_call 的动态库路由同构。
Status test_b135_support_element_link_image() {
    if (auto loaded = libmeta::load_library("rocket_support"); !loaded.ok()) {
        return {};  // 本机无 rocket_support.fne：跳过。
    }
    constexpr std::uint32_t kObjectType = 0x40000001u;  // 模块库下标 0
    constexpr std::uint32_t kObjectTag = 0x25500021u;
    constexpr std::uint32_t kAddrTag = 0x25500022u;
    constexpr std::uint32_t kMethodTag = 0x04500021u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.module_libraries.push_back(builder.intern("rocket_support"));
    program.module_libraries.push_back(builder.intern("spec"));
    program.vars.push_back(
        w17_var_decl(builder, kObjectTag, kObjectType, "json"));
    program.vars.push_back(
        w17_var_decl(builder, kAddrTag, 0x80000301u, "addr"));
    // `取变量地址 (json)` 使该局部被引用；序言的构造/尾声的析构仍会发射。
    ast::Ref address_ref;
    address_ref.kind = ast::RefKind::Lib;
    address_ref.lib = 0;
    address_ref.module_lib = 1;  // spec
    address_ref.tag = 1;
    address_ref.name = builder.intern("取变量地址");
    address_ref.bound = 1;
    ast::Expr address_call;
    address_call.kind = ast::ExprKind::CallExpr;
    address_call.ref = builder.add_ref(address_ref);
    const std::vector<ast::ExprId> address_args{
        w17_variable(builder, kObjectTag)};
    address_call.kids = builder.add_expr_children(address_args);
    const ast::ExprId address_expr = builder.add_expr(address_call);
    ast::Method method;
    method.name = builder.intern("元素对象");
    method.tag = kMethodTag;
    method.ret_type = 0x80000001u;
    method.locals = ast::Range{0, 2};
    method.body = w17_block(
        builder,
        {w17_assign(builder, w17_variable(builder, kAddrTag), address_expr)});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::StructLayout* object =
        layout.value().find_struct(kObjectType);
    if (object == nullptr || !object->from_support_element ||
        object->lifecycle_ctor == codegen::kNoLifecycleCommand ||
        object->lifecycle_dtor == codegen::kNoLifecycleCommand) {
        return fail("b135_support_element_link_image: "
                    "未识别元素对象构造/析构命令");
    }

    std::vector<std::string> link_libraries{
        "krnln", "rocket_support", "spec"};
    std::vector<codegen::DynamicCallLibrary> dynamic_libraries;
    codegen::DynamicCallLibrary rocket;
    rocket.short_name = "rocket_support";
    rocket.lib_id = 0;
    dynamic_libraries.push_back(rocket);
    codegen::MethodCodegenOptions link;
    link.call_abi = codegen::CallAbi::kLinkImage;
    link.link_image_libraries = &link_libraries;
    link.dynamic_libraries = &dynamic_libraries;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), link);
    if (!generated.ok()) {
        return fail("b135_support_element_link_image: " +
                    generated.status().message());
    }
    if (w25_has_fixup(generated.value(), "_ecxx_dyn_call")) {
        return fail("b135_support_element_link_image: LinkImage 仍发 "
                    "COFF _ecxx_dyn_call");
    }
    if (!w25_has_fixup(generated.value(), "__ecxx_help_0x08")) {
        return fail("b135_support_element_link_image: 未走 MCallLibCmd "
                    "help 槽(0x08)");
    }
    if (!w25_has_fixup(generated.value(), "__ecxx_reloc1_libindex")) {
        return fail("b135_support_element_link_image: 缺少库下标重定位 "
                    "__ecxx_reloc1_libindex");
    }
    return {};
}

// B134：支持库形参声明为“本库类型表 1 基下标”（高 16 位为 0）时，
// AS_RECEIVE_VAR 接收槽按实参对象的运行期类型码编组，不能把下标 1 直接
// 当 dt，也不能再用动态库实参白名单拒绝。ECL 探针 tmp/b134/probe
// （rocket_support `取属性("a", child)`）实测：
//   {lo=&child, hi=0, dt=0x00020001}。
// 反面：实参类型不符（整数）时 ECL 报 10052，ecxx 必须报类型不匹配。
Status test_b134_dynamic_own_library_receive_arg() {
    if (auto loaded = libmeta::load_library("rocket_support"); !loaded.ok()) {
        return {};  // 本机无 rocket_support.fne：跳过。
    }
    constexpr std::uint32_t kObjectType = 0x40000001u;  // 模块库类型下标 0
    constexpr std::uint32_t kIntType = 0x80000301u;
    constexpr std::uint32_t kJsonA = 0x0B340001u;
    constexpr std::uint32_t kChildA = 0x0B340002u;
    constexpr std::uint32_t kJsonB = 0x0B340003u;
    constexpr std::uint32_t kWrongB = 0x0B340004u;
    constexpr std::uint32_t kMethodA = 0x0B340011u;
    constexpr std::uint32_t kMethodB = 0x0B340012u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.module_libraries.push_back(builder.intern("rocket_support"));
    program.vars.push_back(w17_var_decl(builder, kJsonA, kObjectType, "jsonA"));
    program.vars.push_back(
        w17_var_decl(builder, kChildA, kObjectType, "childA"));
    program.vars.push_back(w17_var_decl(builder, kJsonB, kObjectType, "jsonB"));
    program.vars.push_back(w17_var_decl(builder, kWrongB, kIntType, "wrongB"));

    ast::Ref call_ref;
    call_ref.kind = ast::RefKind::Lib;
    call_ref.lib = 0xFFFFu;
    call_ref.module_lib = 0;  // module_libraries[0] = rocket_support
    call_ref.tag = 61;        // 取属性(路径, 子对象)
    call_ref.name = builder.intern("取属性");
    call_ref.bound = 1;

    ast::Expr path;
    path.kind = ast::ExprKind::Literal;
    path.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Text);
    path.text = builder.intern("a");
    const ast::ExprId path_id = builder.add_expr(path);

    const auto make_call = [&](std::uint32_t receiver_tag,
                               std::uint32_t arg_tag) {
        ast::Stmt call;
        call.kind = ast::StmtKind::CallStmt;
        call.ref = builder.add_ref(call_ref);
        call.expr_a = w17_variable(builder, receiver_tag);
        const std::vector<ast::ExprId> args{
            path_id, w17_variable(builder, arg_tag)};
        call.kids = builder.add_expr_children(args);
        return call;
    };

    ast::Method method_a;
    method_a.name = builder.intern("接收子对象");
    method_a.tag = kMethodA;
    method_a.ret_type = 0x80000001u;
    method_a.locals = ast::Range{0, 2};
    method_a.body = w17_block(builder, {builder.add_stmt(make_call(kJsonA,
                                                                   kChildA))});
    program.methods.push_back(method_a);

    ast::Method method_b;
    method_b.name = builder.intern("错误子对象");
    method_b.tag = kMethodB;
    method_b.ret_type = 0x80000001u;
    method_b.locals = ast::Range{2, 2};
    method_b.body = w17_block(builder, {builder.add_stmt(make_call(kJsonB,
                                                                   kWrongB))});
    program.methods.push_back(method_b);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    std::vector<codegen::DynamicCallLibrary> dynamic_libraries;
    codegen::DynamicCallLibrary rocket;
    rocket.short_name = "rocket_support";
    rocket.lib_id = 0;
    dynamic_libraries.push_back(rocket);
    codegen::MethodCodegenOptions options;
    options.dynamic_libraries = &dynamic_libraries;

    auto generated =
        codegen::generate_method_ex(program, program.methods[0],
                                    layout.value(), options);
    if (!generated.ok()) {
        return fail("b134_dynamic_own_library_receive_arg: 正例编译失败: " +
                    generated.status().to_string());
    }
    if (!w25_has_fixup(generated.value(), "_ecxx_dyn_call")) {
        return fail("b134_dynamic_own_library_receive_arg: "
                    "未走动态库调用路径");
    }
    // consumer 非空库数(1) + 模块库下标(0) + 1 = 2 → 0x00020001。
    // 成员命令 argc=3（receiver, 路径, 子对象）：第 2 个实参 MDATA 在
    // [esp+24]，dt 写 [esp+0x20]。必须写运行期类型码 0x00020001，
    // 不能写声明下标 1。
    const std::vector<std::uint8_t> dt_write = {
        0xC7, 0x44, 0x24, 0x20, 0x01, 0x00, 0x02, 0x00};
    const auto& code = generated.value().code;
    if (std::search(code.begin(), code.end(), dt_write.begin(),
                    dt_write.end()) == code.end()) {
        return fail("b134_dynamic_own_library_receive_arg: 接收槽 dt 未按"
                    "实参对象的运行期类型码 0x00020001 编组");
    }

    auto rejected =
        codegen::generate_method_ex(program, program.methods[1],
                                    layout.value(), options);
    if (rejected.ok()) {
        return fail("b134_dynamic_own_library_receive_arg: "
                    "整数实参未按类型不匹配拒绝");
    }
    if (rejected.status().message().find("参数类型不匹配") ==
        std::string::npos) {
        return fail("b134_dynamic_own_library_receive_arg: 拒绝诊断不是"
                    "参数类型不匹配: " + rejected.status().message());
    }
    return {};
}

// 批 9（C9-4）：结构/类克隆的元素型生命周期对象必须走库 bit7 复制命令
// （docs/reference/clone-ownership-probe.md §0 A1/A7、§6）：
//   1) 元数据解析记录 lifecycle_copy（BmpOperate 位图：ctor=0/dtor=1/copy=2）；
//   2) `dst = src`（含位图字段）生成 `_bmpoperate_fnDIBCopyConstructor`
//      （argc=2）而不是原始块拷贝；目标旧元素析构命令也在同一方法内；
//   3) 带 ctor/dtor 但缺 bit7 的类型明确拒绝（禁止静默共享句柄）。
Status test_w50h_element_clone_lifecycle() {
    if (auto loaded = libmeta::load_library("BmpOperate"); !loaded.ok()) {
        return {};  // 本机缺少 BmpOperate.fne：跳过。
    }
    constexpr std::uint32_t kBitmapType = 0x00020001u;  // BmpOperate 位图
    constexpr std::uint32_t kTextType = 0x80000004u;
    constexpr std::uint32_t kStructTag = 0x04000301u;
    constexpr std::uint32_t kFieldBmp = 0x03000501u;
    constexpr std::uint32_t kFieldText = 0x03000502u;
    constexpr std::uint32_t kSrc = 0x03000601u;
    constexpr std::uint32_t kDst = 0x03000602u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("BmpOperate"));
    w20c1_add_type(program, builder, kStructTag, "持有位图",
                   {{kFieldBmp, kBitmapType, "bmp"},
                    {kFieldText, kTextType, "t"}});
    const std::uint32_t local_begin =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, kSrc, kStructTag, "src"));
    program.vars.push_back(w17_var_decl(builder, kDst, kStructTag, "dst"));

    auto layout_result = codegen::build_program_data_layout(program);
    if (!layout_result.ok()) return layout_result.status();
    const codegen::ProgramDataLayout& layout = layout_result.value();
    const codegen::StructLayout* bmp = layout.find_struct(kBitmapType);
    if (bmp == nullptr || !bmp->from_support_element ||
        bmp->lifecycle_ctor == codegen::kNoLifecycleCommand ||
        bmp->lifecycle_dtor == codegen::kNoLifecycleCommand) {
        return fail("w50h_element_clone_lifecycle: 位图生命周期命令缺失");
    }
    if (bmp->lifecycle_copy != 2u) {
        return fail("w50h_element_clone_lifecycle: bit7 复制命令下标错误 " +
                    std::to_string(bmp->lifecycle_copy) + " != 2");
    }

    // 负例：有 ctor/dtor 但没有 bit7 的合成布局必须拒绝，不得原始块拷贝。
    codegen::StructLayout synthetic;
    synthetic.from_support_element = true;
    synthetic.type_code = 0x00020009u;
    synthetic.size = 4;
    synthetic.lifecycle_ctor = 0;
    synthetic.lifecycle_dtor = 1;
    auto rejected = codegen::detail::support_element_clone_plan(synthetic);
    if (rejected.ok()) {
        return fail("w50h_element_clone_lifecycle: 缺 bit7 的生命周期类型"
                    "未拒绝克隆");
    }
    if (rejected.status().message().find("bit7") == std::string::npos) {
        return fail("w50h_element_clone_lifecycle: 拒绝诊断未说明 bit7: " +
                    rejected.status().message());
    }
    synthetic.lifecycle_copy = 2;
    auto accepted = codegen::detail::support_element_clone_plan(synthetic);
    if (!accepted.ok() || !accepted.value()) {
        return fail("w50h_element_clone_lifecycle: 有 bit7 时未走复制命令");
    }
    // 无生命周期命令的合成布局（eGrid 表格按钮等）保持既有整块拷贝。
    codegen::StructLayout plain;
    plain.from_support_element = true;
    plain.type_code = 0x0002000Au;
    auto plain_plan = codegen::detail::support_element_clone_plan(plain);
    if (!plain_plan.ok() || plain_plan.value()) {
        return fail("w50h_element_clone_lifecycle: 无生命周期类型应保持"
                    "整块拷贝路径");
    }

    // 正向：结构整体赋值生成库复制命令 + 目标旧元素析构命令。
    const ast::StmtId assign = w17_assign(builder, w17_variable(builder, kDst),
                                          w17_variable(builder, kSrc));
    const ast::StmtId body = w17_block(builder, {assign});
    ast::Method method;
    method.name = builder.intern("main");
    method.tag = 0x01000001u;
    method.ret_type = 0;
    method.body = body;
    method.locals = ast::Range{local_begin, 2};
    program.methods.push_back(method);
    auto generated =
        codegen::generate_method_ex(program, program.methods[0], layout);
    if (!generated.ok()) {
        return fail("w50h_element_clone_lifecycle: " +
                    generated.status().message());
    }
    if (!w25_has_fixup(generated.value(),
                       "_bmpoperate_fnDIBCopyConstructor")) {
        return fail("w50h_element_clone_lifecycle: 结构赋值缺少位图复制"
                    "构造函数调用");
    }
    if (!w25_has_fixup(generated.value(), "_bmpoperate_fnDIBDestructor")) {
        return fail("w50h_element_clone_lifecycle: 结构赋值缺少目标旧元素"
                    "析构命令");
    }
    return {};
}

// N7：元素型支持库对象的合成布局若带库析构命令，块内拥有型字段由库
// 析构命令独占释放（docs/reference/n6-n7-ownership-plan.md §1.4 方案 A）。
// ECL 静态 OBJ 对 `发布文件信息` 只发 `fnInfoDestroy → MFree(块)`；ecxx
// 若先逐字段 MFree，库 dtor 会再释放同一批指针（double free）。
Status test_n7_support_element_dtor_owns_fields() {
    if (auto loaded = libmeta::load_library("btdownload"); !loaded.ok()) {
        return {};  // 本机缺少 btdownload.fne：跳过。
    }
    // btdownload 类型表 index 4 = 发布文件信息（52B，含 5×text/数组）。
    constexpr std::uint32_t kInfoType = 0x00020005u;
    constexpr std::uint32_t kInfoTag = 0x1A700001u;
    constexpr std::uint32_t kAddrTag = 0x1A700003u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("btdownload"));
    program.libraries.push_back(builder.intern("spec"));
    program.vars.push_back(w17_var_decl(builder, kInfoTag, kInfoType, "info"));
    program.vars.push_back(
        w17_var_decl(builder, kAddrTag, 0x80000301u, "addr"));
    // C24-6：`取变量地址 (info)` 保留该局部（A2 裁剪感知扫描），序言构造/
    // 尾声析构继续发射，本用例验证库 dtor + 块 MFree 口径。
    ast::Ref address_ref;
    address_ref.kind = ast::RefKind::Lib;
    address_ref.lib = 2;  // spec
    address_ref.tag = 1;
    address_ref.name = builder.intern("取变量地址");
    address_ref.bound = 1;
    ast::Expr address_call;
    address_call.kind = ast::ExprKind::CallExpr;
    address_call.ref = builder.add_ref(address_ref);
    const std::vector<ast::ExprId> address_args{
        w17_variable(builder, kInfoTag)};
    address_call.kids = builder.add_expr_children(address_args);
    const ast::ExprId address_expr = builder.add_expr(address_call);
    ast::Method method;
    method.name = builder.intern("n7");
    method.tag = 0x1A700002u;
    method.ret_type = 0x80000001u;
    method.locals = ast::Range{0, 2};
    method.body = w17_block(
        builder,
        {w17_assign(builder, w17_variable(builder, kAddrTag), address_expr)});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::StructLayout* info = layout.value().find_struct(kInfoType);
    if (info == nullptr || !info->from_support_element ||
        info->lifecycle_dtor == codegen::kNoLifecycleCommand) {
        return fail("n7_support_element_dtor: 未识别 发布文件信息 析构命令");
    }
    bool has_text = false;
    for (const codegen::StructField& field : info->fields) {
        if (field.type == codegen::ValueType::Text) has_text = true;
    }
    if (!has_text) {
        return fail("n7_support_element_dtor: 布局不含 text 字段，断言无意义");
    }

    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value());
    if (!generated.ok()) {
        return fail("n7_support_element_dtor: " +
                    generated.status().message());
    }
    std::size_t mfree_count = 0;
    for (const codegen::GlobalFixup& fixup : generated.value().fixups) {
        if (fixup.symbol == "_krnl_MFree") ++mfree_count;
    }
    // 尾部只允许父块 1 次 MFree；text 字段交给库 dtor，不得逐字段释放。
    if (mfree_count != 1) {
        return fail("n7_support_element_dtor: 命中库 dtor 的布局应只发 1 次"
                    "块 MFree，实际 " + std::to_string(mfree_count));
    }
    if (!w25_has_fixup(generated.value(), "_btdownload_fnInfoDestroy")) {
        return fail("n7_support_element_dtor: 缺少 fnInfoDestroy 调用");
    }

    // 守卫：含 ecxx 分配的 Variant/对象元素字段时明确拒绝方案 A。
    codegen::StructField variant_field;
    variant_field.type = codegen::ValueType::Variant;
    variant_field.type_code = 0x00010031u;
    variant_field.size = 4;
    codegen::StructLayout guarded;
    guarded.from_support_element = true;
    guarded.type_code = kInfoType;
    guarded.lifecycle_dtor = 0;
    guarded.fields.push_back(variant_field);
    auto guard =
        codegen::detail::validate_support_element_owned_fields(guarded);
    if (guard.ok()) {
        return fail("n7_support_element_dtor: Variant 元素字段未触发守卫");
    }
    if (guard.message().find("0x00010031") == std::string::npos) {
        return fail("n7_support_element_dtor: 守卫诊断未说明 Variant 元素: " +
                    guard.message());
    }
    // 无库 dtor 的合成布局保持逐字段释放（方案 A 不介入）。
    codegen::StructLayout plain;
    plain.from_support_element = true;
    plain.fields.push_back(variant_field);
    if (auto status =
            codegen::detail::validate_support_element_owned_fields(plain);
        !status.ok()) {
        return fail("n7_support_element_dtor: 无 dtor 布局不应触发守卫: " +
                    status.message());
    }
    return {};
}

// ---------- 批 3i：长整数运算符 / Variant 临时释放 / LibConst ----------


namespace {
ast::ExprId w50i_empty_literal(ast::AstBuilder& builder) {
    ast::Expr expr;
    expr.kind = ast::ExprKind::Literal;
    expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Empty);
    return builder.add_expr(expr);
}
}  // namespace

namespace {
ast::StmtId w50i_call_stmt(ast::AstBuilder& builder, ast::RefId ref,
                           ast::ExprId receiver,
                           const std::vector<ast::ExprId>& args) {
    ast::Stmt stmt;
    stmt.kind = ast::StmtKind::CallStmt;
    stmt.ref = ref;
    stmt.expr_a = receiver;
    stmt.kids = builder.add_expr_children(args);
    return builder.add_stmt(stmt);
}
}  // namespace


// `长整数 ＼ 长整数` 走 krnln 命令 17（_krnln_fnIDiv，fdiv+_modf 向零截断），
// 结果 Double；JIT 替身按同一 ABI 计算，验证 64 位被除数不被截断。
Status test_w50i_long_intdiv_runtime() {
    constexpr std::uint32_t kLong = 0x80000401u;
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kParamA = 0x256A0001u;
    constexpr std::uint32_t kParamB = 0x256A0002u;
    constexpr std::uint32_t kParamC = 0x256A0003u;
    constexpr std::uint32_t kMethodTag = 0x046A0001u;
    constexpr std::uint16_t kOpIntDiv = 17;
    constexpr std::uint16_t kOpEq = 38;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w50_param(builder, kParamA, kLong, "a"));
    program.vars.push_back(w50_param(builder, kParamB, kLong, "b"));
    program.vars.push_back(w50_param(builder, kParamC, kLong, "c"));
    ast::Method method;
    method.name = builder.intern("长整数整除");
    method.tag = kMethodTag;
    method.ret_type = kInt;
    method.params = ast::Range{0, 3};
    const ast::ExprId quotient =
        w17_binary(builder, kOpIntDiv, w17_variable(builder, kParamA),
                   w17_variable(builder, kParamB));
    const ast::ExprId equal =
        w17_binary(builder, kOpEq, quotient, w17_variable(builder, kParamC));
    method.body = w17_block(builder, {w17_return(builder, equal)});
    program.methods.push_back(method);

    codegen::GeneratedMethod generated;
    codegen::ProgramDataLayout layout;
    if (auto status = w17_generate(program, generated, layout); !status.ok()) {
        return status;
    }
    bool has_idiv = false;
    for (const codegen::GlobalFixup& fixup : generated.fixups) {
        if (fixup.symbol == "_krnln_fnIDiv") has_idiv = true;
    }
    if (!has_idiv) {
        return fail("w50i_long_intdiv_runtime: 未调用 _krnln_fnIDiv");
    }
    W17JitMemory memory;
    if (auto status = w17_prepare(generated, layout, memory); !status.ok()) {
        return status;
    }
    if (ecxx_jit_invoke_ll3(memory.code, 12345678901234567LL, 1000003LL, 12345641864LL) != 1) {
        return fail("w50i_long_intdiv_runtime: 大数整除结果不正确");
    }
    if (ecxx_jit_invoke_ll3(memory.code, 7LL, 2LL, 3LL) != 1) {
        return fail("w50i_long_intdiv_runtime: 7＼2 不是 3");
    }
    if (ecxx_jit_invoke_ll3(memory.code, -7LL, 2LL, -3LL) != 1) {
        return fail("w50i_long_intdiv_runtime: -7＼2 不是 -3（向零截断）");
    }
    return {};
}

// 长整数乘法：ECL 的 `×` 走 double 中间值，>2^53 时先舍入到 double 再
// fistp 到 8B。JIT 运行 `n ＝ a × b; 返回 (n ＝ c)` 验证舍入（精确乘积
// 1234571593826670369，ECL/ecxx 目标为 ...336）。
Status test_w50i_long_mul_rounding_runtime() {
    constexpr std::uint32_t kLong = 0x80000401u;
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kParamA = 0x256A0004u;
    constexpr std::uint32_t kParamB = 0x256A0005u;
    constexpr std::uint32_t kParamC = 0x256A0006u;
    constexpr std::uint32_t kLocalN = 0x256A0007u;
    constexpr std::uint32_t kMethodTag = 0x046A0002u;
    constexpr std::uint16_t kOpMul = 15;
    constexpr std::uint16_t kOpEq = 38;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w50_param(builder, kParamA, kLong, "a"));
    program.vars.push_back(w50_param(builder, kParamB, kLong, "b"));
    program.vars.push_back(w50_param(builder, kParamC, kLong, "c"));
    program.vars.push_back(w17_var_decl(builder, kLocalN, kLong, "n"));
    ast::Method method;
    method.name = builder.intern("长整数乘法");
    method.tag = kMethodTag;
    method.ret_type = kInt;
    method.params = ast::Range{0, 3};
    method.locals = ast::Range{3, 1};
    const ast::StmtId assign = w17_assign(
        builder, w17_variable(builder, kLocalN),
        w17_binary(builder, kOpMul, w17_variable(builder, kParamA),
                   w17_variable(builder, kParamB)));
    const ast::ExprId equal = w17_binary(
        builder, kOpEq, w17_variable(builder, kLocalN),
        w17_variable(builder, kParamC));
    method.body =
        w17_block(builder, {assign, w17_return(builder, equal)});
    program.methods.push_back(method);

    codegen::GeneratedMethod generated;
    codegen::ProgramDataLayout layout;
    if (auto status = w17_generate(program, generated, layout); !status.ok()) {
        return status;
    }
    W17JitMemory memory;
    if (auto status = w17_prepare(generated, layout, memory); !status.ok()) {
        return status;
    }
    if (ecxx_jit_invoke_ll3(memory.code, 1234567890123LL, 1000003LL, 1234571593826670336LL) != 1) {
        return fail("w50i_long_mul_rounding_runtime: 乘法未按 double 舍入");
    }
    if (ecxx_jit_invoke_ll3(memory.code, 1234567890123LL, 1000003LL, 1234571593826670369LL) != 0) {
        return fail("w50i_long_mul_rounding_runtime: 精确 64 位乘积不应匹配");
    }
    return {};
}

// 变体型临时值释放：语句位置 `v.取变体型()`（命令 617）返回的 16B 块
// 必须 VariantClear(609) + MFree；局部 v/v2 的赋值/退出同样走该协议。
// JIT 替身统计 Clear/MFree 次数，验证被调用且无双重释放崩溃。
Status test_w50i_variant_temp_release_runtime() {
    constexpr std::uint32_t kVariant = 0x00010031u;
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kLocalV = 0x256A0010u;
    constexpr std::uint32_t kLocalV2 = 0x256A0011u;
    constexpr std::uint32_t kMethodTag = 0x046A0003u;
    constexpr std::uint32_t kGetVariant = 617u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, kLocalV, kVariant, "v"));
    program.vars.push_back(w17_var_decl(builder, kLocalV2, kVariant, "v2"));
    ast::Ref ref;
    ref.kind = ast::RefKind::Core;
    ref.tag = kGetVariant;
    ref.name = builder.intern("core#617");
    ref.bound = 1;
    const ast::RefId ref_id = builder.add_ref(ref);
    // v.取变体型() 作为语句丢弃；再 `v2 ＝ v` 走 clone-new→clear/free→install。
    const ast::StmtId call = w50i_call_stmt(
        builder, ref_id, w17_variable(builder, kLocalV),
        {w50i_empty_literal(builder)});
    const ast::StmtId assign =
        w17_assign(builder, w17_variable(builder, kLocalV2),
                   w17_variable(builder, kLocalV));
    ast::Method method;
    method.name = builder.intern("变体型释放");
    method.tag = kMethodTag;
    method.ret_type = kInt;
    method.locals = ast::Range{0, 2};
    method.body = w17_block(builder, {call, assign, w17_return(
                                                  builder,
                                                  w17_int_literal(builder, 0))});
    program.methods.push_back(method);

    g_w17_variant_clear_count = 0;
    g_w17_free_count = 0;
    g_w17_get_property_count = 0;
    int result = -1;
    if (auto status = w17_run_int(program, result); !status.ok()) {
        return status;
    }
    if (result != 0) {
        return fail("w50i_variant_temp_release_runtime: result=" +
                    std::to_string(result));
    }
    if (g_w17_get_property_count != 1) {
        return fail("w50i_variant_temp_release_runtime: Variant 返回命令未执行");
    }
    // 临时值 1 次 + v2 旧值 1 次 + 退出 v/v2 各 1 次 = 4。
    if (g_w17_variant_clear_count < 4 || g_w17_free_count < 4) {
        return fail(
            "w50i_variant_temp_release_runtime: clear=" +
            std::to_string(g_w17_variant_clear_count) + " free=" +
            std::to_string(g_w17_free_count) + " expected>=4");
    }
    return {};
}

// 空文本字面量作为库实参：必须是 econst 的 1 字节 NUL 串指针（非 NULL），
// 与 ECL 实测一致（int64-variant-libconst-plan.md §4）。
Status test_w50i_empty_text_library_argument() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kLocalTag = 0x256A0020u;
    constexpr std::uint32_t kMethodTag = 0x046A0020u;
    constexpr std::uint32_t kToLong = 632u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, kLocalTag, kInt, "n"));
    ast::Method method;
    method.name = builder.intern("空文本实参");
    method.tag = kMethodTag;
    method.ret_type = kInt;
    method.locals = ast::Range{0, 1};
    const ast::StmtId assign = w17_assign(
        builder, w17_variable(builder, kLocalTag),
        w50d_core_call(builder, kToLong, 0,
                       {w25_text_literal(builder, "")}));
    method.body =
        w17_block(builder, {assign, w17_return(builder, w17_int_literal(builder, 0))});
    program.methods.push_back(method);

    codegen::GeneratedMethod generated;
    codegen::ProgramDataLayout layout;
    if (auto status = w17_generate(program, generated, layout); !status.ok()) {
        return status;
    }
    bool has_text_constant = false;
    for (const codegen::GlobalFixup& fixup : generated.fixups) {
        if (fixup.symbol.rfind("__ecxx_txt_", 0) == 0) {
            has_text_constant = true;
        }
    }
    if (!has_text_constant) {
        return fail("w50i_empty_text_library_argument: 空文本未生成 econst 指针");
    }
    return {};
}

// 批 3j：TextCode（文本代码行）不是可执行语句。模块 .ec 用它保留源文本
// （`6A idx0 lib=FFFF flags=0x40`），codegen 必须零发射；程序行为应与没有
// 该行完全一致。
Status test_w50j_text_code_statement() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kMethodTag = 0x046A0021u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);

    ast::Stmt code;
    code.kind = ast::StmtKind::TextCode;
    code.text = builder.intern("伪装代码行");
    const std::uint8_t raw[] = {0x6A, 0x00, 0x00, 0x00, 0x00, 0xFF,
                                0xFF, 0x40, 0x00, 0x00, 0x00, 0x00,
                                0x36, 0x01};
    code.kids = builder.add_blob(raw);
    const ast::StmtId code_id = builder.add_stmt(code);
    const ast::StmtId ret =
        w17_return(builder, w17_int_literal(builder, 0));
    const ast::StmtId body = w17_block(builder, {code_id, ret});

    ast::Method method;
    method.name = builder.intern("文本代码行");
    method.tag = kMethodTag;
    method.ret_type = kInt;
    method.body = body;
    program.methods.push_back(method);

    int result = -1;
    if (auto status = w17_run_int(program, result); !status.ok()) {
        return status;
    }
    if (result != 0) {
        return fail("w50j_text_code_statement: result=" +
                    std::to_string(result));
    }
    return {};
}

// ---------- 批 1：普通编译剩余降级（N/P1/F） ----------

// N：krnln `类自身`（命令 673，reserved=53，无库实现）在类方法内联为
// 隐藏 self 参数 `[ebp+8]`。JIT 用 cdecl 单实参调用即 self。
Status test_batch1_class_self() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kClassTag = 0x49B10001u;
    constexpr std::uint32_t kFieldTag = 0x03B10001u;
    constexpr std::uint32_t kMethodTag = 0x04B10001u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, kFieldTag, kInt, "甲"));
    ast::Assembly klass;
    klass.name = builder.intern("批1类");
    klass.tag = kClassTag;
    klass.members = ast::Range{0, 1};
    program.assemblies.push_back(klass);

    ast::Method method;
    method.name = builder.intern("自身");
    method.tag = kMethodTag;
    method.owner = kClassTag;
    method.ret_type = kInt;
    method.body = w17_block(
        builder, {w17_return(builder, w17_core_call(builder, 673, {}))});
    program.methods.push_back(method);

    // class-model 2a：类方法 self 参数是“保存对象指针的 4B 槽地址”
    // （`&槽`）。`类自身` 直接返回 `[ebp+8]`（ECL OBJ 实测），因此传
    // 入含 0x1234 的槽地址时，返回值必须等于**该槽地址**而不是槽内容。
    std::uint32_t slot = 0x1234;
    const int slot_address = static_cast<int>(
        reinterpret_cast<std::intptr_t>(&slot));
    int result = 0;
    if (auto status = w17_run_int_arg(program, slot_address, result);
        !status.ok()) {
        return status;
    }
    if (result != slot_address) {
        return fail(
            "batch1_class_self: 返回值不是传入的 &槽 (got " +
            std::to_string(result) + ", expected " +
            std::to_string(slot_address) + ")");
    }
    if (result == 0x1234) {
        return fail(
            "batch1_class_self: 返回值是槽内容而不是槽地址（旧 ABI）");
    }
    return {};
}

// N：非类方法没有 self 参数，`类自身()` 必须给出明确诊断，不能发 0。
Status test_batch1_class_self_non_class_error() {
    constexpr std::uint32_t kInt = 0x80000301u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    ast::Method method;
    method.name = builder.intern("普通方法");
    method.tag = 0x04B10002u;
    method.ret_type = kInt;
    method.body = w17_block(
        builder, {w17_return(builder, w17_core_call(builder, 673, {}))});
    program.methods.push_back(method);

    int result = 0;
    auto status = w17_run_int(program, result);
    if (status.ok()) {
        return fail("batch1_class_self_non_class_error: 非类方法不应编译成功");
    }
    if (status.message().find("类自身 只能在类方法中使用") ==
        std::string::npos) {
        return fail("batch1_class_self_non_class_error: 缺少明确的非类方法诊断: " +
                    status.message());
    }
    return {};
}

// P1：库元数据的返回类型是库内类型下标（eGrid #88 `取单元格矩形`
// ret=8 = EGridRect），必须按命令所属库打包为 `(lib_index+1)<<16|low`
// （eGrid 是 program.libraries[5] → 0x00060008），结构整体赋值才能解析到
// 同一布局。本机缺少 eGrid 时跳过。
Status test_batch1_library_return_type_pack() {
    if (auto loaded = libmeta::load_library("eGrid"); !loaded.ok()) {
        return {};
    }
    constexpr std::uint32_t kRectType = 0x00060008u;  // eGrid 类型 #7 1 基
    constexpr std::uint32_t kGridType = 0x00060001u;  // eGrid 类型 #0 1 基
    constexpr std::uint32_t kLocalTag = 0x03B20001u;
    constexpr std::uint32_t kControlTag = 0x16B20001u;
    constexpr std::uint32_t kObjectTag = 0x52B20001u;
    constexpr std::uint32_t kSelfTag = 0x06B20002u;
    constexpr std::uint32_t kOwner = 0x09B20001u;
    constexpr std::uint32_t kMethodTag = 0x04B20001u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("lib1"));
    program.libraries.push_back(builder.intern("lib2"));
    program.libraries.push_back(builder.intern("lib3"));
    program.libraries.push_back(builder.intern("lib4"));
    program.libraries.push_back(builder.intern("eGrid"));  // 下标 5 → high 6

    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, kLocalTag, kRectType, "矩形"));

    ast::Window window;
    window.asm_tag = kOwner;
    window.self_tag = kSelfTag;
    window.name = builder.intern("窗口1");
    program.windows.push_back(window);

    ast::Ref lib_ref;
    lib_ref.kind = ast::RefKind::Lib;
    lib_ref.tag = 88;  // eGrid 取单元格矩形
    lib_ref.lib = 5;
    lib_ref.name = builder.intern("eGrid");
    lib_ref.bound = 1;
    ast::Expr call;
    call.kind = ast::ExprKind::CallExpr;
    call.ref = builder.add_ref(lib_ref);
    call.expr_a = w17_variable(builder, kControlTag);  // 控件接收者
    const std::vector<ast::ExprId> call_args = {
        w17_int_literal(builder, 0), w17_int_literal(builder, 0),
        w17_int_literal(builder, 0)};
    call.kids = builder.add_expr_children(call_args);
    const ast::ExprId call_id = builder.add_expr(call);

    ast::Method method;
    method.name = builder.intern("取矩形");
    method.tag = kMethodTag;
    method.owner = kOwner;
    method.ret_type = 0;
    method.locals = ast::Range{local_index, 1};
    method.body = w17_block(
        builder, {w17_assign(builder, w17_variable(builder, kLocalTag),
                             call_id)});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    if (layout.value().find_struct(kRectType) == nullptr) {
        return fail("batch1_library_return_type_pack: eGrid 矩形布局缺失");
    }
    std::vector<window::WindowVariableRef> windows(2);
    windows[0].tag = kObjectTag;
    windows[0].object_tag = kObjectTag;
    windows[0].self_tag = kSelfTag;
    windows[0].name = "窗口1";
    windows[1].tag = kControlTag;
    windows[1].type_code = kGridType;
    codegen::MethodCodegenOptions options;
    options.windows = &windows;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    // 打包正确时两侧类型码同为 0x00060008、布局一致，赋值检查通过并进入
    // 库调用发射。元素型库返回值的 pRet 块 ABI 仍未验证（见 backlog），
    // 因此这里允许后续停在“库返回类型未实现”，但必须已经到达该命令，
    // 不能再报结构赋值不匹配。
    if (!generated.ok()) {
        const std::string message = generated.status().message();
        if (message.find("struct assignment type mismatch") !=
            std::string::npos) {
            return fail("batch1_library_return_type_pack: 返回类型未打包（仍判"
                        "结构赋值不匹配）");
        }
        if (message.find("取单元格矩形") == std::string::npos) {
            return fail("batch1_library_return_type_pack: 未预期失败: " +
                        message);
        }
    }
    return {};
}

// 批 A（docs/reference/remaining-ui-return-abi.md §1）：eGrid `取单元格
// 矩形` 的元素型返回块归调用方。赋值 = 先释放旧块再安装（转移），丢弃 =
// 析构拥有型字段后 MFree。本机缺少 eGrid 时跳过。
Status test_batchA_egrid_struct_return() {
    if (!libmeta::load_library("eGrid").ok()) return {};
    constexpr std::uint32_t kRectType = 0x00060008u;
    constexpr std::uint32_t kGridType = 0x00060001u;
    constexpr std::uint32_t kLocalTag = 0x03B40001u;
    constexpr std::uint32_t kControlTag = 0x16B40001u;
    constexpr std::uint32_t kObjectTag = 0x52B40001u;
    constexpr std::uint32_t kSelfTag = 0x06B40002u;
    constexpr std::uint32_t kOwner = 0x09B40001u;
    constexpr std::uint32_t kAssignMethod = 0x04B40001u;
    constexpr std::uint32_t kDiscardMethod = 0x04B40002u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    for (int i = 1; i <= 4; ++i) {
        program.libraries.push_back(
            builder.intern("lib" + std::to_string(i)));
    }
    program.libraries.push_back(builder.intern("eGrid"));  // 下标 5 → high 6
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, kLocalTag, kRectType, "矩形"));

    ast::Window window;
    window.asm_tag = kOwner;
    window.self_tag = kSelfTag;
    window.name = builder.intern("窗口1");
    program.windows.push_back(window);

    ast::Ref lib_ref;
    lib_ref.kind = ast::RefKind::Lib;
    lib_ref.tag = 88;  // eGrid 取单元格矩形
    lib_ref.lib = 5;
    lib_ref.name = builder.intern("eGrid");
    lib_ref.bound = 1;

    ast::Assembly assembly;
    assembly.name = builder.intern("批A");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);

    // 方法 1：矩形 ＝ 表.取单元格矩形 (0,0,0)
    ast::Expr call;
    call.kind = ast::ExprKind::CallExpr;
    call.ref = builder.add_ref(lib_ref);
    call.expr_a = w17_variable(builder, kControlTag);
    call.kids = builder.add_expr_children(
        std::vector<ast::ExprId>{w17_int_literal(builder, 0),
                                 w17_int_literal(builder, 0),
                                 w17_int_literal(builder, 0)});
    const ast::ExprId call_id = builder.add_expr(call);
    ast::Method assign_method;
    assign_method.name = builder.intern("取矩形");
    assign_method.tag = kAssignMethod;
    assign_method.owner = kOwner;
    assign_method.locals = ast::Range{local_index, 1};
    assign_method.body = w17_block(
        builder, {w17_assign(builder, w17_variable(builder, kLocalTag),
                             call_id)});
    program.methods.push_back(assign_method);

    // 方法 2：语句丢弃 表.取单元格矩形 (0,0,0)
    ast::Expr discard_call;
    discard_call.kind = ast::ExprKind::CallExpr;
    discard_call.ref = builder.add_ref(lib_ref);
    discard_call.expr_a = w17_variable(builder, kControlTag);
    discard_call.kids = builder.add_expr_children(
        std::vector<ast::ExprId>{w17_int_literal(builder, 0),
                                 w17_int_literal(builder, 0),
                                 w17_int_literal(builder, 0)});
    ast::Stmt discard;
    discard.kind = ast::StmtKind::CallStmt;
    discard.ref = builder.add_ref(lib_ref);
    discard.expr_a = w17_variable(builder, kControlTag);
    discard.kids = builder.add_expr_children(
        std::vector<ast::ExprId>{w17_int_literal(builder, 0),
                                 w17_int_literal(builder, 0),
                                 w17_int_literal(builder, 0)});
    ast::Method discard_method;
    discard_method.name = builder.intern("丢弃矩形");
    discard_method.tag = kDiscardMethod;
    discard_method.owner = kOwner;
    discard_method.body = w17_block(builder, {builder.add_stmt(discard)});
    program.methods.push_back(discard_method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::StructLayout* rect =
        layout.value().find_struct(kRectType);
    if (rect == nullptr || rect->size != 16) {
        return fail("batchA_egrid_struct_return: EGridRect 布局不是 16B");
    }
    std::vector<window::WindowVariableRef> windows(2);
    windows[0].tag = kObjectTag;
    windows[0].object_tag = kObjectTag;
    windows[0].self_tag = kSelfTag;
    windows[0].name = "窗口1";
    windows[1].tag = kControlTag;
    windows[1].type_code = kGridType;
    codegen::MethodCodegenOptions options;
    options.windows = &windows;

    auto assigned = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!assigned.ok()) {
        return fail("batchA_egrid_struct_return: " +
                    assigned.status().message());
    }
    if (assigned.value().library_calls != 1 ||
        assigned.value().struct_copies != 1) {
        return fail("batchA_egrid_struct_return: 赋值未按转移路径发射");
    }
    bool assign_freed = false;
    for (const codegen::GlobalFixup& fixup : assigned.value().fixups) {
        if (fixup.symbol == "_krnl_MFree") assign_freed = true;
    }
    if (!assign_freed) {
        return fail("batchA_egrid_struct_return: 赋值未释放目标旧块");
    }

    auto discarded = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), options);
    if (!discarded.ok()) {
        return fail("batchA_egrid_struct_return(discard): " +
                    discarded.status().message());
    }
    bool freed = false;
    for (const codegen::GlobalFixup& fixup : discarded.value().fixups) {
        if (fixup.symbol == "_krnl_MFree") freed = true;
    }
    if (!freed) {
        return fail("batchA_egrid_struct_return: 丢弃未 MFree 返回块");
    }
    return {};
}

// 批 A（remaining-codegen-abi.md §3）：窗口对象作 `通用型 参考` 实参时，
// 调用方帧内物化 8B {obj=0x52…, unit=0x06…} 并压块地址。
Status test_batchA_window_ref_generic_param() {
    constexpr std::uint32_t kCalleeTag = 0x04B50001u;
    constexpr std::uint32_t kCallerTag = 0x04B50002u;
    constexpr std::uint32_t kOwner = 0x09B50001u;
    constexpr std::uint32_t kParamTag = 0x25B50001u;
    constexpr std::uint32_t kWindowTag = 0x52010002u;
    constexpr std::uint32_t kSelfTag = 0x06010003u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t param_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w50_param(builder, kParamTag, 0x80000000u, "组件", 2u));

    ast::Assembly assembly;
    assembly.name = builder.intern("批A窗口引用");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);

    ast::Method callee;
    callee.name = builder.intern("转换_组件转地址_");
    callee.tag = kCalleeTag;
    callee.owner = kOwner;
    callee.params = ast::Range{param_index, 1};
    callee.body = w17_block(builder, {});
    program.methods.push_back(callee);

    ast::Ref method_ref;
    method_ref.kind = ast::RefKind::Method;
    method_ref.tag = kCalleeTag;
    method_ref.name = builder.intern("转换_组件转地址_");
    method_ref.bound = 1;
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.ref = builder.add_ref(method_ref);
    call.kids = builder.add_expr_children(
        std::vector<ast::ExprId>{w17_variable(builder, kWindowTag)});
    ast::Method caller;
    caller.name = builder.intern("内部_智能体_初始化");
    caller.tag = kCallerTag;
    caller.owner = kOwner;
    caller.ret_type = 0;
    caller.body = w17_block(builder, {builder.add_stmt(call)});
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    std::vector<window::WindowVariableRef> windows(1);
    windows[0].tag = kWindowTag;
    windows[0].object_tag = kWindowTag;
    windows[0].self_tag = kSelfTag;
    windows[0].name = "窗口_主界面";
    codegen::MethodCodegenOptions options;
    options.windows = &windows;
    options.user_methods = &table;
    auto generated = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), options);
    if (!generated.ok()) {
        return fail("batchA_window_ref_generic_param: " +
                    generated.status().message());
    }
    const std::vector<std::uint8_t>& code = generated.value().code;
    // R27-C4：8B 临时块从“声明帧内插”（mov [esp],imm）改为“temp spill 区”
    // （lea edx,[esp+off]; mov [edx],imm / mov [edx+4],imm）。COFF 默认
    // spill，必须命中后者（锁定帧布局）。
    const std::uint8_t obj_seq[] = {0xC7, 0x02, 0x02, 0x00, 0x01, 0x52};
    const std::uint8_t unit_seq[] = {0xC7, 0x42, 0x04, 0x03,
                                     0x00, 0x01, 0x06};
    const auto has = [&code](const std::uint8_t* seq, std::size_t len) {
        return std::search(code.begin(), code.end(), seq, seq + len) !=
               code.end();
    };
    if (!has(obj_seq, sizeof(obj_seq))) {
        return fail("batchA_window_ref_generic_param: 缺少 obj 临时块写入"
                    "（temp spill 区）");
    }
    if (!has(unit_seq, sizeof(unit_seq))) {
        return fail("batchA_window_ref_generic_param: 缺少 unit 临时块写入"
                    "（temp spill 区）");
    }
    return {};
}

// 窗口型 `参考` 形参（非通用型）传窗口对象引用：ECL 物化 8B 组件槽
// {lo=窗口对象 TAG 0x52…, hi=窗口自身 TAG 0x06…}，再压槽地址
// （docs/reference/ref-window-param-abi.md；ECL 探针
// tmp/refabi_ecl.epk 测试入口 code+0x1C..0x2F：
//   `mov edx,0x06010005; mov eax,0x52010006; mov [ebp-8],eax;
//    mov [ebp-4],edx; lea eax,[ebp-8]; push eax`）。
// `参考 通用型` 窗口对象走同一 8B 组件槽（batchA_window_ref_generic_param
// 已锁定），本用例同时回归两种形参类型，确保窗口型不再落到
// `emit_lvalue_address`（不是内存左值）。
namespace {
Status ref_window_param_generate(std::uint32_t param_type,
                                 std::vector<std::uint8_t>& code) {
    constexpr std::uint32_t kCalleeTag = 0x04B50011u;
    constexpr std::uint32_t kCallerTag = 0x04B50012u;
    constexpr std::uint32_t kOwner = 0x09B50011u;
    constexpr std::uint32_t kParamTag = 0x25B50011u;
    constexpr std::uint32_t kWindowTag = 0x52010002u;
    constexpr std::uint32_t kSelfTag = 0x06010003u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t param_index =
        static_cast<std::uint32_t>(program.vars.size());
    // 参考 可空（flags = 2|4）。
    program.vars.push_back(
        w50_param(builder, kParamTag, param_type, "窗口", 6u));

    ast::Assembly assembly;
    assembly.name = builder.intern("窗口参考形参");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);

    ast::Method callee;
    callee.name = builder.intern("窗口打开计数");
    callee.tag = kCalleeTag;
    callee.owner = kOwner;
    callee.params = ast::Range{param_index, 1};
    callee.body = w17_block(builder, {});
    program.methods.push_back(callee);

    ast::Ref method_ref;
    method_ref.kind = ast::RefKind::Method;
    method_ref.tag = kCalleeTag;
    method_ref.name = builder.intern("窗口打开计数");
    method_ref.bound = 1;
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.ref = builder.add_ref(method_ref);
    call.kids = builder.add_expr_children(
        std::vector<ast::ExprId>{w17_variable(builder, kWindowTag)});
    ast::Method caller;
    caller.name = builder.intern("_窗口1_创建完毕");
    caller.tag = kCallerTag;
    caller.owner = kOwner;
    caller.ret_type = 0;
    caller.body = w17_block(builder, {builder.add_stmt(call)});
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    std::vector<window::WindowVariableRef> windows(1);
    windows[0].tag = kWindowTag;
    windows[0].object_tag = kWindowTag;
    windows[0].self_tag = kSelfTag;
    windows[0].name = "窗口1";
    codegen::MethodCodegenOptions options;
    options.windows = &windows;
    options.user_methods = &table;
    auto generated = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), options);
    if (!generated.ok()) return generated.status();
    code = generated.value().code;
    return {};
}
}  // namespace

Status test_ref_window_param_abi() {
    if (!libmeta::load_library("krnln").ok()) return {};
    // 8B 临时块写入：`mov [edx],<obj>` / `mov [edx+4],<unit>`。
    // （kWindowTag=0x52010002、kSelfTag=0x06010003 已编码在字节序列里。）
    const std::uint8_t obj_seq[] = {0xC7, 0x02, 0x02, 0x00, 0x01, 0x52};
    const std::uint8_t unit_seq[] = {0xC7, 0x42, 0x04, 0x03,
                                     0x00, 0x01, 0x06};
    const auto has = [](const std::vector<std::uint8_t>& code,
                        const std::uint8_t* seq, std::size_t len) {
        return std::search(code.begin(), code.end(), seq, seq + len) !=
               code.end();
    };
    const auto check = [&](std::uint32_t param_type,
                           std::string_view label) -> Status {
        std::vector<std::uint8_t> code;
        if (auto status = ref_window_param_generate(param_type, code);
            !status.ok()) {
            return fail("ref_window_param_abi(" + std::string(label) + "): " +
                        status.message());
        }
        if (!has(code, obj_seq, sizeof(obj_seq))) {
            return fail("ref_window_param_abi(" + std::string(label) +
                        "): 缺少 obj 组件槽写入");
        }
        if (!has(code, unit_seq, sizeof(unit_seq))) {
            return fail("ref_window_param_abi(" + std::string(label) +
                        "): 缺少 unit 组件槽写入");
        }
        return {};
    };
    // 窗口型（0x00010001）参考形参：本次修复新增路径。
    if (auto status = check(0x00010001u, "window"); !status.ok()) {
        return status;
    }
    // `通用型`（0x80000000）参考形参：既有 8B 组件槽行为回归。
    return check(0x80000000u, "all");
}

// `选择(cond, 窗口A, 窗口B)` 的窗口/控件/菜单对象分支：结果为 8B
// `{lo=obj, hi=unit}` 组件值（docs/reference/select-window-object-abi.md）。
// 本生成器同时覆盖“传给按值 `窗口` 形参”与“赋给窗口型变量”。
namespace {
Status select_window_object_generate(std::vector<std::uint8_t>& code) {
    constexpr std::uint32_t kCalleeTag = 0x04B60011u;
    constexpr std::uint32_t kCallerTag = 0x04B60012u;
    constexpr std::uint32_t kOwner = 0x09B60011u;
    constexpr std::uint32_t kCondTag = 0x25B60001u;
    constexpr std::uint32_t kWindowATag = 0x25B60002u;
    constexpr std::uint32_t kWindowBTag = 0x25B60003u;
    constexpr std::uint32_t kParamTag = 0x25B60004u;
    constexpr std::uint32_t kWindowType = 0x00010001u;
    constexpr std::uint32_t kBoolType = 0x80000002u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));

    // 调用方形参：条件 + 两个窗口型变量（按值 8B）。
    const std::uint32_t caller_params =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w50_param(builder, kCondTag, kBoolType, "条件"));
    program.vars.push_back(
        w50_param(builder, kWindowATag, kWindowType, "窗口A"));
    program.vars.push_back(
        w50_param(builder, kWindowBTag, kWindowType, "窗口B"));
    // 被调方形参：按值 `窗口`。
    const std::uint32_t callee_params =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w50_param(builder, kParamTag, kWindowType, "参_父窗口"));

    ast::Assembly assembly;
    assembly.name = builder.intern("窗口程序集_选择");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);

    ast::Method callee;
    callee.name = builder.intern("g");
    callee.tag = kCalleeTag;
    callee.owner = kOwner;
    callee.params = ast::Range{callee_params, 1};
    callee.body = w17_block(builder, {});
    program.methods.push_back(callee);

    ast::Ref method_ref;
    method_ref.kind = ast::RefKind::Method;
    method_ref.tag = kCalleeTag;
    method_ref.name = builder.intern("g");
    method_ref.bound = 1;

    // g (选择 (条件, 窗口A, 窗口B))
    const ast::ExprId select_call = w17_core_call(
        builder, 201u,
        {w17_variable(builder, kCondTag), w17_variable(builder, kWindowATag),
         w17_variable(builder, kWindowBTag)});
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.ref = builder.add_ref(method_ref);
    call.kids = builder.add_expr_children(
        std::vector<ast::ExprId>{select_call});

    // 窗口A ＝ 选择 (条件, 窗口A, 窗口B)
    const ast::ExprId select_assign = w17_core_call(
        builder, 201u,
        {w17_variable(builder, kCondTag), w17_variable(builder, kWindowATag),
         w17_variable(builder, kWindowBTag)});
    const ast::StmtId assign = w17_assign(
        builder, w17_variable(builder, kWindowATag), select_assign);

    ast::Method caller;
    caller.name = builder.intern("测试入口");
    caller.tag = kCallerTag;
    caller.owner = kOwner;
    caller.params = ast::Range{caller_params, 3};
    caller.body = w17_block(builder, {builder.add_stmt(call), assign});
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    std::vector<window::WindowVariableRef> windows;
    codegen::MethodCodegenOptions options;
    options.windows = &windows;
    options.user_methods = &table;
    auto generated = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), options);
    if (!generated.ok()) return generated.status();
    code = generated.value().code;
    return {};
}

// 普通标量 `选择` 回归：整数分支仍是 32 位选择，不产生 8B 组件槽。
Status select_scalar_generate(std::vector<std::uint8_t>& code) {
    constexpr std::uint32_t kCalleeTag = 0x04B60021u;
    constexpr std::uint32_t kCallerTag = 0x04B60022u;
    constexpr std::uint32_t kOwner = 0x09B60021u;
    constexpr std::uint32_t kCondTag = 0x25B60021u;
    constexpr std::uint32_t kParamTag = 0x25B60022u;
    constexpr std::uint32_t kIntType = 0x80000301u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));

    const std::uint32_t caller_params =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w50_param(builder, kCondTag, kIntType, "条件"));
    const std::uint32_t callee_params =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w50_param(builder, kParamTag, kIntType, "值"));

    ast::Assembly assembly;
    assembly.name = builder.intern("程序集_标量选择");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);

    ast::Method callee;
    callee.name = builder.intern("h");
    callee.tag = kCalleeTag;
    callee.owner = kOwner;
    callee.params = ast::Range{callee_params, 1};
    callee.body = w17_block(builder, {});
    program.methods.push_back(callee);

    ast::Ref method_ref;
    method_ref.kind = ast::RefKind::Method;
    method_ref.tag = kCalleeTag;
    method_ref.name = builder.intern("h");
    method_ref.bound = 1;

    const ast::ExprId select_call = w17_core_call(
        builder, 201u,
        {w17_variable(builder, kCondTag),
         w17_int_literal(builder, 1), w17_int_literal(builder, 2)});
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.ref = builder.add_ref(method_ref);
    call.kids = builder.add_expr_children(
        std::vector<ast::ExprId>{select_call});

    ast::Method caller;
    caller.name = builder.intern("标量入口");
    caller.tag = kCallerTag;
    caller.owner = kOwner;
    caller.params = ast::Range{caller_params, 1};
    caller.body = w17_block(builder, {builder.add_stmt(call)});
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::MethodCodegenOptions options;
    options.windows = nullptr;
    options.user_methods = &table;
    auto generated = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), options);
    if (!generated.ok()) return generated.status();
    code = generated.value().code;
    return {};
}
}  // namespace

Status test_select_window_object() {
    if (!libmeta::load_library("krnln").ok()) return {};
    const auto has = [](const std::vector<std::uint8_t>& code,
                        const std::uint8_t* seq, std::size_t len) {
        return std::search(code.begin(), code.end(), seq, seq + len) !=
               code.end();
    };
    std::vector<std::uint8_t> code;
    if (auto status = select_window_object_generate(code); !status.ok()) {
        return fail("select_window_object: " + status.message());
    }
    // 8B 组件临时槽：sub esp,8；[esp]=obj（lo）；[esp+4]=unit（hi）。
    const std::uint8_t frame[] = {0x83, 0xEC, 0x08};
    const std::uint8_t lo_slot[] = {0x89, 0x04, 0x24};
    const std::uint8_t hi_slot[] = {0x89, 0x54, 0x24, 0x04};
    // 按值窗口实参：先压 unit、后压 obj。
    const std::uint8_t push_pair[] = {0x52, 0x50};
    // 条件分支 + 被调方按值 8B 实参（callee 由 LinkPlan 单独生成，这里只
    // 校验调用点的成对压栈）。
    const std::uint8_t jz_near[] = {0x0F, 0x84};
    if (!has(code, frame, sizeof(frame))) {
        return fail("select_window_object: 缺少 8B 组件临时槽 sub esp,8");
    }
    if (!has(code, lo_slot, sizeof(lo_slot))) {
        return fail("select_window_object: 缺少 [esp]=obj 槽写入");
    }
    if (!has(code, hi_slot, sizeof(hi_slot))) {
        return fail("select_window_object: 缺少 [esp+4]=unit 槽写入");
    }
    if (!has(code, push_pair, sizeof(push_pair))) {
        return fail("select_window_object: 缺少 push unit; push obj");
    }
    if (!has(code, jz_near, sizeof(jz_near))) {
        return fail("select_window_object: 缺少条件分支 jz");
    }
    // 普通标量 `选择` 回归：不产生 8B 对象槽 / 成对压栈。
    std::vector<std::uint8_t> scalar;
    if (auto status = select_scalar_generate(scalar); !status.ok()) {
        return fail("select_window_object(scalar): " + status.message());
    }
    if (has(scalar, hi_slot, sizeof(hi_slot))) {
        return fail("select_window_object: 标量选择误用 8B 组件槽");
    }
    if (has(scalar, push_pair, sizeof(push_pair))) {
        return fail("select_window_object: 标量选择误用成对压栈");
    }
    return {};
}

// 批 A（remaining-codegen-abi.md §4）：结构字段中的 krnln 菜单对象按 8B
// {obj,unit} 排布，属性写走 MWriteProperty(obj, unit, propIdx=3, -1, val)。
Status test_batchA_menu_field_property() {
    if (!libmeta::load_library("krnln").ok()) return {};
    constexpr std::uint32_t kMenuType = 0x00010003u;
    constexpr std::uint32_t kStructType = 0x410D0001u;
    constexpr std::uint32_t kMenuField = 0x350D0002u;
    constexpr std::uint32_t kIntField = 0x350D0003u;
    constexpr std::uint32_t kLocalTag = 0x250D0004u;
    constexpr std::uint32_t kVisibleLocal = 0x250D0005u;
    constexpr std::uint32_t kOwner = 0x090D0001u;
    constexpr std::uint32_t kMethodTag = 0x040D0001u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t member_begin =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, kMenuField, kMenuType, "菜单"));
    program.vars.push_back(
        w17_var_decl(builder, kIntField, 0x80000301u, "显示区"));
    ast::TypeDecl type;
    type.tag = kStructType;
    type.name = builder.intern("数据类型_流转菜单");
    type.members = ast::Range{member_begin, 2};
    program.types.push_back(type);
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, kLocalTag, kStructType, "局"));
    program.vars.push_back(
        w17_var_decl(builder, kVisibleLocal, 0x80000002u, "局_可视"));

    ast::Assembly assembly;
    assembly.name = builder.intern("批A菜单");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);

    const ast::ExprId menu_field = w25_member_expr(
        builder, w17_variable(builder, kLocalTag), kMenuField, kStructType);
    const ast::ExprId visible = w25_member_expr(builder, menu_field, 4,
                                                kMenuType);  // .可视
    // 读：局_可视 ＝ 局.菜单.可视（新链，避免共享节点）。
    const ast::ExprId read_menu = w25_member_expr(
        builder, w17_variable(builder, kLocalTag), kMenuField, kStructType);
    const ast::ExprId read_visible = w25_member_expr(builder, read_menu, 4,
                                                     kMenuType);
    ast::Method method;
    method.name = builder.intern("设置菜单");
    method.tag = kMethodTag;
    method.owner = kOwner;
    method.locals = ast::Range{local_index, 2};
    method.body = w17_block(
        builder, {w17_assign(builder, visible,
                             w50b_bool_literal(builder, true)),
                  w17_assign(builder, w17_variable(builder, kVisibleLocal),
                             read_visible)});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::StructLayout* structure =
        layout.value().find_struct(kStructType);
    if (structure == nullptr) {
        return fail("batchA_menu_field_property: 结构布局缺失");
    }
    const codegen::StructField* field =
        structure->field_by_tag(kMenuField);
    if (field == nullptr || field->size != 8 || !field->is_component) {
        return fail("batchA_menu_field_property: 菜单字段不是 8B 组件槽");
    }
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value());
    if (!generated.ok()) {
        return fail("batchA_menu_field_property: " +
                    generated.status().message());
    }
    if (generated.value().property_writes != 1 ||
        generated.value().property_reads != 1) {
        return fail("batchA_menu_field_property: 未走菜单属性读写路径");
    }
    bool write_symbol = false;
    bool read_symbol = false;
    for (const codegen::GlobalFixup& fixup : generated.value().fixups) {
        if (fixup.symbol == "_krnl_MWriteProperty") write_symbol = true;
        if (fixup.symbol == "_krnl_MReadProperty") read_symbol = true;
    }
    if (!write_symbol || !read_symbol) {
        return fail("batchA_menu_field_property: 缺少 MRead/MWriteProperty");
    }
    // MWriteProperty 第 4 参 = 0 基属性号 3（.可视）。
    if (!w25_has_u32(generated.value(), 3u)) {
        return fail("batchA_menu_field_property: 缺少属性号 3");
    }
    return {};
}

// 批 A（remaining-codegen-abi.md §5）：DLL 小数型实参按 4B float 压栈，
// 返回 fstp dword；表达式结果低 32 位是 float 位（eax）。
Status test_batchA_dll_float() {
    constexpr std::uint32_t kFloat = 0x80000501u;
    constexpr std::uint32_t kLocalTag = 0x250F0001u;
    constexpr std::uint32_t kParamTag = 0x250F0002u;
    constexpr std::uint32_t kOwner = 0x090F0001u;
    constexpr std::uint32_t kMethodTag = 0x040F0001u;
    constexpr std::uint32_t kDllTag = 0x0A0F0001u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, kLocalTag, kFloat, "d"));
    const std::uint32_t param_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, kParamTag, kFloat, "值"));

    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("取小数");
    dll.dll_name = builder.intern("msvcrt.dll");
    dll.func_name = builder.intern("__libm_sse2_sinf");
    dll.ret_type = kFloat;
    dll.params = ast::Range{param_index, 1};
    program.dlls.push_back(dll);

    ast::Assembly assembly;
    assembly.name = builder.intern("批A小数");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);

    ast::Ref dll_ref;
    dll_ref.kind = ast::RefKind::Dll;
    dll_ref.tag = kDllTag;
    dll_ref.name = builder.intern("取小数");
    dll_ref.bound = 1;
    // d ＝ 1.5
    const ast::StmtId init = w17_assign(
        builder, w17_variable(builder, kLocalTag),
        w17_double_literal(builder, 1.5));
    // 取小数 (d) 作为语句（float 实参）
    ast::Stmt call_stmt;
    call_stmt.kind = ast::StmtKind::CallStmt;
    call_stmt.ref = builder.add_ref(dll_ref);
    call_stmt.kids = builder.add_expr_children(
        std::vector<ast::ExprId>{w17_variable(builder, kLocalTag)});
    // d ＝ 取小数 (d)（float 返回）
    ast::Expr call_expr;
    call_expr.kind = ast::ExprKind::CallExpr;
    call_expr.ref = builder.add_ref(dll_ref);
    call_expr.kids = builder.add_expr_children(
        std::vector<ast::ExprId>{w17_variable(builder, kLocalTag)});
    const ast::ExprId call_id = builder.add_expr(call_expr);
    const ast::StmtId result = w17_assign(
        builder, w17_variable(builder, kLocalTag), call_id);
    ast::Method method;
    method.name = builder.intern("置小数");
    method.tag = kMethodTag;
    method.owner = kOwner;
    method.locals = ast::Range{local_index, 1};
    method.body = w17_block(
        builder, {init, builder.add_stmt(call_stmt), result});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dll_calls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dll_calls;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) {
        return fail("batchA_dll_float: " + generated.status().message());
    }
    if (generated.value().dll_calls != 2) {
        return fail("batchA_dll_float: DLL 调用点数不正确");
    }
    const codegen::VariableSlot* local =
        generated.value().layout.find(kLocalTag);
    if (local == nullptr || local->type != codegen::ValueType::Float ||
        local->size != 4) {
        return fail("batchA_dll_float: 小数型局部不是 4B Float 槽");
    }
    const std::uint8_t fstp_seq[] = {0xD9, 0x1C, 0x24};  // fstp dword [esp]
    if (std::search(generated.value().code.begin(),
                    generated.value().code.end(), fstp_seq,
                    fstp_seq + 3) == generated.value().code.end()) {
        return fail("batchA_dll_float: 缺少 fstp dword 返回存储");
    }
    return {};
}

// 批 A（remaining-codegen-abi.md §6）：方法调用作赋值目标在可达方法里
// 按 ECL 报 10051，不实现“写穿返回值”。
Status test_batchA_call_expr_lvalue_10051() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    ast::Method method;
    method.name = builder.intern("Search_放行查询");
    method.tag = 0x04110001u;
    const ast::ExprId lhs = w17_core_call(builder, 90, {});  // 到文本
    method.body = w17_block(
        builder, {w17_assign(builder, lhs, w17_int_literal(builder, 1))});
    program.methods.push_back(method);
    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value());
    if (generated.ok()) {
        return fail("batchA_call_expr_lvalue_10051: 调用作左值未被拒绝");
    }
    if (generated.status().message().find("10051") == std::string::npos) {
        return fail("batchA_call_expr_lvalue_10051: 诊断不是 ECL 10051: " +
                    generated.status().message());
    }
    return {};
}

// 方案 B（reachability-parity-plan.md §3）：构造“窗口工程 + 0x0C 导入类
// 方法”的最小 AST。坏方法把 CallExpr 当赋值目标（ECL 10051）。ref_mode
// 为真时增加一个可达的普通方法直接调用坏方法，制造可达引用。
common::Result<codegen::ProgramObject> batchB_generate_imported_class_10051(
    bool caller_references_bad, bool prune) {
    constexpr std::uint32_t kClassOwner = 0x497230D2u;
    constexpr std::uint32_t kStartupTag = 0x04700001u;
    constexpr std::uint32_t kBadTag = 0x04722EEBu;
    constexpr std::uint32_t kCallerTag = 0x0470000Cu;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    ast::Assembly class_assembly;
    class_assembly.tag = kClassOwner;
    class_assembly.name = builder.intern("www1npedi");
    program.assemblies.push_back(class_assembly);

    ast::Method startup;
    startup.name = builder.intern("_启动子程序");
    startup.tag = kStartupTag;
    startup.owner = 0x04700000u;
    startup.body = w17_block(
        builder, {w17_return(builder, w17_int_literal(builder, 0))});

    ast::Method bad;
    bad.name = builder.intern("Search_放行查询");
    bad.tag = kBadTag;
    bad.owner = kClassOwner;
    bad.body = w17_block(
        builder,
        {w17_assign(builder, w17_core_call(builder, 90, {}),
                    w17_int_literal(builder, 1))});
    program.methods.push_back(startup);
    program.methods.push_back(bad);

    if (caller_references_bad) {
        // 用 `&Search_放行查询`（SubPtr）制造可达引用：调用图/可达性会把它
        // 计入 referenced_method_tags，而 SubPtr 本身不要求类接收者，能
        // 正常编译，从而让坏方法自身的 10051 成为第一处失败。
        ast::Ref sub;
        sub.kind = ast::RefKind::SubPtr;
        sub.tag = kBadTag;
        sub.name = builder.intern("Search_放行查询");
        sub.bound = 1;
        ast::Expr literal;
        literal.kind = ast::ExprKind::Literal;
        literal.lit_kind = static_cast<std::uint8_t>(ast::LitKind::SubPtr);
        literal.ref = builder.add_ref(sub);
        ast::Method caller;
        caller.name = builder.intern("调用者");
        caller.tag = kCallerTag;
        caller.owner = 0x04700000u;
        caller.ret_type = 0x80000006u;  // 子程序指针
        caller.body = w17_block(
            builder, {w17_return(builder, builder.add_expr(literal))});
        program.methods.push_back(caller);
    }

    window::WindowImage image;
    image.has_window = true;
    window::KrnlnBackend backend;
    codegen::LinkPlan plan;
    codegen::ProgramObjectOptions options;
    options.startup_tag = kStartupTag;
    options.window_image = &image;
    options.window_backend = &backend;
    options.windows.emplace_back();
    options.prune_methods = prune;
    std::unordered_set<std::uint32_t> imported_tags{kBadTag};
    options.imported_method_tags = &imported_tags;
    if (prune) {
        plan.method_keep.assign(program.methods.size(), 0);
        plan.method_keep[0] = 1;  // 启动方法
        plan.method_keep[1] = 1;  // 整类保留带入的导入类方法
        if (caller_references_bad) plan.method_keep[2] = 1;
        options.link_plan = &plan;
    }
    return codegen::generate_program_object(program, options);
}

bool batchB_has_warning(const codegen::ProgramObject& object,
                        std::string_view needle) {
    for (const std::string& warning : object.warnings) {
        if (warning.find(needle) != std::string::npos) return true;
    }
    return false;
}

// 导入类不可达方法（无任何可达引用）在普通裁剪编译下不产生 warning、
// 不计降级，但方法仍以 3B 空桩发射（产物字节与降级路径相同）。
Status test_batchB_imported_class_10051_unchecked() {
    auto generated = batchB_generate_imported_class_10051(false, true);
    if (!generated.ok()) {
        return fail("batchB_imported_class_unchecked: 生成失败: " +
                    generated.status().message());
    }
    const codegen::ProgramObject& object = generated.value();
    if (batchB_has_warning(object, "0x04722EEB")) {
        return fail("batchB_imported_class_unchecked: 不可达导入类方法仍告警");
    }
    if (batchB_has_warning(object, "窗口降级汇总")) {
        return fail("batchB_imported_class_unchecked: 仍产生降级汇总");
    }
    bool found = false;
    for (const codegen::ProgramMethodInfo& method : object.methods) {
        if (method.tag != 0x04722EEBu) continue;
        found = true;
        if (method.size != 3) {
            return fail("batchB_imported_class_unchecked: 空桩大小=" +
                        std::to_string(method.size) + "（期望 3）");
        }
    }
    if (!found) {
        return fail("batchB_imported_class_unchecked: 目标方法未发射");
    }
    return {};
}

// 同类方法被可达方法调用时属于 codegen 实现缺口：默认硬错误，不得再
// 发射空桩；--no-prune 全量发射同样报错。
Status test_batchB_imported_class_10051_referenced() {
    const auto expect_hard_error = [](common::Result<codegen::ProgramObject>&&
                                          result) -> Status {
        if (result.ok()) {
            return fail("batchB_imported_class_referenced: 可达引用仍降级");
        }
        const std::string message = result.status().message();
        if (message.find("10051") == std::string::npos ||
            message.find("0x04722EEB") == std::string::npos ||
            message.find("window project method") == std::string::npos ||
            message.find("根因") == std::string::npos) {
            return fail("batchB_imported_class_referenced: 诊断缺少定位: " +
                        message);
        }
        return {};
    };
    if (auto status = expect_hard_error(
            batchB_generate_imported_class_10051(true, true));
        !status.ok()) {
        return status;
    }
    // --no-prune：条件不生效（不可达判定只在裁剪编译下成立），仍硬错误。
    return expect_hard_error(
        batchB_generate_imported_class_10051(false, false));
}

// WIN-STRICT 正例：外部数据陈旧（模块预编译体引用常量表之外的旧 TAG）
// 不阻断窗口工程编译：仅 warning + 该方法的空实现，产物仍生成。
Status test_win_strict_stale_constant_degrades() {
    constexpr std::uint32_t kStartupTag = 0x04700001u;
    constexpr std::uint32_t kStaleTag = 0x04700002u;
    constexpr std::uint32_t kOldConstTag = 0x2810FFFFu;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));

    ast::Method startup;
    startup.name = builder.intern("_启动子程序");
    startup.tag = kStartupTag;
    startup.owner = 0x04700000u;
    ast::Ref call;
    call.kind = ast::RefKind::Method;
    call.tag = kStaleTag;
    call.name = builder.intern("EXE_Update");
    call.bound = 1;
    startup.body = w17_block(
        builder,
        {w13_call(builder, builder.add_ref(call),
                  std::span<const ast::ExprId>{}, ast::MemberStyle::Flat, 0),
         w17_return(builder, w17_int_literal(builder, 0))});

    ast::Method stale;
    stale.name = builder.intern("EXE_Update");
    stale.tag = kStaleTag;
    stale.owner = 0x04700000u;
    ast::Ref const_ref;
    const_ref.kind = ast::RefKind::Constant;
    const_ref.tag = kOldConstTag;
    const_ref.name = builder.intern("EXE_Update");
    const_ref.symbol_named = 1;
    const_ref.bound = 1;
    ast::Expr literal;
    literal.kind = ast::ExprKind::Literal;
    literal.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Const);
    literal.ref = builder.add_ref(const_ref);
    stale.body = w17_block(
        builder, {w17_return(builder, builder.add_expr(literal))});
    program.methods.push_back(startup);
    program.methods.push_back(stale);

    window::WindowImage image;
    image.has_window = true;
    window::KrnlnBackend backend;
    codegen::ProgramObjectOptions options;
    options.startup_tag = kStartupTag;
    options.window_image = &image;
    options.window_backend = &backend;
    options.windows.emplace_back();
    auto generated = codegen::generate_program_object(program, options);
    if (!generated.ok()) {
        return fail("win_strict_stale: 外部数据陈旧不应阻断编译: " +
                    generated.status().message());
    }
    const codegen::ProgramObject& object = generated.value();
    if (!batchB_has_warning(object, "外部数据陈旧")) {
        return fail("win_strict_stale: 缺少外部数据陈旧诊断");
    }
    if (!batchB_has_warning(object, "EXE_Update") ||
        !batchB_has_warning(object, "0x04700002") ||
        !batchB_has_warning(object, "窗口降级汇总")) {
        return fail("win_strict_stale: 诊断未定位方法/TAG 或未汇总");
    }
    bool stub_found = false;
    for (const codegen::ProgramMethodInfo& method : object.methods) {
        if (method.tag != kStaleTag) continue;
        stub_found = true;
        if (method.size != 3) {
            return fail("win_strict_stale: 陈旧方法未发射空实现, size=" +
                        std::to_string(method.size));
        }
    }
    if (!stub_found) {
        return fail("win_strict_stale: 陈旧方法未发射");
    }
    return {};
}

// R23-R1：LinkImage/EPK 通路没有窗口启动包装，但同样只能看到模块预编译
// 体；外部数据陈旧（旧常量 TAG）必须与窗口通路一致降级为 warning + 空
// 实现，不阻断 LinkImage 发射，且不得伪造常量值。
Status test_r23_link_image_stale_constant_degrades() {
    constexpr std::uint32_t kStartupTag = 0x04710001u;
    constexpr std::uint32_t kStaleTag = 0x04710002u;
    constexpr std::uint32_t kOldConstTag = 0x2811FFFFu;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));

    ast::Method startup;
    startup.name = builder.intern("_启动子程序");
    startup.tag = kStartupTag;
    startup.owner = 0x04710000u;
    ast::Ref call;
    call.kind = ast::RefKind::Method;
    call.tag = kStaleTag;
    call.name = builder.intern("发信");
    call.bound = 1;
    startup.body = w17_block(
        builder,
        {w13_call(builder, builder.add_ref(call),
                  std::span<const ast::ExprId>{}, ast::MemberStyle::Flat, 0),
         w17_return(builder, w17_int_literal(builder, 0))});

    ast::Method stale;
    stale.name = builder.intern("发信");
    stale.tag = kStaleTag;
    stale.owner = 0x04710000u;
    ast::Ref const_ref;
    const_ref.kind = ast::RefKind::Constant;
    const_ref.tag = kOldConstTag;
    const_ref.name = builder.intern("EXE_SENDMAIL");
    const_ref.symbol_named = 1;
    const_ref.bound = 1;
    ast::Expr literal;
    literal.kind = ast::ExprKind::Literal;
    literal.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Const);
    literal.ref = builder.add_ref(const_ref);
    stale.body = w17_block(
        builder, {w17_return(builder, builder.add_expr(literal))});
    program.methods.push_back(startup);
    program.methods.push_back(stale);

    // 无窗口：window_launch=false，只能由 export_link_image_data 触发降级。
    codegen::ProgramObjectOptions options;
    options.startup_tag = kStartupTag;
    options.export_link_image_data = true;
    options.link_image_module = true;
    auto generated = codegen::generate_program_object(program, options);
    if (!generated.ok()) {
        return fail("r23_link_image_stale: 外部数据陈旧不应阻断 LinkImage: " +
                    generated.status().message());
    }
    const codegen::ProgramObject& object = generated.value();
    if (!batchB_has_warning(object, "外部数据陈旧")) {
        return fail("r23_link_image_stale: 缺少外部数据陈旧诊断");
    }
    if (!batchB_has_warning(object, "发信") ||
        !batchB_has_warning(object, "0x04710002") ||
        !batchB_has_warning(object, "EXE_SENDMAIL") ||
        !batchB_has_warning(object, "模块降级汇总")) {
        return fail("r23_link_image_stale: 诊断未定位方法/常量或未汇总");
    }
    bool stub_found = false;
    for (const codegen::ProgramMethodInfo& method : object.methods) {
        if (method.tag != kStaleTag) continue;
        stub_found = true;
        if (method.size != 3) {
            return fail("r23_link_image_stale: 陈旧方法未发射空实现, size=" +
                        std::to_string(method.size));
        }
    }
    if (!stub_found) {
        return fail("r23_link_image_stale: 陈旧方法未发射");
    }
    // 普通 COFF/exe（无窗口、export_link_image_data=false）不享受该降级：
    // 同样的旧常量引用仍必须硬错误，避免把 LinkImage 的宽松语义扩大到
    // 普通 exe。
    codegen::ProgramObjectOptions coff_options;
    coff_options.startup_tag = kStartupTag;
    auto coff = codegen::generate_program_object(program, coff_options);
    if (coff.ok()) {
        return fail("r23_link_image_stale: 普通 COFF 路径不得降级");
    }
    const std::string coff_message = coff.status().message();
    if (coff_message.find("旧常量 TAG") == std::string::npos ||
        coff_message.find("0x2811FFFF") == std::string::npos ||
        coff_message.find("发信") == std::string::npos) {
        return fail("r23_link_image_stale: 普通 COFF 硬错误诊断缺少定位: " +
                    coff_message);
    }
    return {};
}

// R24：模块方法版本漂移（0x500 名能定位同名实现，但形参/接口与消费者
// 声明桩不一致，bind 无法回绑）属于外部数据陈旧：窗口工程保留 warning +
// 空实现，不阻断编译；普通 COFF/exe 仍硬错误。
Status test_r24_module_unbound_stale_degrades() {
    constexpr std::uint32_t kStartupTag = 0x04720001u;
    constexpr std::uint32_t kModuleRefTag = 0x04720002u;
    constexpr std::uint32_t kImplTag = 0x04E20003u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const ast::StringId name = builder.intern("使用卡控件HTTP服务端");

    // 模块侧同名实现体（参数 3 个）——存在实现，但 bind 因签名/版本
    // 不回绑，codegen 走“模块方法未绑定；同名方法 N 个”诊断。
    ast::Method impl;
    impl.name = name;
    impl.tag = kImplTag;
    impl.owner = 0x49E20000u;
    impl.body = w17_block(
        builder, {w17_return(builder, w17_int_literal(builder, 0))});
    program.methods.push_back(impl);

    ast::Method startup;
    startup.name = builder.intern("_启动子程序");
    startup.tag = kStartupTag;
    startup.owner = 0x04720000u;
    ast::Ref call;
    call.kind = ast::RefKind::Module;
    call.tag = kModuleRefTag;
    call.name = name;
    call.symbol_named = 1;
    call.bound = 1;
    startup.body = w17_block(
        builder,
        {w13_call(builder, builder.add_ref(call),
                  std::span<const ast::ExprId>{}, ast::MemberStyle::Flat, 0),
         w17_return(builder, w17_int_literal(builder, 0))});
    program.methods.push_back(startup);

    window::WindowImage image;
    image.has_window = true;
    window::KrnlnBackend backend;
    codegen::ProgramObjectOptions options;
    options.startup_tag = kStartupTag;
    options.window_image = &image;
    options.window_backend = &backend;
    options.windows.emplace_back();
    auto generated = codegen::generate_program_object(program, options);
    if (!generated.ok()) {
        return fail("r24_module_unbound_stale: 版本漂移不应阻断窗口编译: " +
                    generated.status().message());
    }
    const codegen::ProgramObject& object = generated.value();
    if (!batchB_has_warning(object, "外部数据陈旧") ||
        !batchB_has_warning(object, "模块方法版本漂移") ||
        !batchB_has_warning(object, "使用卡控件HTTP服务端") ||
        !batchB_has_warning(object, "窗口降级汇总")) {
        return fail("r24_module_unbound_stale: 缺少版本漂移诊断/汇总");
    }
    for (const codegen::ProgramMethodInfo& method : object.methods) {
        if (method.tag != kStartupTag) continue;
        if (method.size != 3) {
            return fail("r24_module_unbound_stale: 未发射空实现, size=" +
                        std::to_string(method.size));
        }
    }
    // 普通 COFF/exe（无窗口）仍是硬错误。
    codegen::ProgramObjectOptions coff_options;
    coff_options.startup_tag = kStartupTag;
    auto coff = codegen::generate_program_object(program, coff_options);
    if (coff.ok()) {
        return fail("r24_module_unbound_stale: 普通 COFF 路径不得降级");
    }
    const std::string coff_message = coff.status().message();
    if (coff_message.find("模块方法未绑定") == std::string::npos ||
        coff_message.find("同名方法") == std::string::npos) {
        return fail("r24_module_unbound_stale: COFF 诊断缺少定位: " +
                    coff_message);
    }
    return {};
}

// F：裸控件名（RefExpr 直接绑到 0x16 控件 TAG）作为成员命令接收者时，
// 接收者类型码必须回退到窗口变量表（只按 TAG 查表）。krnln `recv`
// (命令 437) 同时登记在 UDP2/UDP 两个类型下，旧实现会误报歧义。
Status test_batch1_bare_control_receiver() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};
    }
    constexpr std::uint32_t kObjectTag = 0x52B30001u;
    constexpr std::uint32_t kSelfTag = 0x06B30002u;
    constexpr std::uint32_t kControlTag = 0x16B30001u;
    constexpr std::uint32_t kUdpType = 0x00010024u;  // krnln 类型 #35 + 1
    constexpr std::uint32_t kOwner = 0x09B30001u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));

    ast::Window window;
    window.asm_tag = kOwner;
    window.self_tag = kSelfTag;
    window.name = builder.intern("窗口1");
    program.windows.push_back(window);

    ast::Ref lib_ref;
    lib_ref.kind = ast::RefKind::Lib;
    lib_ref.tag = 437;  // krnln recv（UDP/UDP2 共有成员命令）
    lib_ref.lib = 0;
    lib_ref.name = builder.intern("krnln");
    lib_ref.bound = 1;
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.ref = builder.add_ref(lib_ref);
    call.expr_a = w17_variable(builder, kControlTag);

    ast::Method method;
    method.name = builder.intern("控件接收者");
    method.tag = 0x04B30001u;
    method.owner = kOwner;
    method.body = w17_block(builder, {builder.add_stmt(call)});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    std::vector<window::WindowVariableRef> windows(2);
    windows[0].tag = kObjectTag;
    windows[0].object_tag = kObjectTag;
    windows[0].self_tag = kSelfTag;
    windows[0].name = "窗口1";
    windows[1].tag = kControlTag;
    windows[1].type_code = kUdpType;
    codegen::MethodCodegenOptions options;
    options.windows = &windows;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) {
        return fail("batch1_bare_control_receiver: " +
                    generated.status().message());
    }
    const codegen::GeneratedMethod& code = generated.value();
    bool udp_symbol = false;
    for (const codegen::GlobalFixup& fixup : code.fixups) {
        if (fixup.symbol == "_krnln_fnUDPRecv") udp_symbol = true;
    }
    if (!udp_symbol) {
        return fail("batch1_bare_control_receiver: 缺少 _krnln_fnUDPRecv 调用");
    }
    const std::uint8_t bytes[4] = {
        static_cast<std::uint8_t>(kUdpType & 0xFFu),
        static_cast<std::uint8_t>((kUdpType >> 8) & 0xFFu),
        static_cast<std::uint8_t>((kUdpType >> 16) & 0xFFu),
        static_cast<std::uint8_t>((kUdpType >> 24) & 0xFFu)};
    if (std::search(code.code.begin(), code.code.end(), bytes, bytes + 4) ==
        code.code.end()) {
        return fail("batch1_bare_control_receiver: 接收者 MDATA 未写入窗口表"
                    "类型码 0x00010024");
    }
    return {};
}

// ---------- 组件型支持库对象返回值 ABI（ECL OBJ 实测） ----------
//
// 协议：EDX:EAX = {obj,unit}，无隐藏返回槽、普通 ret N；不 clone、不转移。
// 见 docs/reference/component-return-abi.md §2/§3/§5。


namespace {
constexpr std::uint32_t kCretSetType = 0x00020002u;   // eDB 记录集
}  // namespace



// 用户方法返回全局组件对象：被调方发 EDX:EAX = {obj,unit}；调用方
// `x = f()` 直接覆盖目标 8B 槽（JIT 读回两个 dword）。
Status test_creta_component_return_assign_jit() {
    if (sizeof(void*) != 4) return {};
    if (!cret_has_edb()) return {};
    constexpr std::uint32_t kSource = 0x15100001u;
    constexpr std::uint32_t kTarget = 0x15100002u;
    constexpr std::uint32_t kGetterTag = 0x04100011u;
    constexpr std::uint32_t kCallerTag = 0x04100012u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("eDB"));
    program.vars.push_back(
        w17_var_decl(builder, kSource, kCretConnType, "g_source"));
    program.vars.push_back(
        w17_var_decl(builder, kTarget, kCretConnType, "g_target"));
    program.globals = ast::Range{0, 2};

    ast::Method getter;
    getter.name = builder.intern("取连接");
    getter.tag = kGetterTag;
    getter.ret_type = kCretConnType;
    getter.body = w17_block(
        builder, {w17_return(builder, w17_variable(builder, kSource))});
    ast::Method caller;
    caller.name = builder.intern("调用方");
    caller.tag = kCallerTag;
    caller.ret_type = kCretInt;
    caller.body = w17_block(
        builder,
        {w17_assign(builder, w17_variable(builder, kTarget),
                    w50_user_call(builder, kGetterTag, 0, {})),
         w17_return(builder, w17_int_literal(builder, 1))});
    program.methods.push_back(getter);
    program.methods.push_back(caller);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    const codegen::ProgramDataLayout& layout = built.value();
    codegen::UserMethodTable table = w50_user_table(program);
    // 被调方 JIT 代码经此符号转发（避免手写符号解析）。
    table.methods[0].symbol = "_ecxx_component_return";
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    auto getter_code =
        codegen::generate_method_ex(program, program.methods[0], layout,
                                    options);
    if (!getter_code.ok()) return getter_code.status();
    auto caller_code =
        codegen::generate_method_ex(program, program.methods[1], layout,
                                    options);
    if (!caller_code.ok()) return caller_code.status();

    W17JitMemory getter_mem;
    W17JitMemory caller_mem;
    if (auto status = w17_prepare(getter_code.value(), layout, getter_mem);
        !status.ok()) {
        return status;
    }
    if (auto status = w17_prepare(caller_code.value(), layout, caller_mem);
        !status.ok()) {
        return status;
    }
    const codegen::DataVariable* source = layout.find(kSource);
    const codegen::DataVariable* target = layout.find(kTarget);
    if (source == nullptr || target == nullptr) {
        return fail("creta_component_return_assign: 全局组件槽布局缺失");
    }
    auto* source_slot = reinterpret_cast<std::uint32_t*>(
        static_cast<std::uint8_t*>(getter_mem.data) + source->offset);
    source_slot[0] = kJitComponentObj;
    source_slot[1] = kJitComponentUnit;

    g_ecxx_jit_component_target =
        reinterpret_cast<std::uint64_t (*)()>(getter_mem.code);
    const int result = ecxx_jit_invoke0(caller_mem.code);
    g_ecxx_jit_component_target = nullptr;
    if (result != 1) {
        return fail("creta_component_return_assign: 调用返回 " +
                    std::to_string(result) + " expected 1");
    }
    const auto* target_slot = reinterpret_cast<const std::uint32_t*>(
        static_cast<const std::uint8_t*>(caller_mem.data) + target->offset);
    if (target_slot[0] != kJitComponentObj ||
        target_slot[1] != kJitComponentUnit) {
        return fail("creta_component_return_assign: 目标槽 obj/unit 错误 0x" +
                    std::to_string(target_slot[0]) + "/0x" +
                    std::to_string(target_slot[1]));
    }
    return {};
}

// 返回组件作按值对象实参传给用户方法：先压 unit、后压 obj。
Status test_creta_component_return_argument_jit() {
    if (sizeof(void*) != 4) return {};
    if (!cret_has_edb()) return {};
    constexpr std::uint32_t kParam = 0x25100011u;
    constexpr std::uint32_t kGetterTag = 0x04100013u;
    constexpr std::uint32_t kSinkTag = 0x04100014u;
    constexpr std::uint32_t kCallerTag = 0x04100015u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("eDB"));
    program.vars.push_back(w50_param(builder, kParam, kCretConnType, "p"));

    ast::Method getter;
    getter.name = builder.intern("取连接");
    getter.tag = kGetterTag;
    getter.ret_type = kCretConnType;
    getter.body = w17_block(builder, {});
    ast::Method sink;
    sink.name = builder.intern("接收");
    sink.tag = kSinkTag;
    sink.params = ast::Range{0, 1};
    sink.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用方");
    caller.tag = kCallerTag;
    caller.ret_type = kCretInt;
    const ast::StmtId call_sink = w50_user_call_stmt(
        builder, kSinkTag, 0, {w50_user_call(builder, kGetterTag, 0, {})});
    caller.body = w17_block(
        builder,
        {call_sink, w17_return(builder, w17_int_literal(builder, 1))});
    program.methods.push_back(getter);
    program.methods.push_back(sink);
    program.methods.push_back(caller);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    const codegen::ProgramDataLayout& layout = built.value();
    codegen::UserMethodTable table = w50_user_table(program);
    table.methods[0].symbol = "_ecxx_component_const";
    table.methods[1].symbol = "_ecxx_component_record";
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    auto caller_code = codegen::generate_method_ex(
        program, program.methods[2], layout, options);
    if (!caller_code.ok()) return caller_code.status();

    W17JitMemory memory;
    if (auto status = w17_prepare(caller_code.value(), layout, memory);
        !status.ok()) {
        return status;
    }
    g_ecxx_jit_component_args = 0;
    g_ecxx_jit_component_obj = 0;
    g_ecxx_jit_component_unit = 0;
    const int result = ecxx_jit_invoke0(memory.code);
    if (result != 1 || g_ecxx_jit_component_args != 1) {
        return fail("creta_component_return_argument: 调用次数/返回错误 " +
                    std::to_string(g_ecxx_jit_component_args));
    }
    if (g_ecxx_jit_component_obj != kJitComponentObj ||
        g_ecxx_jit_component_unit != kJitComponentUnit) {
        return fail(
            "creta_component_return_argument: 实参 obj/unit 顺序错误 0x" +
            std::to_string(g_ecxx_jit_component_obj) + "/0x" +
            std::to_string(g_ecxx_jit_component_unit));
    }
    return {};
}

// 返回组件作库命令组件实参：MDATA {dt=实际类型码, hi=unit, lo=obj}。
Status test_creta_component_return_library_argument_jit() {
    if (sizeof(void*) != 4) return {};
    if (!cret_has_edb()) return {};
    constexpr std::uint32_t kReceiver = 0x15100011u;
    constexpr std::uint32_t kGetterTag = 0x04100016u;
    constexpr std::uint32_t kCallerTag = 0x04100017u;
    constexpr std::uint32_t kSetConnection = 12u;  // 记录集.置连接

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("eDB"));
    program.vars.push_back(
        w17_var_decl(builder, kReceiver, kCretSetType, "rs"));
    program.globals = ast::Range{0, 1};

    ast::Method getter;
    getter.name = builder.intern("取连接");
    getter.tag = kGetterTag;
    getter.ret_type = kCretConnType;
    getter.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用方");
    caller.tag = kCallerTag;
    caller.ret_type = kCretInt;
    ast::Ref set_ref;
    set_ref.kind = ast::RefKind::Lib;
    set_ref.tag = kSetConnection;
    set_ref.lib = 1;
    set_ref.bound = 1;
    set_ref.name = builder.intern("置连接");
    ast::Stmt call_stmt;
    call_stmt.kind = ast::StmtKind::CallStmt;
    call_stmt.ref = builder.add_ref(set_ref);
    call_stmt.expr_a = w17_variable(builder, kReceiver);
    const std::vector<ast::ExprId> set_args = {
        w50_user_call(builder, kGetterTag, 0, {})};
    call_stmt.kids = builder.add_expr_children(set_args);
    const ast::StmtId stmt_id = builder.add_stmt(call_stmt);
    caller.body = w17_block(
        builder, {stmt_id, w17_return(builder, w17_int_literal(builder, 1))});
    program.methods.push_back(getter);
    program.methods.push_back(caller);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    const codegen::ProgramDataLayout& layout = built.value();
    codegen::UserMethodTable table = w50_user_table(program);
    table.methods[0].symbol = "_ecxx_component_const";
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    auto caller_code = codegen::generate_method_ex(
        program, program.methods[1], layout, options);
    if (!caller_code.ok()) return caller_code.status();

    W17JitMemory memory;
    if (auto status = w17_prepare(caller_code.value(), layout, memory);
        !status.ok()) {
        return status;
    }
    g_ecxx_jit_lib_argc = -1;
    g_ecxx_jit_lib_mdata[0] = EcxxJitMdata{};
    g_ecxx_jit_lib_mdata[1] = EcxxJitMdata{};
    const int result = ecxx_jit_invoke0(memory.code);
    if (result != 1 || g_ecxx_jit_lib_argc != 2) {
        return fail("creta_component_return_library_argument: argc=" +
                    std::to_string(g_ecxx_jit_lib_argc) + " expected 2");
    }
    const EcxxJitMdata& argument = g_ecxx_jit_lib_mdata[1];
    if (argument.dt != kCretConnType ||
        argument.lo != kJitComponentObj ||
        argument.hi != kJitComponentUnit) {
        return fail(
            "creta_component_return_library_argument: 实参 MDATA 错误 dt=0x" +
            std::to_string(argument.dt) + " lo=0x" +
            std::to_string(argument.lo) + " hi=0x" +
            std::to_string(argument.hi));
    }
    if (g_ecxx_jit_lib_mdata[0].dt != kCretSetType) {
        return fail(
            "creta_component_return_library_argument: 接收者 dt 错误 0x" +
            std::to_string(g_ecxx_jit_lib_mdata[0].dt));
    }
    return {};
}

// 链式接收者 `f().关闭()`：ECL 1.2.5.7 编译挂起、无 OBJ，保持明确诊断。
Status test_creta_component_return_chain_receiver_error() {
    if (!cret_has_edb()) return {};
    constexpr std::uint32_t kGetterTag = 0x04100018u;
    constexpr std::uint32_t kCallerTag = 0x04100019u;
    constexpr std::uint32_t kClose = 3u;  // 数据库连接.关闭

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("eDB"));

    ast::Method getter;
    getter.name = builder.intern("取连接");
    getter.tag = kGetterTag;
    getter.ret_type = kCretConnType;
    getter.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用方");
    caller.tag = kCallerTag;
    // 接收者是 `取连接()` 的调用结果（链式）。
    ast::Ref close_ref;
    close_ref.kind = ast::RefKind::Lib;
    close_ref.tag = kClose;
    close_ref.lib = 1;
    close_ref.bound = 1;
    close_ref.name = builder.intern("关闭");
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.ref = builder.add_ref(close_ref);
    call.expr_a = w50_user_call(builder, kGetterTag, 0, {});
    caller.body = w17_block(builder, {builder.add_stmt(call)});
    program.methods.push_back(getter);
    program.methods.push_back(caller);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    codegen::UserMethodTable table = w50_user_table(program);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    auto caller_code = codegen::generate_method_ex(
        program, program.methods[1], built.value(), options);
    if (caller_code.ok()) {
        return fail("creta_component_return_chain: 链式接收者不应编译成功");
    }
    const std::string message = caller_code.status().message();
    if (message.find("链式接收者") == std::string::npos ||
        message.find("暂未实现") == std::string::npos) {
        return fail("creta_component_return_chain: 缺少明确未实现诊断: " +
                    message);
    }
    return {};
}

// ---------- C9-2：组件返回剩余路径（R9-1 ECL OBJ 定标） ----------

// 项 1：组件 `参考` 形参接收调用结果。调用方把被调返回的 EDX:EAX
// 物化到 8B 帧临时并压该临时地址；被调方 4B 槽解引用一次。
Status test_cretc_component_ref_param_call_jit() {
    if (sizeof(void*) != 4) return {};
    if (!cret_has_edb()) return {};
    constexpr std::uint32_t kParam = 0x25100031u;
    constexpr std::uint32_t kTarget = 0x15100031u;
    constexpr std::uint32_t kGetterTag = 0x04100041u;
    constexpr std::uint32_t kEchoTag = 0x04100042u;
    constexpr std::uint32_t kCallerTag = 0x04100043u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("eDB"));
    program.vars.push_back(
        w50_param(builder, kParam, kCretConnType, "p", 2u));  // 参考
    program.vars.push_back(
        w17_var_decl(builder, kTarget, kCretConnType, "g_target"));
    program.globals = ast::Range{1, 1};

    ast::Method getter;
    getter.name = builder.intern("取连接");
    getter.tag = kGetterTag;
    getter.ret_type = kCretConnType;
    getter.body = w17_block(builder, {});
    ast::Method echo;
    echo.name = builder.intern("回传");
    echo.tag = kEchoTag;
    echo.ret_type = kCretConnType;
    echo.params = ast::Range{0, 1};
    echo.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用方");
    caller.tag = kCallerTag;
    caller.ret_type = kCretInt;
    caller.body = w17_block(
        builder,
        {w17_assign(
             builder, w17_variable(builder, kTarget),
             w50_user_call(
                 builder, kEchoTag, 0,
                 {w50_user_call(builder, kGetterTag, 0, {})})),
         w17_return(builder, w17_int_literal(builder, 1))});
    program.methods.push_back(getter);
    program.methods.push_back(echo);
    program.methods.push_back(caller);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    const codegen::ProgramDataLayout& layout = built.value();
    codegen::UserMethodTable table = w50_user_table(program);
    table.methods[0].symbol = "_ecxx_component_const";
    table.methods[1].symbol = "_ecxx_component_ref_echo";
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    auto caller_code = codegen::generate_method_ex(
        program, program.methods[2], layout, options);
    if (!caller_code.ok()) return caller_code.status();

    W17JitMemory memory;
    if (auto status = w17_prepare(caller_code.value(), layout, memory);
        !status.ok()) {
        return status;
    }
    const int result = ecxx_jit_invoke0(memory.code);
    if (result != 1) {
        return fail("cretc_component_ref_param_call: 调用返回 " +
                    std::to_string(result) + " expected 1");
    }
    const codegen::DataVariable* target = layout.find(kTarget);
    if (target == nullptr) {
        return fail("cretc_component_ref_param_call: 全局槽缺失");
    }
    const auto* slot = reinterpret_cast<const std::uint32_t*>(
        static_cast<const std::uint8_t*>(memory.data) + target->offset);
    if (slot[0] != kJitComponentObj || slot[1] != kJitComponentUnit) {
        return fail("cretc_component_ref_param_call: obj/unit 错误 0x" +
                    std::to_string(slot[0]) + "/0x" +
                    std::to_string(slot[1]));
    }
    return {};
}

// 项 1 负例：参考形参类型不匹配必须编译期 ECL 10044。
Status test_cretc_component_ref_param_type_mismatch() {
    if (!cret_has_edb()) return {};
    constexpr std::uint32_t kParam = 0x25100032u;
    constexpr std::uint32_t kGetterTag = 0x04100044u;
    constexpr std::uint32_t kEchoTag = 0x04100045u;
    constexpr std::uint32_t kCallerTag = 0x04100046u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("eDB"));
    program.vars.push_back(
        w50_param(builder, kParam, kCretConnType, "p", 2u));  // 参考

    ast::Method getter;
    getter.name = builder.intern("取记录集");
    getter.tag = kGetterTag;
    getter.ret_type = kCretSetType;
    getter.body = w17_block(builder, {});
    ast::Method echo;
    echo.name = builder.intern("回传");
    echo.tag = kEchoTag;
    echo.ret_type = kCretInt;
    echo.params = ast::Range{0, 1};
    echo.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用方");
    caller.tag = kCallerTag;
    caller.ret_type = kCretInt;
    caller.body = w17_block(
        builder,
        {w50_user_call_stmt(
            builder, kEchoTag, 0,
            {w50_user_call(builder, kGetterTag, 0, {})}),
         w17_return(builder, w17_int_literal(builder, 1))});
    program.methods.push_back(getter);
    program.methods.push_back(echo);
    program.methods.push_back(caller);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    codegen::UserMethodTable table = w50_user_table(program);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    auto caller_code = codegen::generate_method_ex(
        program, program.methods[2], built.value(), options);
    if (caller_code.ok()) {
        return fail("cretc_component_ref_param_type: 类型不匹配不应编译成功");
    }
    if (caller_code.status().message().find("ECL_10044") ==
        std::string::npos) {
        return fail("cretc_component_ref_param_type: 缺少 ECL_10044: " +
                    caller_code.status().message());
    }
    return {};
}

// ---------- N6-A：`可空` 组件 `参考` 形参的省略实参 / 调用结果 ----------
// ABI 证据：docs/reference/n6-n7-ownership-plan.md §2.1（ECL OBJ
// tmp/n6-n7/p_optcomp{,2,3}/）。三种实参形态都压“指向调用方 8B 组件槽的
// 地址”：变量原槽、调用结果物化、省略/空实参清零；标志单独压 4B。
// 定义在文件后段的匿名命名空间内（同名命名空间在本 TU 内连续）。


// 省略可空组件参考实参：发射“清零 8B 临时 → push 0(标志) → push 地址”，
// 不是两次 push 0；JIT 下被调方收到非 NULL 地址并读到 {0,0}。
Status test_n6a_optional_component_ref_omitted_jit() {
    if (sizeof(void*) != 4) return {};
    if (!cret_has_edb()) return {};
    constexpr std::uint32_t kParam = 0x25100051u;
    constexpr std::uint32_t kTarget = 0x15100051u;
    constexpr std::uint32_t kEchoTag = 0x04100051u;
    constexpr std::uint32_t kCallerTag = 0x04100052u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("eDB"));
    program.vars.push_back(w50_param(builder, kParam, kCretConnType, "p",
                                     2u | 4u));  // 参考 可空
    program.vars.push_back(
        w17_var_decl(builder, kTarget, kCretConnType, "g_target"));
    program.globals = ast::Range{1, 1};

    ast::Method echo;
    echo.name = builder.intern("回传");
    echo.tag = kEchoTag;
    echo.ret_type = kCretConnType;
    echo.params = ast::Range{0, 1};
    echo.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用方");
    caller.tag = kCallerTag;
    caller.ret_type = kCretInt;
    // `g_target = 回传 ()`：省略可空组件参考实参。
    caller.body = w17_block(
        builder,
        {w17_assign(builder, w17_variable(builder, kTarget),
                    w50_user_call(builder, kEchoTag, 0, {})),
         w17_return(builder, w17_int_literal(builder, 1))});
    program.methods.push_back(echo);
    program.methods.push_back(caller);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    const codegen::ProgramDataLayout& layout = built.value();
    codegen::UserMethodTable table = w50_user_table(program);
    table.methods[0].symbol = "_ecxx_component_ref_echo";
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    auto caller_code = codegen::generate_method_ex(
        program, program.methods[1], layout, options);
    if (!caller_code.ok()) return caller_code.status();
    const codegen::GeneratedMethod& code = caller_code.value();
    // 旧形态：sub esp,8; mov [esp],0; mov [esp+4],0; push 0(标志);
    // lea eax,[esp+4]; push eax  —— ECL p_optcomp3/ecl.dis 0x9-0x1D。
    // R27-C4：COFF 下 8B 临时改在 temp spill 区（lea edx,[esp+off];
    // mov [edx],0; mov [edx+4],0），标志与压地址序列不变。
    const bool old_inline =
        w53_has_bytes(code,
                      {0x83, 0xEC, 0x08,
                       0xC7, 0x04, 0x24, 0x00, 0x00, 0x00, 0x00,
                       0xC7, 0x44, 0x24, 0x04, 0x00, 0x00, 0x00, 0x00,
                       0x68, 0x00, 0x00, 0x00, 0x00,
                       0x8D, 0x44, 0x24, 0x04,
                       0x50});
    const bool spill =
        w53_has_bytes(code,
                      {0x8D, 0x14, 0x24,
                       0xC7, 0x02, 0x00, 0x00, 0x00, 0x00,
                       0xC7, 0x42, 0x04, 0x00, 0x00, 0x00, 0x00}) &&
        w53_has_bytes(code,
                      {0x68, 0x00, 0x00, 0x00, 0x00,
                       0x8D, 0x44, 0x24, 0x04,
                       0x50});
    if (!old_inline && !spill) {
        return fail(
            "n6a_optional_component_ref_omitted: 未发射“清零 8B 临时 + 压地址”");
    }
    // 旧形态（标志 + 空地址两次 push 0 后直接 call）不得再出现。
    if (w53_has_bytes(code,
                      {0x68, 0x00, 0x00, 0x00, 0x00,
                       0x68, 0x00, 0x00, 0x00, 0x00,
                       0xE8})) {
        return fail(
            "n6a_optional_component_ref_omitted: 仍传空地址（push 0 + push 0）");
    }

    W17JitMemory memory;
    if (auto status = w17_prepare(caller_code.value(), layout, memory);
        !status.ok()) {
        return status;
    }
    g_ecxx_jit_component_ref_addr = 0;
    g_ecxx_jit_component_ref_lo = 0xFFFFFFFFu;
    g_ecxx_jit_component_ref_hi = 0xFFFFFFFFu;
    const int result = ecxx_jit_invoke0(memory.code);
    if (result != 1) {
        return fail("n6a_optional_component_ref_omitted: 调用返回 " +
                    std::to_string(result) + " expected 1");
    }
    if (g_ecxx_jit_component_ref_addr == 0) {
        return fail("n6a_optional_component_ref_omitted: 被调方收到空地址");
    }
    if (g_ecxx_jit_component_ref_lo != 0 ||
        g_ecxx_jit_component_ref_hi != 0) {
        return fail(
            "n6a_optional_component_ref_omitted: 临时槽未清零 0x" +
            std::to_string(g_ecxx_jit_component_ref_lo) + "/0x" +
            std::to_string(g_ecxx_jit_component_ref_hi));
    }
    return {};
}

// 批 100：普通（非 legacy）`通用型`（ALL）可空形参的「省略实参」与
// 「显式空 `()`」按 ECL 压 16B 帧：`6A 00 FF 75 00 FF 75 FC FF 75 F8`
// （b99-all-omitted-16b.md 样本2）。批 101：present 整数实参按 ECL 压
// 4B value + 4B flag（8B），不再是 12B MDATA + 4B。本用例同时验证：
//   * 6 个全省略 → 6 份 16B 帧；调用方 `add esp,0x68`（ESP 平衡）；
//   * 1 个显式空 + 5 个 present 整数 → 1 份 16B 帧 + 5×8B，
//     `add esp,0x40`（4+4+16+5×8=64）；
//   * JIT 运行：cdecl 替身拿到 (this=1, 序号=1)/(2,3)，返回和值，
//     证明压栈顺序/清理后调用方仍能正确取值。
Status test_b100_ordinary_all_omitted_16b_jit() {
    if (sizeof(void*) != 4) return {};
    constexpr std::uint32_t kTarget = 0x15100061u;
    constexpr std::uint32_t kCaller = 0x04100062u;
    constexpr std::uint32_t kCallerEmpty = 0x04100063u;
    constexpr std::uint32_t kAll = 0x80000000u;
    constexpr std::uint32_t kInt = kCretInt;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t params_begin =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w50_param(builder, 0x25100061u, kInt, "this"));
    program.vars.push_back(w50_param(builder, 0x25100062u, kInt, "序号"));
    for (int n = 1; n <= 6; ++n) {
        program.vars.push_back(w50_param(
            builder, 0x25100070u + static_cast<std::uint32_t>(n), kAll,
            "p" + std::to_string(n), 4u));
    }

    ast::Method target;
    target.name = builder.intern("调用com方法");
    target.tag = kTarget;
    target.ret_type = kInt;
    target.params = ast::Range{params_begin, 8};
    target.body = w17_block(
        builder, {w17_return(builder, w17_int_literal(builder, 0))});

    const auto empty_literal = [&builder]() {
        ast::Expr expr;
        expr.kind = ast::ExprKind::Literal;
        expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Empty);
        return builder.add_expr(expr);
    };

    ast::Method caller;
    caller.name = builder.intern("caller_omitted");
    caller.tag = kCaller;
    caller.ret_type = kInt;
    caller.body = w17_block(
        builder,
        {w17_return(
            builder,
            w50_user_call(builder, kTarget, 0,
                          {w17_int_literal(builder, 1),
                           w17_int_literal(builder, 1)}))});

    ast::Method caller_empty;
    caller_empty.name = builder.intern("caller_empty");
    caller_empty.tag = kCallerEmpty;
    caller_empty.ret_type = kInt;
    caller_empty.body = w17_block(
        builder,
        {w17_return(
            builder,
            w50_user_call(builder, kTarget, 0,
                          {w17_int_literal(builder, 2),
                           w17_int_literal(builder, 3), empty_literal(),
                           w17_int_literal(builder, 0),
                           w17_int_literal(builder, 0),
                           w17_int_literal(builder, 0),
                           w17_int_literal(builder, 0),
                           w17_int_literal(builder, 0)}))});

    program.methods.push_back(target);
    program.methods.push_back(caller);
    program.methods.push_back(caller_empty);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    codegen::UserMethodTable table = w50_user_table(program);
    // 目标方法替换为 2 参 cdecl 求和替身（返回 this+序号）。
    table.methods[0].symbol = "_ecxx_b98_flat_sum";
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;

    // ECL 16B 省略/显式空帧字节（低→高：{lo,hi,dt,flag=0}）。
    const std::vector<std::uint8_t> frame = {0x6A, 0x00, 0xFF, 0x75, 0x00,
                                             0xFF, 0x75, 0xFC, 0xFF, 0x75,
                                             0xF8};
    const auto count_frames = [&frame](const codegen::GeneratedMethod& code) {
        std::uint32_t count = 0;
        for (std::size_t at = 0;;) {
            const auto hit = std::search(
                code.code.begin() + static_cast<std::ptrdiff_t>(at),
                code.code.end(), frame.begin(), frame.end());
            if (hit == code.code.end()) break;
            ++count;
            at = static_cast<std::size_t>(hit - code.code.begin()) + 1;
        }
        return count;
    };
    const std::vector<std::uint8_t> add_esp_0x68 = {0x83, 0xC4, 0x68};
    const std::vector<std::uint8_t> add_esp_0x40 = {0x83, 0xC4, 0x40};
    const auto has_bytes = [](const codegen::GeneratedMethod& code,
                              const std::vector<std::uint8_t>& needle) {
        return std::search(code.code.begin(), code.code.end(),
                           needle.begin(), needle.end()) != code.code.end();
    };

    auto run_caller = [&](const ast::Method& method, std::uint32_t expected_frames,
                          const std::vector<std::uint8_t>& expected_cleanup,
                          int expected_result,
                          const char* label) -> Status {
        auto generated = codegen::generate_method_ex(
            program, method, built.value(), options);
        if (!generated.ok()) {
            return fail(std::string("b100_all_omitted_16b: ") + label +
                        " 生成失败: " + generated.status().message());
        }
        if (count_frames(generated.value()) != expected_frames) {
            return fail(std::string("b100_all_omitted_16b: ") + label +
                        " 16B 帧数量 " +
                        std::to_string(count_frames(generated.value())) +
                        " 期望 " + std::to_string(expected_frames));
        }
        if (!has_bytes(generated.value(), expected_cleanup)) {
            return fail(std::string("b100_all_omitted_16b: ") + label +
                        " 缺少期望的 add esp 清理");
        }
        W17JitMemory memory;
        if (auto status =
                w17_prepare(generated.value(), built.value(), memory);
            !status.ok()) {
            return status;
        }
        const int result = ecxx_jit_invoke0(memory.code);
        if (result != expected_result) {
            return fail(std::string("b100_all_omitted_16b: ") + label +
                        " JIT 返回 " + std::to_string(result) + " 期望 " +
                        std::to_string(expected_result));
        }
        return {};
    };
    if (auto status = run_caller(caller, 6, add_esp_0x68, 2, "全省略");
        !status.ok()) {
        return status;
    }
    return run_caller(caller_empty, 1, add_esp_0x40, 5, "显式空混合");
}

// 批 101：普通 `通用型`（ALL）present 实参按 ECL 实参静态类型压栈：
//   整数/文本/字节集/小数 → 4B value；长整数/双精度 → 8B value；
//   可空再 +4B flag（flag 在高地址一侧），不可空无 flag。
// JIT 替身按 cdecl 帧 dword 校验宽度、值、flag 与长整数/双精度高低
// dword 顺序；同时断言调用方 `add esp` 清理字节（ESP 平衡静态证据）。
Status test_b101_all_present_value_jit() {
    if (sizeof(void*) != 4) return {};
    constexpr std::uint32_t kOptTarget = 0x15100101u;
    constexpr std::uint32_t kReqTarget = 0x15100102u;
    constexpr std::uint32_t kCaller = 0x04100101u;
    constexpr std::uint32_t kFloatLocal = 0x15100103u;
    constexpr std::uint32_t kLongLocal = 0x15100104u;
    constexpr std::uint32_t kAll = 0x80000000u;
    constexpr std::uint32_t kFloat = 0x80000501u;
    constexpr std::uint32_t kLong = 0x80000401u;
    constexpr std::uint32_t kInt = kCretInt;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t opt_begin =
        static_cast<std::uint32_t>(program.vars.size());
    for (int n = 1; n <= 6; ++n) {
        program.vars.push_back(w50_param(
            builder, 0x25100100u + static_cast<std::uint32_t>(n), kAll,
            "opt" + std::to_string(n), 4u));
    }
    const std::uint32_t req_begin =
        static_cast<std::uint32_t>(program.vars.size());
    for (int n = 1; n <= 6; ++n) {
        program.vars.push_back(w50_param(
            builder, 0x25100110u + static_cast<std::uint32_t>(n), kAll,
            "req" + std::to_string(n), 0u));
    }
    const std::uint32_t local_begin =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, kFloatLocal, kFloat, "f"));
    program.vars.push_back(w17_var_decl(builder, kLongLocal, kLong, "l"));

    ast::Method opt;
    opt.name = builder.intern("opt_probe");
    opt.tag = kOptTarget;
    opt.ret_type = kInt;
    opt.params = ast::Range{opt_begin, 6};
    opt.body = w17_block(
        builder, {w17_return(builder, w17_int_literal(builder, 0))});

    ast::Method req;
    req.name = builder.intern("req_probe");
    req.tag = kReqTarget;
    req.ret_type = kInt;
    req.params = ast::Range{req_begin, 6};
    req.body = w17_block(
        builder, {w17_return(builder, w17_int_literal(builder, 0))});

    const std::vector<ast::ExprId> args = {
        w17_int_literal(builder, 0x11223344),
        w25_text_literal(builder, "ABC"),
        w50f_byteset_literal(builder, {1, 2, 3}),
        w17_variable(builder, kFloatLocal),
        w17_variable(builder, kLongLocal),
        w17_double_literal(builder, 2.5),
    };

    ast::Method caller;
    caller.name = builder.intern("caller_present");
    caller.tag = kCaller;
    caller.ret_type = kInt;
    caller.locals = ast::Range{local_begin, 2};
    const ast::ExprId opt_call =
        w50_user_call(builder, kOptTarget, 0, args);
    const ast::ExprId req_call =
        w50_user_call(builder, kReqTarget, 0, args);
    const ast::ExprId scaled =
        w17_binary(builder, 15, opt_call, w17_int_literal(builder, 100));
    const ast::ExprId sum = w17_binary(builder, 19, scaled, req_call);
    caller.body = w17_block(
        builder,
        {w17_assign(builder, w17_variable(builder, kFloatLocal),
                    w17_double_literal(builder, 1.5)),
         // 长整数实参走 `长整数型` 局部（小数值字面量 >int32 会被 ECL
         // 定型为双精度，超出 2^53 会丢低位；取 0x1_12345678 可精确转换）。
         w17_assign(builder, w17_variable(builder, kLongLocal),
                    w17_int_literal(builder, 0x0000000112345678LL)),
         w17_return(builder, sum)});

    program.methods.push_back(opt);
    program.methods.push_back(req);
    program.methods.push_back(caller);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    codegen::UserMethodTable table = w50_user_table(program);
    table.methods[0].symbol = "_ecxx_b100_all_opt_probe";
    table.methods[1].symbol = "_ecxx_b100_all_req_probe";
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;

    auto generated = codegen::generate_method_ex(
        program, program.methods[2], built.value(), options);
    if (!generated.ok()) {
        return fail("b101_all_present: 生成失败: " +
                    generated.status().message());
    }
    const auto has_bytes = [](const codegen::GeneratedMethod& code,
                              const std::vector<std::uint8_t>& needle) {
        return std::search(code.code.begin(), code.code.end(),
                           needle.begin(), needle.end()) != code.code.end();
    };
    // 可空：4×8B + 2×12B = 56 = 0x38；不可空：4×4B + 2×8B = 32 = 0x20。
    const std::vector<std::uint8_t> cleanup_opt = {0x83, 0xC4, 0x38};
    const std::vector<std::uint8_t> cleanup_req = {0x83, 0xC4, 0x20};
    if (!has_bytes(generated.value(), cleanup_opt)) {
        return fail("b101_all_present: 可空调用缺少 add esp,0x38");
    }
    if (!has_bytes(generated.value(), cleanup_req)) {
        return fail("b101_all_present: 不可空调用缺少 add esp,0x20");
    }
    W17JitMemory memory;
    if (auto status = w17_prepare(generated.value(), built.value(), memory);
        !status.ok()) {
        return status;
    }
    const int result = ecxx_jit_invoke0(memory.code);
    // 两个探针各返回 0x3F 位掩码；caller = opt*100 + req = 6363。
    if (result != 6363) {
        return fail("b101_all_present: JIT 返回 " + std::to_string(result) +
                    " 期望 6363（0x3F 掩码：整数/文本/字节集/小数/"
                    "长整数/双精度）");
    }
    return {};
}

// 批 101e：`参考 通用型 可空` 的调用帧按 ECL 1.2.5.7 静态 OBJ 实测
// （tmp/b101e/watch/keep/ecl.obj，工程 p2_refall_opt.e）：
//   present：`6A 01; lea eax,[ebp-4]; push eax; call`，callee `ret 0x8`；
//   省略：   `6A 00; lea eax,[...]; push eax; call`，callee `ret 0x8`。
// 即 ECL **不忽略**该可空标志（存在标志 1），省略也不报 10042（标志 0）。
// ecxx 以 4B 标志 + 4B 地址同形发射；具体类型实参先装箱到 12B 临时槽
// （批 68 既有决定，不复刻 ECL 指向调用方 4B 变量的越界读）。
Status test_b101e_ref_all_optional_jit() {
    if (sizeof(void*) != 4) return {};
    constexpr std::uint32_t kTarget = 0x15100121u;
    constexpr std::uint32_t kCallerPresent = 0x04100121u;
    constexpr std::uint32_t kCallerOmitted = 0x04100122u;
    constexpr std::uint32_t kParam = 0x25100121u;
    constexpr std::uint32_t kAll = 0x80000000u;
    constexpr std::uint32_t kInt = kCretInt;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    // flags 6 = 参考(2) + 可空(4)：t2e/`.e` 里写作 `参考 可空`。
    program.vars.push_back(w50_param(builder, kParam, kAll, "p", 6u));

    ast::Method target;
    target.name = builder.intern("参考可空");
    target.tag = kTarget;
    target.ret_type = kInt;
    target.params = ast::Range{0, 1};
    target.body = w17_block(
        builder, {w17_return(builder, w17_int_literal(builder, 0))});

    ast::Method present;
    present.name = builder.intern("caller_present");
    present.tag = kCallerPresent;
    present.ret_type = kInt;
    present.body = w17_block(
        builder,
        {w17_return(builder,
                    w50_user_call(builder, kTarget, 0,
                                  {w17_int_literal(builder, 7)}))});

    ast::Method omitted;
    omitted.name = builder.intern("caller_omitted");
    omitted.tag = kCallerOmitted;
    omitted.ret_type = kInt;
    omitted.body = w17_block(
        builder,
        {w17_return(builder, w50_user_call(builder, kTarget, 0, {}))});

    program.methods.push_back(target);
    program.methods.push_back(present);
    program.methods.push_back(omitted);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    codegen::UserMethodTable table = w50_user_table(program);
    table.methods[0].symbol = "_ecxx_b101e_refall_opt_probe";
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;

    const auto has_bytes = [](const codegen::GeneratedMethod& code,
                              const std::vector<std::uint8_t>& needle) {
        return std::search(code.code.begin(), code.code.end(),
                           needle.begin(), needle.end()) != code.code.end();
    };
    // `参考 通用型` 不在 classify_all_present 的自然宽度分支里，存在标志
    // 走通用 `push_imm32`（`68 01 00 00 00` / `68 00 00 00 00`），与
    // ECL 的 `6A 01`/`6A 00` 等价（同一 4B 标志；ECL 用 push imm8 编码）。
    const std::vector<std::uint8_t> flag_present = {0x68, 0x01, 0, 0, 0};
    const std::vector<std::uint8_t> flag_omitted = {0x68, 0x00, 0, 0, 0};
    // 4B 标志 + 4B 地址 = 8B 调用帧；另有 12B 装箱临时槽在 temp spill
    // 区（`sub esp,0xC` / `add esp,0x14` 同点清理）。被调方帧仍是 8B，
    // LinkImage/EPK 的 callee cleanup 为 `ret 8`（link_image_cleanup_bytes
    // = 参考 4 + 可空 4）。
    const std::vector<std::uint8_t> cleanup_call = {0x83, 0xC4, 0x14};

    const auto run = [&](const ast::Method& method,
                         const std::vector<std::uint8_t>& flag_bytes,
                         bool flag_expected, std::int32_t lo_expected,
                         int result_expected, const char* label) -> Status {
        auto generated = codegen::generate_method_ex(
            program, method, built.value(), options);
        if (!generated.ok()) {
            return fail(std::string("b101e_ref_all_opt: ") + label +
                        " 生成失败: " + generated.status().message());
        }
        if (!has_bytes(generated.value(), flag_bytes)) {
            return fail(std::string("b101e_ref_all_opt: ") + label +
                        (flag_expected
                             ? " 缺少 `68 01 00 00 00`（存在标志 1 + 4B 地址）"
                             : " 缺少 `68 00 00 00 00`（省略帧标志 0 + 4B 地址）"));
        }
        if (!has_bytes(generated.value(), cleanup_call)) {
            return fail(std::string("b101e_ref_all_opt: ") + label +
                        " 缺少 add esp,0x14（12B 装箱槽 + 4B 标志 + 4B 地址）");
        }
        W17JitMemory memory;
        if (auto status =
                w17_prepare(generated.value(), built.value(), memory);
            !status.ok()) {
            return status;
        }
        g_ecxx_jit_b101e_flag = -1;
        g_ecxx_jit_b101e_ptr = 0;
        g_ecxx_jit_b101e_lo = -1;
        const int result = ecxx_jit_invoke0(memory.code);
        if (result != result_expected) {
            return fail(std::string("b101e_ref_all_opt: ") + label +
                        " JIT 返回 " + std::to_string(result) + " 期望 " +
                        std::to_string(result_expected));
        }
        if ((g_ecxx_jit_b101e_flag != 0) != flag_expected) {
            return fail(std::string("b101e_ref_all_opt: ") + label +
                        " 存在标志=" +
                        std::to_string(g_ecxx_jit_b101e_flag));
        }
        if (g_ecxx_jit_b101e_ptr == 0) {
            return fail(std::string("b101e_ref_all_opt: ") + label +
                        " 被调方收到空地址（ECL 恒为非空槽地址）");
        }
        if (g_ecxx_jit_b101e_lo != lo_expected) {
            return fail(std::string("b101e_ref_all_opt: ") + label +
                        " 槽值=" + std::to_string(g_ecxx_jit_b101e_lo) +
                        " 期望 " + std::to_string(lo_expected));
        }
        return {};
    };
    // present：flag=1、槽内 lo=7 → 返回 1+2=3。
    if (auto status =
            run(present, flag_present, true, 7, 3, "present");
        !status.ok()) {
        return status;
    }
    // 省略：ECL 不报 10042；flag=0、清零槽 → 返回 0+2=2。
    return run(omitted, flag_omitted, false, 0, 2, "省略");
}

// 批 101e：ECL 1.2.5.7 对**任何** `通用型` 形参的 `是否为空` 报
// `错误(10051): “是否为空”库命令的参数“欲测试的参数变量”需要直接提供
// 数组或非数组变量。`（参考/非参考、可空/非可空均相同）。
// 对照：`参考 整数型 可空` 的 `是否为空` ECL 编译成功（读 4B 标志）。
Status test_b101e_isempty_all_10051() {
    if (sizeof(void*) != 4) return {};
    constexpr std::uint32_t kIsMissing = 203u;
    constexpr std::uint32_t kAll = 0x80000000u;
    constexpr std::uint32_t kInt = kCretInt;

    const auto generate = [&](std::uint32_t type, std::uint32_t flags,
                              std::uint32_t tag) {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        program.libraries.push_back(builder.intern("krnln"));
        program.vars.push_back(w50_param(builder, tag, type, "p", flags));
        ast::Method method;
        method.name = builder.intern("是否为空测试");
        method.tag = tag + 1u;
        method.ret_type = kInt;
        method.params = ast::Range{0, 1};
        const ast::ExprId missing = w50e_call_expr(
            builder, ast::RefKind::Core, kIsMissing,
            {w17_variable(builder, tag)});
        method.body = w17_block(builder, {w17_return(builder, missing)});
        program.methods.push_back(method);
        auto built = codegen::build_program_data_layout(program);
        if (!built.ok()) return common::Result<codegen::GeneratedMethod>(
            built.status());
        codegen::MethodCodegenOptions options;
        return codegen::generate_method_ex(program, program.methods[0],
                                           built.value(), options);
    };
    const auto expect_10051 = [&](std::uint32_t type, std::uint32_t flags,
                                  std::uint32_t tag,
                                  const char* label) -> Status {
        auto generated = generate(type, flags, tag);
        if (generated.ok()) {
            return fail(std::string("b101e_isempty_all: ") + label +
                        " 不应编译成功");
        }
        const std::string message = generated.status().message();
        if (message.find("10051") == std::string::npos ||
            message.find("需要直接提供数组或非数组变量") ==
                std::string::npos) {
            return fail(std::string("b101e_isempty_all: ") + label +
                        " 诊断不是 ECL 10051: " + message);
        }
        return {};
    };
    // 参考 + 可空、纯可空、参考（不可空）三种通用型形参均 10051。
    if (auto status =
            expect_10051(kAll, 6u, 0x25100131u, "参考 可空 通用型");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_10051(kAll, 4u, 0x25100133u, "可空 通用型");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_10051(kAll, 2u, 0x25100135u, "参考 通用型");
        !status.ok()) {
        return status;
    }
    // 对照：`参考 整数型 可空` 仍可读 4B 存在标志。
    auto control = generate(kInt, 6u, 0x25100137u);
    if (!control.ok()) {
        return fail(std::string("b101e_isempty_all: 参考 整数型 可空 应可编译: ") +
                    control.status().message());
    }
    return {};
}

// 可空组件参考实参接收调用结果：不再拒绝；标志 1 + 物化 8B + 压地址。
Status test_n6a_optional_component_ref_call_result_jit() {
    if (sizeof(void*) != 4) return {};
    if (!cret_has_edb()) return {};
    constexpr std::uint32_t kParam = 0x25100052u;
    constexpr std::uint32_t kTarget = 0x15100052u;
    constexpr std::uint32_t kGetterTag = 0x04100053u;
    constexpr std::uint32_t kEchoTag = 0x04100054u;
    constexpr std::uint32_t kCallerTag = 0x04100055u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("eDB"));
    program.vars.push_back(w50_param(builder, kParam, kCretConnType, "p",
                                     2u | 4u));  // 参考 可空
    program.vars.push_back(
        w17_var_decl(builder, kTarget, kCretConnType, "g_target"));
    program.globals = ast::Range{1, 1};

    ast::Method getter;
    getter.name = builder.intern("取连接");
    getter.tag = kGetterTag;
    getter.ret_type = kCretConnType;
    getter.body = w17_block(builder, {});
    ast::Method echo;
    echo.name = builder.intern("回传");
    echo.tag = kEchoTag;
    echo.ret_type = kCretConnType;
    echo.params = ast::Range{0, 1};
    echo.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用方");
    caller.tag = kCallerTag;
    caller.ret_type = kCretInt;
    caller.body = w17_block(
        builder,
        {w17_assign(
             builder, w17_variable(builder, kTarget),
             w50_user_call(
                 builder, kEchoTag, 0,
                 {w50_user_call(builder, kGetterTag, 0, {})})),
         w17_return(builder, w17_int_literal(builder, 1))});
    program.methods.push_back(getter);
    program.methods.push_back(echo);
    program.methods.push_back(caller);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    const codegen::ProgramDataLayout& layout = built.value();
    codegen::UserMethodTable table = w50_user_table(program);
    table.methods[0].symbol = "_ecxx_component_const";
    table.methods[1].symbol = "_ecxx_component_ref_echo";
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    auto caller_code = codegen::generate_method_ex(
        program, program.methods[2], layout, options);
    if (!caller_code.ok()) {
        return fail(
            "n6a_optional_component_ref_call_result: 不应报错: " +
            caller_code.status().message());
    }
    const codegen::GeneratedMethod& code = caller_code.value();
    // 预留/清零 8B 临时后压标志 1（ECL p_optcomp2 的“标志=1”）。
    // R27-C4：COFF 下清零走 temp spill 区（lea edx,[esp+off]）。
    const bool zero_inline =
        w53_has_bytes(code,
                      {0x83, 0xEC, 0x08,
                       0xC7, 0x04, 0x24, 0x00, 0x00, 0x00, 0x00,
                       0xC7, 0x44, 0x24, 0x04, 0x00, 0x00, 0x00, 0x00});
    const bool zero_spill =
        w53_has_bytes(code,
                      {0x8D, 0x14, 0x24,
                       0xC7, 0x02, 0x00, 0x00, 0x00, 0x00,
                       0xC7, 0x42, 0x04, 0x00, 0x00, 0x00, 0x00});
    if ((!zero_inline && !zero_spill) ||
        !w53_has_bytes(code, {0x68, 0x01, 0x00, 0x00, 0x00})) {
        return fail(
            "n6a_optional_component_ref_call_result: 未发射 标志=1 + 8B 临时");
    }
    // 物化 EDX:EAX 到临时（标志之上 esp+4/esp+8）再压其地址。
    if (!w53_has_bytes(code,
                       {0x89, 0x44, 0x24, 0x04,
                        0x89, 0x54, 0x24, 0x08,
                        0x8D, 0x44, 0x24, 0x04,
                        0x50})) {
        return fail(
            "n6a_optional_component_ref_call_result: 未物化 8B 并压临时地址");
    }

    W17JitMemory memory;
    if (auto status = w17_prepare(caller_code.value(), layout, memory);
        !status.ok()) {
        return status;
    }
    const int result = ecxx_jit_invoke0(memory.code);
    if (result != 1) {
        return fail("n6a_optional_component_ref_call_result: 调用返回 " +
                    std::to_string(result) + " expected 1");
    }
    const codegen::DataVariable* target = layout.find(kTarget);
    if (target == nullptr) {
        return fail("n6a_optional_component_ref_call_result: 全局槽缺失");
    }
    const auto* slot = reinterpret_cast<const std::uint32_t*>(
        static_cast<const std::uint8_t*>(memory.data) + target->offset);
    if (slot[0] != kJitComponentObj || slot[1] != kJitComponentUnit) {
        return fail(
            "n6a_optional_component_ref_call_result: obj/unit 错误 0x" +
            std::to_string(slot[0]) + "/0x" + std::to_string(slot[1]));
    }
    return {};
}

// 非可空缺实参：仍报 “too few arguments”（文案/路径保持）。
Status test_n6a_component_ref_omitted_too_few_arguments() {
    if (!cret_has_edb()) return {};
    constexpr std::uint32_t kParam = 0x25100053u;
    constexpr std::uint32_t kEchoTag = 0x04100056u;
    constexpr std::uint32_t kCallerTag = 0x04100057u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("eDB"));
    program.vars.push_back(
        w50_param(builder, kParam, kCretConnType, "p", 2u));  // 只 参考

    ast::Method echo;
    echo.name = builder.intern("回传");
    echo.tag = kEchoTag;
    echo.ret_type = kCretConnType;
    echo.params = ast::Range{0, 1};
    echo.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用方");
    caller.tag = kCallerTag;
    caller.ret_type = kCretInt;
    caller.body = w17_block(
        builder,
        {w50_user_call_stmt(builder, kEchoTag, 0, {}),
         w17_return(builder, w17_int_literal(builder, 1))});
    program.methods.push_back(echo);
    program.methods.push_back(caller);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    codegen::UserMethodTable table = w50_user_table(program);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    auto caller_code = codegen::generate_method_ex(
        program, program.methods[1], built.value(), options);
    if (caller_code.ok()) {
        return fail(
            "n6a_component_ref_omitted_too_few: 非可空缺实参不应编译成功");
    }
    const std::string message = caller_code.status().message();
    if (message.find("too few arguments for method") == std::string::npos) {
        return fail(
            "n6a_component_ref_omitted_too_few: 缺少 too few arguments: " +
            message);
    }
    return {};
}

// 项 2：`arr[i] = f()`（组件元素数组）。边界检查后算元素地址，把
// EDX:EAX 写入 8B 元素；不 clone、不析构旧元素。
Status test_cretc_component_array_element_call_jit() {
    if (sizeof(void*) != 4) return {};
    if (!cret_has_edb()) return {};
    constexpr std::uint32_t kTarget = 0x15100032u;
    constexpr std::uint32_t kArray = 0x15100033u;
    constexpr std::uint32_t kGetterTag = 0x04100047u;
    constexpr std::uint32_t kCallerTag = 0x04100048u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("eDB"));
    program.vars.push_back(
        w17_var_decl(builder, kTarget, kCretConnType, "g_target"));
    ast::VarDecl array =
        w17_var_decl(builder, kArray, kCretConnType, "arr");
    array.dims = 1;
    std::uint32_t lens[1] = {2};
    array.dim_lens = builder.add_dim_lens(lens);
    program.vars.push_back(array);
    program.globals = ast::Range{0, 1};

    ast::Method getter;
    getter.name = builder.intern("取连接");
    getter.tag = kGetterTag;
    getter.ret_type = kCretConnType;
    getter.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用方");
    caller.tag = kCallerTag;
    caller.ret_type = kCretInt;
    caller.locals = ast::Range{1, 1};
    const ast::ExprId element =
        w22_index_const(builder, w17_variable(builder, kArray), 1);
    caller.body = w17_block(
        builder,
        {w17_assign(builder, element,
                    w50_user_call(builder, kGetterTag, 0, {})),
         w17_assign(builder, w17_variable(builder, kTarget), element),
         w17_return(builder, w17_int_literal(builder, 1))});
    program.methods.push_back(getter);
    program.methods.push_back(caller);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    const codegen::ProgramDataLayout& layout = built.value();
    codegen::UserMethodTable table = w50_user_table(program);
    table.methods[0].symbol = "_ecxx_component_const";
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    auto caller_code = codegen::generate_method_ex(
        program, program.methods[1], layout, options);
    if (!caller_code.ok()) return caller_code.status();

    W17JitMemory memory;
    if (auto status = w17_prepare(caller_code.value(), layout, memory);
        !status.ok()) {
        return status;
    }
    const int result = ecxx_jit_invoke0(memory.code);
    if (result != 1) {
        return fail("cretc_component_array_element_call: 调用返回 " +
                    std::to_string(result) + " expected 1");
    }
    const codegen::DataVariable* target = layout.find(kTarget);
    if (target == nullptr) {
        return fail("cretc_component_array_element_call: 全局槽缺失");
    }
    const auto* slot = reinterpret_cast<const std::uint32_t*>(
        static_cast<const std::uint8_t*>(memory.data) + target->offset);
    if (slot[0] != kJitComponentObj || slot[1] != kJitComponentUnit) {
        return fail("cretc_component_array_element_call: obj/unit 错误 0x" +
                    std::to_string(slot[0]) + "/0x" +
                    std::to_string(slot[1]));
    }
    return {};
}

// 项 2 负例：元素类型与返回类型不一致必须编译期 ECL 10044。
Status test_cretc_component_array_element_type_mismatch() {
    if (!cret_has_edb()) return {};
    constexpr std::uint32_t kArray = 0x15100034u;
    constexpr std::uint32_t kGetterTag = 0x04100049u;
    constexpr std::uint32_t kCallerTag = 0x0410004Au;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("eDB"));
    ast::VarDecl array =
        w17_var_decl(builder, kArray, kCretSetType, "arr");
    array.dims = 1;
    std::uint32_t lens[1] = {2};
    array.dim_lens = builder.add_dim_lens(lens);
    program.vars.push_back(array);

    ast::Method getter;
    getter.name = builder.intern("取连接");
    getter.tag = kGetterTag;
    getter.ret_type = kCretConnType;
    getter.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用方");
    caller.tag = kCallerTag;
    caller.ret_type = kCretInt;
    caller.locals = ast::Range{0, 1};
    const ast::ExprId element =
        w22_index_const(builder, w17_variable(builder, kArray), 1);
    caller.body = w17_block(
        builder,
        {w17_assign(builder, element,
                    w50_user_call(builder, kGetterTag, 0, {})),
         w17_return(builder, w17_int_literal(builder, 1))});
    program.methods.push_back(getter);
    program.methods.push_back(caller);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    codegen::UserMethodTable table = w50_user_table(program);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    auto caller_code = codegen::generate_method_ex(
        program, program.methods[1], built.value(), options);
    if (caller_code.ok()) {
        return fail("cretc_component_array_element_type: 类型不匹配不应编译成功");
    }
    if (caller_code.status().message().find("ECL_10044") ==
        std::string::npos) {
        return fail("cretc_component_array_element_type: 缺少 ECL_10044: " +
                    caller_code.status().message());
    }
    return {};
}

// 项 3：库命令返回组件（eDB `记录集.取连接`，命令 13，ret_type=1）。
// pRet = {lo=obj, hi=unit, dt=0}；赋值写 8B 槽，丢弃不释放。
Status test_cretc_library_component_return_jit() {
    if (sizeof(void*) != 4) return {};
    if (!cret_has_edb()) return {};
    constexpr std::uint32_t kReceiver = 0x15100035u;
    constexpr std::uint32_t kTarget = 0x15100036u;
    constexpr std::uint32_t kCallerTag = 0x0410004Bu;
    constexpr std::uint32_t kGetConnection = 13u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("eDB"));
    program.vars.push_back(
        w17_var_decl(builder, kReceiver, kCretSetType, "rs"));
    program.vars.push_back(
        w17_var_decl(builder, kTarget, kCretConnType, "conn"));
    program.globals = ast::Range{0, 2};

    ast::Ref lib_ref;
    lib_ref.kind = ast::RefKind::Lib;
    lib_ref.tag = kGetConnection;
    lib_ref.lib = 1;
    lib_ref.bound = 1;
    lib_ref.name = builder.intern("取连接");
    const ast::RefId call_ref = builder.add_ref(lib_ref);
    const auto make_call = [&]() {
        ast::Expr expr;
        expr.kind = ast::ExprKind::CallExpr;
        expr.ref = call_ref;
        expr.expr_a = w17_variable(builder, kReceiver);
        return builder.add_expr(expr);
    };
    ast::Method caller;
    caller.name = builder.intern("调用方");
    caller.tag = kCallerTag;
    caller.ret_type = kCretInt;
    const ast::ExprId call_value = make_call();
    ast::Stmt discard;
    discard.kind = ast::StmtKind::CallStmt;
    discard.ref = call_ref;
    discard.expr_a = w17_variable(builder, kReceiver);
    caller.body = w17_block(
        builder,
        {w17_assign(builder, w17_variable(builder, kTarget), call_value),
         builder.add_stmt(discard),
         w17_return(builder, w17_int_literal(builder, 1))});
    program.methods.push_back(caller);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    const codegen::ProgramDataLayout& layout = built.value();
    codegen::MethodCodegenOptions options;
    auto caller_code =
        codegen::generate_method_ex(program, program.methods[0], layout,
                                    options);
    if (!caller_code.ok()) return caller_code.status();
    if (w25_has_fixup(caller_code.value(), "_krnl_MFree")) {
        return fail("cretc_library_component_return: 组件返回不得 MFree");
    }

    W17JitMemory memory;
    if (auto status = w17_prepare(caller_code.value(), layout, memory);
        !status.ok()) {
        return status;
    }
    const int result = ecxx_jit_invoke0(memory.code);
    if (result != 1) {
        return fail("cretc_library_component_return: 调用返回 " +
                    std::to_string(result) + " expected 1");
    }
    const codegen::DataVariable* target = layout.find(kTarget);
    if (target == nullptr) {
        return fail("cretc_library_component_return: 全局槽缺失");
    }
    const auto* slot = reinterpret_cast<const std::uint32_t*>(
        static_cast<const std::uint8_t*>(memory.data) + target->offset);
    if (slot[0] != kJitComponentObj || slot[1] != kJitComponentUnit) {
        return fail("cretc_library_component_return: obj/unit 错误 0x" +
                    std::to_string(slot[0]) + "/0x" +
                    std::to_string(slot[1]));
    }
    return {};
}

// 项 4：`.e` 形态的链式接收者 `f().关闭()`。ECL 1.2.5.7 挂起/-9、无 OBJ；
// ecxx 必须报专用诊断（不是误导性的 10029），且不生成错误代码。
Status test_cretc_chain_receiver_e_bind_diagnostic() {
    const std::string path = common::path_join(
        w13b_repo_root(),
        common::path_join(
            "tests",
            common::path_join(
                "fixtures",
                common::path_join("r9-component", "p4_chain.e"))));
    if (!common::path_exists(path)) {
        return fail("cretc_chain_receiver_e: 缺少 fixture " + path);
    }
    const auto cli = run_cli({"check", path});
    const std::string text = cli.out + cli.err;
    if (cli.code != 1) {
        return fail("cretc_chain_receiver_e: check exit=" +
                    std::to_string(cli.code));
    }
    if (text.find("ECL_CHAIN_RECEIVER") == std::string::npos ||
        text.find("链式接收者") == std::string::npos) {
        return fail("cretc_chain_receiver_e: 缺少专用诊断: " + text);
    }
    if (text.find("ECL_10029") != std::string::npos) {
        return fail("cretc_chain_receiver_e: 仍误报 10029");
    }
    return {};
}

// 批 74：DLL 工程（程序类型 2）端到端回归。
//   1. txt 工程（配置程序类型 2）→ ecxx exe → 真 PE32 DLL：DLL 位、
//      Subsystem 2、ImageBase 0x10000000、导出 add/加法（GBK 名）；
//   2. C 消费者 `int __stdcall add(int,int)` → add(11,31)=42；
//   3. 只 LoadLibrary 也执行 `_启动子程序`（写 INIT 文件）；
//   4. 负例：无公开方法 10109、缺 `_启动子程序`。
Status test_b74_dll_project_e2e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b74: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };

    const std::string config =
        "{\n"
        "    \"程序类型\": 2,\n"
        "    \"名称\": \"b74_dll\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const auto write_project = [&](const std::string& name,
                                   std::string_view body) -> Status {
        const std::string project = common::path_join(directory, name);
        auto status = w19_write_file(
            common::path_join(project, "配置.config.json"), config);
        if (!status.ok()) return status;
        return w19_write_file(
            common::path_join(
                project,
                common::path_join("代码", "程序集1.static.e.txt")),
            body);
    };
    const std::string init_path =
        common::path_join(directory, "init-ran.txt");
    std::string init_literal;
    for (const char ch : init_path) {
        init_literal.push_back(ch);
        if (ch == '\\') init_literal.push_back('\\');  // txt 字符串转义
    }
    const std::string body =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , DLL 初始化\n"
        "    写到文件 (\"" +
        init_literal +
        "\", 到字节集 (\"INIT\"))\n"
        "    返回 (0)\n"
        "\n"
        ".子程序 add, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 (a ＋ b)\n"
        "\n"
        ".子程序 加法, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 (a ＋ b)\n";
    if (auto status = write_project("proj", body); !status.ok()) {
        cleanup();
        return status;
    }
    const std::string project = common::path_join(directory, "proj");
    const std::string dll_path =
        common::path_join(directory, "b74_dll_ecxx.dll");
    auto build = run_cli({"exe", "--static", project, dll_path});
    if (build.code != 0 ||
        !exe_build_ok(build.out) ||
        build.out.find("dll=on exports=2") == std::string::npos) {
        cleanup();
        return fail("b74: DLL 编译失败 code=" +
                    std::to_string(build.code) + " out=" + build.out +
                    " err=" + build.err);
    }
    auto file = common::read_all(dll_path);
    if (!file.ok()) {
        cleanup();
        return file.status();
    }
    const std::vector<std::uint8_t>& data = file.value();
    const auto load16 = [&](std::size_t offset) -> std::uint32_t {
        if (offset + 2 > data.size()) return 0xFFFFFFFFu;
        return static_cast<std::uint32_t>(data[offset]) |
               (static_cast<std::uint32_t>(data[offset + 1]) << 8);
    };
    const auto load32 = [&](std::size_t offset) -> std::uint32_t {
        if (offset + 4 > data.size()) return 0xFFFFFFFFu;
        return static_cast<std::uint32_t>(data[offset]) |
               (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
               (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
               (static_cast<std::uint32_t>(data[offset + 3]) << 24);
    };
    if (data.size() < 0x100 || data[0] != 'M' || data[1] != 'Z') {
        cleanup();
        return fail("b74: 产物不是 MZ");
    }
    const std::uint32_t pe = load32(0x3C);
    if (pe + 24 + 96 > data.size() || data[pe] != 'P' || data[pe + 1] != 'E') {
        cleanup();
        return fail("b74: 缺少 PE 签名");
    }
    const std::uint32_t characteristics = load16(pe + 22);
    if ((characteristics & 0x2000u) == 0) {
        cleanup();
        return fail("b74: PE 缺少 DLL 位 characteristics=0x" +
                    std::to_string(characteristics));
    }
    const std::size_t optional = pe + 24;
    if (load16(optional) != 0x010B) {
        cleanup();
        return fail("b74: 不是 PE32");
    }
    if (load16(optional + 68) != 2) {
        cleanup();
        return fail("b74: Subsystem 不是 2");
    }
    if (load32(optional + 28) != 0x10000000u) {
        cleanup();
        return fail("b74: ImageBase 不是 0x10000000");
    }
    const std::uint32_t export_rva = load32(optional + 96);
    const std::uint32_t export_size = load32(optional + 100);
    if (export_rva == 0 || export_size == 0) {
        cleanup();
        return fail("b74: 没有导出目录");
    }
    const std::size_t section_count = load16(pe + 6);
    const std::size_t section_table = optional + load16(pe + 20);
    const auto map_rva = [&](std::uint32_t rva, std::size_t need,
                             std::size_t& out) -> bool {
        for (std::size_t i = 0; i < section_count; ++i) {
            const std::size_t entry = section_table + i * 40;
            if (entry + 40 > data.size()) return false;
            const std::uint32_t virtual_size = load32(entry + 8);
            const std::uint32_t virtual_address = load32(entry + 12);
            const std::uint32_t raw_size = load32(entry + 16);
            const std::uint32_t raw_pointer = load32(entry + 20);
            if (rva < virtual_address) continue;
            const std::uint64_t delta =
                static_cast<std::uint64_t>(rva) - virtual_address;
            const std::uint32_t span =
                virtual_size > raw_size ? virtual_size : raw_size;
            if (delta >= span) continue;
            const std::uint64_t offset =
                static_cast<std::uint64_t>(raw_pointer) + delta;
            if (offset > data.size() || data.size() - offset < need) {
                return false;
            }
            out = static_cast<std::size_t>(offset);
            return true;
        }
        return false;
    };
    std::size_t export_dir = 0;
    if (!map_rva(export_rva, 40, export_dir)) {
        cleanup();
        return fail("b74: 导出目录无法映射");
    }
    const std::uint32_t name_count = load32(export_dir + 24);
    const std::uint32_t names_rva = load32(export_dir + 32);
    if (name_count != 2) {
        cleanup();
        return fail("b74: 导出数量 " + std::to_string(name_count) + " != 2");
    }
    std::size_t names_offset = 0;
    if (!map_rva(names_rva, 8, names_offset)) {
        cleanup();
        return fail("b74: 导出名表无法映射");
    }
    bool has_ascii = false;
    bool has_gbk = false;
    for (std::uint32_t i = 0; i < name_count; ++i) {
        std::size_t offset = 0;
        if (!map_rva(load32(names_offset + i * 4), 1, offset)) continue;
        std::size_t end = offset;
        while (end < data.size() && data[end] != 0) ++end;
        const std::string_view name(
            reinterpret_cast<const char*>(data.data() + offset), end - offset);
        if (name == "add") has_ascii = true;
        static constexpr std::uint8_t kGbk[] = {0xBC, 0xD3, 0xB7, 0xA8};
        if (name.size() == sizeof(kGbk) &&
            std::memcmp(name.data(), kGbk, sizeof(kGbk)) == 0) {
            has_gbk = true;
        }
    }
    if (!has_ascii || !has_gbk) {
        cleanup();
        return fail("b74: 导出名缺少 add 或 GBK 加法");
    }

    // C 消费者（i686 MinGW；存在时编译运行，缺失时只做 PE 断言）。
    std::string gxx;
    if (const char* env = std::getenv("ECXX_GXX");
        env != nullptr && *env != '\0' && common::path_exists(env)) {
        gxx = env;
    }
    if (gxx.empty() && common::path_exists(
                           "D:\\soft\\mingw32\\bin\\g++.exe")) {
        gxx = "D:\\soft\\mingw32\\bin\\g++.exe";
    }
    if (!gxx.empty()) {
        const std::string consumer_c =
            common::path_join(directory, "consumer.c");
        const std::string consumer_exe =
            common::path_join(directory, "consumer.exe");
        // DLL 路径编进消费者（run_executable_capture 不传实参）。
        std::string dll_literal;
        for (const char ch : dll_path) {
            if (ch == '\\' || ch == '"') dll_literal.push_back('\\');
            dll_literal.push_back(ch);
        }
        const std::string source =
            "#include <windows.h>\n"
            "#include <stdio.h>\n"
            "typedef int (__stdcall *add_fn)(int, int);\n"
            "int main(int argc, char** argv) {\n"
            "    (void)argc; (void)argv;\n"
            "    HMODULE h = LoadLibraryA(\"" +
            dll_literal +
            "\");\n"
            "    if (!h) { printf(\"load failed %lu\\n\", GetLastError());"
            " return 3; }\n"
            "    add_fn add = (add_fn)GetProcAddress(h, \"add\");\n"
            "    if (!add) { printf(\"gpa failed\\n\"); return 4; }\n"
            "    int r = add(11, 31);\n"
            "    printf(\"add(11,31)=%d\\n\", r);\n"
            "    FreeLibrary(h);\n"
            "    return r == 42 ? 0 : 5;\n"
            "}\n";
        if (auto status = w19_write_file(consumer_c, source); !status.ok()) {
            cleanup();
            return status;
        }
        int compile_code = -1;
        std::string compile_out;
        if (auto status = run_process_capture(
                gxx,
                {"-m32", "-O2", "-static", "-static-libgcc", "-o",
                 consumer_exe, consumer_c},
                compile_code, compile_out);
            !status.ok()) {
            cleanup();
            return status;
        }
        if (compile_code != 0) {
            cleanup();
            return fail("b74: 消费者编译失败: " + compile_out);
        }
        int run_code = -1;
        std::string stdout_bytes;
        if (auto status = run_executable_capture(consumer_exe, run_code,
                                                 stdout_bytes);
            !status.ok()) {
            cleanup();
            return status;
        }
        if (run_code != 0 ||
            stdout_bytes.find("add(11,31)=42") == std::string::npos) {
            cleanup();
            return fail("b74: 消费者结果 code=" + std::to_string(run_code) +
                        " out=" + w18_escape(stdout_bytes));
        }
        // 只 LoadLibrary 也执行 `_启动子程序`（初始化副作用）。
        auto init = common::read_all(init_path);
        if (!init.ok() || std::string(init.value().begin(),
                                      init.value().end()) != "INIT") {
            cleanup();
            return fail("b74: 初始化文件未生成/内容错误");
        }
    }

    // 负例 1：无公开方法 → ECL 10109 等价错误，无产物。
    const std::string no_public_body =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        "\n"
        ".子程序 add, 整数型\n"
        ".参数 a, 整数型\n"
        "    返回 (a)\n";
    if (auto status = write_project("nopub", no_public_body); !status.ok()) {
        cleanup();
        return status;
    }
    const std::string nopub_out =
        common::path_join(directory, "nopub.dll");
    auto nopub = run_cli(
        {"exe", "--static", common::path_join(directory, "nopub"),
         nopub_out});
    if (nopub.code != 3 ||
        nopub.err.find("10109") == std::string::npos) {
        cleanup();
        return fail("b74: 无公开方法未报 10109 code=" +
                    std::to_string(nopub.code) + " err=" + nopub.err);
    }
    if (common::path_exists(nopub_out)) {
        cleanup();
        return fail("b74: 10109 后仍产出 DLL");
    }

    // 负例 2：缺少 `_启动子程序`。
    const std::string no_start_body =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1\n"
        "\n"
        ".子程序 _初始化入口, 整数型\n"
        "    返回 (0)\n"
        "\n"
        ".子程序 add, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        "    返回 (a)\n";
    if (auto status = write_project("nostart", no_start_body); !status.ok()) {
        cleanup();
        return status;
    }
    const std::string nostart_out =
        common::path_join(directory, "nostart.dll");
    auto nostart = run_cli(
        {"exe", "--static", common::path_join(directory, "nostart"),
         nostart_out});
    if (nostart.code != 3 ||
        nostart.err.find("_启动子程序") == std::string::npos) {
        cleanup();
        return fail("b74: 缺启动方法未报错 code=" +
                    std::to_string(nostart.code) + " err=" + nostart.err);
    }
    if (common::path_exists(nostart_out)) {
        cleanup();
        return fail("b74: 缺启动方法后仍产出 DLL");
    }
    cleanup();
    return {};
}

// 批 75：DLL 工程阶段 2（文本 4B 槽参数/文本返回所有权、小数 EAX→ST0、
// 双精度/长整数透传、混合参数）。full-only：链接并运行 C 消费者。
Status test_b75_dll_abi_e2e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b75: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };

    const std::string config =
        "{\n"
        "    \"程序类型\": 2,\n"
        "    \"名称\": \"b75_dll\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const auto write_project = [&](const std::string& name,
                                   std::string_view body) -> Status {
        const std::string project = common::path_join(directory, name);
        auto status = w19_write_file(
            common::path_join(project, "配置.config.json"), config);
        if (!status.ok()) return status;
        return w19_write_file(
            common::path_join(
                project,
                common::path_join("代码", "程序集1.static.e.txt")),
            body);
    };
    const std::string body =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , DLL 初始化\n"
        "    返回 (0)\n"
        "\n"
        ".子程序 addi, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 (a ＋ b)\n"
        "\n"
        ".子程序 addd, 小数型, 公开\n"
        ".参数 a, 小数型\n"
        ".参数 b, 小数型\n"
        "    返回 (a ＋ b)\n"
        "\n"
        ".子程序 adddb, 双精度小数型, 公开\n"
        ".参数 a, 双精度小数型\n"
        ".参数 b, 双精度小数型\n"
        "    返回 (a ＋ b)\n"
        "\n"
        ".子程序 concat, 文本型, 公开\n"
        ".参数 a, 文本型\n"
        ".参数 b, 文本型\n"
        "    返回 (a ＋ b)\n"
        "\n"
        ".子程序 mix, 文本型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 文本型\n"
        "    返回 (b)\n"
        "\n"
        ".子程序 mixd, 双精度小数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 双精度小数型\n"
        "    返回 (a ＋ b)\n"
        "\n"
        ".子程序 flag, 整数型, 公开\n"
        "    返回 (1)\n";
    if (auto status = write_project("proj", body); !status.ok()) {
        cleanup();
        return status;
    }
    const std::string project = common::path_join(directory, "proj");
    const std::string dll_path =
        common::path_join(directory, "b75_dll_ecxx.dll");
    auto build = run_cli({"exe", "--static", project, dll_path});
    if (build.code != 0 ||
        !exe_build_ok(build.out) ||
        build.out.find("dll=on exports=7") == std::string::npos) {
        cleanup();
        return fail("b75: DLL 编译失败 code=" +
                    std::to_string(build.code) + " out=" + build.out +
                    " err=" + build.err);
    }
    auto file = common::read_all(dll_path);
    if (!file.ok()) {
        cleanup();
        return file.status();
    }
    const std::vector<std::uint8_t>& data = file.value();
    const auto load16 = [&](std::size_t offset) -> std::uint32_t {
        if (offset + 2 > data.size()) return 0xFFFFFFFFu;
        return static_cast<std::uint32_t>(data[offset]) |
               (static_cast<std::uint32_t>(data[offset + 1]) << 8);
    };
    const auto load32 = [&](std::size_t offset) -> std::uint32_t {
        if (offset + 4 > data.size()) return 0xFFFFFFFFu;
        return static_cast<std::uint32_t>(data[offset]) |
               (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
               (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
               (static_cast<std::uint32_t>(data[offset + 3]) << 24);
    };
    if (data.size() < 0x100 || data[0] != 'M' || data[1] != 'Z') {
        cleanup();
        return fail("b75: 产物不是 MZ");
    }
    const std::uint32_t pe = load32(0x3C);
    if (pe + 24 + 96 > data.size() || data[pe] != 'P' || data[pe + 1] != 'E') {
        cleanup();
        return fail("b75: 缺少 PE 签名");
    }
    if ((load16(pe + 22) & 0x2000u) == 0) {
        cleanup();
        return fail("b75: PE 缺少 DLL 位");
    }
    const std::size_t optional = pe + 24;
    if (load16(optional) != 0x010B) {
        cleanup();
        return fail("b75: 不是 PE32");
    }
    if (load16(optional + 68) != 2) {
        cleanup();
        return fail("b75: Subsystem 不是 2");
    }
    if (load32(optional + 28) != 0x10000000u) {
        cleanup();
        return fail("b75: ImageBase 不是 0x10000000");
    }
    const std::uint32_t export_rva = load32(optional + 96);
    const std::uint32_t export_size = load32(optional + 100);
    if (export_rva == 0 || export_size == 0) {
        cleanup();
        return fail("b75: 没有导出目录");
    }
    const std::size_t section_count = load16(pe + 6);
    const std::size_t section_table = optional + load16(pe + 20);
    const auto map_rva = [&](std::uint32_t rva, std::size_t need,
                             std::size_t& out) -> bool {
        for (std::size_t i = 0; i < section_count; ++i) {
            const std::size_t entry = section_table + i * 40;
            if (entry + 40 > data.size()) return false;
            const std::uint32_t virtual_size = load32(entry + 8);
            const std::uint32_t virtual_address = load32(entry + 12);
            const std::uint32_t raw_size = load32(entry + 16);
            const std::uint32_t raw_pointer = load32(entry + 20);
            if (rva < virtual_address) continue;
            const std::uint64_t delta =
                static_cast<std::uint64_t>(rva) - virtual_address;
            const std::uint32_t span =
                virtual_size > raw_size ? virtual_size : raw_size;
            if (delta >= span) continue;
            const std::uint64_t offset =
                static_cast<std::uint64_t>(raw_pointer) + delta;
            if (offset > data.size() || data.size() - offset < need) {
                return false;
            }
            out = static_cast<std::size_t>(offset);
            return true;
        }
        return false;
    };
    std::size_t export_dir = 0;
    if (!map_rva(export_rva, 40, export_dir)) {
        cleanup();
        return fail("b75: 导出目录无法映射");
    }
    const std::uint32_t name_count = load32(export_dir + 24);
    const std::uint32_t function_count = load32(export_dir + 20);
    const std::uint32_t functions_rva = load32(export_dir + 28);
    const std::uint32_t names_rva = load32(export_dir + 32);
    if (name_count != 7 || function_count != 7) {
        cleanup();
        return fail("b75: 导出数量 " +
                    std::to_string(name_count) + "/" +
                    std::to_string(function_count) + " != 7");
    }
    std::size_t names_offset = 0;
    std::size_t functions_offset = 0;
    if (!map_rva(names_rva, 4 * name_count, names_offset) ||
        !map_rva(functions_rva, 4 * function_count, functions_offset)) {
        cleanup();
        return fail("b75: 导出表无法映射");
    }
    // 序号按 GBK 名升序：addd/adddb/addi/concat/flag/mix/mixd。
    static constexpr const char* kNames[] = {
        "addd", "adddb", "addi", "concat", "flag", "mix", "mixd"};
    std::vector<std::uint32_t> function_rvas(function_count, 0);
    for (std::uint32_t i = 0; i < function_count; ++i) {
        function_rvas[i] = load32(functions_offset + i * 4);
    }
    for (std::uint32_t i = 0; i < name_count; ++i) {
        std::size_t offset = 0;
        if (!map_rva(load32(names_offset + i * 4), 1, offset)) continue;
        std::size_t end = offset;
        while (end < data.size() && data[end] != 0) ++end;
        const std::string_view name(
            reinterpret_cast<const char*>(data.data() + offset),
            end - offset);
        if (name != kNames[i]) {
            cleanup();
            return fail(std::string("b75: 导出名顺序错误: ") +
                        std::string(name) + " != " + kNames[i]);
        }
    }
    const auto thunk_bytes = [&](std::uint32_t rva, std::size_t count,
                                 std::size_t& out) -> bool {
        return map_rva(rva, count, out);
    };
    // addd：小数返回 EAX 位模式 → ST0（`mov [esp-4],eax; fld dword`）。
    std::size_t addd = 0;
    if (!thunk_bytes(function_rvas[0], 32, addd)) {
        cleanup();
        return fail("b75: addd thunk 无法映射");
    }
    static constexpr std::uint8_t kAdddHead[] = {
        0x53, 0x56, 0x57, 0xFF, 0x74, 0x24, 0x14,
        0xFF, 0x74, 0x24, 0x14, 0xE8};
    static constexpr std::uint8_t kAdddTail[] = {
        0x83, 0xC4, 0x08, 0x89, 0x44, 0x24, 0xFC,
        0xD9, 0x44, 0x24, 0xFC, 0x5F, 0x5E, 0x5B, 0xC2, 0x08, 0x00};
    // 头部 12B（含 E8）+ 4B rel32 之后是返回转换尾部。
    if (std::memcmp(data.data() + addd, kAdddHead, sizeof(kAdddHead)) != 0 ||
        std::memcmp(data.data() + addd + 12 + 4, kAdddTail,
                    sizeof(kAdddTail)) != 0) {
        cleanup();
        return fail("b75: addd thunk 字节不符合 EAX→ST0 约定");
    }
    // adddb：双精度返回透传 ST0（thunk 不做 x87 转换）。
    std::size_t adddb = 0;
    if (!thunk_bytes(function_rvas[1], 32, adddb)) {
        cleanup();
        return fail("b75: adddb thunk 无法映射");
    }
    static constexpr std::uint8_t kAdddbTail[] = {
        0x83, 0xC4, 0x10, 0x5F, 0x5E, 0x5B, 0xC2, 0x10, 0x00};
    if (std::memcmp(data.data() + adddb + 3 + 16 + 5, kAdddbTail,
                    sizeof(kAdddbTail)) != 0) {
        cleanup();
        return fail("b75: adddb thunk 字节不符合双精度透传约定");
    }
    // concat：文本返回所有权。批 79 起含文本形参的导出在 thunk 内复制形参
    // 并释放槽；文本返回所有权释放按 ECL 顺序挪到槽释放之后、保存新返回值
    // 之前（B98-3 起 `50 FF 35` = push eax; push dword [本导出槽]；
    // 每导出独立 4B 槽，释放走无条件 _krnl_MFree），避免实参复用上次
    // 返回指针时的 UAF。thunk 不再以 A1 开头；槽区清理仍为
    // 8 实参 + 8 槽 = 0x10。
    static constexpr std::size_t kConcatSpan = 200;
    std::size_t concat = 0;
    if (!thunk_bytes(function_rvas[3], kConcatSpan, concat)) {
        cleanup();
        return fail("b75: concat thunk 无法映射");
    }
    if (data[concat] != 0x53) {
        cleanup();
        return fail("b75: concat thunk 开头不是 push ebx（文本形参复制）");
    }
    static constexpr std::uint8_t kConcatStore[] = {
        0x83, 0xC4, 0x10};  // add esp,0x10（8 实参 + 8 槽）
    static constexpr std::uint8_t kConcatRet[] = {
        0x5F, 0x5E, 0x5B, 0xC2, 0x08, 0x00};
    bool concat_store = false;
    bool concat_ret = false;
    bool concat_late_release = false;
    for (std::size_t i = 0; i + 3 <= kConcatSpan; ++i) {
        if (std::memcmp(data.data() + concat + i, kConcatStore, 3) == 0) {
            concat_store = true;
        }
    }
    for (std::size_t i = 0; i + 6 <= kConcatSpan; ++i) {
        if (std::memcmp(data.data() + concat + i, kConcatRet, 6) == 0) {
            concat_ret = true;
        }
    }
    for (std::size_t i = 0; i + 2 <= kConcatSpan; ++i) {
        // push eax（保护新返回值）; push dword [本导出返回槽]（释放旧值）
        if (data[concat + i] == 0x50 && data[concat + i + 1] == 0xFF &&
            data[concat + i + 2] == 0x35) {
            concat_late_release = true;
        }
    }
    if (!concat_store || !concat_ret || !concat_late_release) {
        cleanup();
        return fail("b75: concat thunk 缺少文本返回保存/槽区清理/延后释放");
    }

    // C 消费者（i686 MinGW；存在时编译运行，缺失时只做 PE/字节断言）。
    std::string gxx;
    if (const char* env = std::getenv("ECXX_GXX");
        env != nullptr && *env != '\0' && common::path_exists(env)) {
        gxx = env;
    }
    if (gxx.empty() && common::path_exists(
                           "D:\\soft\\mingw32\\bin\\g++.exe")) {
        gxx = "D:\\soft\\mingw32\\bin\\g++.exe";
    }
    if (!gxx.empty()) {
        const std::string consumer_c =
            common::path_join(directory, "consumer.c");
        const std::string consumer_exe =
            common::path_join(directory, "consumer.exe");
        std::string dll_literal;
        for (const char ch : dll_path) {
            if (ch == '\\' || ch == '"') dll_literal.push_back('\\');
            dll_literal.push_back(ch);
        }
        const std::string source =
            "#include <windows.h>\n"
            "#include <stdio.h>\n"
            "#include <string.h>\n"
            "typedef int (__stdcall *addi_fn)(int, int);\n"
            "typedef float (__stdcall *addd_fn)(float, float);\n"
            "typedef double (__stdcall *adddb_fn)(double, double);\n"
            "typedef char* (__stdcall *concat_fn)(const char*, const char*);\n"
            "typedef char* (__stdcall *mix_fn)(int, const char*);\n"
            "typedef double (__stdcall *mixd_fn)(int, double);\n"
            "typedef int (__stdcall *flag_fn)(void);\n"
            "int main(int argc, char** argv) {\n"
            "    (void)argc; (void)argv;\n"
            "    HMODULE h = LoadLibraryA(\"" +
            dll_literal +
            "\");\n"
            "    if (!h) { printf(\"load failed %lu\\n\", GetLastError());"
            " return 3; }\n"
            "    addi_fn addi = (addi_fn)GetProcAddress(h, \"addi\");\n"
            "    addd_fn addd = (addd_fn)GetProcAddress(h, \"addd\");\n"
            "    adddb_fn adddb = (adddb_fn)GetProcAddress(h, \"adddb\");\n"
            "    concat_fn concat = (concat_fn)GetProcAddress(h,"
            " \"concat\");\n"
            "    mix_fn mix = (mix_fn)GetProcAddress(h, \"mix\");\n"
            "    mixd_fn mixd = (mixd_fn)GetProcAddress(h, \"mixd\");\n"
            "    flag_fn flag = (flag_fn)GetProcAddress(h, \"flag\");\n"
            "    if (!addi || !addd || !adddb || !concat || !mix || !mixd"
            " || !flag) { printf(\"gpa failed\\n\"); return 4; }\n"
            "    int ai = addi(11, 31);\n"
            "    float af = addd(1.5f, 2.25f);\n"
            "    double ad = adddb(1.5, 2.25);\n"
            "    char* s = concat(\"abc\", \"def\");\n"
            "    char* m = mix(7, \"xy\");\n"
            "    double md = mixd(3, 0.5);\n"
            "    int f = flag();\n"
            "    printf(\"addi=%d\\n\", ai);\n"
            "    printf(\"addd=%f\\n\", af);\n"
            "    printf(\"adddb=%f\\n\", ad);\n"
            "    printf(\"concat=%s\\n\", s ? s : \"(null)\");\n"
            "    printf(\"mix=%s\\n\", m ? m : \"(null)\");\n"
            "    printf(\"mixd=%f\\n\", md);\n"
            "    printf(\"flag=%d\\n\", f);\n"
            // DLL 返回块由每导出返回槽持有，下一次同导出调用与
            // FreeLibrary/detach 都会释放它（ECL 同构）；先 snapshot 文本
            // 内容再进入 concat 复用循环，避免读已释放的返回块。
            "    int has_s = s != 0, has_m = m != 0;\n"
            "    char s_copy[64] = {0}, m_copy[16] = {0};\n"
            "    if (s) { strncpy(s_copy, s, sizeof(s_copy) - 1); }\n"
            "    if (m) { strncpy(m_copy, m, sizeof(m_copy) - 1); }\n"
            "    char* last = 0; int ok = 1;\n"
            "    for (int i = 0; i < 100; ++i) {\n"
            "        last = concat(\"abc\", \"def\");\n"
            "        if (!last || strcmp(last, \"abcdef\") != 0) ok = 0;\n"
            "    }\n"
            "    printf(\"repeat100=%d last=%s\\n\", ok,"
            " last ? last : \"(null)\");\n"
            // 判定必须全部基于 FreeLibrary 前的 snapshot：FreeLibrary 触发
            // detach，返回槽中的文本块此时已被释放（ECL 同构）。
            "    int good = ai == 42 && af > 3.749f && af < 3.751f &&\n"
            "               ad > 3.749 && ad < 3.751 && has_s &&\n"
            "               strcmp(s_copy, \"abcdef\") == 0 && has_m &&\n"
            "               strcmp(m_copy, \"xy\") == 0 && md > 3.499 &&\n"
            "               md < 3.501 && f == 1 && ok;\n"
            "    FreeLibrary(h);\n"
            "    return good ? 0 : 5;\n"
            "}\n";
        if (auto status = w19_write_file(consumer_c, source); !status.ok()) {
            cleanup();
            return status;
        }
        int compile_code = -1;
        std::string compile_out;
        if (auto status = run_process_capture(
                gxx,
                {"-m32", "-O2", "-static", "-static-libgcc", "-o",
                 consumer_exe, consumer_c},
                compile_code, compile_out);
            !status.ok()) {
            cleanup();
            return status;
        }
        if (compile_code != 0) {
            cleanup();
            return fail("b75: 消费者编译失败: " + compile_out);
        }
        int run_code = -1;
        std::string stdout_bytes;
        if (auto status = run_executable_capture(consumer_exe, run_code,
                                                 stdout_bytes);
            !status.ok()) {
            cleanup();
            return status;
        }
        static constexpr const char* kExpect[] = {
            "addi=42",       "addd=3.750000", "adddb=3.750000",
            "concat=abcdef", "mix=xy",        "mixd=3.500000",
            "flag=1",        "repeat100=1 last=abcdef"};
        for (const char* item : kExpect) {
            if (stdout_bytes.find(item) == std::string::npos) {
                cleanup();
                return fail("b75: 消费者输出缺少 " + std::string(item) +
                            " out=" + w18_escape(stdout_bytes));
            }
        }
        if (run_code != 0) {
            cleanup();
            return fail("b75: 消费者退出码 " + std::to_string(run_code));
        }
    }

    // 负例：参考文本形参仍不在导出范围（批 78 起按 ECL 10111 文案）。
    const std::string ref_body =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        "\n"
        ".子程序 bad, 整数型, 公开\n"
        ".参数 a, 文本型, 参考\n"
        "    返回 (0)\n";
    if (auto status = write_project("refparam", ref_body); !status.ok()) {
        cleanup();
        return status;
    }
    const std::string ref_out = common::path_join(directory, "refparam.dll");
    auto ref = run_cli(
        {"exe", "--static", common::path_join(directory, "refparam"),
         ref_out});
    if (ref.code != 3 ||
        ref.err.find("错误(10111)") == std::string::npos) {
        cleanup();
        return fail("b75: 参考文本形参未报 10111 code=" +
                    std::to_string(ref.code) + " err=" + ref.err);
    }
    if (common::path_exists(ref_out)) {
        cleanup();
        return fail("b75: 参考文本形参拒绝后仍产出 DLL");
    }
    cleanup();
    return {};
}

// 批 78：DLL 导出集合/类型白名单/错误口径对齐 ECL。
//   1. `_临时子程序` 即使公开也不导出、不计入 10109；
//   2. 允许日期/子程序指针/参考基本类型/字节集返回（C 消费者验证 ABI）；
//   3. 拒绝类型按 ECL 错误码与顺序（10060/10061/10062/10063/10111）；
//   4. 通用型按 ecxx 独立判据 rc=3（ECL 1.2.5.7 ABI 缺陷，不复刻）。
Status test_b78_dll_export_types_e2e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b78: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };

    const std::string config =
        "{\n"
        "    \"程序类型\": 2,\n"
        "    \"名称\": \"b78_dll\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const auto write_project = [&](const std::string& name,
                                   std::string_view body) -> Status {
        const std::string project = common::path_join(directory, name);
        auto status = w19_write_file(
            common::path_join(project, "配置.config.json"), config);
        if (!status.ok()) return status;
        return w19_write_file(
            common::path_join(
                project,
                common::path_join("代码", "程序集1.static.e.txt")),
            body);
    };
    const std::string header =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1\n"
        "\n";
    const std::string startup =
        ".子程序 _启动子程序, 整数型, , DLL 初始化\n"
        "    返回 (0)\n"
        "\n";
    // 白名单正值：日期回显（8B 形参 → EDX:EAX 返回）、字节集返回、
    // 参考整数写回、子程序指针往返；公开 `_临时子程序` 必须被剔除。
    const std::string positive =
        header + startup +
        ".子程序 _临时子程序, , 公开\n"
        "\n"
        ".子程序 日期回显, 日期时间型, 公开\n"
        ".参数 d, 日期时间型\n"
        "    返回 (d)\n"
        "\n"
        ".子程序 字节集常量, 字节集, 公开\n"
        "    返回 ({1, 2, 3, 4})\n"
        "\n"
        ".子程序 参考加一, 整数型, 公开\n"
        ".参数 a, 整数型, 参考\n"
        "    a ＝ a ＋ 1\n"
        "    返回 (a)\n"
        "\n"
        ".子程序 指针往返, 子程序指针, 公开\n"
        ".参数 p, 子程序指针\n"
        "    返回 (p)\n";
    if (auto status = write_project("proj", positive); !status.ok()) {
        cleanup();
        return status;
    }
    const std::string dll_path =
        common::path_join(directory, "b78_dll_ecxx.dll");
    auto build = run_cli({"exe", "--static",
                          common::path_join(directory, "proj"), dll_path});
    // 导出名按 GBK 字节升序：参考加一(B2..) 日期回显(C8..) 指针往返(D6..)
    // 字节集常量(D7..)；`_临时子程序` 必须不在导出集合（其它 prune 日志
    // 仍会列出该方法，不能全文搜索）。
    static constexpr const char* kExportLine =
        "dll=on exports=4 names=参考加一,日期回显,指针往返,字节集常量 "
        "subsystem=windows";
    if (build.code != 0 ||
        build.out.find(kExportLine) == std::string::npos) {
        cleanup();
        return fail("b78: 白名单正值编译失败/导出集合错误 code=" +
                    std::to_string(build.code) + " out=" + build.out +
                    " err=" + build.err);
    }
    if (!common::path_exists(dll_path)) {
        cleanup();
        return fail("b78: 白名单正值没有产物");
    }

    // C 消费者（i686 MinGW；存在时编译运行，缺失时只做导出集合断言）。
    std::string gxx;
    if (const char* env = std::getenv("ECXX_GXX");
        env != nullptr && *env != '\0' && common::path_exists(env)) {
        gxx = env;
    }
    if (gxx.empty() && common::path_exists(
                           "D:\\soft\\mingw32\\bin\\g++.exe")) {
        gxx = "D:\\soft\\mingw32\\bin\\g++.exe";
    }
    if (!gxx.empty()) {
        const std::string consumer_c =
            common::path_join(directory, "consumer.c");
        const std::string consumer_exe =
            common::path_join(directory, "consumer.exe");
        std::string dll_literal;
        for (const char ch : dll_path) {
            if (ch == '\\' || ch == '"') dll_literal.push_back('\\');
            dll_literal.push_back(ch);
        }
        const std::string source =
            "#include <windows.h>\n"
            "#include <stdio.h>\n"
            "#include <string.h>\n"
            "#include <stdint.h>\n"
            "typedef int64_t (__stdcall *date_fn)(double);\n"
            "typedef void* (__stdcall *bin_fn)(void);\n"
            "typedef int (__stdcall *ref_fn)(int*);\n"
            "typedef void* (__stdcall *sub_fn)(void*);\n"
            "int main(int argc, char** argv) {\n"
            "    (void)argc; (void)argv;\n"
            "    HMODULE h = LoadLibraryA(\"" +
            dll_literal +
            "\");\n"
            "    if (!h) { printf(\"load failed %lu\\n\", GetLastError());"
            " return 3; }\n"
            // 导出名是 GBK 字节（ECL 口径），GetProcAddressA 按 ANSI 匹配。
            "    date_fn date = (date_fn)GetProcAddress(h, \""
            "\xC8\xD5\xC6\xDA\xBB\xD8\xCF\xD4"
            "\");\n"
            "    bin_fn bin = (bin_fn)GetProcAddress(h, \""
            "\xD7\xD6\xBD\xDA\xBC\xAF\xB3\xA3\xC1\xBF"
            "\");\n"
            "    ref_fn ref = (ref_fn)GetProcAddress(h, \""
            "\xB2\xCE\xBF\xBC\xBC\xD3\xD2\xBB"
            "\");\n"
            "    sub_fn sub = (sub_fn)GetProcAddress(h, \""
            "\xD6\xB8\xD5\xEB\xCD\xF9\xB7\xB5"
            "\");\n"
            "    if (!date || !bin || !ref || !sub) {"
            " printf(\"gpa failed\\n\"); return 4; }\n"
            "    int64_t bits = date(1234.5);\n"
            "    double back; memcpy(&back, &bits, 8);\n"
            "    unsigned char* bp = (unsigned char*)bin();\n"
            "    int32_t len = 0;\n"
            "    if (bp) memcpy(&len, bp - 4, 4);\n"
            // DLL 返回块由每导出返回槽持有，FreeLibrary/detach 时释放
            // （ECL 同构）；先在卸载前 snapshot 字节集内容与长度。
            "    int has_bp = bp != 0;\n"
            "    int b0 = bp ? bp[0] : -1;\n"
            "    int b1 = bp ? bp[1] : -1;\n"
            "    int b2 = bp ? bp[2] : -1;\n"
            "    int b3 = bp ? bp[3] : -1;\n"
            "    int x = 41;\n"
            "    int rr = ref(&x);\n"
            "    void* sent = (void*)0x12345678;\n"
            "    void* sback = sub(sent);\n"
            "    printf(\"DATE back=%f\\n\", back);\n"
            "    printf(\"BIN len=%d bytes=%d,%d,%d,%d\\n\", len,\n"
            "           b0, b1, b2, b3);\n"
            "    printf(\"REF r=%d x=%d\\n\", rr, x);\n"
            "    printf(\"SUB same=%d\\n\", sback == sent);\n"
            "    int good = back > 1234.499 && back < 1234.501 &&\n"
            "               len == 4 && has_bp && b0 == 1 && b1 == 2 &&\n"
            "               b2 == 3 && b3 == 4 && rr == 42 && x == 42 &&\n"
            "               sback == sent;\n"
            "    FreeLibrary(h);\n"
            "    return good ? 0 : 5;\n"
            "}\n";
        if (auto status = w19_write_file(consumer_c, source); !status.ok()) {
            cleanup();
            return status;
        }
        int compile_code = -1;
        std::string compile_out;
        if (auto status = run_process_capture(
                gxx,
                {"-m32", "-O2", "-static", "-static-libgcc", "-o",
                 consumer_exe, consumer_c},
                compile_code, compile_out);
            !status.ok()) {
            cleanup();
            return status;
        }
        if (compile_code != 0) {
            cleanup();
            return fail("b78: 消费者编译失败: " + compile_out);
        }
        int run_code = -1;
        std::string stdout_bytes;
        if (auto status = run_executable_capture(consumer_exe, run_code,
                                                 stdout_bytes);
            !status.ok()) {
            cleanup();
            return status;
        }
        static constexpr const char* kExpect[] = {
            "DATE back=1234.500000", "BIN len=4 bytes=1,2,3,4",
            "REF r=42 x=42", "SUB same=1"};
        for (const char* item : kExpect) {
            if (stdout_bytes.find(item) == std::string::npos) {
                cleanup();
                return fail("b78: 消费者输出缺少 " + std::string(item) +
                            " out=" + w18_escape(stdout_bytes));
            }
        }
        if (run_code != 0) {
            cleanup();
            return fail("b78: 消费者退出码 " + std::to_string(run_code));
        }
    }

    // 负例：错误码/顺序。
    const auto expect_error = [&](const std::string& name,
                                  const std::string& method_body,
                                  const char* needle,
                                  bool only_temp) -> std::string {
        std::string body = header + startup + method_body;
        if (only_temp) {
            body = header + startup +
                   ".子程序 _临时子程序, , 公开\n"
                   "\n";
        }
        if (auto status = write_project(name, body); !status.ok()) {
            return "write:" + status.to_string();
        }
        const std::string out =
            common::path_join(directory, name + "_out.dll");
        auto result = run_cli(
            {"exe", "--static", common::path_join(directory, name), out});
        if (result.code != 3) {
            return name + ": rc=" + std::to_string(result.code) +
                   " err=" + result.err;
        }
        if (result.err.find(needle) == std::string::npos) {
            return name + ": 缺少诊断 " + needle + " err=" + result.err;
        }
        if (common::path_exists(out)) {
            return name + ": 拒绝后仍产出 DLL";
        }
        return {};
    };
    const auto method = [](const char* name, const char* ret,
                           const char* param, const char* modifier) {
        std::string out = ".子程序 ";
        out += name;
        out += ", ";
        out += ret;
        out += ", 公开\n";
        if (param != nullptr) {
            out += ".参数 a, ";
            out += param;
            if (modifier != nullptr) {
                out += ", ";
                out += modifier;
            }
            out += "\n";
        }
        return out + "    返回 (0)\n";
    };
    struct Negative {
        const char* project;
        const char* method_body;
        const char* needle;
        bool only_temp;
    };
    const std::string array_method = method("f", "整数型", "整数型", "数组");
    const std::string nullable_method = method("f", "整数型", "整数型", "可空");
    const std::string binary_method = method("f", "整数型", "字节集", nullptr);
    const std::string reftext_method = method("f", "整数型", "文本型", "参考");
    const std::string object_return =
        ".子程序 f, 对象, 公开\n"
        "    .局部变量 o, 对象\n"
        "    返回 (o)\n";
    const std::string generic_method = method("f", "整数型", "通用型", nullptr);
    const Negative negatives[] = {
        {"neg_array", array_method.c_str(), "错误(10060)", false},
        {"neg_nullable", nullable_method.c_str(), "错误(10061)", false},
        {"neg_binary", binary_method.c_str(), "错误(10063)", false},
        {"neg_reftext", reftext_method.c_str(), "错误(10111)", false},
        {"neg_objret", object_return.c_str(), "错误(10062)", false},
        {"neg_generic", generic_method.c_str(), "ECL 1.2.5.7 导出 ABI", false},
        {"neg_temp_only", "", "错误(10109)", true},
    };
    for (const Negative& item : negatives) {
        const std::string error = expect_error(
            item.project, item.method_body, item.needle, item.only_temp);
        if (!error.empty()) {
            cleanup();
            return fail("b78: " + error);
        }
    }
    cleanup();
    return {};
}

// 批 79：DLL 导出 thunk 的文本形参所有权对齐 ECL。
//   thunk 内 strlen+1 → _krnl_MMalloc → 复制（NULL → econst 空串），
//   调用后按槽当前值 _krnl_MFree；含文本形参的导出把“上次文本返回”释放
//   挪到槽释放之后，避免实参复用上次返回指针时的 UAF。
// full-only：链接并运行 C 消费者（循环 1000/2000 次暴露双释放/UAF）。
Status test_b79_dll_text_param_copy() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b79: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };

    const std::string config =
        "{\n"
        "    \"程序类型\": 2,\n"
        "    \"名称\": \"b79_dll\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const auto write_project = [&](const std::string& name,
                                   std::string_view body) -> Status {
        const std::string project = common::path_join(directory, name);
        auto status = w19_write_file(
            common::path_join(project, "配置.config.json"), config);
        if (!status.ok()) return status;
        return w19_write_file(
            common::path_join(
                project,
                common::path_join("代码", "程序集1.static.e.txt")),
            body);
    };
    const std::string body =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , DLL 初始化\n"
        "    返回 (0)\n"
        "\n"
        ".子程序 cat, 文本型, 公开\n"
        ".参数 a, 文本型\n"
        ".参数 b, 文本型\n"
        "    返回 (a ＋ b)\n"
        "\n"
        ".子程序 setlit, 文本型, 公开\n"
        ".参数 a, 文本型\n"
        "    a ＝ \"XYZ\"\n"
        "    返回 (a)\n"
        "\n"
        ".子程序 app, 文本型, 公开\n"
        ".参数 a, 文本型\n"
        "    a ＝ a ＋ \"!\"\n"
        "    返回 (a)\n"
        "\n"
        ".子程序 assignab, 文本型, 公开\n"
        ".参数 a, 文本型\n"
        ".参数 b, 文本型\n"
        "    a ＝ b\n"
        "    返回 (a)\n"
        "\n"
        ".子程序 reuse, 文本型, 公开\n"
        ".参数 p, 文本型\n"
        "    p ＝ p ＋ \"c\"\n"
        "    返回 (p)\n"
        "\n"
        ".子程序 novoid, , 公开\n"
        ".参数 a, 文本型\n"
        "    a ＝ \"XYZ\"\n"
        "\n"
        ".子程序 fret, 小数型, 公开\n"
        ".参数 a, 文本型\n"
        "    a ＝ a ＋ \"!\"\n"
        "    返回 (1.5)\n"
        "\n"
        ".子程序 dret, 日期时间型, 公开\n"
        ".参数 a, 文本型\n"
        "    a ＝ a ＋ \"!\"\n"
        // ECL 10044 实测（tmp/b79ecl）：日期时间型返回不接受双精度字面量
        // `1234.5`。改用 OLE 日期字面量 [1903年5月18日12时0分0秒] =
        // 1234.5（日期↔日期），保持原有 DRET ABI 断言不变。
        "    返回 ([1903年5月18日12时0分0秒])\n";
    if (auto status = write_project("proj", body); !status.ok()) {
        cleanup();
        return status;
    }
    const std::string dll_path =
        common::path_join(directory, "b79_dll_ecxx.dll");
    auto build = run_cli({"exe", "--static",
                          common::path_join(directory, "proj"), dll_path});
    if (build.code != 0 ||
        build.out.find("dll=on exports=8") == std::string::npos ||
        build.out.find(
            "names=app,assignab,cat,dret,fret,novoid,reuse,setlit") ==
            std::string::npos ||
        build.out.find("subsystem=windows") == std::string::npos) {
        cleanup();
        return fail("b79: DLL 编译失败/导出集合错误 code=" +
                    std::to_string(build.code) + " out=" + build.out +
                    " err=" + build.err);
    }
    if (!common::path_exists(dll_path)) {
        cleanup();
        return fail("b79: 没有产物");
    }

    // C 消费者（i686 MinGW；存在时编译运行）。导出名为 ASCII，可直接
    // GetProcAddress。返回值由 DLL 持有，比较必须在下一次文本返回调用前。
    std::string gxx;
    if (const char* env = std::getenv("ECXX_GXX");
        env != nullptr && *env != '\0' && common::path_exists(env)) {
        gxx = env;
    }
    if (gxx.empty() && common::path_exists(
                           "D:\\soft\\mingw32\\bin\\g++.exe")) {
        gxx = "D:\\soft\\mingw32\\bin\\g++.exe";
    }
    if (!gxx.empty()) {
        const std::string consumer_c =
            common::path_join(directory, "consumer.c");
        const std::string consumer_exe =
            common::path_join(directory, "consumer.exe");
        std::string dll_literal;
        for (const char ch : dll_path) {
            if (ch == '\\' || ch == '"') dll_literal.push_back('\\');
            dll_literal.push_back(ch);
        }
        const std::string source =
            "#include <windows.h>\n"
            "#include <stdio.h>\n"
            "#include <string.h>\n"
            "#include <stdlib.h>\n"
            "typedef char* (__stdcall *fn1)(const char*);\n"
            "typedef char* (__stdcall *fn2)(const char*, const char*);\n"
            "typedef void (__stdcall *fnv)(const char*);\n"
            "typedef float (__stdcall *ffn)(const char*);\n"
            "typedef unsigned long long (__stdcall *dfn)(const char*);\n"
            "static char g_static[32] = \"staticbuf\";\n"
            "static int fails;\n"
            "int main(int argc, char** argv) {\n"
            "    (void)argc; (void)argv;\n"
            "    setvbuf(stdout, NULL, _IONBF, 0);\n"
            "    HMODULE h = LoadLibraryA(\"" +
            dll_literal +
            "\");\n"
            "    if (!h) { printf(\"load failed %lu\\n\", GetLastError());"
            " return 3; }\n"
            "    fn2 cat = (fn2)GetProcAddress(h, \"cat\");\n"
            "    fn1 setlit = (fn1)GetProcAddress(h, \"setlit\");\n"
            "    fn1 app = (fn1)GetProcAddress(h, \"app\");\n"
            "    fn2 assignab = (fn2)GetProcAddress(h, \"assignab\");\n"
            "    fn1 reuse = (fn1)GetProcAddress(h, \"reuse\");\n"
            "    fnv novoid = (fnv)GetProcAddress(h, \"novoid\");\n"
            "    ffn fret = (ffn)GetProcAddress(h, \"fret\");\n"
            "    dfn dret = (dfn)GetProcAddress(h, \"dret\");\n"
            "    if (!cat || !setlit || !app || !assignab || !reuse ||"
            " !novoid || !fret || !dret) {"
            " printf(\"gpa failed\\n\"); return 4; }\n"
            "    char* heapA = (char*)malloc(32); strcpy(heapA, \"heapA\");\n"
            "    char* heapB = (char*)malloc(32); strcpy(heapB, \"heapB\");\n"
            "    char* heapT = (char*)malloc(32);"
            " strcpy(heapT, \"heaptext\");\n"
            "    int i, ok;\n"
            "    ok = 1;\n"
            "    for (i = 0; i < 1000; ++i) {\n"
            "        char* r = cat(heapA, heapB);\n"
            "        if (!r || strcmp(r, \"heapAheapB\") != 0) { ok = 0;"
            " break; }\n"
            "    }\n"
            "    printf(\"CAT ok=%d\\n\", ok); if (!ok) ++fails;\n"
            "    ok = 1;\n"
            "    for (i = 0; i < 2000; ++i) {\n"
            "        const char* src = (i % 3 == 0) ? \"hello\" :\n"
            "            ((i % 3 == 1) ? g_static : heapT);\n"
            "        char* r = setlit(src);\n"
            "        if (!r || strcmp(r, \"XYZ\") != 0) { ok = 0; break; }\n"
            "    }\n"
            "    printf(\"SETLIT ok=%d\\n\", ok); if (!ok) ++fails;\n"
            "    ok = 1;\n"
            "    for (i = 0; i < 2000; ++i) {\n"
            "        char* r = app(heapT);\n"
            "        if (!r || strcmp(r, \"heaptext!\") != 0) { ok = 0;"
            " break; }\n"
            "    }\n"
            "    printf(\"APP ok=%d\\n\", ok); if (!ok) ++fails;\n"
            "    ok = 1;\n"
            "    for (i = 0; i < 1000; ++i) {\n"
            "        char* r = assignab(heapA, heapB);\n"
            "        if (!r || strcmp(r, \"heapB\") != 0) { ok = 0; break; }\n"
            "    }\n"
            "    printf(\"ASSIGNAB ok=%d\\n\", ok); if (!ok) ++fails;\n"
            "    {\n"
            "        char* r = assignab(NULL, NULL);\n"
            "        printf(\"NULLASSIGN=%s'%s'\\n\", r ? \"\" : \"NULL\","
            " r ? r : \"\");\n"
            "        if (!r || r[0] != 0) ++fails;\n"
            "    }\n"
            "    char* p = reuse(\"h\");\n"
            "    ok = 1;\n"
            "    for (i = 0; i < 1000; ++i) {\n"
            "        p = reuse(p);\n"
            "        if (!p) { ok = 0; break; }\n"
            "    }\n"
            "    {\n"
            "        size_t len = p ? strlen(p) : 0;\n"
            "        int good = p && len == 1002 && p[0] == 'h' &&\n"
            "                   p[len - 1] == 'c';\n"
            "        printf(\"REUSE ok=%d len=%u\\n\", good,"
            " (unsigned)len);\n"
            "        if (!good) ++fails;\n"
            "    }\n"
            "    for (i = 0; i < 2000; ++i) novoid(heapT);\n"
            "    printf(\"NOVOID ok=1\\n\");\n"
            "    ok = 1;\n"
            "    for (i = 0; i < 2000; ++i) {\n"
            "        float fv = fret(heapT);\n"
            "        if (fv != 1.5f) { ok = 0; break; }\n"
            "    }\n"
            "    printf(\"FRET ok=%d\\n\", ok); if (!ok) ++fails;\n"
            "    ok = 1;\n"
            "    for (i = 0; i < 2000; ++i) {\n"
            "        unsigned long long bits = dret(heapT);\n"
            "        double dv; memcpy(&dv, &bits, 8);\n"
            "        if (dv != 1234.5) { ok = 0; break; }\n"
            "    }\n"
            "    printf(\"DRET ok=%d\\n\", ok); if (!ok) ++fails;\n"
            "    printf(\"fails=%d\\n\", fails);\n"
            "    free(heapA); free(heapB); free(heapT);\n"
            "    FreeLibrary(h);\n"
            "    return fails ? 5 : 0;\n"
            "}\n";
        if (auto status = w19_write_file(consumer_c, source); !status.ok()) {
            cleanup();
            return status;
        }
        int compile_code = -1;
        std::string compile_out;
        if (auto status = run_process_capture(
                gxx,
                {"-m32", "-O2", "-static", "-static-libgcc", "-o",
                 consumer_exe, consumer_c},
                compile_code, compile_out);
            !status.ok()) {
            cleanup();
            return status;
        }
        if (compile_code != 0) {
            cleanup();
            return fail("b79: 消费者编译失败: " + compile_out);
        }
        int run_code = -1;
        std::string stdout_bytes;
        if (auto status = run_executable_capture(consumer_exe, run_code,
                                                 stdout_bytes);
            !status.ok()) {
            cleanup();
            return status;
        }
        static constexpr const char* kExpect[] = {
            "CAT ok=1",      "SETLIT ok=1", "APP ok=1",
            "ASSIGNAB ok=1", "NULLASSIGN=''", "REUSE ok=1 len=1002",
            "NOVOID ok=1",   "FRET ok=1",    "DRET ok=1",
            "fails=0"};
        for (const char* item : kExpect) {
            if (stdout_bytes.find(item) == std::string::npos) {
                cleanup();
                return fail("b79: 消费者输出缺少 " + std::string(item) +
                            " out=" + w18_escape(stdout_bytes));
            }
        }
        if (run_code != 0) {
            cleanup();
            return fail("b79: 消费者退出码 " + std::to_string(run_code) +
                        " out=" + w18_escape(stdout_bytes));
        }
    }
    cleanup();
    return {};
}

// 批 80（C80-1）：动态 DLL = LinkImage + loader DLL（ECL 默认 DLL 同构）。
//   * 显式 `--dynamic` 产出真 PE32 DLL：DLL 位、Subsystem 2、ImageBase
//     0x10000000、DllCharacteristics 0、GBK 导出名/序号、可执行可写
//     LinkImage 节与有效 .reloc；
//   * 惰性初始化：LoadLibrary 不执行 `_启动子程序`；首次导出调用才加载
//     krnln（同目录 .fnr → 注册表 .fne）并执行；
//   * ABI：整数 EAX、文本所有权、小数 ST0、日期 EDX:EAX；
//   * FreeLibrary 执行 krnln 清理并卸载（GetModuleHandleA 归零），可再次
//     Load/Call/Free。
// full-only：链接并运行 C 消费者。
Status test_b80_dll_dynamic_e2e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b80: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };

    const std::string config =
        "{\n"
        "    \"程序类型\": 2,\n"
        "    \"名称\": \"b80_dll\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const auto write_project = [&](const std::string& name,
                                   std::string_view body) -> Status {
        const std::string project = common::path_join(directory, name);
        auto status = w19_write_file(
            common::path_join(project, "配置.config.json"), config);
        if (!status.ok()) return status;
        return w19_write_file(
            common::path_join(
                project,
                common::path_join("代码", "程序集1.static.e.txt")),
            body);
    };
    const std::string init_path =
        common::path_join(directory, "b80-init-ran.txt");
    std::string init_literal;
    for (const char ch : init_path) {
        init_literal.push_back(ch);
        if (ch == '\\') init_literal.push_back('\\');  // txt 字符串转义
    }
    const std::string body =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , DLL 初始化\n"
        "    写到文件 (\"" +
        init_literal +
        "\", 到字节集 (\"INIT\"))\n"
        "    返回 (0)\n"
        "\n"
        ".子程序 add, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 (a ＋ b)\n"
        "\n"
        ".子程序 cat, 文本型, 公开\n"
        ".参数 a, 文本型\n"
        ".参数 b, 文本型\n"
        "    返回 (a ＋ b)\n"
        "\n"
        ".子程序 fret, 小数型, 公开\n"
        ".参数 a, 文本型\n"
        "    a ＝ a ＋ \"!\"\n"
        "    返回 (1.5)\n"
        "\n"
        ".子程序 dret, 日期时间型, 公开\n"
        ".参数 a, 文本型\n"
        "    a ＝ a ＋ \"!\"\n"
        // ECL 10044 实测（tmp/b79ecl）：日期时间型返回不接受双精度字面量
        // `1234.5`。改用 OLE 日期字面量 [1903年5月18日12时0分0秒] =
        // 1234.5（日期↔日期），保持原有 DRET ABI 断言不变。
        "    返回 ([1903年5月18日12时0分0秒])\n"
        "\n"
        ".子程序 加法, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 (a ＋ b)\n";
    if (auto status = write_project("proj", body); !status.ok()) {
        cleanup();
        return status;
    }
    const std::string project = common::path_join(directory, "proj");
    const std::string dll_path =
        common::path_join(directory, "b80_dll_dynamic.dll");
    // C80-2：默认（不传模式）= 动态 loader DLL。
    auto build = run_cli({"exe", project, dll_path});
    if (build.code != 0 ||
        build.out.find("dll=dynamic exports=5") == std::string::npos ||
        build.out.find("names=add,cat,dret,fret,加法") ==
            std::string::npos ||
        build.out.find("subsystem=windows") == std::string::npos) {
        cleanup();
        return fail("b80: 默认动态 DLL 编译失败 code=" +
                    std::to_string(build.code) + " out=" + build.out +
                    " err=" + build.err);
    }
    // 默认产物必须与显式 --dynamic 逐字节相同（导出目录 Name 为空，
    // 输出文件名不影响字节）。
    const std::string explicit_path =
        common::path_join(directory, "b80_dll_explicit.dll");
    auto explicit_build =
        run_cli({"exe", "--dynamic", project, explicit_path});
    if (explicit_build.code != 0 ||
        explicit_build.out.find("dll=dynamic exports=5") ==
            std::string::npos) {
        cleanup();
        return fail("b80: 显式 --dynamic DLL 编译失败 code=" +
                    std::to_string(explicit_build.code) + " out=" +
                    explicit_build.out + " err=" + explicit_build.err);
    }
    auto explicit_file = common::read_all(explicit_path);
    if (!explicit_file.ok()) {
        cleanup();
        return explicit_file.status();
    }
    auto file = common::read_all(dll_path);
    if (!file.ok()) {
        cleanup();
        return file.status();
    }
    if (file.value() != explicit_file.value()) {
        cleanup();
        return fail("b80: 默认产物与显式 --dynamic 不逐字节相同");
    }
    const std::vector<std::uint8_t>& data = file.value();
    const auto load16 = [&](std::size_t offset) -> std::uint32_t {
        if (offset + 2 > data.size()) return 0xFFFFFFFFu;
        return static_cast<std::uint32_t>(data[offset]) |
               (static_cast<std::uint32_t>(data[offset + 1]) << 8);
    };
    const auto load32 = [&](std::size_t offset) -> std::uint32_t {
        if (offset + 4 > data.size()) return 0xFFFFFFFFu;
        return static_cast<std::uint32_t>(data[offset]) |
               (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
               (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
               (static_cast<std::uint32_t>(data[offset + 3]) << 24);
    };
    if (data.size() < 0x100 || data[0] != 'M' || data[1] != 'Z') {
        cleanup();
        return fail("b80: 产物不是 MZ");
    }
    const std::uint32_t pe = load32(0x3C);
    if (pe + 24 + 96 > data.size() || data[pe] != 'P' ||
        data[pe + 1] != 'E') {
        cleanup();
        return fail("b80: 缺少 PE 签名");
    }
    if ((load16(pe + 22) & 0x2000u) == 0) {
        cleanup();
        return fail("b80: PE 缺少 DLL 位");
    }
    const std::size_t optional = pe + 24;
    if (load16(optional) != 0x010B) {
        cleanup();
        return fail("b80: 不是 PE32");
    }
    if (load16(optional + 68) != 2) {
        cleanup();
        return fail("b80: Subsystem 不是 2");
    }
    if (load32(optional + 28) != 0x10000000u) {
        cleanup();
        return fail("b80: ImageBase 不是 0x10000000");
    }
    if (load16(optional + 70) != 0) {
        cleanup();
        return fail("b80: DllCharacteristics 不是 0");
    }
    if (load32(optional + 96 + 5 * 8) == 0) {
        cleanup();
        return fail("b80: 缺少 .reloc 重定位目录");
    }
    const std::uint32_t export_rva = load32(optional + 96);
    if (export_rva == 0) {
        cleanup();
        return fail("b80: 没有导出目录");
    }
    const std::size_t section_count = load16(pe + 6);
    const std::size_t section_table = optional + load16(pe + 20);
    const auto map_rva = [&](std::uint32_t rva, std::size_t need,
                             std::size_t& out) -> bool {
        for (std::size_t i = 0; i < section_count; ++i) {
            const std::size_t entry = section_table + i * 40;
            if (entry + 40 > data.size()) return false;
            const std::uint32_t virtual_size = load32(entry + 8);
            const std::uint32_t virtual_address = load32(entry + 12);
            const std::uint32_t raw_size = load32(entry + 16);
            const std::uint32_t raw_pointer = load32(entry + 20);
            if (rva < virtual_address) continue;
            const std::uint64_t delta =
                static_cast<std::uint64_t>(rva) - virtual_address;
            const std::uint32_t span =
                virtual_size > raw_size ? virtual_size : raw_size;
            if (delta >= span) continue;
            const std::uint64_t offset =
                static_cast<std::uint64_t>(raw_pointer) + delta;
            if (offset > data.size() || data.size() - offset < need) {
                return false;
            }
            out = static_cast<std::size_t>(offset);
            return true;
        }
        return false;
    };
    std::size_t export_dir = 0;
    if (!map_rva(export_rva, 40, export_dir)) {
        cleanup();
        return fail("b80: 导出目录无法映射");
    }
    const std::uint32_t count = load32(export_dir + 20);
    if (count != 5 || load32(export_dir + 24) != 5) {
        cleanup();
        return fail("b80: 导出数量不是 5");
    }
    // 导出目录 Name 为空（ECL 默认）。
    std::size_t empty_name = 0;
    if (!map_rva(load32(export_dir + 12), 1, empty_name) ||
        data[empty_name] != 0) {
        cleanup();
        return fail("b80: 导出目录 Name 不是空串");
    }
    std::size_t functions = 0;
    std::size_t names = 0;
    std::size_t ordinals = 0;
    if (!map_rva(load32(export_dir + 28), count * 4, functions) ||
        !map_rva(load32(export_dir + 32), count * 4, names) ||
        !map_rva(load32(export_dir + 36), count * 2, ordinals)) {
        cleanup();
        return fail("b80: 导出目录子表无法映射");
    }
    // 前四项为 ASCII；第五项 `加法` 是 GBK 字节（BC D3 B7 A8），单独断言。
    static const char* kExpectedNames[] = {"add", "cat", "dret", "fret"};
    for (std::uint32_t i = 0; i < count; ++i) {
        std::size_t name_offset = 0;
        if (!map_rva(load32(names + i * 4), 1, name_offset)) {
            cleanup();
            return fail("b80: 导出名无法映射");
        }
        std::string name;
        while (name_offset < data.size() && data[name_offset] != 0) {
            name.push_back(static_cast<char>(data[name_offset++]));
        }
        if (i < 4 && name != kExpectedNames[i]) {
            cleanup();
            return fail("b80: 导出名顺序/内容错误: " + name);
        }
        // 序号表：名称 i 映射到函数 i（Base=1 → ordinal i+1）。
        if (load16(ordinals + i * 2) != i) {
            cleanup();
            return fail("b80: 导出序号映射错误 index=" +
                        std::to_string(i));
        }
        std::size_t shim = 0;
        if (!map_rva(load32(functions + i * 4), 10, shim) ||
            data[shim] != 0xB8 || data[shim + 5] != 0xE9) {
            cleanup();
            return fail("b80: 导出 shim 形态错误 index=" +
                        std::to_string(i));
        }
    }
    // `加法` GBK 字节 = BC D3 B7 A8；add ordinal 1（名称表第 0 项）。
    {
        std::size_t name_offset = 0;
        if (!map_rva(load32(names + 4 * 4), 4, name_offset)) {
            cleanup();
            return fail("b80: 加法导出名无法映射");
        }
        static constexpr std::uint8_t kGbk[] = {0xBC, 0xD3, 0xB7, 0xA8};
        if (std::memcmp(data.data() + name_offset, kGbk, 4) != 0) {
            cleanup();
            return fail("b80: 加法导出名不是 GBK BC D3 B7 A8");
        }
    }

    // --static 仍走批 74/75 静态 COFF + krnln_static.lib：输出 dll=on，
    // 形态与 loader DLL 不同（DLL 文件名写入导出目录 Name、链接器版本
    // 资源等），且字节不相同。
    const std::string static_path =
        common::path_join(directory, "b80_dll_static.dll");
    auto static_build = run_cli({"exe", "--static", project, static_path});
    if (static_build.code != 0 ||
        static_build.out.find("dll=on exports=5") == std::string::npos ||
        !exe_build_ok(static_build.out)) {
        cleanup();
        return fail("b80: --static DLL 编译失败 code=" +
                    std::to_string(static_build.code) + " out=" +
                    static_build.out + " err=" + static_build.err);
    }
    auto static_file = common::read_all(static_path);
    if (!static_file.ok()) {
        cleanup();
        return static_file.status();
    }
    if (static_file.value() == data) {
        cleanup();
        return fail("b80: --static 产物与动态 loader DLL 字节相同");
    }
    {
        const std::vector<std::uint8_t>& sdata = static_file.value();
        if (sdata.size() < 0x100 || sdata[0] != 'M' || sdata[1] != 'Z') {
            cleanup();
            return fail("b80: --static 产物不是 MZ");
        }
        const std::uint32_t spe =
            static_cast<std::uint32_t>(sdata[0x3C]) |
            (static_cast<std::uint32_t>(sdata[0x3D]) << 8) |
            (static_cast<std::uint32_t>(sdata[0x3E]) << 16) |
            (static_cast<std::uint32_t>(sdata[0x3F]) << 24);
        if (spe + 24 + 96 > sdata.size() || sdata[spe] != 'P' ||
            sdata[spe + 1] != 'E') {
            cleanup();
            return fail("b80: --static 产物缺少 PE 签名");
        }
        const std::uint32_t s_opt = spe + 24;
        const std::uint32_t s_chars =
            static_cast<std::uint32_t>(sdata[spe + 22]) |
            (static_cast<std::uint32_t>(sdata[spe + 23]) << 8);
        const std::uint32_t s_dllchars =
            static_cast<std::uint32_t>(sdata[s_opt + 70]) |
            (static_cast<std::uint32_t>(sdata[s_opt + 71]) << 8);
        // W36b：VC6 `/LARGEADDRESSAWARE` → Characteristics 0x212E；
        // VC6 不支持 /NXCOMPAT、/DYNAMICBASE，DllCharacteristics=0。
        const std::uint32_t s_linker =
            (static_cast<std::uint32_t>(sdata[s_opt + 2]) << 8) |
            static_cast<std::uint32_t>(sdata[s_opt + 3]);
        if ((s_chars & 0x2000u) == 0 || s_chars != 0x212Eu ||
            s_dllchars != 0 || s_linker != 0x0600u) {
            cleanup();
            return fail("b80: --static 产物不是 VC6 PE32 DLL "
                        "(chars=" + std::to_string(s_chars) + " dllchars=" +
                        std::to_string(s_dllchars) + " linker=" +
                        std::to_string(s_linker) + ")");
        }
    }

    // C 消费者（i686 MinGW）：惰性 INIT、krnln 句柄、两轮 load/call/free、
    // 文本/浮点/日期 ABI。
    std::string gxx;
    if (const char* env = std::getenv("ECXX_GXX");
        env != nullptr && *env != '\0' && common::path_exists(env)) {
        gxx = env;
    }
    if (gxx.empty() && common::path_exists(
                           "D:\\soft\\mingw32\\bin\\g++.exe")) {
        gxx = "D:\\soft\\mingw32\\bin\\g++.exe";
    }
    if (!gxx.empty()) {
        const std::string consumer_c =
            common::path_join(directory, "consumer.c");
        const std::string consumer_exe =
            common::path_join(directory, "consumer.exe");
        const auto c_literal = [](const std::string& text) {
            std::string out;
            for (const char ch : text) {
                if (ch == '\\' || ch == '"') out.push_back('\\');
                out.push_back(ch);
            }
            return out;
        };
        const std::string source =
            "#include <windows.h>\n"
            "#include <stdio.h>\n"
            "#include <string.h>\n"
            "typedef int (__stdcall *add_fn)(int,int);\n"
            "typedef char* (__stdcall *cat_fn)(const char*,const char*);\n"
            "typedef float (__stdcall *f_fn)(const char*);\n"
            "typedef unsigned long long (__stdcall *d_fn)(const char*);\n"
            "static const char* kDll = \"" +
            c_literal(dll_path) +
            "\";\n"
            "static const char* kMarker = \"" +
            c_literal(init_path) +
            "\";\n"
            "static int exists(const char* p){HANDLE h=CreateFileA(p,0,"
            "FILE_SHARE_READ,0,OPEN_EXISTING,0,0);if(h==INVALID_HANDLE_"
            "VALUE)return 0;CloseHandle(h);return 1;}\n"
            "int main(void){\n"
            "  setvbuf(stdout,NULL,_IONBF,0);\n"
            "  int fails=0;\n"
            "  DeleteFileA(kMarker);\n"
            "  HMODULE h=LoadLibraryA(kDll);\n"
            "  if(!h){printf(\"LOADFAIL %lu\\n\",GetLastError());"
            "return 3;}\n"
            "  printf(\"LOAD init=%d krnln=%d\\n\",exists(kMarker),"
            "GetModuleHandleA(\"krnln.fne\")!=0);\n"
            "  add_fn add=(add_fn)GetProcAddress(h,\"add\");\n"
            "  cat_fn cat=(cat_fn)GetProcAddress(h,\"cat\");\n"
            "  f_fn fret=(f_fn)GetProcAddress(h,\"fret\");\n"
            "  d_fn dret=(d_fn)GetProcAddress(h,\"dret\");\n"
            "  if(!add||!cat||!fret||!dret){printf(\"GPAFAIL\\n\");"
            "return 4;}\n"
            "  int r=add(11,31);\n"
            "  printf(\"ADD r=%d init=%d krnln=%d\\n\",r,exists(kMarker),"
            "GetModuleHandleA(\"krnln.fne\")!=0);\n"
            "  if(r!=42)++fails;\n"
            "  char* t=cat(\"abc\",\"def\");\n"
            "  printf(\"CAT t=%s\\n\",t?t:\"(null)\");\n"
            "  if(!t||strcmp(t,\"abcdef\")!=0)++fails;\n"
            "  float fv=fret(\"x\");\n"
            "  printf(\"FRET %g\\n\",(double)fv);\n"
            "  if(fv!=1.5f)++fails;\n"
            "  unsigned long long bits=dret(\"x\");\n"
            "  double dv; memcpy(&dv,&bits,8);\n"
            "  printf(\"DRET %g\\n\",dv);\n"
            "  if(dv!=1234.5)++fails;\n"
            "  FreeLibrary(h);\n"
            "  printf(\"FREE1 krnln=%d\\n\","
            "GetModuleHandleA(\"krnln.fne\")!=0);\n"
            "  if(GetModuleHandleA(\"krnln.fne\")!=0)++fails;\n"
            "  h=LoadLibraryA(kDll);\n"
            "  add=(add_fn)GetProcAddress(h,\"add\");\n"
            "  int r2=add?add(2,3):-1;\n"
            "  FreeLibrary(h);\n"
            "  printf(\"ROUND2 r=%d krnln=%d\\n\",r2,"
            "GetModuleHandleA(\"krnln.fne\")!=0);\n"
            "  if(r2!=5||GetModuleHandleA(\"krnln.fne\")!=0)++fails;\n"
            "  printf(\"fails=%d\\n\",fails);\n"
            "  return fails?5:0;\n"
            "}\n";
        if (auto status = w19_write_file(consumer_c, source); !status.ok()) {
            cleanup();
            return status;
        }
        int compile_code = -1;
        std::string compile_out;
        if (auto status = run_process_capture(
                gxx,
                {"-m32", "-O2", "-static", "-static-libgcc", "-o",
                 consumer_exe, consumer_c},
                compile_code, compile_out);
            !status.ok()) {
            cleanup();
            return status;
        }
        if (compile_code != 0) {
            cleanup();
            return fail("b80: 消费者编译失败: " + compile_out);
        }
        int run_code = -1;
        std::string stdout_bytes;
        if (auto status = run_executable_capture(consumer_exe, run_code,
                                                 stdout_bytes);
            !status.ok()) {
            cleanup();
            return status;
        }
        static constexpr const char* kExpect[] = {
            "LOAD init=0 krnln=0",     "ADD r=42 init=1 krnln=1",
            "CAT t=abcdef",            "FRET 1.5",
            "DRET 1234.5",             "FREE1 krnln=0",
            "ROUND2 r=5 krnln=0",      "fails=0"};
        for (const char* item : kExpect) {
            if (stdout_bytes.find(item) == std::string::npos) {
                cleanup();
                return fail("b80: 消费者输出缺少 " + std::string(item) +
                            " out=" + w18_escape(stdout_bytes));
            }
        }
        if (run_code != 0) {
            cleanup();
            return fail("b80: 消费者退出码 " +
                        std::to_string(run_code) +
                        " out=" + w18_escape(stdout_bytes));
        }
    }

    // 基线（C80-2，B104 T4 更新）：test2/dll.e 默认（不传模式）= 6,144B loader DLL，
    // sha 固定；与显式 --dynamic 逐字节相同。--static 必须与既有
    // `tmp/verify75_dll.dll` 基线（760,832B）逐字节相同（静态 COFF 会把
    // 输出文件名写入导出目录 Name，故测试输出名固定为 verify75_dll.dll）。
    // 显式 --independent：批 81（C81-2）起为 loader DLL + 内嵌资产。
    const std::string sample =
        test2_external_sample_path("dll.e");
    if (common::path_exists(sample)) {
        const std::string baseline_out =
            common::path_join(directory, "dll_ecxx.dll");
        auto baseline = run_cli({"exe", sample, baseline_out});
        if (baseline.code != 0 ||
            baseline.out.find("dll=dynamic") == std::string::npos) {
            cleanup();
            return fail("b80: test2/dll.e 默认编译失败 code=" +
                        std::to_string(baseline.code) + " out=" +
                        baseline.out + " err=" + baseline.err);
        }
        auto bytes = common::read_all(baseline_out);
        if (!bytes.ok()) {
            cleanup();
            return bytes.status();
        }
        const std::string sha = codegen::sha256_hex(
            std::span<const std::uint8_t>(bytes.value()));
        if (bytes.value().size() != 6144 ||
            sha !=
                "231b805aac2c1214c96c172b08bc73030a0ca6774500ab0284142fea"
                "7d575b54") {
            cleanup();
            return fail("b80: test2/dll.e 默认动态产物基线变化 size=" +
                        std::to_string(bytes.value().size()) + " sha=" +
                        sha);
        }
        const std::string sample_dyn =
            common::path_join(directory, "dll_sample_dynamic.dll");
        auto dynamic = run_cli({"exe", "--dynamic", sample, sample_dyn});
        if (dynamic.code != 0 ||
            dynamic.out.find("dll=dynamic") == std::string::npos) {
            cleanup();
            return fail("b80: test2/dll.e --dynamic 失败 code=" +
                        std::to_string(dynamic.code) + " err=" +
                        dynamic.err);
        }
        auto dyn_bytes = common::read_all(sample_dyn);
        if (!dyn_bytes.ok()) {
            cleanup();
            return dyn_bytes.status();
        }
        if (dyn_bytes.value() != bytes.value()) {
            cleanup();
            return fail("b80: test2/dll.e 默认与 --dynamic 不逐字节相同");
        }
        const std::string static_out = common::path_join(
            common::path_join(directory, "static_baseline"),
            "verify75_dll.dll");
        auto static_build =
            run_cli({"exe", "--static", sample, static_out});
        if (static_build.code != 0 ||
            static_build.out.find("dll=on") == std::string::npos) {
            cleanup();
            return fail("b80: test2/dll.e --static 失败 code=" +
                        std::to_string(static_build.code) + " err=" +
                        static_build.err);
        }
        auto static_bytes = common::read_all(static_out);
        if (!static_bytes.ok()) {
            cleanup();
            return static_bytes.status();
        }
        const std::string static_sha = codegen::sha256_hex(
            std::span<const std::uint8_t>(static_bytes.value()));
        if (static_bytes.value().size() != 745472 ||
            static_sha !=
                "7144b9358f750434fd698e0eb1114cff19b6b3d07ee1cfb36b20dc32f29ec"
                "e3b") {
            cleanup();
            return fail("b80: test2/dll.e --static 基线变化 size=" +
                        std::to_string(static_bytes.value().size()) +
                        " sha=" + static_sha);
        }
        // 批 81（C81-2）：--independent DLL 已实现（loader DLL 内嵌资产），
        // 具体行为由 b82_independent_dll_e2e 覆盖；这里只确认不再 rc=3。
        const std::string indep =
            common::path_join(directory, "dll_independent.dll");
        auto independent =
            run_cli({"exe", "--independent", sample, indep});
        if (independent.code != 0 ||
            independent.out.find("dll=independent") ==
                std::string::npos ||
            !common::path_exists(indep)) {
            cleanup();
            return fail("b80: --independent DLL 应成功 rc=" +
                        std::to_string(independent.code) + " err=" +
                        independent.err);
        }
    }
    cleanup();
    return {};
}

// 批 101d（B101d）：动态（LinkImage + loader）DLL 的 `结束()` 退出路径。
// ECL 动态 DLL：导出方法体 `结束 ()` = `push 0; call [help+0x24]`
// （_krnl_MExitProcess），进程有序退出、C 消费者 rc=0（ecl8/out.dll 实测）。
// ecxx loader 在 `GetNewSock(1003)` 前漏了 ECL 的 `mov ebx,<state>`
// （dll_default.dll 0x10001234 `bb 00 30 00 10`），krnln 把宿主栈值登记成
// 退出回调状态块，MExitProcess 时 `call [栈垃圾]` → 0xC0000005。
// 用例：合成 DLL（add/quit）默认动态编译 → C 消费者
// LoadLibrary → add(2,3)==5 → quit() → rc=0、无 AV、无 AFTER。
// 同时断言两种 loader 的 `push 1003; mov ebx,<state>; call esi` 字节序列。
Status test_b101d_dll_quit_e2e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b101d: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };

    const std::string config =
        "{\n"
        "    \"程序类型\": 2,\n"
        "    \"名称\": \"b101d_dll\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string project = common::path_join(directory, "proj");
    Status status = w19_write_file(
        common::path_join(project, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(
                project,
                common::path_join("代码", "程序集1.static.e.txt")),
            ".版本 2\n"
            ".支持库 krnln\n"
            "\n"
            ".程序集 程序集1\n"
            "\n"
            ".子程序 _启动子程序, 整数型, , \n"
            "    返回 (0)\n"
            "\n"
            ".子程序 add, 整数型, 公开\n"
            ".参数 a, 整数型\n"
            ".参数 b, 整数型\n"
            "    返回 (a ＋ b)\n"
            "\n"
            ".子程序 quit, , 公开\n"
            "    结束 ()\n");
    }
    if (!status.ok()) {
        cleanup();
        return status;
    }

    // `push 1003; mov ebx,<state>; call esi` 的机器码模板（B101d）。
    const auto has_state_arg = [](std::span<const std::uint8_t> bytes) {
        for (std::size_t i = 0; i + 12 <= bytes.size(); ++i) {
            if (bytes[i] == 0x68 && bytes[i + 1] == 0xEB &&
                bytes[i + 2] == 0x03 && bytes[i + 3] == 0x00 &&
                bytes[i + 4] == 0x00 && bytes[i + 5] == 0xBB &&
                bytes[i + 10] == 0xFF && bytes[i + 11] == 0xD6) {
                return true;
            }
        }
        return false;
    };

    const std::string dll_path =
        common::path_join(directory, "b101d_dll_quit.dll");
    auto build = run_cli({"exe", project, dll_path});
    if (build.code != 0 ||
        build.out.find("dll=dynamic") == std::string::npos) {
        cleanup();
        return fail("b101d: 默认动态 DLL 编译失败 code=" +
                    std::to_string(build.code) + " out=" + build.out +
                    " err=" + build.err);
    }
    auto bytes = common::read_all(dll_path);
    if (!bytes.ok()) {
        cleanup();
        return bytes.status();
    }
    if (!has_state_arg(std::span<const std::uint8_t>(bytes.value()))) {
        cleanup();
        return fail("b101d: loader 缺少 `push 1003; mov ebx,<state>; "
                    "call esi`（EBX 状态块）序列");
    }
    // --independent 走同一 build_loader_dll_code 分支（state_rva 可能不同，
    // 只断言序列形状）。
    const std::string indep_path =
        common::path_join(directory, "b101d_dll_quit_indep.dll");
    auto indep = run_cli({"exe", "--independent", project, indep_path});
    if (indep.code != 0) {
        cleanup();
        return fail("b101d: --independent DLL 编译失败 code=" +
                    std::to_string(indep.code) + " err=" + indep.err);
    }
    auto indep_bytes = common::read_all(indep_path);
    if (!indep_bytes.ok()) {
        cleanup();
        return indep_bytes.status();
    }
    if (!has_state_arg(
            std::span<const std::uint8_t>(indep_bytes.value()))) {
        cleanup();
        return fail("b101d: --independent loader 缺少 EBX 状态块序列");
    }

    std::string gxx;
    if (const char* env = std::getenv("ECXX_GXX");
        env != nullptr && *env != '\0' && common::path_exists(env)) {
        gxx = env;
    }
    if (gxx.empty() &&
        common::path_exists("D:\\soft\\mingw32\\bin\\g++.exe")) {
        gxx = "D:\\soft\\mingw32\\bin\\g++.exe";
    }
    if (gxx.empty()) {
        cleanup();
        return fail("b101d: 找不到 i686 g++（ECXX_GXX）");
    }
    std::string dll_literal;
    for (const char ch : dll_path) {
        if (ch == '\\') dll_literal += "\\\\";
        else dll_literal.push_back(ch);
    }
    const std::string consumer_c =
        common::path_join(directory, "b101d_consumer.c");
    const std::string consumer_exe =
        common::path_join(directory, "b101d_consumer.exe");
    const std::string source =
        "#include <windows.h>\n"
        "#include <stdio.h>\n"
        "static LONG WINAPI quiet(EXCEPTION_POINTERS* p){\n"
        "  (void)p; return EXCEPTION_EXECUTE_HANDLER; }\n"
        "int main(void){\n"
        "  SetErrorMode(0x8003);\n"
        "  SetUnhandledExceptionFilter(quiet);\n"
        "  const char* kDll=\"" + dll_literal + "\";\n"
        "  HMODULE h=LoadLibraryA(kDll);\n"
        "  if(!h){printf(\"LOAD_FAIL %lu\\n\","
        "(unsigned long)GetLastError());return 2;}\n"
        "  printf(\"LOADED\\n\");fflush(stdout);\n"
        "  typedef int (*add_fn)(int,int);\n"
        "  add_fn add=(add_fn)(void*)GetProcAddress(h,\"add\");\n"
        "  int r=add?add(2,3):-1;\n"
        "  printf(\"ADD %d\\n\",r);fflush(stdout);\n"
        "  if(r!=5)return 3;\n"
        "  typedef void (*quit_fn)(void);\n"
        "  quit_fn q=(quit_fn)(void*)GetProcAddress(h,\"quit\");\n"
        "  if(!q){printf(\"NO_QUIT\\n\");return 3;}\n"
        "  printf(\"CALL\\n\");fflush(stdout);\n"
        "  q();\n"
        "  printf(\"AFTER\\n\");fflush(stdout);\n"
        "  return 0;\n"
        "}\n";
    if (auto w = w19_write_file(consumer_c, source); !w.ok()) {
        cleanup();
        return w;
    }
    int compile_code = -1;
    std::string compile_out;
    if (auto s = run_process_capture(
            gxx,
            {"-m32", "-O2", "-static", "-static-libgcc", "-o", consumer_exe,
             consumer_c},
            compile_code, compile_out);
        !s.ok()) {
        cleanup();
        return s;
    }
    if (compile_code != 0) {
        cleanup();
        return fail("b101d: 消费者编译失败: " + compile_out);
    }
    int run_code = -1;
    std::string stdout_bytes;
    if (auto s = run_executable_capture(consumer_exe, run_code,
                                        stdout_bytes);
        !s.ok()) {
        cleanup();
        return s;
    }
    const auto expect = [&](const char* item) {
        return stdout_bytes.find(item) != std::string::npos;
    };
    if (run_code != 0 || !expect("LOADED") || !expect("ADD 5") ||
        !expect("CALL")) {
        cleanup();
        return fail("b101d: quit() 消费者失败 rc=" +
                    std::to_string(run_code) + " out=" +
                    w18_escape(stdout_bytes) +
                    "（应为 MExitProcess 有序退出 rc=0）");
    }
    if (expect("AFTER")) {
        cleanup();
        return fail("b101d: 结束() 后仍返回调用方 out=" +
                    w18_escape(stdout_bytes) + "（ECL 为进程退出）");
    }
    cleanup();
    return {};
}

// 批 77：DLL 导出 thunk 对 raw-ret 目标的双清栈缺陷。目标方法体以
// `leave; ret 8` 返回（raw-ret 8），导出 thunk 不得再 `add esp,8`；
// 否则 `pop edi/esi/ebx` 越过保存区，ret 取到垃圾。断言 thunk 字节：
// push ebx/esi/edi → push 两个实参 → call rel32 → pop edi/esi/ebx →
// ret 8（call 后没有 add esp）。
Status test_b77_dll_raw_ret_export() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b77_dll: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };

    const std::string config =
        "{\n"
        "    \"程序类型\": 2,\n"
        "    \"名称\": \"b77_dll\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string project = common::path_join(directory, "proj");
    Status status = w19_write_file(
        common::path_join(project, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(
                project,
                common::path_join("代码", "程序集1.static.e.txt")),
            ".版本 2\n"
            ".支持库 krnln\n"
            "\n"
            ".程序集 程序集1\n"
            "\n"
            ".子程序 _启动子程序, 整数型, , DLL 初始化\n"
            "    返回 (0)\n"
            "\n"
            ".子程序 addr, 整数型, 公开\n"
            ".参数 a, 整数型\n"
            ".参数 b, 整数型\n"
            "    置入代码 ({ 139, 69, 8, 3, 69, 12, 201, 194, 8, 0 })\n"
            "    返回 (0)\n");
    }
    if (!status.ok()) {
        cleanup();
        return status;
    }
    const std::string dll_path =
        common::path_join(directory, "b77_dll_ecxx.dll");
    auto build = run_cli({"exe", "--static", project, dll_path});
    if (build.code != 0 ||
        !exe_build_ok(build.out) ||
        build.out.find("dll=on exports=1") == std::string::npos) {
        cleanup();
        return fail("b77_dll: DLL 编译失败 code=" +
                    std::to_string(build.code) + " out=" + build.out +
                    " err=" + build.err);
    }
    auto file = common::read_all(dll_path);
    if (!file.ok()) {
        cleanup();
        return file.status();
    }
    const std::vector<std::uint8_t>& data = file.value();
    const auto load16 = [&](std::size_t offset) -> std::uint32_t {
        if (offset + 2 > data.size()) return 0xFFFFFFFFu;
        return static_cast<std::uint32_t>(data[offset]) |
               (static_cast<std::uint32_t>(data[offset + 1]) << 8);
    };
    const auto load32 = [&](std::size_t offset) -> std::uint32_t {
        if (offset + 4 > data.size()) return 0xFFFFFFFFu;
        return static_cast<std::uint32_t>(data[offset]) |
               (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
               (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
               (static_cast<std::uint32_t>(data[offset + 3]) << 24);
    };
    if (data.size() < 0x100 || data[0] != 'M' || data[1] != 'Z') {
        cleanup();
        return fail("b77_dll: 产物不是 MZ");
    }
    const std::uint32_t pe = load32(0x3C);
    if (pe + 24 + 96 > data.size() || data[pe] != 'P' ||
        data[pe + 1] != 'E') {
        cleanup();
        return fail("b77_dll: 缺少 PE 签名");
    }
    const std::size_t optional = pe + 24;
    if (load16(optional) != 0x010B) {
        cleanup();
        return fail("b77_dll: 不是 PE32");
    }
    const std::uint32_t export_rva = load32(optional + 96);
    if (export_rva == 0) {
        cleanup();
        return fail("b77_dll: 没有导出目录");
    }
    const std::size_t section_count = load16(pe + 6);
    const std::size_t section_table = optional + load16(pe + 20);
    const auto map_rva = [&](std::uint32_t rva, std::size_t need,
                             std::size_t& out) -> bool {
        for (std::size_t i = 0; i < section_count; ++i) {
            const std::size_t entry = section_table + i * 40;
            if (entry + 40 > data.size()) return false;
            const std::uint32_t virtual_size = load32(entry + 8);
            const std::uint32_t virtual_address = load32(entry + 12);
            const std::uint32_t raw_size = load32(entry + 16);
            const std::uint32_t raw_pointer = load32(entry + 20);
            if (rva < virtual_address) continue;
            const std::uint64_t delta =
                static_cast<std::uint64_t>(rva) - virtual_address;
            const std::uint32_t span =
                virtual_size > raw_size ? virtual_size : raw_size;
            if (delta >= span) continue;
            const std::uint64_t offset =
                static_cast<std::uint64_t>(raw_pointer) + delta;
            if (offset > data.size() || data.size() - offset < need) {
                return false;
            }
            out = static_cast<std::size_t>(offset);
            return true;
        }
        return false;
    };
    std::size_t export_dir = 0;
    if (!map_rva(export_rva, 40, export_dir)) {
        cleanup();
        return fail("b77_dll: 导出目录无法映射");
    }
    if (load32(export_dir + 20) != 1) {
        cleanup();
        return fail("b77_dll: 导出数量 " +
                    std::to_string(load32(export_dir + 20)) + " != 1");
    }
    std::size_t functions = 0;
    if (!map_rva(load32(export_dir + 28), 4, functions)) {
        cleanup();
        return fail("b77_dll: 导出函数表无法映射");
    }
    std::size_t thunk = 0;
    if (!map_rva(load32(functions), 22, thunk)) {
        cleanup();
        return fail("b77_dll: 导出 thunk 无法映射");
    }
    // 53 56 57 | ff 74 24 14 ×2 | e8 rel32 | 5f 5e 5b | c2 08 00
    // 两个 `push [esp+0x14]` 各 4B：call 位于 +11，pop 位于 +16。
    static constexpr std::uint8_t kHead[] = {0x53, 0x56, 0x57};
    if (std::memcmp(data.data() + thunk, kHead, sizeof(kHead)) != 0) {
        cleanup();
        return fail("b77_dll: thunk 开头不是 push ebx/esi/edi");
    }
    if (data[thunk + 11] != 0xE8) {
        cleanup();
        return fail("b77_dll: thunk 缺少 call rel32");
    }
    // raw-ret 目标已 `ret 8` 清实参；thunk 在 call 后必须直接 pop，
    // 不得发射 `add esp,8`（83 c4 08 / 81 c4 08 00 00 00）。
    if (data[thunk + 16] != 0x5F || data[thunk + 17] != 0x5E ||
        data[thunk + 18] != 0x5B || data[thunk + 19] != 0xC2 ||
        data[thunk + 20] != 0x08 || data[thunk + 21] != 0x00) {
        cleanup();
        return fail("b77_dll: thunk 仍双清栈（call 后字节 " +
                    w18_escape(std::string(
                        reinterpret_cast<const char*>(data.data() + thunk),
                        22)) +
                    "）");
    }
    cleanup();
    return {};
}

// ---------- 批 81（C81-1a）：--independent exe 可观察语义 ----------

namespace {

// 只在子进程运行期间覆盖 TMP/TEMP（GetTempPathW 先看 TMP，再看 TEMP）。
class B81TempScope final {
public:
    explicit B81TempScope(const std::string& directory) {
        set("TMP", directory);
        set("TEMP", directory);
    }
    ~B81TempScope() {
        restore("TMP");
        restore("TEMP");
    }

private:
    struct Saved {
        bool had = false;
        std::string value;
    };
    static void capture(const char* name, Saved& saved) {
        const DWORD needed = GetEnvironmentVariableA(name, nullptr, 0);
        if (needed == 0) return;
        std::string buffer(needed, '\0');
        const DWORD got =
            GetEnvironmentVariableA(name, buffer.data(), needed);
        if (got == 0 || got >= needed) return;
        buffer.resize(got);
        saved.had = true;
        saved.value = std::move(buffer);
    }
    void set(const char* name, const std::string& value) {
        Saved& saved = std::strcmp(name, "TMP") == 0 ? tmp_ : temp_;
        capture(name, saved);
        SetEnvironmentVariableA(name, value.c_str());
    }
    void restore(const char* name) {
        const Saved& saved = std::strcmp(name, "TMP") == 0 ? tmp_ : temp_;
        SetEnvironmentVariableA(name, saved.had ? saved.value.c_str()
                                                : nullptr);
    }
    Saved tmp_;
    Saved temp_;
};

struct B81Child {
    PROCESS_INFORMATION info{};
    std::string out_path;
};

Status b81_start(const std::string& exe, const std::string& out_path,
                 B81Child& child) {
    auto wide_exe = common::utf8_to_wide(exe);
    auto wide_out = common::utf8_to_wide(out_path);
    if (!wide_exe.ok()) return wide_exe.status();
    if (!wide_out.ok()) return wide_out.status();
    SECURITY_ATTRIBUTES attributes{};
    attributes.nLength = sizeof(attributes);
    attributes.bInheritHandle = TRUE;
    HANDLE file = CreateFileW(wide_out.value().c_str(), GENERIC_WRITE,
                              FILE_SHARE_READ, &attributes, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return fail("b81: 无法创建子进程输出文件: " + out_path);
    }
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = file;
    startup.hStdError = file;
    std::wstring command = L"\"";
    command += wide_exe.value();
    command.push_back(L'"');
    BOOL created = FALSE;
    for (int attempt = 0; attempt < 3; ++attempt) {
        created = CreateProcessW(nullptr, command.data(), nullptr, nullptr,
                                 TRUE, CREATE_NO_WINDOW, nullptr, nullptr,
                                 &startup, &child.info);
        if (created != 0) break;
        if (GetLastError() != 225) break;  // ERROR_VIRUS_INFECTED
        Sleep(200);
    }
    CloseHandle(file);
    if (created == 0) {
        return fail("b81: CreateProcessW 失败: " +
                    std::to_string(static_cast<unsigned long>(
                        GetLastError())));
    }
    child.out_path = out_path;
    return {};
}

// 超时必须 kill（发布版失败会弹 ECL 同款模态框）。
Status b81_wait(B81Child& child, DWORD timeout_ms, std::string_view label,
                int& exit_code, std::string& output) {
    const DWORD waited =
        WaitForSingleObject(child.info.hProcess, timeout_ms);
    if (waited != WAIT_OBJECT_0) {
        (void)TerminateProcess(child.info.hProcess, 124);
        (void)WaitForSingleObject(child.info.hProcess, 5000);
        CloseHandle(child.info.hThread);
        CloseHandle(child.info.hProcess);
        (void)common::remove_file(child.out_path);
        return fail(std::string(label) + ": 子进程超时/挂起");
    }
    DWORD code = 1;
    const BOOL got = GetExitCodeProcess(child.info.hProcess, &code);
    CloseHandle(child.info.hThread);
    CloseHandle(child.info.hProcess);
    auto bytes = common::read_all(child.out_path);
    (void)common::remove_file(child.out_path);
    if (!got) return fail(std::string(label) + ": GetExitCodeProcess 失败");
    if (!bytes.ok()) return bytes.status();
    output.assign(bytes.value().begin(), bytes.value().end());
    exit_code = static_cast<int>(code);
    return {};
}

Status b81_run(const std::string& exe, const std::string& out_path,
               DWORD timeout_ms, std::string_view label, int& exit_code,
               std::string& output) {
    B81Child child;
    if (auto status = b81_start(exe, out_path, child); !status.ok()) {
        return status;
    }
    return b81_wait(child, timeout_ms, label, exit_code, output);
}

struct B81Asset {
    std::string name;
    std::string path;
    std::string sha;
    std::uint64_t size = 0;
};

Status b81_library_asset(const std::string& short_name, B81Asset& out) {
    for (const char* dir : {"D:\\e\\lib", "C:\\e\\lib"}) {
        for (const char* extension : {".fnr", ".fne"}) {
            const std::string path =
                common::path_join(dir, short_name + extension);
            if (!common::path_exists(path)) continue;
            auto sha = codegen::sha256_file_hex(path);
            auto size = common::file_size(path);
            if (!sha.ok() || !size.ok()) continue;
            out.name = short_name + extension;
            out.path = path;
            out.sha = sha.value();
            out.size = size.value();
            return {};
        }
    }
    return fail("b81: 本机找不到 " + short_name + ".fnr/.fne");
}

Status b81_list_files(const std::string& directory,
                      std::vector<std::string>& names) {
    names.clear();
    auto wide = common::utf8_to_wide(directory);
    if (!wide.ok()) return wide.status();
    std::error_code error;
    std::filesystem::directory_iterator it(
        std::filesystem::path(wide.value()), error);
    if (error) return fail("b81: 无法列目录 " + directory);
    for (const auto& entry : it) {
        if (!entry.is_regular_file(error)) continue;
        auto name =
            common::wide_to_utf8(entry.path().filename().wstring());
        if (!name.ok()) continue;
        names.push_back(name.value());
    }
    std::sort(names.begin(), names.end());
    return {};
}

Status b81_expect_files(const std::string& directory,
                        const std::vector<B81Asset>& expected,
                        const std::string& label) {
    std::vector<std::string> names;
    if (auto status = b81_list_files(directory, names); !status.ok()) {
        return status;
    }
    std::sort(names.begin(), names.end());
    std::vector<std::string> wanted;
    for (const B81Asset& asset : expected) wanted.push_back(asset.name);
    std::sort(wanted.begin(), wanted.end());
    if (names != wanted) {
        std::string actual;
        std::string want;
        for (const std::string& name : names) actual += name + ",";
        for (const std::string& name : wanted) want += name + ",";
        return fail(label + ": 解包文件集合不符: 实际 {" + actual +
                    "} 期望 {" + want + "}");
    }
    for (const B81Asset& asset : expected) {
        const std::string path =
            common::path_join(directory, asset.name);
        auto size = common::file_size(path);
        if (!size.ok() || size.value() != asset.size) {
            return fail(label + ": " + asset.name + " 大小不符");
        }
        auto sha = codegen::sha256_file_hex(path);
        if (!sha.ok() || sha.value() != asset.sha) {
            return fail(label + ": " + asset.name + " SHA-256 与 " +
                        asset.path + " 不一致");
        }
    }
    return {};
}

Status b81_write_project(const std::string& project,
                         const std::string& libraries_json,
                         const std::string& code) {
    std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b81\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": " +
        libraries_json +
        ",\n"
        "    \"模块\": []\n"
        "}";
    if (auto status = w19_write_file(
            common::path_join(project, "配置.config.json"), config);
        !status.ok()) {
        return status;
    }
    return w19_write_file(
        common::path_join(
            project,
            common::path_join("代码", "程序集1.static.e.txt")),
        code);
}

}  // namespace

Status test_b81_independent_e2e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b81: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };

    // 文本工程：语义与 tmp/r81/src/proj_* 的 ECL 黄金样本一致。
    const std::string alpha = common::path_join(directory, "alpha");
    const std::string eta = common::path_join(directory, "eta");
    const std::string zeta = common::path_join(directory, "zeta");
    const std::string epsilon = common::path_join(directory, "epsilon");
    const std::string delta = common::path_join(directory, "delta");
    {
        const std::string header =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".支持库 spec\n"
            "\n"
            ".程序集 程序集1\n";
        if (auto status = b81_write_project(
                alpha, "[\"krnln\", \"spec\"]",
                header +
                    "\n"
                    ".子程序 _启动子程序, 整数型\n"
                    "    标准输出 (, “a”)\n"
                    "    输出调试文本 (1, “a”)\n"
                    "    调试输出 ({ 1, 2, 3, 4 })\n"
                    "    返回 (0)\n");
            !status.ok()) {
            cleanup();
            return status;
        }
        if (auto status = b81_write_project(
                epsilon, "[\"krnln\", \"spec\"]",
                header +
                    "\n"
                    ".子程序 _启动子程序, 整数型\n"
                    "    标准输出 (, “epsilon”)\n"
                    "    返回 (0)\n"
                    "\n"
                    ".子程序 未调用但引用, , , \n"
                    "    调试输出 (“dead”)\n");
            !status.ok()) {
            cleanup();
            return status;
        }
        if (auto status = b81_write_project(
                delta, "[\"krnln\", \"spec\"]",
                header +
                    "\n"
                    ".子程序 _启动子程序, 整数型\n"
                    "    标准输出 (, “delta”)\n"
                    "    返回 (0)\n");
            !status.ok()) {
            cleanup();
            return status;
        }
        const std::string rocket_header =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".支持库 rocket_support\n"
            "\n"
            ".程序集 程序集1\n";
        if (auto status = b81_write_project(
                eta, "[\"krnln\", \"rocket_support\"]",
                rocket_header +
                    "\n"
                    ".子程序 _启动子程序, 整数型\n"
                    "    标准输出 (, “eta”)\n"
                    "    返回 (0)\n");
            !status.ok()) {
            cleanup();
            return status;
        }
        if (auto status = b81_write_project(
                zeta, "[\"krnln\", \"rocket_support\"]",
                rocket_header +
                    "\n"
                    ".子程序 _启动子程序, 整数型\n"
                    "    .局部变量 n, 整数型\n"
                    "    n ＝ 火箭_缓冲_取条数 ()\n"
                    "    标准输出 (, 到文本 (n))\n"
                    "    返回 (0)\n");
            !status.ok()) {
            cleanup();
            return status;
        }
    }

    B81Asset krnln_asset;
    B81Asset spec_asset;
    B81Asset rocket_asset;
    for (const auto& item :
         std::initializer_list<std::pair<const char*, B81Asset*>>{
             {"krnln", &krnln_asset},
             {"spec", &spec_asset},
             {"rocket_support", &rocket_asset}}) {
        if (auto status = b81_library_asset(item.first, *item.second);
            !status.ok()) {
            cleanup();
            return status;
        }
    }

    const std::string alpha_exe =
        common::path_join(directory, "alpha_i.exe");
    const std::string eta_exe = common::path_join(directory, "eta_i.exe");
    const std::string zeta_exe =
        common::path_join(directory, "zeta_i.exe");
    const std::string epsilon_exe =
        common::path_join(directory, "epsilon_i.exe");
    const std::string delta_exe =
        common::path_join(directory, "delta_i.exe");

    auto build = [&](const std::string& project, const std::string& out,
                     const std::vector<std::string>& extra)
        -> CliResult {
        std::vector<std::string> args = {"exe", "--independent"};
        args.insert(args.end(), extra.begin(), extra.end());
        args.push_back(project);
        args.push_back(out);
        return run_cli(args);
    };
    const auto reject = [&](const CliResult& result,
                            const std::string& label) -> Status {
        if (result.code != 0) {
            return fail(label + ": 编译失败 code=" +
                        std::to_string(result.code) + " out=" + result.out +
                        " err=" + result.err);
        }
        return {};
    };
    const CliResult alpha_build = build(alpha, alpha_exe, {});
    const CliResult eta_build = build(eta, eta_exe, {});
    const CliResult zeta_build = build(zeta, zeta_exe, {});
    const CliResult epsilon_build = build(epsilon, epsilon_exe, {});
    const CliResult delta_build = build(delta, delta_exe, {});
    for (const auto& item :
         std::initializer_list<std::pair<const char*, const CliResult*>>{
             {"b81 alpha", &alpha_build},
             {"b81 eta", &eta_build},
             {"b81 zeta", &zeta_build},
             {"b81 epsilon", &epsilon_build},
             {"b81 delta", &delta_build}}) {
        if (auto status = reject(*item.second, item.first);
            !status.ok()) {
            cleanup();
            return status;
        }
    }
    // 包内顺序：krnln 恒第一，其后按支持库声明顺序（alpha: krnln→spec；
    // zeta: krnln→rocket_support）。
    {
        for (const auto& item :
             std::initializer_list<std::pair<const CliResult*,
                                             std::string>>{
                 {&alpha_build,
                  std::string("embedded=") +
                      std::string(codegen::kDynamicResourcePrefix) +
                      "krnln_" + krnln_asset.sha.substr(0, 8) + "," +
                      std::string(codegen::kDynamicResourcePrefix) +
                      "spec_" + spec_asset.sha.substr(0, 8)},
                 {&zeta_build,
                  std::string("embedded=") +
                      std::string(codegen::kDynamicResourcePrefix) +
                      "krnln_" + krnln_asset.sha.substr(0, 8) + "," +
                      std::string(codegen::kDynamicResourcePrefix) +
                      "rocket_support_" +
                      rocket_asset.sha.substr(0, 8)}}) {
            if (item.first->out.find(item.second) == std::string::npos) {
                cleanup();
                return fail("b81: 内嵌资源顺序不符: 期望 " + item.second +
                            " out=" + item.first->out);
            }
        }
    }

    // 资产集合：krnln 恒在；声明未用不包；未调用子程序里的引用算数。
    const auto has_resource = [](const std::string& exe,
                                 const std::string& short_name,
                                 const B81Asset& asset) {
        return codegen::has_dynamic_resource(
            exe, std::string(codegen::kDynamicResourcePrefix) + short_name +
                     "_" + asset.sha.substr(0, 8));
    };
    const auto krnln_resource = [&](const std::string& exe) {
        return has_resource(exe, "krnln", krnln_asset);
    };
    if (!krnln_resource(alpha_exe) || !krnln_resource(eta_exe) ||
        !krnln_resource(zeta_exe) || !krnln_resource(epsilon_exe) ||
        !krnln_resource(delta_exe)) {
        cleanup();
        return fail("b81: 独立产物缺少 krnln 内嵌资源");
    }
    if (has_resource(eta_exe, "rocket_support", rocket_asset)) {
        cleanup();
        return fail("b81 eta: 声明未用的 rocket_support 不应打包");
    }
    if (has_resource(delta_exe, "spec", spec_asset)) {
        cleanup();
        return fail("b81 delta: 声明未用的 spec 不应打包");
    }
    if (!has_resource(alpha_exe, "spec", spec_asset)) {
        cleanup();
        return fail("b81 alpha: 使用的 spec 未打包");
    }
    if (!has_resource(epsilon_exe, "spec", spec_asset)) {
        cleanup();
        return fail("b81 epsilon: 未调用子程序里的 spec 引用应打包");
    }
    if (!has_resource(zeta_exe, "rocket_support", rocket_asset)) {
        cleanup();
        return fail("b81 zeta: 使用的 rocket_support 未打包");
    }

    // 运行期：干净 TEMP，断言解包目录/文件集合/大小/SHA 与 D:\e\lib 一致。
    const std::string alpha_temp =
        common::path_join(directory, "temp_alpha");
    const std::string eta_temp = common::path_join(directory, "temp_eta");
    const std::string zeta_temp =
        common::path_join(directory, "temp_zeta");
    const std::string epsilon_temp =
        common::path_join(directory, "temp_epsilon");
    for (const std::string& temp :
         {alpha_temp, eta_temp, zeta_temp, epsilon_temp}) {
        auto wide = common::utf8_to_wide(temp);
        if (!wide.ok()) {
            cleanup();
            return wide.status();
        }
        CreateDirectoryW(wide.value().c_str(), nullptr);
    }
    const auto run_in_temp = [&](const std::string& exe,
                                 const std::string& temp,
                                 const std::string& label, int& code,
                                 std::string& output) -> Status {
        B81TempScope scope(temp);
        return b81_run(exe, common::path_join(directory, label + ".out"),
                       30000, label, code, output);
    };
    {
        int code = 1;
        std::string output;
        if (auto status =
                run_in_temp(alpha_exe, alpha_temp, "b81 alpha run", code,
                            output);
            !status.ok()) {
            cleanup();
            return status;
        }
        if (code != 0 || output != "a") {
            cleanup();
            return fail("b81 alpha: rc=" + std::to_string(code) +
                        " stdout=" + output);
        }
        if (auto status = b81_expect_files(
                common::path_join(alpha_temp, "E_N60005"),
                {krnln_asset, spec_asset}, "b81 alpha");
            !status.ok()) {
            cleanup();
            return status;
        }
    }
    {
        int code = 1;
        std::string output;
        if (auto status = run_in_temp(eta_exe, eta_temp, "b81 eta run",
                                      code, output);
            !status.ok()) {
            cleanup();
            return status;
        }
        if (code != 0 || output != "eta") {
            cleanup();
            return fail("b81 eta: rc=" + std::to_string(code) +
                        " stdout=" + output);
        }
        if (auto status = b81_expect_files(
                common::path_join(eta_temp, "E_N60005"), {krnln_asset},
                "b81 eta");
            !status.ok()) {
            cleanup();
            return status;
        }
    }
    {
        int code = 1;
        std::string output;
        if (auto status = run_in_temp(zeta_exe, zeta_temp, "b81 zeta run",
                                      code, output);
            !status.ok()) {
            cleanup();
            return status;
        }
        if (code != 0 || output != "0") {
            cleanup();
            return fail("b81 zeta: rc=" + std::to_string(code) +
                        " stdout=" + output);
        }
        if (auto status = b81_expect_files(
                common::path_join(zeta_temp, "E_N60005"),
                {krnln_asset, rocket_asset}, "b81 zeta");
            !status.ok()) {
            cleanup();
            return status;
        }
    }
    {
        int code = 1;
        std::string output;
        if (auto status =
                run_in_temp(epsilon_exe, epsilon_temp, "b81 epsilon run",
                            code, output);
            !status.ok()) {
            cleanup();
            return status;
        }
        if (code != 0 || output != "epsilon") {
            cleanup();
            return fail("b81 epsilon: rc=" + std::to_string(code) +
                        " stdout=" + output);
        }
        if (auto status = b81_expect_files(
                common::path_join(epsilon_temp, "E_N60005"),
                {krnln_asset, spec_asset}, "b81 epsilon");
            !status.ok()) {
            cleanup();
            return status;
        }
    }

    // ECL 黄金（若 tmp/r81 样本存在）：同一程序 stdout 必须相同。
    const std::string root = w13b_repo_root();
    const std::string ecl_dir =
        common::path_join(root, "tmp/r81/ecl");
    for (const auto& item :
         std::initializer_list<std::pair<const char*, const std::string*>>{
             {"alpha_d.exe", &alpha_temp},
             {"zeta_d.exe", &zeta_temp}}) {
        const std::string golden =
            common::path_join(ecl_dir, item.first);
        if (!common::path_exists(golden)) continue;
        const std::string golden_temp = common::path_join(
            directory, std::string("golden_") + item.first);
        auto wide = common::utf8_to_wide(golden_temp);
        if (!wide.ok()) {
            cleanup();
            return wide.status();
        }
        CreateDirectoryW(wide.value().c_str(), nullptr);
        int golden_code = 1;
        std::string golden_out;
        if (auto status = run_in_temp(golden, golden_temp,
                                      std::string("b81 ") + item.first,
                                      golden_code, golden_out);
            !status.ok()) {
            cleanup();
            return status;
        }
        int code = 1;
        std::string output;
        const std::string exe =
            std::strcmp(item.first, "alpha_d.exe") == 0 ? alpha_exe
                                                        : zeta_exe;
        if (auto status = run_in_temp(
                exe, *item.second, std::string("b81 ecxx ") + item.first,
                code, output);
            !status.ok()) {
            cleanup();
            return status;
        }
        if (golden_code != 0 || code != golden_code ||
            output != golden_out) {
            cleanup();
            return fail(std::string("b81: ") + item.first +
                        " 与 ECL stdout/rc 不一致: ecl=" +
                        std::to_string(golden_code) + " '" + golden_out +
                        "' ecxx=" + std::to_string(code) + " '" + output +
                        "'");
        }
    }

    // --outlibdir r81one：目录名来自命令行（不再用 E_N60005）。
    {
        const std::string exe =
            common::path_join(directory, "alpha_one.exe");
        auto result = build(alpha, exe, {"--outlibdir", "r81one"});
        if (result.code != 0 ||
            result.out.find("outlibdir=r81one") == std::string::npos) {
            cleanup();
            return fail("b81: --outlibdir r81one 编译失败: " +
                        result.out + result.err);
        }
        const std::string temp =
            common::path_join(directory, "temp_r81one");
        auto wide = common::utf8_to_wide(temp);
        if (!wide.ok()) {
            cleanup();
            return wide.status();
        }
        CreateDirectoryW(wide.value().c_str(), nullptr);
        int code = 1;
        std::string output;
        if (auto status =
                run_in_temp(exe, temp, "b81 r81one run", code, output);
            !status.ok()) {
            cleanup();
            return status;
        }
        if (code != 0 || output != "a") {
            cleanup();
            return fail("b81 r81one: rc=" + std::to_string(code) +
                        " stdout=" + output);
        }
        if (auto status = b81_expect_files(common::path_join(temp, "r81one"),
                                           {krnln_asset, spec_asset},
                                           "b81 r81one");
            !status.ok()) {
            cleanup();
            return status;
        }
        if (common::path_exists(common::path_join(temp, "E_N60005"))) {
            cleanup();
            return fail("b81 r81one: 不应同时使用缺省 E_N60005");
        }
    }

    // 非法 --outlibdir：rc=3 且文案对齐 ECL（不挂起）。
    {
        struct Case {
            std::string name;
            std::string message;
        };
        const std::vector<Case> cases = {
            {"", "-outlibdir 的输出目录名称不能为空!"},
            {"a\\b",
             "-outlibdir 是输出目录名称而不是路径,不能包含 \\ / : * ? "
             "\" < > | 等字符!"},
            {"a/b",
             "-outlibdir 是输出目录名称而不是路径,不能包含 \\ / : * ? "
             "\" < > | 等字符!"},
            {"a:b",
             "-outlibdir 是输出目录名称而不是路径,不能包含 \\ / : * ? "
             "\" < > | 等字符!"},
            {".", "-outlibdir 的输出目录名称无效: . !"},
            {"..", "-outlibdir 的输出目录名称无效: .. !"},
            {"abc.", "-outlibdir 的输出目录名称不能以空格或点结尾!"},
            {"abc ", "-outlibdir 的输出目录名称不能以空格或点结尾!"},
            {"r81 space",
             "-outlibdir 的输出目录名称不能包含空白字符"},
            {std::string(260, 'x'),
             "-outlibdir 的输出目录名称过长,最多 259 个字符!"},
        };
        for (const Case& item : cases) {
            auto result = build(
                alpha, common::path_join(directory, "bad.exe"),
                {"--outlibdir", item.name});
            if (result.code != 3 ||
                result.err.find(item.message) == std::string::npos) {
                cleanup();
                return fail("b81: 非法 --outlibdir '" + item.name +
                            "' code=" + std::to_string(result.code) +
                            " err=" + result.err);
            }
        }
        // 非独立模式：明确诊断并忽略（rc 不受影响）。
        auto ignored = run_cli({"exe", "--dynamic", "--outlibdir", "zzz",
                                alpha,
                                common::path_join(directory, "ignored.exe")});
        if (ignored.code != 0 ||
            ignored.err.find("--outlibdir 仅独立编译") ==
                std::string::npos) {
            cleanup();
            return fail("b81: --dynamic --outlibdir 诊断不符: " +
                        ignored.err);
        }
    }

    // 篡改后重跑恢复原 SHA（ECL CREATE_ALWAYS 语义）。
    {
        const std::string dir = common::path_join(alpha_temp, "E_N60005");
        if (auto status = w19_write_file(
                common::path_join(dir, krnln_asset.name), "garbage");
            !status.ok()) {
            cleanup();
            return status;
        }
        int code = 1;
        std::string output;
        if (auto status =
                run_in_temp(alpha_exe, alpha_temp, "b81 tamper run", code,
                            output);
            !status.ok()) {
            cleanup();
            return status;
        }
        if (code != 0 || output != "a") {
            cleanup();
            return fail("b81 tamper: rc=" + std::to_string(code));
        }
        if (auto status = b81_expect_files(dir, {krnln_asset, spec_asset},
                                           "b81 tamper");
            !status.ok()) {
            cleanup();
            return status;
        }
    }

    // 失败路径：--debug-build 必须非模态、非 0（禁止挂起）。
    {
        const std::string exe =
            common::path_join(directory, "alpha_dbg.exe");
        if (auto status =
                reject(build(alpha, exe, {"--debug-build"}), "b81 debug");
            !status.ok()) {
            cleanup();
            return status;
        }
        // 1) 解包目录被普通文件占位。
        const std::string temp =
            common::path_join(directory, "temp_occupied");
        auto wide = common::utf8_to_wide(temp);
        if (!wide.ok()) {
            cleanup();
            return wide.status();
        }
        CreateDirectoryW(wide.value().c_str(), nullptr);
        if (auto status = w19_write_file(
                common::path_join(temp, "E_N60005"), "occupied");
            !status.ok()) {
            cleanup();
            return status;
        }
        int code = 1;
        std::string output;
        if (auto status = run_in_temp(exe, temp, "b81 occupied", code,
                                      output);
            !status.ok()) {
            cleanup();
            return status;
        }
        if (code == 0 ||
            output.find("Failed to load kernel library!") ==
                std::string::npos) {
            cleanup();
            return fail("b81 occupied: 期望非模态失败 code=" +
                        std::to_string(code) + " out=" + output);
        }
        // 2) 现有文件损坏 + 只读：写失败后 SHA 不符 → 加载失败。
        const std::string temp2 =
            common::path_join(directory, "temp_readonly");
        auto wide2 = common::utf8_to_wide(temp2);
        if (!wide2.ok()) {
            cleanup();
            return wide2.status();
        }
        CreateDirectoryW(wide2.value().c_str(), nullptr);
        int first = 1;
        std::string first_out;
        if (auto status =
                run_in_temp(exe, temp2, "b81 readonly first", first,
                            first_out);
            !status.ok()) {
            cleanup();
            return status;
        }
        const std::string target =
            common::path_join(common::path_join(temp2, "E_N60005"),
                              spec_asset.name);
        if (auto status = w19_write_file(target, "bad"); !status.ok()) {
            cleanup();
            return status;
        }
        auto target_wide = common::utf8_to_wide(target);
        if (!target_wide.ok()) {
            cleanup();
            return target_wide.status();
        }
        SetFileAttributesW(target_wide.value().c_str(),
                           FILE_ATTRIBUTE_READONLY);
        int code2 = 1;
        std::string output2;
        const Status ran =
            run_in_temp(exe, temp2, "b81 readonly", code2, output2);
        SetFileAttributesW(target_wide.value().c_str(),
                           FILE_ATTRIBUTE_NORMAL);
        if (!ran.ok()) {
            cleanup();
            return ran;
        }
        if (code2 == 0) {
            cleanup();
            return fail("b81 readonly: 期望失败但 rc=0");
        }
    }

    // 并发冷启动（同一 TEMP，4 实例）：全部成功且文件 SHA 正确。
    {
        const std::string temp =
            common::path_join(directory, "temp_concurrent");
        auto wide = common::utf8_to_wide(temp);
        if (!wide.ok()) {
            cleanup();
            return wide.status();
        }
        CreateDirectoryW(wide.value().c_str(), nullptr);
        B81TempScope scope(temp);
        std::vector<B81Child> children(4);
        for (std::size_t i = 0; i < children.size(); ++i) {
            const std::string out = common::path_join(
                directory, "b81_conc_" + std::to_string(i) + ".out");
            if (auto status = b81_start(zeta_exe, out, children[i]);
                !status.ok()) {
                cleanup();
                return status;
            }
        }
        for (std::size_t i = 0; i < children.size(); ++i) {
            int code = 1;
            std::string output;
            if (auto status = b81_wait(
                    children[i], 30000,
                    "b81 concurrent " + std::to_string(i), code, output);
                !status.ok()) {
                cleanup();
                return status;
            }
            if (code != 0 || output != "0") {
                cleanup();
                return fail("b81 concurrent " + std::to_string(i) +
                            ": rc=" + std::to_string(code) + " out=" +
                            output);
            }
        }
        if (auto status = b81_expect_files(
                common::path_join(temp, "E_N60005"),
                {krnln_asset, rocket_asset}, "b81 concurrent");
            !status.ok()) {
            cleanup();
            return status;
        }
    }

    cleanup();
    return {};
}

// ---------- 批 81（C81-2）：--independent DLL（loader DLL 内嵌资产） ----------

Status test_b82_independent_dll_e2e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b82: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };

    const std::string project = common::path_join(directory, "proj");
    const std::string config =
        "{\n"
        "    \"程序类型\": 2,\n"
        "    \"名称\": \"b82_dll\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string init_path =
        common::path_join(directory, "b82-init-ran.txt");
    std::string init_literal;
    for (const char ch : init_path) {
        init_literal.push_back(ch);
        if (ch == '\\') init_literal.push_back('\\');
    }
    const std::string body =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , DLL 初始化\n"
        "    写到文件 (\"" +
        init_literal +
        "\", 到字节集 (\"INIT\"))\n"
        "    返回 (0)\n"
        "\n"
        ".子程序 add, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 (a ＋ b)\n"
        "\n"
        ".子程序 cat, 文本型, 公开\n"
        ".参数 a, 文本型\n"
        ".参数 b, 文本型\n"
        "    返回 (a ＋ b)\n"
        "\n"
        ".子程序 fret, 小数型, 公开\n"
        ".参数 a, 文本型\n"
        "    a ＝ a ＋ \"!\"\n"
        "    返回 (1.5)\n"
        "\n"
        ".子程序 dret, 日期时间型, 公开\n"
        ".参数 a, 文本型\n"
        "    a ＝ a ＋ \"!\"\n"
        // ECL 10044 实测（tmp/b79ecl）：日期时间型返回不接受双精度字面量
        // `1234.5`。改用 OLE 日期字面量 [1903年5月18日12时0分0秒] =
        // 1234.5（日期↔日期），保持原有 DRET ABI 断言不变。
        "    返回 ([1903年5月18日12时0分0秒])\n";
    if (auto status = w19_write_file(
            common::path_join(project, "配置.config.json"), config);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (auto status = w19_write_file(
            common::path_join(
                project,
                common::path_join("代码", "程序集1.static.e.txt")),
            body);
        !status.ok()) {
        cleanup();
        return status;
    }

    // 独立编译：loader DLL + 内嵌 krnln.fnr。
    const std::string dll_path =
        common::path_join(directory, "b82_ind.dll");
    auto build = run_cli({"exe", "--independent", project, dll_path});
    if (build.code != 0 ||
        build.out.find("dll=independent exports=4") ==
            std::string::npos ||
        build.out.find("outlibdir=E_N60005") == std::string::npos ||
        build.out.find("embedded=ecxx_fne_krnln_") ==
            std::string::npos) {
        cleanup();
        return fail("b82: 独立 DLL 编译失败 code=" +
                    std::to_string(build.code) + " out=" + build.out +
                    " err=" + build.err);
    }
    auto dll_bytes = common::read_all(dll_path);
    if (!dll_bytes.ok()) {
        cleanup();
        return dll_bytes.status();
    }
    if (dll_bytes.value().size() < 1'000'000) {
        cleanup();
        return fail("b82: 独立 DLL 未内嵌 krnln size=" +
                    std::to_string(dll_bytes.value().size()));
    }
    // PE 形态仍为 loader DLL（DLL 位/PE32/Subsystem 2/ImageBase）。
    {
        const std::vector<std::uint8_t>& data = dll_bytes.value();
        const auto load16 = [&](std::size_t at) -> std::uint32_t {
            return static_cast<std::uint32_t>(data[at]) |
                   (static_cast<std::uint32_t>(data[at + 1]) << 8);
        };
        const auto load32 = [&](std::size_t at) -> std::uint32_t {
            return static_cast<std::uint32_t>(data[at]) |
                   (static_cast<std::uint32_t>(data[at + 1]) << 8) |
                   (static_cast<std::uint32_t>(data[at + 2]) << 16) |
                   (static_cast<std::uint32_t>(data[at + 3]) << 24);
        };
        const std::uint32_t pe = load32(0x3C);
        if (data.size() < 0x100 || data[0] != 'M' || data[1] != 'Z' ||
            pe + 24 + 96 > data.size() || data[pe] != 'P' ||
            data[pe + 1] != 'E') {
            cleanup();
            return fail("b82: 独立 DLL 缺少 PE 签名");
        }
        const std::size_t optional = pe + 24;
        if ((load16(pe + 22) & 0x2000u) == 0 ||
            load16(optional) != 0x010B ||
            load16(optional + 68) != 2 ||
            load32(optional + 28) != 0x10000000u ||
            load16(optional + 70) != 0) {
            cleanup();
            return fail("b82: 独立 DLL PE 形态不符（DLL/PE32/GUI/base/"
                        "DllCharacteristics）");
        }
        if (load32(optional + 96 + 5 * 8) == 0 ||
            load32(optional + 96) == 0) {
            cleanup();
            return fail("b82: 独立 DLL 缺少 .reloc 或导出目录");
        }
        // UpdateResourceW 写入了资源节。
        bool has_resource_section = false;
        const std::size_t section_count = load16(pe + 6);
        const std::size_t section_table = optional + load16(pe + 20);
        for (std::size_t i = 0; i < section_count; ++i) {
            const std::size_t entry = section_table + i * 40;
            if (entry + 8 > data.size()) break;
            if (std::memcmp(data.data() + entry, ".rsrc", 5) == 0) {
                has_resource_section = true;
            }
        }
        if (!has_resource_section) {
            cleanup();
            return fail("b82: 独立 DLL 没有 .rsrc 资源节");
        }
    }
    // 默认动态 / --static 通路仍可用且与独立产物不同（具体 sha 基线由
    // b80_dll_dynamic_e2e 覆盖）。
    {
        const std::string dynamic_path =
            common::path_join(directory, "b82_dynamic.dll");
        auto dynamic = run_cli({"exe", project, dynamic_path});
        if (dynamic.code != 0 ||
            dynamic.out.find("dll=dynamic exports=4") ==
                std::string::npos) {
            cleanup();
            return fail("b82: 默认动态 DLL 编译失败 code=" +
                        std::to_string(dynamic.code) + " err=" +
                        dynamic.err);
        }
        const std::string static_path =
            common::path_join(directory, "b82_static.dll");
        auto static_build =
            run_cli({"exe", "--static", project, static_path});
        if (static_build.code != 0 ||
            static_build.out.find("dll=on exports=4") ==
                std::string::npos) {
            cleanup();
            return fail("b82: --static DLL 编译失败 code=" +
                        std::to_string(static_build.code) + " err=" +
                        static_build.err);
        }
    }

    B81Asset krnln_asset;
    if (auto status = b81_library_asset("krnln", krnln_asset);
        !status.ok()) {
        cleanup();
        return status;
    }

    std::string gxx;
    if (const char* env = std::getenv("ECXX_GXX");
        env != nullptr && *env != '\0' && common::path_exists(env)) {
        gxx = env;
    }
    if (gxx.empty() &&
        common::path_exists("D:\\soft\\mingw32\\bin\\g++.exe")) {
        gxx = "D:\\soft\\mingw32\\bin\\g++.exe";
    }
    if (gxx.empty()) {
        cleanup();
        return {};
    }
    const auto c_literal = [](const std::string& text) {
        std::string out;
        for (const char ch : text) {
            if (ch == '\\' || ch == '"') out.push_back('\\');
            out.push_back(ch);
        }
        return out;
    };
    const auto build_consumer = [&](const std::string& name,
                                    const std::string& dll,
                                    std::string& exe_path) -> Status {
        const std::string source_path =
            common::path_join(directory, name + ".c");
        exe_path = common::path_join(directory, name + ".exe");
        const std::string source =
            "#include <windows.h>\n"
            "#include <stdio.h>\n"
            "#include <string.h>\n"
            "typedef int (__stdcall *add_fn)(int,int);\n"
            "typedef char* (__stdcall *cat_fn)(const char*,const char*);\n"
            "typedef float (__stdcall *f_fn)(const char*);\n"
            "typedef unsigned long long (__stdcall *d_fn)(const char*);\n"
            "static const char* kDll = \"" +
            c_literal(dll) +
            "\";\n"
            "static const char* kMarker = \"" +
            c_literal(init_path) +
            "\";\n"
            "static int exists(const char* p){HANDLE h=CreateFileA(p,0,"
            "FILE_SHARE_READ,0,OPEN_EXISTING,0,0);if(h==INVALID_HANDLE_"
            "VALUE)return 0;CloseHandle(h);return 1;}\n"
            "int main(void){\n"
            "  setvbuf(stdout,NULL,_IONBF,0);\n"
            "  int fails=0;\n"
            "  char dir[MAX_PATH],lib[MAX_PATH];\n"
            "  GetTempPathA(MAX_PATH,dir);\n"
            "  snprintf(lib,sizeof(lib),\"%sE_N60005\\\\krnln.fnr\",dir);\n"
            "  printf(\"PRE init=%d krnln=%d file=%d\\n\",exists(kMarker),"
            "GetModuleHandleA(\"krnln.fnr\")!=0,exists(lib));\n"
            "  HMODULE h=LoadLibraryA(kDll);\n"
            "  if(!h){printf(\"LOADFAIL %lu\\n\",GetLastError());"
            "return 3;}\n"
            "  printf(\"LOAD init=%d krnln=%d file=%d\\n\",exists(kMarker),"
            "GetModuleHandleA(\"krnln.fnr\")!=0,exists(lib));\n"
            "  add_fn add=(add_fn)GetProcAddress(h,\"add\");\n"
            "  cat_fn cat=(cat_fn)GetProcAddress(h,\"cat\");\n"
            "  f_fn fret=(f_fn)GetProcAddress(h,\"fret\");\n"
            "  d_fn dret=(d_fn)GetProcAddress(h,\"dret\");\n"
            "  if(!add||!cat||!fret||!dret){printf(\"GPAFAIL\\n\");"
            "return 4;}\n"
            "  int r=add(11,31);\n"
            "  printf(\"ADD r=%d init=%d krnln=%d file=%d\\n\",r,"
            "exists(kMarker),GetModuleHandleA(\"krnln.fnr\")!=0,"
            "exists(lib));\n"
            "  if(r!=42)++fails;\n"
            "  char* t=cat(\"abc\",\"def\");\n"
            "  printf(\"CAT %s\\n\",t?t:\"(null)\");\n"
            "  if(!t||strcmp(t,\"abcdef\")!=0)++fails;\n"
            "  float fv=fret(\"x\");\n"
            "  printf(\"FRET %g\\n\",(double)fv);\n"
            "  if(fv!=1.5f)++fails;\n"
            "  unsigned long long bits=dret(\"x\");\n"
            "  double dv; memcpy(&dv,&bits,8);\n"
            "  printf(\"DRET %g\\n\",dv);\n"
            "  if(dv!=1234.5)++fails;\n"
            "  FreeLibrary(h);\n"
            "  printf(\"FREE1 krnln=%d\\n\","
            "GetModuleHandleA(\"krnln.fnr\")!=0);\n"
            "  if(GetModuleHandleA(\"krnln.fnr\")!=0)++fails;\n"
            "  h=LoadLibraryA(kDll);\n"
            "  add=(add_fn)GetProcAddress(h,\"add\");\n"
            "  int r2=add?add(2,3):-1;\n"
            "  FreeLibrary(h);\n"
            "  printf(\"ROUND2 r=%d krnln=%d\\n\",r2,"
            "GetModuleHandleA(\"krnln.fnr\")!=0);\n"
            "  if(r2!=5||GetModuleHandleA(\"krnln.fnr\")!=0)++fails;\n"
            "  printf(\"fails=%d\\n\",fails);\n"
            "  return fails?5:0;\n"
            "}\n";
        if (auto status = w19_write_file(source_path, source);
            !status.ok()) {
            return status;
        }
        int code = -1;
        std::string output;
        if (auto status = run_process_capture(
                gxx,
                {"-m32", "-O2", "-static", "-static-libgcc", "-o",
                 exe_path, source_path},
                code, output);
            !status.ok()) {
            return status;
        }
        if (code != 0) return fail("b82: 消费者编译失败: " + output);
        return {};
    };

    std::string consumer_exe;
    if (auto status =
            build_consumer("consumer", dll_path, consumer_exe);
        !status.ok()) {
        cleanup();
        return status;
    }
    // 干净 TEMP：只 LoadLibrary 不产生目录/不加载 krnln；首次导出调用才解包。
    const std::string clean_temp =
        common::path_join(directory, "temp_clean");
    {
        auto wide = common::utf8_to_wide(clean_temp);
        if (!wide.ok()) {
            cleanup();
            return wide.status();
        }
        CreateDirectoryW(wide.value().c_str(), nullptr);
    }
    {
        int code = 1;
        std::string output;
        B81TempScope scope(clean_temp);
        if (auto status = b81_run(consumer_exe,
                                  common::path_join(directory, "b82-run1.out"),
                                  30000, "b82 run1", code, output);
            !status.ok()) {
            cleanup();
            return status;
        }
        static constexpr const char* kExpect[] = {
            "PRE init=0 krnln=0 file=0",
            "LOAD init=0 krnln=0 file=0",
            "ADD r=42 init=1 krnln=1 file=1",
            "CAT abcdef",
            "FRET 1.5",
            "DRET 1234.5",
            "FREE1 krnln=0",
            "ROUND2 r=5 krnln=0",
            "fails=0"};
        for (const char* item : kExpect) {
            if (output.find(item) == std::string::npos) {
                cleanup();
                return fail("b82: 消费者输出缺少 " + std::string(item) +
                            " out=" + w18_escape(output));
            }
        }
        if (code != 0) {
            cleanup();
            return fail("b82: 消费者 rc=" + std::to_string(code) +
                        " out=" + w18_escape(output));
        }
    }
    if (auto status = b81_expect_files(
            common::path_join(clean_temp, "E_N60005"), {krnln_asset},
            "b82 run1");
        !status.ok()) {
        cleanup();
        return status;
    }
    // 篡改已解包文件后重跑：每次重写恢复 SHA（ECL `-d` 语义）。
    {
        const std::string lib =
            common::path_join(clean_temp,
                              common::path_join("E_N60005", "krnln.fnr"));
        if (auto status = w19_write_file(lib, "bad"); !status.ok()) {
            cleanup();
            return status;
        }
        int code = 1;
        std::string output;
        B81TempScope scope(clean_temp);
        if (auto status = b81_run(consumer_exe,
                                  common::path_join(directory, "b82-run2.out"),
                                  30000, "b82 run2", code, output);
            !status.ok()) {
            cleanup();
            return status;
        }
        if (code != 0 ||
            output.find("ADD r=42") == std::string::npos ||
            output.find("fails=0") == std::string::npos) {
            cleanup();
            return fail("b82: 篡改后重跑失败 rc=" + std::to_string(code) +
                        " out=" + w18_escape(output));
        }
    }
    if (auto status = b81_expect_files(
            common::path_join(clean_temp, "E_N60005"), {krnln_asset},
            "b82 tamper");
        !status.ok()) {
        cleanup();
        return status;
    }

    // 2026-12-05：`--debug-build` 统一生成 exe；DLL 工程 debug 不再产出
    // DLL，因此原“独立 debug DLL 失败路径”用例改为断言 exe 产物语义。
    {
        const std::string debug_exe =
            common::path_join(directory, "b82_ind_debug.exe");
        auto debug_build = run_cli(
            {"exe", "--independent", "--debug-build", project, debug_exe});
        if (debug_build.code != 0 ||
            !common::path_exists(debug_exe) ||
            debug_build.out.find("dll=") != std::string::npos ||
            debug_build.out.find("subsystem=console") ==
                std::string::npos) {
            cleanup();
            return fail("b82: --debug-build 应产出 CUI exe, code=" +
                        std::to_string(debug_build.code) +
                        " out=" + debug_build.out +
                        " err=" + debug_build.err);
        }
    }

    // 外部样本：test2/dll.e 的 --independent 产物可编译（无 ECL 黄金）。
    const std::string sample =
        test2_external_sample_path("dll.e");
    if (common::path_exists(sample)) {
        const std::string output_path =
            common::path_join(directory, "dll_ind_sample.dll");
        auto sample_build =
            run_cli({"exe", "--independent", sample, output_path});
        if (sample_build.code != 0 ||
            // B101d：test2/dll.e 现含 add/quit 两个公开方法（用户新增
            // `结束()` 探针），导出计数为 2。
            sample_build.out.find("dll=independent exports=2") ==
                std::string::npos ||
            sample_build.out.find("embedded=ecxx_fne_krnln_") ==
                std::string::npos) {
            cleanup();
            return fail("b82: test2/dll.e --independent 失败 code=" +
                        std::to_string(sample_build.code) + " err=" +
                        sample_build.err);
        }
    }

    cleanup();
    return {};
}

// 批 104：进程退出（不 FreeLibrary）路径。C 消费者 LoadLibrary → 调用
// 导出 add(2,3)==5 → 直接 return 0；ExitProcess 触发 DllMain detach 且
// lpReserved != 0。B98 已让导出返回槽 cleanup 在该分支跳过（loader.cpp
// DllMain detach `[ebp+0x10]` 判据）；本用例复验随后的 notify/FreeLibrary
// 不再 AV（rc=0），覆盖默认动态与 --independent 两种产物。full-only：
// 编译并运行 C 消费者（8s 进程守卫，非模态错误接管）。
Status test_b104_dll_process_exit_e2e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b104: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };

    const std::string config =
        "{\n"
        "    \"程序类型\": 2,\n"
        "    \"名称\": \"b104_dll\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string project = common::path_join(directory, "proj");
    Status status = w19_write_file(
        common::path_join(project, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(
                project,
                common::path_join("代码", "程序集1.static.e.txt")),
            ".版本 2\n"
            ".支持库 krnln\n"
            "\n"
            ".程序集 程序集1\n"
            "\n"
            ".子程序 _启动子程序, 整数型, , \n"
            "    返回 (0)\n"
            "\n"
            ".子程序 add, 整数型, 公开\n"
            ".参数 a, 整数型\n"
            ".参数 b, 整数型\n"
            "    返回 (a ＋ b)\n");
    }
    if (!status.ok()) {
        cleanup();
        return status;
    }

    // 两种产物：默认动态（LinkImage + loader DLL）与独立（内嵌资产）。
    const std::string dynamic_dll =
        common::path_join(directory, "b104_dynamic.dll");
    auto dynamic_build = run_cli({"exe", project, dynamic_dll});
    if (dynamic_build.code != 0 ||
        dynamic_build.out.find("dll=dynamic exports=1") ==
            std::string::npos) {
        cleanup();
        return fail("b104: 默认动态 DLL 编译失败 code=" +
                    std::to_string(dynamic_build.code) + " out=" +
                    dynamic_build.out + " err=" + dynamic_build.err);
    }
    const std::string independent_dll =
        common::path_join(directory, "b104_independent.dll");
    auto independent_build =
        run_cli({"exe", "--independent", project, independent_dll});
    if (independent_build.code != 0 ||
        independent_build.out.find("dll=independent exports=1") ==
            std::string::npos) {
        cleanup();
        return fail("b104: 独立 DLL 编译失败 code=" +
                    std::to_string(independent_build.code) + " out=" +
                    independent_build.out + " err=" +
                    independent_build.err);
    }

    std::string gxx;
    if (const char* env = std::getenv("ECXX_GXX");
        env != nullptr && *env != '\0' && common::path_exists(env)) {
        gxx = env;
    }
    if (gxx.empty() &&
        common::path_exists("D:\\soft\\mingw32\\bin\\g++.exe")) {
        gxx = "D:\\soft\\mingw32\\bin\\g++.exe";
    }
    if (gxx.empty()) {
        cleanup();
        return fail("b104: 找不到 i686 g++（ECXX_GXX）");
    }
    const auto c_literal = [](const std::string& text) {
        std::string out;
        for (const char ch : text) {
            if (ch == '\\' || ch == '"') out.push_back('\\');
            out.push_back(ch);
        }
        return out;
    };
    const auto build_consumer = [&](const std::string& name,
                                    const std::string& dll,
                                    std::string& exe_path) -> Status {
        const std::string source_path =
            common::path_join(directory, name + ".c");
        exe_path = common::path_join(directory, name + ".exe");
        const std::string source =
            "#include <windows.h>\n"
            "#include <stdio.h>\n"
            "static LONG WINAPI quiet(EXCEPTION_POINTERS* p){\n"
            "  (void)p; return EXCEPTION_EXECUTE_HANDLER; }\n"
            "int main(void){\n"
            "  SetErrorMode(0x8003);\n"
            "  SetUnhandledExceptionFilter(quiet);\n"
            "  const char* kDll=\"" +
            c_literal(dll) +
            "\";\n"
            "  HMODULE h=LoadLibraryA(kDll);\n"
            "  if(!h){printf(\"LOAD_FAIL %lu\\n\","
            "(unsigned long)GetLastError());return 2;}\n"
            "  printf(\"LOADED\\n\");fflush(stdout);\n"
            "  typedef int (*add_fn)(int,int);\n"
            "  add_fn add=(add_fn)(void*)GetProcAddress(h,\"add\");\n"
            "  if(!add){printf(\"NO_ADD\\n\");return 3;}\n"
            "  int r=add(2,3);\n"
            "  printf(\"ADD %d\\n\",r);fflush(stdout);\n"
            "  if(r!=5)return 4;\n"
            "  /* 不调用 FreeLibrary：return 0 后 ExitProcess→\n"
            "     DllMain(detach, lpReserved!=0)。 */\n"
            "  printf(\"RETURNING\\n\");fflush(stdout);\n"
            "  return 0;\n"
            "}\n";
        if (auto write = w19_write_file(source_path, source);
            !write.ok()) {
            return write;
        }
        int code = -1;
        std::string output;
        if (auto run = run_process_capture(
                gxx,
                {"-m32", "-O2", "-static", "-static-libgcc", "-o",
                 exe_path, source_path},
                code, output);
            !run.ok()) {
            return run;
        }
        if (code != 0) {
            return fail("b104: 消费者 " + name + " 编译失败: " + output);
        }
        return {};
    };

    // 默认动态：直接跑。
    std::string dynamic_consumer;
    if (auto s = build_consumer("b104_dyn_consumer", dynamic_dll,
                                dynamic_consumer);
        !s.ok()) {
        cleanup();
        return s;
    }
    {
        int code = 1;
        std::string output;
        if (auto s = b81_run(dynamic_consumer,
                             common::path_join(directory, "b104-dyn.out"),
                             8000, "b104 dynamic process exit", code,
                             output);
            !s.ok()) {
            cleanup();
            return s;
        }
        if (code != 0 || output.find("LOADED") == std::string::npos ||
            output.find("ADD 5") == std::string::npos ||
            output.find("RETURNING") == std::string::npos) {
            cleanup();
            return fail(
                "b104: 默认动态 DLL 进程退出失败 rc=" +
                std::to_string(code) + " out=" + w18_escape(output) +
                "（应为 DllMain detach 不 AV、rc=0）");
        }
    }

    // 独立：干净 TEMP 触发惰性解包；退出时同样不 FreeLibrary。
    std::string independent_consumer;
    if (auto s = build_consumer("b104_indep_consumer", independent_dll,
                                independent_consumer);
        !s.ok()) {
        cleanup();
        return s;
    }
    {
        const std::string clean_temp =
            common::path_join(directory, "temp_clean");
        auto wide = common::utf8_to_wide(clean_temp);
        if (!wide.ok()) {
            cleanup();
            return wide.status();
        }
        CreateDirectoryW(wide.value().c_str(), nullptr);
        int code = 1;
        std::string output;
        B81TempScope scope(clean_temp);
        if (auto s = b81_run(
                independent_consumer,
                common::path_join(directory, "b104-indep.out"), 8000,
                "b104 independent process exit", code, output);
            !s.ok()) {
            cleanup();
            return s;
        }
        if (code != 0 || output.find("LOADED") == std::string::npos ||
            output.find("ADD 5") == std::string::npos ||
            output.find("RETURNING") == std::string::npos) {
            cleanup();
            return fail(
                "b104: 独立 DLL 进程退出失败 rc=" +
                std::to_string(code) + " out=" + w18_escape(output) +
                "（应为 DllMain detach 不 AV、rc=0）");
        }
    }

    cleanup();
    return {};
}

// 批 104（T5）：动态/独立 DLL 的全局生命周期。DLL 含全局类 `全局对象`
// （_初始化 写 n=123，_销毁 写标记文件并输出 DTOR）。ECL 语义：
//   * 首次导出调用返回时不得内联析构全局；
//   * FreeLibrary（loader DllMain detach，lpReserved=0）执行 cleanup 片段，
//     析构恰好一次；
//   * 不 FreeLibrary 直接 return 0：krnln 退出回调执行 cleanup（进程终止
//     前），同样恰好一次且不得 AV。
// 两种产物：默认动态 DLL 与 --independent DLL（干净 TEMP 惰性解包）。
// full-only：编译并运行 C 消费者（8s 进程守卫，非模态错误接管）。
Status test_b104c_dll_global_cleanup_e2e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b104c: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };

    const std::string project = common::path_join(directory, "proj");
    const std::string config =
        "{\n"
        "    \"程序类型\": 2,\n"
        "    \"名称\": \"b104c_dll\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string marker_path =
        common::path_join(directory, "b104c-dtor.txt");
    std::string marker_literal;
    for (const char ch : marker_path) {
        marker_literal.push_back(ch);
        if (ch == '\\') marker_literal.push_back('\\');
    }
    Status status = w19_write_file(
        common::path_join(project, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(project, "全局变量.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            "\n"
            ".全局变量 全局对象, 元素\n");
    }
    if (status.ok()) {
        // `_销毁` 同时写标记文件（进程外可观察）和标准输出（可计数）。
        status = w19_write_file(
            common::path_join(project, common::path_join(
                                            "代码", "元素.class.e.txt")),
            ".版本 2\n"
            ".支持库 krnln\n"
            "\n"
            ".程序集 元素\n"
            "\n"
            ".程序集变量 n, 整数型\n"
            "\n"
            ".子程序 _初始化, , , 构造\n"
            "    n ＝ 123\n"
            "\n"
            ".子程序 _销毁, , , 析构\n"
            "    标准输出 (, \"DTOR\" ＋ 字符 (10))\n"
            "    写到文件 (\"" +
                marker_literal +
                "\", 到字节集 (\"D\"))\n"
                "\n"
                ".子程序 取值, 整数型, 公开\n"
                "    返回 (n)\n");
    }
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(
                project,
                common::path_join("代码", "程序集1.static.e.txt")),
            ".版本 2\n"
            ".支持库 krnln\n"
            "\n"
            ".程序集 程序集1\n"
            "\n"
            ".子程序 _启动子程序, 整数型, , \n"
            "    返回 (0)\n"
            "\n"
            ".子程序 probe, 整数型, 公开\n"
            "    返回 (全局对象.取值 ())\n"
            "\n"
            ".子程序 probe_text, 文本型, 公开\n"
            "    返回 (到文本 (全局对象.取值 ()))\n");
    }
    if (!status.ok()) {
        cleanup();
        return status;
    }

    const std::string dynamic_dll =
        common::path_join(directory, "b104c_dynamic.dll");
    auto dynamic_build = run_cli({"exe", project, dynamic_dll});
    if (dynamic_build.code != 0 ||
        dynamic_build.out.find("dll=dynamic exports=2") ==
            std::string::npos) {
        cleanup();
        return fail("b104c: 默认动态 DLL 编译失败 code=" +
                    std::to_string(dynamic_build.code) + " out=" +
                    dynamic_build.out + " err=" + dynamic_build.err);
    }
    const std::string independent_dll =
        common::path_join(directory, "b104c_independent.dll");
    auto independent_build =
        run_cli({"exe", "--independent", project, independent_dll});
    if (independent_build.code != 0 ||
        independent_build.out.find("dll=independent exports=2") ==
            std::string::npos) {
        cleanup();
        return fail("b104c: 独立 DLL 编译失败 code=" +
                    std::to_string(independent_build.code) + " out=" +
                    independent_build.out + " err=" +
                    independent_build.err);
    }

    std::string gxx;
    if (const char* env = std::getenv("ECXX_GXX");
        env != nullptr && *env != '\0' && common::path_exists(env)) {
        gxx = env;
    }
    if (gxx.empty() &&
        common::path_exists("D:\\soft\\mingw32\\bin\\g++.exe")) {
        gxx = "D:\\soft\\mingw32\\bin\\g++.exe";
    }
    if (gxx.empty()) {
        cleanup();
        return fail("b104c: 找不到 i686 g++（ECXX_GXX）");
    }
    const auto c_literal = [](const std::string& text) {
        std::string out;
        for (const char ch : text) {
            if (ch == '\\' || ch == '"') out.push_back('\\');
            out.push_back(ch);
        }
        return out;
    };
    const auto build_consumer = [&](const std::string& name,
                                    const std::string& dll, bool free_mode,
                                    std::string& exe_path) -> Status {
        const std::string source_path =
            common::path_join(directory, name + ".c");
        exe_path = common::path_join(directory, name + ".exe");
        const std::string source =
            "#include <windows.h>\n"
            "#include <stdio.h>\n"
            "#include <string.h>\n"
            "#ifndef FREE_MODE\n"
            "#define FREE_MODE 1\n"
            "#endif\n"
            "typedef int (__stdcall *probe_fn)(void);\n"
            "typedef char* (__stdcall *text_fn)(void);\n"
            "static int exists(const char* p){HANDLE h=CreateFileA(p,0,"
            "FILE_SHARE_READ,0,OPEN_EXISTING,0,0);if(h==INVALID_HANDLE_"
            "VALUE)return 0;CloseHandle(h);return 1;}\n"
            "int main(void){\n"
            "  const char* kDll=\"" +
            c_literal(dll) +
            "\";\n"
            "  const char* kMarker=\"" +
            c_literal(marker_path) +
            "\";\n"
            "  int fails=0;\n"
            "  setvbuf(stdout,NULL,_IONBF,0);\n"
            "  DeleteFileA(kMarker);\n"
            "  HMODULE h=LoadLibraryA(kDll);\n"
            "  if(!h){printf(\"LOADFAIL %lu\\n\","
            "(unsigned long)GetLastError());return 3;}\n"
            "  probe_fn probe=(probe_fn)(void*)GetProcAddress(h,"
            "\"probe\");\n"
            "  if(!probe){printf(\"GPAFAIL\\n\");return 4;}\n"
            "  text_fn probe_text=(text_fn)(void*)GetProcAddress(h,"
            "\"probe_text\");\n"
            "  char* t=probe_text?probe_text():0;\n"
            "  printf(\"TEXT %s\\n\",t?t:\"(null)\");\n"
            "  if(!t||strcmp(t,\"123\")!=0)++fails;\n"
            "  int r=probe();\n"
            "  int m=exists(kMarker);\n"
            "  printf(\"CALL r=%d marker=%d\\n\",r,m);\n"
            "  if(r!=123)++fails;\n"
            "  if(m){printf(\"EARLY_DTOR\\n\");++fails;}\n"
            "#if FREE_MODE\n"
            "  FreeLibrary(h);\n"
            "  printf(\"FREE marker=%d\\n\",exists(kMarker));\n"
            "  if(!exists(kMarker)){printf(\"NO_DTOR\\n\");++fails;}\n"
            "#else\n"
            "  printf(\"NOFREE marker=%d\\n\",exists(kMarker));\n"
            "  if(exists(kMarker))++fails;\n"
            "#endif\n"
            "  printf(\"END\\n\");\n"
            "  return fails?5:0;\n"
            "}\n";
        if (auto write = w19_write_file(source_path, source);
            !write.ok()) {
            return write;
        }
        int code = -1;
        std::string output;
        if (auto run = run_process_capture(
                gxx,
                {"-m32", "-O2", "-static", "-static-libgcc",
                 free_mode ? "-DFREE_MODE=1" : "-DFREE_MODE=0", "-o",
                 exe_path, source_path},
                code, output);
            !run.ok()) {
            return run;
        }
        if (code != 0) {
            return fail("b104c: 消费者 " + name + " 编译失败: " + output);
        }
        return {};
    };
    const auto count_occurrences = [](const std::string& text,
                                      const std::string& needle) {
        std::size_t count = 0;
        for (std::size_t at = text.find(needle); at != std::string::npos;
             at = text.find(needle, at + needle.size())) {
            ++count;
        }
        return count;
    };
    const auto run_case = [&](const std::string& label,
                              const std::string& dll, bool free_mode,
                              const std::string& temp_dir) -> Status {
        std::string consumer;
        if (auto s = build_consumer(label, dll, free_mode, consumer);
            !s.ok()) {
            return s;
        }
        int code = 1;
        std::string output;
        auto wide = common::utf8_to_wide(temp_dir);
        if (!wide.ok()) return wide.status();
        CreateDirectoryW(wide.value().c_str(), nullptr);
        B81TempScope scope(temp_dir);
        if (auto s = b81_run(
                consumer,
                common::path_join(directory, label + ".out"), 8000,
                "b104c " + label, code, output);
            !s.ok()) {
            return s;
        }
        if (code != 0 ||
            output.find("TEXT 123") == std::string::npos ||
            output.find("CALL r=123 marker=0") == std::string::npos ||
            output.find(free_mode ? "FREE marker=1"
                                  : "NOFREE marker=0") ==
                std::string::npos ||
            output.find("EARLY_DTOR") != std::string::npos ||
            output.find("NO_DTOR") != std::string::npos ||
            count_occurrences(output, "DTOR") != 1 ||
            !common::path_exists(marker_path)) {
            return fail("b104c: " + label +
                        " 生命周期不符 rc=" + std::to_string(code) +
                        " out=" + w18_escape(output));
        }
        return {};
    };

    if (auto s = run_case("b104c_dyn_free", dynamic_dll, true,
                          common::path_join(directory, "temp_dyn_free"));
        !s.ok()) {
        cleanup();
        return s;
    }
    if (auto s = run_case("b104c_dyn_nofree", dynamic_dll, false,
                          common::path_join(directory, "temp_dyn_nofree"));
        !s.ok()) {
        cleanup();
        return s;
    }
    if (auto s = run_case("b104c_ind_free", independent_dll, true,
                          common::path_join(directory, "temp_ind_free"));
        !s.ok()) {
        cleanup();
        return s;
    }
    if (auto s = run_case("b104c_ind_nofree", independent_dll, false,
                          common::path_join(directory, "temp_ind_nofree"));
        !s.ok()) {
        cleanup();
        return s;
    }

    cleanup();
    return {};
}

// 批 81（C81-1b）：`exe --independent` 窗口工程 = LinkImage + loader exe。
// 验证 test5（无关闭确认）与 test1（`_可否被关闭` 弹 是否钮）：
//   * 产物为 GUI 子系统（subsystem=windows）；
//   * 启动后出现 WTWindow；
//   * WM_CLOSE（必要时按 IDYES 关闭确认框）后 4s 内 exit 0。
Status test_b81b_independent_window_e2e() {
    const std::string root = w13b_repo_root();
    if (root.empty()) return {};
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b81b: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };

    struct Case {
        const char* path;
        const char* label;
    };
    const Case cases[] = {
        {"tests/fixtures/w26b2/test5", "test5"},
        {"tests/fixtures/w26b2/test1", "test1"},
    };
    for (const Case& item : cases) {
        const std::string project = common::path_join(root, item.path);
        if (!common::path_exists(project)) {
            cleanup();
            return fail(std::string("b81b: 缺少 fixture ") + item.path);
        }
        const std::string exe_path = common::path_join(
            directory, std::string("b81b_") + item.label + ".exe");
        const CliResult built =
            run_cli({"exe", "--independent", project, exe_path});
        if (built.code != 0 ||
            built.out.find("subsystem=windows") == std::string::npos ||
            built.out.find("exe: outlibdir=") == std::string::npos) {
            cleanup();
            return fail(std::string("b81b ") + item.label +
                        ": 编译失败 code=" + std::to_string(built.code) +
                        " out=" + built.out + " err=" + built.err);
        }
        W24ProcessGuard guard;
        if (!w24_start_process(exe_path, guard.process)) {
            cleanup();
            return fail(std::string("b81b ") + item.label +
                        ": CreateProcess failed");
        }
        guard.hwnd = w24_find_main_window(guard.process.dwProcessId, 60, 100);
        if (guard.hwnd == nullptr) {
            cleanup();
            return fail(std::string("b81b ") + item.label +
                        ": 未出现可见 WTWindow");
        }
        // test1 的 `_可否被关闭` 会弹是否钮确认框；用异步 WM_CLOSE 后
        // 循环关闭 #32770（IDYES），避免同步 SendMessage 被模态框阻塞。
        PostMessageA(guard.hwnd, WM_CLOSE, 0, 0);
        bool exited = false;
        DWORD exit_code = 1;
        constexpr DWORD kBudgetMs = 4000;
        for (DWORD waited = 0; waited < kBudgetMs; waited += 50) {
            W24a2DialogSearch dialogs;
            dialogs.pid = guard.process.dwProcessId;
            EnumWindows(&w24a2_enum_dialog_proc,
                        reinterpret_cast<LPARAM>(&dialogs));
            if (WaitForSingleObject(guard.process.hProcess, 50) ==
                WAIT_OBJECT_0) {
                exited = true;
                GetExitCodeProcess(guard.process.hProcess, &exit_code);
                break;
            }
        }
        if (!exited) {
            cleanup();
            return fail(std::string("b81b ") + item.label +
                        ": WM_CLOSE 后 4s 未退出");
        }
        if (exit_code != 0) {
            cleanup();
            return fail(std::string("b81b ") + item.label +
                        ": exit=" + std::to_string(exit_code));
        }
    }
    cleanup();
    return {};
}

// ---------- 批 82（C82-3）：显式启动 + 无 `载入` 按 ECL 不建窗 ----------

namespace {

// 递归复制 UTF-8 路径目录（测试里用于派生“无载入”工程副本）。
bool b82_loadwin_copy_tree(const std::string& from, const std::string& to) {
    auto wide_from = common::utf8_to_wide(from);
    auto wide_to = common::utf8_to_wide(to);
    if (!wide_from.ok() || !wide_to.ok()) return false;
    std::error_code error;
    std::filesystem::copy(
        std::filesystem::path(wide_from.value()),
        std::filesystem::path(wide_to.value()),
        std::filesystem::copy_options::recursive |
            std::filesystem::copy_options::overwrite_existing,
        error);
    return !error;
}

// 删掉 test5 启动方法中的 `载入 (窗口1, , 真)` 整行，保留显式 `_启动子程序`。
Status b82_loadwin_strip_load(const std::string& project) {
    const std::string path = common::path_join(
        common::path_join(project, "代码"), "程序集9.static.e.txt");
    auto bytes = common::read_all(path);
    if (!bytes.ok()) return bytes.status();
    std::string text(bytes.value().begin(), bytes.value().end());
    const std::string needle = "载入 (窗口1, , 真)";
    const std::size_t at = text.find(needle);
    if (at == std::string::npos) {
        return fail("b82_loadwin_e2e: 启动方法缺少 `载入 (窗口1, , 真)`");
    }
    std::size_t line_begin = text.rfind('\n', at);
    line_begin = line_begin == std::string::npos ? 0 : line_begin + 1;
    std::size_t line_end = text.find('\n', at);
    line_end = line_end == std::string::npos ? text.size() : line_end + 1;
    text.erase(line_begin, line_end - line_begin);
    return w19_write_file(path, text);
}

// 编译 `exe --independent` → 启动后应有可见 WTWindow → WM_CLOSE 后 4s
// 内 exit 0。所有进程都由 W24ProcessGuard（析构 kill）兜底。
Status b82_loadwin_run_closed(const std::string& project,
                              const std::string& label,
                              const std::string& directory) {
    const std::string exe_path = common::path_join(directory, label + ".exe");
    const CliResult built =
        run_cli({"exe", "--independent", project, exe_path});
    if (built.code != 0 ||
        built.out.find("subsystem=windows") == std::string::npos ||
        built.out.find("exe: outlibdir=") == std::string::npos) {
        return fail("b82_loadwin " + label +
                    ": 编译失败 code=" + std::to_string(built.code) +
                    " out=" + built.out + " err=" + built.err);
    }
    W24ProcessGuard guard;
    if (!w24_start_process(exe_path, guard.process)) {
        return fail("b82_loadwin " + label + ": CreateProcess failed");
    }
    guard.hwnd = w24_find_main_window(guard.process.dwProcessId, 60, 100);
    if (guard.hwnd == nullptr) {
        return fail("b82_loadwin " + label + ": 未出现可见 WTWindow");
    }
    PostMessageA(guard.hwnd, WM_CLOSE, 0, 0);
    bool exited = false;
    DWORD exit_code = 1;
    constexpr DWORD kBudgetMs = 4000;
    for (DWORD waited = 0; waited < kBudgetMs; waited += 50) {
        if (WaitForSingleObject(guard.process.hProcess, 50) ==
            WAIT_OBJECT_0) {
            exited = true;
            GetExitCodeProcess(guard.process.hProcess, &exit_code);
            break;
        }
    }
    if (!exited) {
        return fail("b82_loadwin " + label + ": WM_CLOSE 后 4s 未退出");
    }
    if (exit_code != 0) {
        return fail("b82_loadwin " + label +
                    ": exit=" + std::to_string(exit_code));
    }
    return {};
}

// 编译（默认 COFF 或 `--independent`）→ 运行：800ms 内不得出现可见
// WTWindow，进程在预算内 exit 0。黄金：ECL 显式 `_启动子程序` 且方法内
// 无 `载入` 时 0 窗口、立即 exit 0（b82-epk-loadwin-runtime.md §7.1）。
Status b82_loadwin_run_no_window(const std::string& project, bool independent,
                                 const std::string& label,
                                 const std::string& directory) {
    const std::string exe_path = common::path_join(directory, label + ".exe");
    const CliResult built =
        independent ? run_cli({"exe", "--independent", project, exe_path})
                    : run_cli({"exe", project, exe_path});
    if (built.code != 0 ||
        built.out.find("subsystem=windows") == std::string::npos) {
        return fail("b82_loadwin " + label +
                    ": 编译失败 code=" + std::to_string(built.code) +
                    " out=" + built.out + " err=" + built.err);
    }
    if (independent &&
        built.out.find("exe: outlibdir=") == std::string::npos) {
        return fail("b82_loadwin " + label +
                    ": 独立编译缺少 outlibdir: " + built.out);
    }
    W24ProcessGuard guard;
    if (!w24_start_process(exe_path, guard.process)) {
        return fail("b82_loadwin " + label + ": CreateProcess failed");
    }
    bool exited = false;
    DWORD exit_code = 1;
    // 800ms 窗口观察窗：期间出现任何可见 WTWindow 即失败。
    constexpr DWORD kWindowWatchMs = 800;
    constexpr DWORD kPollMs = 100;
    for (DWORD watched = 0; watched < kWindowWatchMs; watched += kPollMs) {
        W24a2WindowList list;
        list.pid = guard.process.dwProcessId;
        EnumWindows(&w24a2_enum_windows_proc,
                    reinterpret_cast<LPARAM>(&list));
        if (!list.windows.empty()) {
            return fail("b82_loadwin " + label +
                        ": 显式启动无载入不应出现 WTWindow");
        }
        if (WaitForSingleObject(guard.process.hProcess, kPollMs) ==
            WAIT_OBJECT_0) {
            exited = true;
            GetExitCodeProcess(guard.process.hProcess, &exit_code);
            break;
        }
    }
    // 观察窗末尾再检查一次（最后一次 Sleep 期间也可能建窗）。
    if (!exited) {
        W24a2WindowList list;
        list.pid = guard.process.dwProcessId;
        EnumWindows(&w24a2_enum_windows_proc,
                    reinterpret_cast<LPARAM>(&list));
        if (!list.windows.empty()) {
            return fail("b82_loadwin " + label +
                        ": 显式启动无载入不应出现 WTWindow");
        }
    }
    // 宽松预算：独立编译需要解包 krnln 到 TEMP，慢机首启可慢于 800ms。
    constexpr DWORD kBudgetMs = 4000;
    for (DWORD waited = 0; !exited && waited < kBudgetMs; waited += 50) {
        if (WaitForSingleObject(guard.process.hProcess, 50) ==
            WAIT_OBJECT_0) {
            exited = true;
            GetExitCodeProcess(guard.process.hProcess, &exit_code);
            break;
        }
    }
    if (!exited) {
        return fail("b82_loadwin " + label + ": 4s 内未退出（应无窗口立即退出）");
    }
    if (exit_code != 0) {
        return fail("b82_loadwin " + label +
                    ": exit=" + std::to_string(exit_code));
    }
    return {};
}

}  // namespace

// 批 82（C82-3，用户 2026-11-19 决策“按 ECL 的来”）：显式
// `_启动子程序` 且方法内无 `载入` 时，ECL 不自动建窗（0 窗口、exit 0）。
// ecxx 已删除三参 LoadWin 合成包装，默认与 `--independent` 两后端都只按
// 模板 `call 启动方法 → MMessageLoop → MExitProcess(0)` 执行。
// 回归：test5（显式启动 + 载入）与 r15-window-no-startup（合成启动）
// 的 `--independent` 窗口/关窗 exit 0 不变。
Status test_b82_loadwin_e2e() {
    const std::string root = w13b_repo_root();
    if (root.empty()) return {};
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b82_loadwin: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };

    const std::string fixture = common::path_join(
        root, "tests/fixtures/w26b2/test5");
    if (!common::path_exists(fixture)) {
        cleanup();
        return fail("b82_loadwin: 缺少 fixture tests/fixtures/w26b2/test5");
    }
    const std::string noload = common::path_join(directory, "test5_noload");
    if (!b82_loadwin_copy_tree(fixture, noload)) {
        cleanup();
        return fail("b82_loadwin: 复制 test5 失败");
    }
    if (auto status = b82_loadwin_strip_load(noload); !status.ok()) {
        cleanup();
        return status;
    }
    // 显式启动 + 无 `载入`：默认 COFF 与 `--independent` 都不得建窗，
    // 且进程应快速 exit 0（此前会常驻或模态载入建窗）。
    if (auto status = b82_loadwin_run_no_window(
            noload, false, "b82_loadwin_noload_default", directory);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (auto status = b82_loadwin_run_no_window(
            noload, true, "b82_loadwin_noload_independent", directory);
        !status.ok()) {
        cleanup();
        return status;
    }

    // 回归：含 `载入` 的显式启动。
    if (auto status =
            b82_loadwin_run_closed(fixture, "b82_loadwin_test5", directory);
        !status.ok()) {
        cleanup();
        return status;
    }
    // 回归：无显式启动（合成启动 MLoadBeginWin + MMessageLoop）。
    const std::string synthetic = common::path_join(
        root, "tests/fixtures/r15-window-no-startup");
    if (!common::path_exists(synthetic)) {
        cleanup();
        return fail("b82_loadwin: 缺少 fixture r15-window-no-startup");
    }
    if (auto status = b82_loadwin_run_closed(
            synthetic, "b82_loadwin_synthetic", directory);
        !status.ok()) {
        cleanup();
        return status;
    }

    cleanup();
    return {};
}

// ---------- 批 82（C82-1）：LinkImage EPK import / help+0x34 ----------

namespace {

// 独立 loader exe 把 LinkImage 放在 image_rva = 0x9000（ImageBase 0x400000）。
// 按 PE 节表把该 RVA 映射为文件偏移，返回映像起始到文件尾的字节。
Status b82_embedded_image(const std::string& exe,
                          std::vector<std::uint8_t>& image) {
    auto bytes = common::read_all(exe);
    if (!bytes.ok()) return bytes.status();
    const std::vector<std::uint8_t>& data = bytes.value();
    if (data.size() < 0x40) return fail("b82: exe 过小: " + exe);
    const auto u16 = [&data](std::size_t offset) -> std::uint32_t {
        return static_cast<std::uint32_t>(data[offset]) |
               (static_cast<std::uint32_t>(data[offset + 1]) << 8);
    };
    const auto u32 = [&data](std::size_t offset) -> std::uint32_t {
        return static_cast<std::uint32_t>(data[offset]) |
               (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
               (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
               (static_cast<std::uint32_t>(data[offset + 3]) << 24);
    };
    constexpr std::uint32_t kImageRva = 0x9000;
    const std::uint32_t pe = u32(0x3C);
    if (static_cast<std::uint64_t>(pe) + 24 > data.size()) {
        return fail("b82: PE 头越界: " + exe);
    }
    const std::uint32_t sections = u16(pe + 6);
    const std::uint32_t optional = u16(pe + 20);
    const std::size_t table = static_cast<std::size_t>(pe) + 24 + optional;
    for (std::uint32_t i = 0; i < sections; ++i) {
        const std::size_t section = table + i * 40u;
        if (section + 40 > data.size()) break;
        const std::uint32_t virtual_address = u32(section + 12);
        const std::uint32_t raw_size = u32(section + 16);
        const std::uint32_t raw_pointer = u32(section + 20);
        if (kImageRva < virtual_address ||
            kImageRva >= virtual_address + raw_size) {
            continue;
        }
        const std::size_t offset =
            raw_pointer + (kImageRva - virtual_address);
        if (offset >= data.size()) break;
        image.assign(data.begin() + static_cast<std::ptrdiff_t>(offset),
                     data.end());
        return {};
    }
    return fail("b82: 找不到 LinkImage 节 (RVA 0x9000): " + exe);
}

Status b82_check_import(const std::string& exe, std::size_t expected_sites,
                        std::size_t expected_keys,
                        const std::string& expected_key_prefix,
                        const std::string& label) {
    std::vector<std::uint8_t> image;
    if (auto status = b82_embedded_image(exe, image); !status.ok()) {
        return status;
    }
    auto parsed = codegen::parse_link_image(image);
    if (!parsed.ok()) {
        return fail(label + ": LinkImage 解析失败: " +
                    parsed.status().to_string());
    }
    const codegen::LinkImageSummary& summary = parsed.value();
    // 头 +0x34 原样透传 head0，不由 import 记录改写（R82-1b 实测）。
    if (summary.import_record == 0xFFFFFFFFu) {
        return fail(label + ": 缺少 import 记录");
    }
    if (summary.epk_import_sites.size() != expected_sites) {
        return fail(label + ": import 调用点数 " +
                    std::to_string(summary.epk_import_sites.size()) +
                    " != " + std::to_string(expected_sites));
    }
    if (summary.epk_import_keys.size() != expected_keys) {
        return fail(label + ": import 唯一键数 " +
                    std::to_string(summary.epk_import_keys.size()) +
                    " != " + std::to_string(expected_keys));
    }
    if (!expected_key_prefix.empty()) {
        if (summary.epk_import_keys.empty() ||
            summary.epk_import_keys.front().rfind(expected_key_prefix, 0) !=
                0) {
            return fail(label + ": 首个 import 键不以 " +
                        expected_key_prefix + " 开头");
        }
    }
    return {};
}

std::string b82_slashes(std::string text) {
    for (char& ch : text) {
        if (ch == '\\') ch = '/';
    }
    return text;
}

Status b82_write_consumer_project(const std::string& project,
                                  const std::string& declaration_path,
                                  const std::string& code) {
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b82cons\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": [\"" +
        b82_slashes(declaration_path) +
        "\"]\n"
        "}\n";
    if (auto status = w19_write_file(
            common::path_join(project, "配置.config.json"), config);
        !status.ok()) {
        return status;
    }
    return w19_write_file(
        common::path_join(
            project, common::path_join("代码", "程序集1.static.e.txt")),
        code);
}

const char* b82_types_module_code() {
    return
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 mInt, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        "    返回 (a)\n"
        ".子程序 mLong, 长整数型, 公开\n"
        ".参数 a, 长整数型\n"
        "    返回 (a)\n"
        ".子程序 mFlt, 小数型, 公开\n"
        ".参数 a, 小数型\n"
        "    返回 (a)\n"
        ".子程序 mDbl, 双精度小数型, 公开\n"
        ".参数 a, 双精度小数型\n"
        "    返回 (a)\n"
        ".子程序 mDate, 日期时间型, 公开\n"
        ".参数 a, 日期时间型\n"
        "    返回 (a)\n"
        ".子程序 mText, 文本型, 公开\n"
        ".参数 a, 文本型\n"
        "    返回 (a ＋ “!”)\n"
        ".子程序 mBin, 字节集, 公开\n"
        ".参数 a, 字节集\n"
        "    返回 (a)\n"
        ".子程序 mRef, 整数型, 公开\n"
        ".参数 a, 整数型, 参考\n"
        ".参数 b, 整数型, 参考\n"
        "    a ＝ a ＋ b\n"
        "    b ＝ 0\n"
        "    返回 (a)\n";
}

}  // namespace

Status test_b82_epk_import_e2e() {
    const std::string root = w16_repo_root();
    if (root.empty()) return fail("b82: 找不到仓库根目录");
    const std::string fixture_consumer = common::path_join(
        root, common::path_join(
                  "tests", common::path_join(
                               "fixtures", common::path_join(
                                               "epk-e0c", "consumer.e"))));
    const std::string fixture_module = common::path_join(
        root, common::path_join(
                  "tests", common::path_join(
                               "fixtures", common::path_join(
                                               "epk-e0c", "src"))));
    if (!common::path_exists(fixture_consumer) ||
        !common::path_exists(common::path_join(fixture_module, "mod"))) {
        return fail("b82: 缺少 fixtures/epk-e0c");
    }
    B81Asset krnln_asset;
    if (auto status = b81_library_asset("krnln", krnln_asset);
        !status.ok()) {
        return status;
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b82: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };

    // ---- 用例 1：fixture 消费者（真|5）+ TEMP 只解包 krnln ----
    {
        const std::string work =
            common::path_join(directory, "work1");
        const std::string epk_path =
            common::path_join(work, "c9fix.epk");
        const std::string exe_path =
            common::path_join(work, "consumer.exe");
        const CliResult built_epk = run_cli(
            {"epk", common::path_join(fixture_module, "mod"), epk_path});
        if (built_epk.code != 0) {
            cleanup();
            return fail("b82 epk: exit=" + std::to_string(built_epk.code) +
                        " err=" + built_epk.err);
        }
        auto consumer = common::read_all(fixture_consumer);
        if (!consumer.ok()) {
            cleanup();
            return consumer.status();
        }
        if (auto status = common::write_all(
                common::path_join(work, "consumer.e"), consumer.value());
            !status.ok()) {
            cleanup();
            return status;
        }
        auto declaration = common::read_all(
            common::path_join(work, "c9fix.ec"));
        if (!declaration.ok()) {
            cleanup();
            return declaration.status();
        }
        if (auto status = common::write_all(
                common::path_join(work, "c9fix.ec"),
                declaration.value());
            !status.ok()) {
            cleanup();
            return status;
        }
        const CliResult compiled =
            run_cli({"exe", "--independent",
                     common::path_join(work, "consumer.e"), exe_path});
        if (compiled.code != 0 ||
            compiled.out.find("exe: independent") == std::string::npos) {
            cleanup();
            return fail("b82 independent: exit=" +
                        std::to_string(compiled.code) + " out=" +
                        compiled.out + " err=" + compiled.err);
        }
        if (compiled.out.find("embedded=") == std::string::npos ||
            compiled.out.find("c9fix") != std::string::npos) {
            cleanup();
            return fail("b82 independent: EPK 不应进入内嵌资产: " +
                        compiled.out);
        }
        if (auto status =
                b82_check_import(exe_path, 1, 1, "C9FIX.c9add@", "b82 c9fix");
            !status.ok()) {
            cleanup();
            return status;
        }
        const std::string temp = common::path_join(directory, "temp1");
        {
            auto wide = common::utf8_to_wide(temp);
            if (!wide.ok()) {
                cleanup();
                return wide.status();
            }
            CreateDirectoryW(wide.value().c_str(), nullptr);
        }
        int code = 1;
        std::string output;
        {
            B81TempScope scope(temp);
            if (auto status =
                    b81_run(exe_path,
                            common::path_join(directory, "b82_run.out"),
                            30000, "b82 run", code, output);
                !status.ok()) {
                cleanup();
                return status;
            }
        }
        if (code != 0 || output != "\xD5\xE6|5") {
            cleanup();
            return fail("b82 run: rc=" + std::to_string(code) +
                        " stdout=" + w18_escape(output));
        }
        if (auto status = b81_expect_files(
                common::path_join(temp, "E_N60005"), {krnln_asset},
                "b82 temp");
            !status.ok()) {
            cleanup();
            return status;
        }
    }

    // ---- 用例 2/3：类型矩阵 + 同键多调用点（index 去重） ----
    {
        const std::string name = "typesmod";
        std::string epk_path;
        std::string declaration_path;
        if (auto status = w54_build_module_epk(
                directory, name, b82_types_module_code(), std::string(),
                std::string(), &epk_path, &declaration_path);
            !status.ok()) {
            cleanup();
            return status;
        }
        const std::string project = common::path_join(directory, "cons2");
        const std::string exe_path =
            common::path_join(project, "cons2.exe");
        const std::string code =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 程序集1\n"
            ".子程序 _启动子程序, 整数型\n"
            ".局部变量 i, 整数型\n"
            ".局部变量 l, 长整数型\n"
            ".局部变量 f, 小数型\n"
            ".局部变量 d, 双精度小数型\n"
            ".局部变量 dt, 日期时间型\n"
            ".局部变量 t, 文本型\n"
            ".局部变量 b, 字节集\n"
            ".局部变量 j, 整数型\n"
            ".局部变量 k, 整数型\n"
            "    载入易包文件 (“" +
            b82_slashes(epk_path) +
            "”, “typesmod”)\n"
            "    i ＝ mInt (7)\n"
            "    l ＝ mLong (4000000000)\n"
            "    f ＝ 1.5\n"
            "    f ＝ mFlt (f)\n"
            "    d ＝ 2.5\n"
            "    d ＝ mDbl (d)\n"
            "    dt ＝ mDate (取现行时间 ())\n"
            "    t ＝ mText (“abc”)\n"
            "    b ＝ 到字节集 (“xy”)\n"
            "    b ＝ mBin (b)\n"
            "    j ＝ 3\n"
            "    i ＝ mRef (i, j)\n"
            "    k ＝ mInt (1)\n"
            "    标准输出 (, 到文本 (i) ＋ “|” ＋ 到文本 (l) ＋ “|” ＋ "
            "到文本 (f) ＋ “|” ＋ 到文本 (d) ＋ “|” ＋ 到文本 (t) ＋ “|” "
            "＋ 到文本 (j) ＋ “|” ＋ 到文本 (k))\n"
            "    返回 (0)\n";
        if (auto status = b82_write_consumer_project(
                project, declaration_path, code);
            !status.ok()) {
            cleanup();
            return status;
        }
        const CliResult compiled =
            run_cli({"exe", "--independent", project, exe_path});
        if (compiled.code != 0 ||
            compiled.out.find("exe: independent") == std::string::npos) {
            cleanup();
            return fail("b82 types: exit=" +
                        std::to_string(compiled.code) + " out=" +
                        compiled.out + " err=" + compiled.err);
        }
        // 9 个调用点（mInt 两次）、8 个唯一键；键序 = 首次调用点顺序。
        if (auto status = b82_check_import(exe_path, 9, 8,
                                           "TYPESMOD.mInt@", "b82 types");
            !status.ok()) {
            cleanup();
            return status;
        }
        const std::string temp = common::path_join(directory, "temp2");
        {
            auto wide = common::utf8_to_wide(temp);
            if (!wide.ok()) {
                cleanup();
                return wide.status();
            }
            CreateDirectoryW(wide.value().c_str(), nullptr);
        }
        int exit_code = 1;
        std::string output;
        {
            B81TempScope scope(temp);
            if (auto status =
                    b81_run(exe_path,
                            common::path_join(directory, "b82_types.out"),
                            30000, "b82 types run", exit_code, output);
                !status.ok()) {
                cleanup();
                return status;
            }
        }
        if (exit_code != 0 ||
            output != "10|4000000000|1.5|2.5|abc!|0|1") {
            cleanup();
            return fail("b82 types run: rc=" +
                        std::to_string(exit_code) + " stdout=" +
                        w18_escape(output));
        }
    }
    cleanup();
    return {};
}

// ---------- 批 83（C83-1）：--independent exe 与 ECL `-d` 对齐的 .rsrc ----------

namespace {

struct B83ResourceInfo {
    std::uint32_t icon_count = 0;        // RT_ICON 条目数
    bool icons_1_to_3 = false;           // RT_ICON id 1/2/3 均可读
    std::uint32_t group_count = 0;       // RT_GROUP_ICON 129 组内图像数
    std::uint32_t rcdata_count = 0;      // RT_RCDATA（内嵌库资产）条目数
    bool manifest = false;               // RT_MANIFEST id 1 / lang 2052
    std::uint32_t manifest_bytes = 0;
    bool version = false;                // RT_VERSION id 1 / lang 2052
    std::uint32_t version_bytes = 0;
    std::uint32_t version_ms = 0;        // VS_FIXEDFILEINFO dwFileVersionMS
    std::uint32_t version_ls = 0;        // VS_FIXEDFILEINFO dwFileVersionLS
};

BOOL CALLBACK b83_count_resource_proc(HMODULE, LPCWSTR, LPWSTR,
                                      LONG_PTR param) {
    ++*reinterpret_cast<std::uint32_t*>(param);
    return TRUE;
}

std::uint32_t b83_u16(std::span<const std::uint8_t> data, std::size_t at) {
    return static_cast<std::uint32_t>(data[at]) |
           (static_cast<std::uint32_t>(data[at + 1]) << 8);
}

std::uint32_t b83_u32(std::span<const std::uint8_t> data, std::size_t at) {
    return static_cast<std::uint32_t>(data[at]) |
           (static_cast<std::uint32_t>(data[at + 1]) << 8) |
           (static_cast<std::uint32_t>(data[at + 2]) << 16) |
           (static_cast<std::uint32_t>(data[at + 3]) << 24);
}

bool b83_read_resource(HMODULE module, LPCWSTR type, LPCWSTR name,
                       WORD language, std::vector<std::uint8_t>& out) {
    HRSRC resource = FindResourceExW(module, type, name, language);
    if (resource == nullptr) return false;
    const DWORD size = SizeofResource(module, resource);
    HGLOBAL handle = LoadResource(module, resource);
    if (handle == nullptr) return false;
    const void* data = LockResource(handle);
    if (data == nullptr) return false;
    out.assign(static_cast<const std::uint8_t*>(data),
               static_cast<const std::uint8_t*>(data) + size);
    return true;
}

Status b83_read_exe_resources(const std::string& exe_path,
                              B83ResourceInfo& info) {
    auto wide = common::utf8_to_wide(exe_path);
    if (!wide.ok()) return fail("b83: exe 路径编码失败");
    HMODULE module = LoadLibraryExW(
        wide.value().c_str(), nullptr,
        LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (module == nullptr) {
        return fail("b83: 无法以资源模式加载独立 exe");
    }
    Status status;
    // 独立/动态 exe 走 LinkImage + 官方 krnln.fnr：其默认图标链按固定数字
    // 组 129 取资源，RT_ICON 从 1 起、lang 2052（与 ECL 默认/`-d` 一致，
    // 见 docs/reference/client-window-icon.md）。静态 COFF 才用
    // DEFAULT_ICON / id 3 起 / lang 0。
    // RT_ICON：无工程图标时 ECL 默认三张图（id 1..3）。
    if (EnumResourceNamesW(module, MAKEINTRESOURCEW(3),
                           &b83_count_resource_proc,
                           reinterpret_cast<LONG_PTR>(
                               &info.icon_count)) == 0) {
        status = fail("b83: 无法枚举 RT_ICON");
    }
    if (status.ok()) {
        std::vector<std::uint8_t> image;
        info.icons_1_to_3 =
            b83_read_resource(module, MAKEINTRESOURCEW(3),
                              MAKEINTRESOURCEW(1), 2052, image) &&
            b83_read_resource(module, MAKEINTRESOURCEW(3),
                              MAKEINTRESOURCEW(2), 2052, image) &&
            b83_read_resource(module, MAKEINTRESOURCEW(3),
                              MAKEINTRESOURCEW(3), 2052, image);
    }
    // RT_GROUP_ICON 129 (lang 2052)：3 条、引用 id 1..3。
    if (status.ok()) {
        std::vector<std::uint8_t> group;
        if (!b83_read_resource(module, MAKEINTRESOURCEW(14),
                               MAKEINTRESOURCEW(129), 2052, group)) {
            status = fail("b83: 缺少 RT_GROUP_ICON 129/lang2052");
        } else if (group.size() < 6 || b83_u16(group, 0) != 0 ||
                   b83_u16(group, 2) != 1) {
            status = fail("b83: RT_GROUP_ICON 129 组头无效");
        } else {
            info.group_count = b83_u16(group, 4);
            if (info.group_count != 3 ||
                group.size() < 6 + 3u * 14u) {
                status = fail("b83: RT_GROUP_ICON 129 组条目数不是 3");
            } else {
                for (std::uint32_t i = 0; i < 3; ++i) {
                    const std::size_t at = 6 + i * 14 + 12;
                    if (b83_u16(group, at) != 1 + i) {
                        status = fail("b83: RT_GROUP_ICON 129 引用 id 不是 1..3");
                        break;
                    }
                }
            }
        }
    }
    // RT_RCDATA：库资产必须仍在（两个 BeginUpdateResourceW 互不清空）。
    if (status.ok() &&
        EnumResourceNamesW(module, MAKEINTRESOURCEW(10),
                           &b83_count_resource_proc,
                           reinterpret_cast<LONG_PTR>(
                               &info.rcdata_count)) == 0) {
        status = fail("b83: 无法枚举 RT_RCDATA");
    }
    // RT_MANIFEST id 1 / lang 2052：ECL 461B 原文。
    if (status.ok()) {
        std::vector<std::uint8_t> manifest;
        if (b83_read_resource(module, MAKEINTRESOURCEW(24),
                              MAKEINTRESOURCEW(1), 2052, manifest)) {
            info.manifest = true;
            info.manifest_bytes =
                static_cast<std::uint32_t>(manifest.size());
        }
    }
    // RT_VERSION id 1 / lang 2052；定位 VS_FIXEDFILEINFO 的签名。
    if (status.ok()) {
        std::vector<std::uint8_t> version;
        if (b83_read_resource(module, MAKEINTRESOURCEW(16),
                              MAKEINTRESOURCEW(1), 2052, version)) {
            info.version = true;
            info.version_bytes =
                static_cast<std::uint32_t>(version.size());
            for (std::size_t i = 0; i + 52 <= version.size(); ++i) {
                if (version[i] == 0xBD && version[i + 1] == 0x04 &&
                    version[i + 2] == 0xEF && version[i + 3] == 0xFE) {
                    info.version_ms = b83_u32(version, i + 8);
                    info.version_ls = b83_u32(version, i + 12);
                    break;
                }
            }
        }
    }
    FreeLibrary(module);
    if (!status.ok()) return status;
    if (!info.manifest || info.manifest_bytes != 461) {
        return fail("b83: RT_MANIFEST id 1 缺失或不是 ECL 461B");
    }
    if (!info.version || info.version_ms == 0) {
        return fail("b83: RT_VERSION id 1/lang 2052 缺失或无固定版本");
    }
    return {};
}

}  // namespace

Status test_b83_independent_resources_e2e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b83: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };
    const std::string project = common::path_join(directory, "project");
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        "    标准输出 (, “res”)\n"
        "    返回 (0)\n";
    if (auto status = b81_write_project(project, "[\"krnln\"]", code);
        !status.ok()) {
        cleanup();
        return status;
    }
    // 1) 默认版本 1.0.0.0：console 独立 exe 的四类资源 + RT_RCDATA。
    const std::string exe_path =
        common::path_join(directory, "b83_default.exe");
    auto build = run_cli({"exe", "--independent", project, exe_path});
    if (build.code != 0) {
        cleanup();
        return fail("b83: 独立编译失败 code=" +
                    std::to_string(build.code) + " out=" + build.out +
                    " err=" + build.err);
    }
    if (build.out.find("subsystem=console") == std::string::npos ||
        build.out.find("exe: resources=icons:3 bytes=") ==
            std::string::npos ||
        // b81 工程名称 "b81"（3 字符）比默认回退串 "易语言程序"（5 字符）
        // 短，RT_VERSION = 576 - 4 = 572（S6a-RT 工程元数据参与）。
        build.out.find("default=1 manifest=1 version=1 version_bytes=572") ==
            std::string::npos) {
        cleanup();
        return fail("b83: 资源统计输出不符: out=" + build.out);
    }
    B83ResourceInfo info;
    if (auto status = b83_read_exe_resources(exe_path, info);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (info.icon_count != 3 || !info.icons_1_to_3) {
        cleanup();
        return fail("b83: RT_ICON 数量/编号不符 count=" +
                    std::to_string(info.icon_count));
    }
    if (info.group_count != 3) {
        cleanup();
        return fail("b83: RT_GROUP_ICON 129 组条目数=" +
                    std::to_string(info.group_count));
    }
    if (info.rcdata_count == 0) {
        cleanup();
        return fail("b83: 独立 exe 的 RT_RCDATA 库资产被资源写入清空");
    }
    if (info.version_ms != 0x00010000u || info.version_ls != 0) {
        cleanup();
        return fail("b83: 默认 RT_VERSION 不是 1.0.0.0");
    }
    // 2) `-ver 2.3.4.5` 生效。
    const std::string ver_exe =
        common::path_join(directory, "b83_ver.exe");
    auto ver_build = run_cli(
        {"exe", "--independent", "-ver", "2.3.4.5", project, ver_exe});
    if (ver_build.code != 0) {
        cleanup();
        return fail("b83 -ver: 独立编译失败 code=" +
                    std::to_string(ver_build.code) + " err=" +
                    ver_build.err);
    }
    if (ver_build.out.find("exe: resources=") == std::string::npos ||
        ver_build.out.find("version=1 version_bytes=572") ==
            std::string::npos) {
        cleanup();
        return fail("b83 -ver: 资源统计输出不符: out=" + ver_build.out);
    }
    B83ResourceInfo ver_info;
    if (auto status = b83_read_exe_resources(ver_exe, ver_info);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (ver_info.version_ms != 0x00020003u ||
        ver_info.version_ls != 0x00040005u) {
        cleanup();
        return fail("b83 -ver: RT_VERSION 不是 2.3.4.5");
    }
    // 3) 运行行为不变：TEMP 解包 + rc=0 + stdout。
    const std::string temp = common::path_join(directory, "temp");
    {
        auto wide = common::utf8_to_wide(temp);
        if (!wide.ok()) {
            cleanup();
            return wide.status();
        }
        CreateDirectoryW(wide.value().c_str(), nullptr);
    }
    int exit_code = 1;
    std::string output;
    {
        B81TempScope scope(temp);
        if (auto status = b81_run(
                exe_path, common::path_join(directory, "b83.out"),
                30000, "b83 run", exit_code, output);
            !status.ok()) {
            cleanup();
            return status;
        }
    }
    if (exit_code != 0 || output != "res") {
        cleanup();
        return fail("b83 run: rc=" + std::to_string(exit_code) +
                    " stdout=" + w18_escape(output));
    }
    cleanup();
    return {};
}

// ---------- 批 104（T4）：动态/独立 DLL 的 RT_VERSION 资源 ----------

namespace {

// 断言 DLL 的 .rsrc 含 RT_VERSION id 1 / lang 2052（VS_FIXEDFILEINFO
// 签名与 4 段版本），并按 expect_rcdata 校验内嵌库资产是否仍在。
Status b104b_check_dll_resources(const std::string& dll_path,
                                 std::uint32_t expected_ms,
                                 std::uint32_t expected_ls,
                                 bool expect_rcdata) {
    auto wide = common::utf8_to_wide(dll_path);
    if (!wide.ok()) return fail("b104b: DLL 路径编码失败");
    // AS_DATAFILE 不执行 DllMain；仅映射资源目录，不会加载 krnln。
    HMODULE module = LoadLibraryExW(
        wide.value().c_str(), nullptr,
        LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (module == nullptr) {
        return fail("b104b: 无法以资源模式加载 " + dll_path);
    }
    std::vector<std::uint8_t> version;
    const bool has_version =
        b83_read_resource(module, MAKEINTRESOURCEW(16), MAKEINTRESOURCEW(1),
                          2052, version);
    std::uint32_t rcdata_count = 0;
    (void)EnumResourceNamesW(
        module, MAKEINTRESOURCEW(10), &b83_count_resource_proc,
        reinterpret_cast<LONG_PTR>(&rcdata_count));
    FreeLibrary(module);
    if (!has_version) {
        return fail("b104b: " + dll_path + " 缺 RT_VERSION id1/lang2052");
    }
    // 工程名称 "b104b_dll"（9 字符）比默认回退串 "易语言程序"（5 字符）
    // 长：RT_VERSION = 576 + 8 = 584。作者/描述为空。
    if (version.size() != 584) {
        return fail("b104b: RT_VERSION 字节数=" +
                    std::to_string(version.size()) + "（应为 584）");
    }
    bool signature = false;
    std::uint32_t ms = 0;
    std::uint32_t ls = 0;
    std::uint32_t file_type = 0;
    std::size_t fixed_at = 0;
    for (std::size_t i = 0; i + 52 <= version.size(); ++i) {
        if (version[i] == 0xBD && version[i + 1] == 0x04 &&
            version[i + 2] == 0xEF && version[i + 3] == 0xFE) {
            ms = b83_u32(version, i + 8);
            ls = b83_u32(version, i + 12);
            file_type = b83_u32(version, i + 36);  // dwFileType
            fixed_at = i;
            signature = true;
            break;
        }
    }
    if (!signature) {
        return fail("b104b: RT_VERSION 缺 VS_FIXEDFILEINFO 签名");
    }
    (void)fixed_at;
    if (ms != expected_ms || ls != expected_ls) {
        return fail("b104b: RT_VERSION 版本不符 ms=0x" +
                    std::to_string(ms) + " ls=0x" + std::to_string(ls));
    }
    if (file_type != 2) {
        return fail("b104b: DLL dwFileType=" + std::to_string(file_type) +
                    "（应为 VFT_DLL=2）");
    }
    // ProductName 必须是工程名称 "b104b_dll"（UTF-16LE），且作者空时无
    // CompanyName；以此为工程元数据参与 RT_VERSION 的锚点。
    const auto has_utf16 = [&version](std::string_view ascii) {
        std::vector<std::uint8_t> needle;
        for (const char ch : ascii) {
            needle.push_back(static_cast<std::uint8_t>(ch));
            needle.push_back(0);
        }
        for (std::size_t i = 0; i + needle.size() <= version.size(); ++i) {
            bool same = true;
            for (std::size_t j = 0; j < needle.size(); ++j) {
                if (version[i + j] != needle[j]) {
                    same = false;
                    break;
                }
            }
            if (same) return true;
        }
        return false;
    };
    if (!has_utf16("b104b_dll")) {
        return fail("b104b: RT_VERSION 缺 ProductName=b104b_dll");
    }
    if (has_utf16("CompanyName")) {
        return fail("b104b: 作者为空时不应出现 CompanyName 键");
    }
    if (expect_rcdata && rcdata_count == 0) {
        return fail("b104b: 独立 DLL 的 RT_RCDATA 库资产被 RT_VERSION 写入清空");
    }
    if (!expect_rcdata && rcdata_count != 0) {
        return fail("b104b: 默认动态 DLL 不应含 RT_RCDATA，实际=" +
                    std::to_string(rcdata_count));
    }
    return {};
}

}  // namespace

Status test_b104b_dll_version_resource_e2e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b104b: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };

    const std::string config =
        "{\n"
        "    \"程序类型\": 2,\n"
        "    \"名称\": \"b104b_dll\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string project = common::path_join(directory, "proj");
    Status status = w19_write_file(
        common::path_join(project, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(
                project,
                common::path_join("代码", "程序集1.static.e.txt")),
            ".版本 2\n"
            ".支持库 krnln\n"
            "\n"
            ".程序集 程序集1\n"
            "\n"
            ".子程序 _启动子程序, 整数型, , \n"
            "    返回 (0)\n"
            "\n"
            ".子程序 add, 整数型, 公开\n"
            ".参数 a, 整数型\n"
            ".参数 b, 整数型\n"
            "    返回 (a ＋ b)\n");
    }
    if (!status.ok()) {
        cleanup();
        return status;
    }

    // 默认动态 DLL：无 RT_RCDATA，只应有 RT_VERSION。
    const std::string dynamic_dll =
        common::path_join(directory, "b104b_dynamic.dll");
    auto dynamic_build = run_cli({"exe", project, dynamic_dll});
    if (dynamic_build.code != 0 ||
        dynamic_build.out.find("dll=dynamic exports=1") ==
            std::string::npos ||
        dynamic_build.out.find("resources=version=1 version_bytes=584") ==
            std::string::npos) {
        cleanup();
        return fail("b104b: 默认动态 DLL 编译/资源输出不符 code=" +
                    std::to_string(dynamic_build.code) + " out=" +
                    dynamic_build.out + " err=" + dynamic_build.err);
    }
    if (auto checked = b104b_check_dll_resources(dynamic_dll, 0x00010000u, 0,
                                                 false);
        !checked.ok()) {
        cleanup();
        return checked;
    }

    // 独立 DLL：先写 RT_RCDATA，再追加 RT_VERSION，两者必须共存。
    const std::string independent_dll =
        common::path_join(directory, "b104b_independent.dll");
    auto independent_build =
        run_cli({"exe", "--independent", project, independent_dll});
    if (independent_build.code != 0 ||
        independent_build.out.find("dll=independent exports=1") ==
            std::string::npos ||
        independent_build.out.find("resources=version=1 version_bytes=584") ==
            std::string::npos) {
        cleanup();
        return fail("b104b: 独立 DLL 编译/资源输出不符 code=" +
                    std::to_string(independent_build.code) + " out=" +
                    independent_build.out + " err=" +
                    independent_build.err);
    }
    if (auto checked = b104b_check_dll_resources(
            independent_dll, 0x00010000u, 0, true);
        !checked.ok()) {
        cleanup();
        return checked;
    }

    // `-ver` 也应生效（与 embed_window_resources 同一 RT_VERSION 构造器）。
    const std::string ver_dll =
        common::path_join(directory, "b104b_ver.dll");
    auto ver_build =
        run_cli({"exe", "-ver", "2.3.4.5", project, ver_dll});
    if (ver_build.code != 0 ||
        ver_build.out.find("resources=version=1 version_bytes=584") ==
            std::string::npos) {
        cleanup();
        return fail("b104b -ver: 编译失败 code=" +
                    std::to_string(ver_build.code) + " err=" +
                    ver_build.err);
    }
    if (auto checked = b104b_check_dll_resources(
            ver_dll, 0x00020003u, 0x00040005u, false);
        !checked.ok()) {
        cleanup();
        return checked;
    }
    cleanup();
    return {};
}

// ---------- 批 85（C85-1）：DLL 窗口工程（程序类型 2） ----------

namespace {

// 自包含的 1 窗口 0 控件 DLL 文本工程。
// `export_showwin`：导出方法 showwin 内非模态 `载入`；
// `add_unreachable_load`：私有不可达方法内 `载入`（ECL unreach）。
Status b85_write_window_dll_project(const std::string& project,
                                    bool export_showwin,
                                    bool add_unreachable_load) {
    const std::string config =
        "{\n"
        "    \"程序类型\": 2,\n"
        "    \"名称\": \"b85win\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"C85 window dll\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    if (auto status = w19_write_file(
            common::path_join(project, "配置.config.json"), config);
        !status.ok()) {
        return status;
    }
    std::string body =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , DLL 初始化\n"
        "    返回 (0)\n"
        "\n"
        ".子程序 hello, 整数型, 公开\n"
        "    返回 (7)\n";
    if (export_showwin) {
        body +=
            "\n"
            ".子程序 showwin, 整数型, 公开\n"
            "    载入 (窗口1, , 假)\n"
            "    返回 (1)\n";
    } else if (add_unreachable_load) {
        body +=
            "\n"
            ".子程序 私有载入, 整数型\n"
            "    载入 (窗口1, , 假)\n"
            "    返回 (1)\n";
    }
    if (auto status = w19_write_file(
            common::path_join(
                project,
                common::path_join("代码", "程序集1.static.e.txt")),
            body);
        !status.ok()) {
        return status;
    }
    const std::string assembly =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 窗口程序集_窗口1\n"
        "\n"
        ".子程序 _窗口1_创建完毕\n";
    if (auto status = w19_write_file(
            common::path_join(
                project,
                common::path_join("代码",
                                  "窗口程序集_窗口1.form.e.txt")),
            assembly);
        !status.ok()) {
        return status;
    }
    const std::string form =
        "{\n"
        "    \"组件类型\": \"窗口\",\n"
        "    \"高度\": 300,\n"
        "    \"宽度\": 400,\n"
        "    \"左边\": 100,\n"
        "    \"顶边\": 100,\n"
        "    \"名称\": \"窗口1\",\n"
        "    \"绑定程序集\": \"窗口程序集_窗口1\",\n"
        "    \"事件\": {\"创建完毕\": \"_窗口1_创建完毕\"},\n"
        "    \"子控件\": []\n"
        "}\n";
    return w19_write_file(
        common::path_join(
            project, common::path_join("窗口", "窗口1.form.json")),
        form);
}

// 默认/独立 loader DLL 的 LinkImage 位于 characteristics=0xE0000040 的
// 节；返回 form 记录的 data_size（有窗口 >4，noload/unreach == 4）。
Status b85_link_image_form_size(const std::string& dll,
                                std::uint32_t& form_size) {
    auto bytes = common::read_all(dll);
    if (!bytes.ok()) return bytes.status();
    const std::vector<std::uint8_t>& data = bytes.value();
    if (data.size() < 0x100 || data[0] != 'M' || data[1] != 'Z') {
        return fail("b85: " + dll + " 不是 MZ");
    }
    const auto u16 = [&data](std::size_t offset) -> std::uint32_t {
        return static_cast<std::uint32_t>(data[offset]) |
               (static_cast<std::uint32_t>(data[offset + 1]) << 8);
    };
    const auto u32 = [&data](std::size_t offset) -> std::uint32_t {
        return static_cast<std::uint32_t>(data[offset]) |
               (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
               (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
               (static_cast<std::uint32_t>(data[offset + 3]) << 24);
    };
    const std::uint32_t pe = u32(0x3C);
    if (static_cast<std::uint64_t>(pe) + 24 > data.size() ||
        data[pe] != 'P' || data[pe + 1] != 'E') {
        return fail("b85: " + dll + " 缺少 PE 签名");
    }
    const std::uint32_t sections = u16(pe + 6);
    const std::uint32_t optional = u16(pe + 20);
    const std::size_t table =
        static_cast<std::size_t>(pe) + 24 + optional;
    for (std::uint32_t i = 0; i < sections; ++i) {
        const std::size_t section = table + i * 40u;
        if (section + 40 > data.size()) break;
        if (u32(section + 36) != 0xE0000040u) continue;
        const std::uint32_t virtual_size = u32(section + 8);
        const std::uint32_t raw_size = u32(section + 16);
        const std::uint32_t raw_pointer = u32(section + 20);
        const std::uint64_t size =
            std::min<std::uint64_t>(virtual_size, raw_size);
        if (static_cast<std::uint64_t>(raw_pointer) + size >
            data.size()) {
            return fail("b85: " + dll + " LinkImage 节越界");
        }
        auto parsed = codegen::parse_link_image(
            std::span<const std::uint8_t>(data.data() + raw_pointer,
                                          static_cast<std::size_t>(size)));
        if (!parsed.ok()) {
            return fail("b85: " + dll + " LinkImage 解析失败: " +
                        parsed.status().to_string());
        }
        for (const codegen::LinkImageRecordInfo& record :
             parsed.value().records) {
            if (record.name == "form") {
                form_size = record.data_size;
                return {};
            }
        }
        return fail("b85: " + dll + " LinkImage 缺少 form 记录");
    }
    return fail("b85: " + dll + " 找不到 LinkImage 节");
}

}  // namespace

// 批 85（C85-1）：DLL 工程支持窗口（默认动态/--static/--independent）。
//   * 默认/独立：loader DLL + LinkImage form 记录（有界面 >4B）；
//   * 静态：静态 eform 注册（___eapp_info+0x18/+0x1C + _DllMain@12）；
//   * C 消费者：LoadLibrary 不建窗；showwin() 内非模态 `载入` 后出现可见
//     WTWindow，WM_CLOSE + 泵消息后关闭，FreeLibrary 正常；
//   * noload/unreach：form 保持 4B，运行无窗口（ECL 同构）。
// full-only：链接/运行 C 消费者（30s 进程守卫）。
Status test_b85_dll_window_e2e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b85: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };

    const std::string win_project =
        common::path_join(directory, "winproj");
    if (auto status =
            b85_write_window_dll_project(win_project, true, false);
        !status.ok()) {
        cleanup();
        return status;
    }
    const std::string dyn_dll =
        common::path_join(directory, "b85_win_dynamic.dll");
    auto dyn_build = run_cli({"exe", win_project, dyn_dll});
    if (dyn_build.code != 0 ||
        dyn_build.out.find("dll=dynamic exports=2 names=hello,showwin") ==
            std::string::npos) {
        cleanup();
        return fail("b85: 默认窗口 DLL 编译失败 code=" +
                    std::to_string(dyn_build.code) + " out=" +
                    dyn_build.out + " err=" + dyn_build.err);
    }
    std::uint32_t form_size = 0;
    if (auto status = b85_link_image_form_size(dyn_dll, form_size);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (form_size <= 4) {
        cleanup();
        return fail("b85: 窗口 DLL LinkImage form=" +
                    std::to_string(form_size) + "（应 >4）");
    }

    const std::string static_dll =
        common::path_join(directory, "b85_win_static.dll");
    auto static_build = run_cli({"exe", "--static", win_project, static_dll});
    if (static_build.code != 0 ||
        static_build.out.find("dll=on exports=2") == std::string::npos ||
        !exe_build_ok(static_build.out)) {
        cleanup();
        return fail("b85: --static 窗口 DLL 编译失败 code=" +
                    std::to_string(static_build.code) + " out=" +
                    static_build.out + " err=" + static_build.err);
    }

    const std::string indep_dll =
        common::path_join(directory, "b85_win_independent.dll");
    auto indep_build =
        run_cli({"exe", "--independent", win_project, indep_dll});
    if (indep_build.code != 0 ||
        indep_build.out.find("dll=independent exports=2") ==
            std::string::npos) {
        cleanup();
        return fail("b85: --independent 窗口 DLL 编译失败 code=" +
                    std::to_string(indep_build.code) + " out=" +
                    indep_build.out + " err=" + indep_build.err);
    }

    // noload：有窗口资源但全工程无 `载入`；unreach：只有不可达私有方法
    // 调用 `载入`。ECL 两者 form=4B、事件方法不发射、运行无窗口。
    const std::string noload_project =
        common::path_join(directory, "noloadproj");
    if (auto status =
            b85_write_window_dll_project(noload_project, false, false);
        !status.ok()) {
        cleanup();
        return status;
    }
    const std::string noload_dll =
        common::path_join(directory, "b85_noload.dll");
    auto noload_build = run_cli({"exe", noload_project, noload_dll});
    if (noload_build.code != 0) {
        cleanup();
        return fail("b85: noload DLL 编译失败 code=" +
                    std::to_string(noload_build.code) + " err=" +
                    noload_build.err);
    }
    if (auto status = b85_link_image_form_size(noload_dll, form_size);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (form_size != 4) {
        cleanup();
        return fail("b85: noload form=" + std::to_string(form_size) +
                    "（ECL 为 4）");
    }
    const std::string unreach_project =
        common::path_join(directory, "unreachproj");
    if (auto status =
            b85_write_window_dll_project(unreach_project, false, true);
        !status.ok()) {
        cleanup();
        return status;
    }
    const std::string unreach_dll =
        common::path_join(directory, "b85_unreach.dll");
    auto unreach_build = run_cli({"exe", unreach_project, unreach_dll});
    if (unreach_build.code != 0) {
        cleanup();
        return fail("b85: unreach DLL 编译失败 code=" +
                    std::to_string(unreach_build.code) + " err=" +
                    unreach_build.err);
    }
    if (auto status = b85_link_image_form_size(unreach_dll, form_size);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (form_size != 4) {
        cleanup();
        return fail("b85: unreach form=" + std::to_string(form_size) +
                    "（ECL 为 4）");
    }

    // 无窗口 DLL 基线（批 80/75）：默认动态与 --static sha 不得变化。
    const std::string sample =
        test2_external_sample_path("dll.e");
    if (common::path_exists(sample)) {
        const std::string baseline_out =
            common::path_join(directory, "b85_dll_baseline.dll");
        auto baseline = run_cli({"exe", sample, baseline_out});
        if (baseline.code != 0) {
            cleanup();
            return fail("b85: test2/dll.e 默认编译失败 code=" +
                        std::to_string(baseline.code) + " err=" +
                        baseline.err);
        }
        auto bytes = common::read_all(baseline_out);
        if (!bytes.ok()) {
            cleanup();
            return bytes.status();
        }
        const std::string sha = codegen::sha256_hex(
            std::span<const std::uint8_t>(bytes.value()));
        if (bytes.value().size() != 6144 ||
            sha != "231b805aac2c1214c96c172b08bc73030a0ca6774500ab0284142fea"
                   "7d575b54") {
            cleanup();
            return fail("b85: 无窗口 DLL 默认基线变化 size=" +
                        std::to_string(bytes.value().size()) + " sha=" +
                        sha);
        }
        const std::string static_out = common::path_join(
            common::path_join(directory, "static_baseline"),
            "verify75_dll.dll");
        auto static_base =
            run_cli({"exe", "--static", sample, static_out});
        if (static_base.code != 0) {
            cleanup();
            return fail("b85: test2/dll.e --static 失败 code=" +
                        std::to_string(static_base.code) + " err=" +
                        static_base.err);
        }
        auto static_bytes = common::read_all(static_out);
        if (!static_bytes.ok()) {
            cleanup();
            return static_bytes.status();
        }
        const std::string static_sha = codegen::sha256_hex(
            std::span<const std::uint8_t>(static_bytes.value()));
        if (static_bytes.value().size() != 745472 ||
            static_sha !=
                "7144b9358f750434fd698e0eb1114cff19b6b3d07ee1cfb36b20dc32f29ec"
                "e3b") {
            cleanup();
            return fail("b85: 无窗口 DLL --static 基线变化 size=" +
                        std::to_string(static_bytes.value().size()) +
                        " sha=" + static_sha);
        }
    }

    // C 消费者（i686 MinGW）：LoadLibrary 不建窗；showwin() 建可见
    // WTWindow；WM_CLOSE + 泵消息后关闭；noload/unreach 无 showwin。
    std::string gxx;
    if (const char* env = std::getenv("ECXX_GXX");
        env != nullptr && *env != '\0' && common::path_exists(env)) {
        gxx = env;
    }
    if (gxx.empty() &&
        common::path_exists("D:\\soft\\mingw32\\bin\\g++.exe")) {
        gxx = "D:\\soft\\mingw32\\bin\\g++.exe";
    }
    if (!gxx.empty()) {
        const std::string target_dll =
            common::path_join(directory, "b85_target.dll");
        const std::string consumer_c =
            common::path_join(directory, "b85_consumer.c");
        const std::string consumer_exe =
            common::path_join(directory, "b85_consumer.exe");
        const auto c_literal = [](const std::string& text) {
            std::string out;
            for (const char ch : text) {
                if (ch == '\\' || ch == '"') out.push_back('\\');
                out.push_back(ch);
            }
            return out;
        };
        const std::string source =
            "#include <windows.h>\n"
            "#include <stdio.h>\n"
            "#include <string.h>\n"
            "typedef int (__stdcall *intfn)(void);\n"
            "typedef char* (__stdcall *textfn)(void);\n"
            "static const char* kDll = \"" +
            c_literal(target_dll) +
            "\";\n"
            "static DWORD g_pid; static HWND g_wt; static int g_count;\n"
            "static BOOL CALLBACK enum_proc(HWND h, LPARAM p) {\n"
            "  (void)p; DWORD pid=0; GetWindowThreadProcessId(h,&pid);\n"
            "  if(pid!=g_pid) return TRUE;\n"
            "  char cls[64]={0}; GetClassNameA(h,cls,63);\n"
            "  if(strcmp(cls,\"WTWindow\")==0 && IsWindowVisible(h)){\n"
            "    ++g_count; if(!g_wt) g_wt=h; }\n"
            "  return TRUE;\n"
            "}\n"
            "static int count_wt(void){ g_count=0; g_wt=NULL;\n"
            "  EnumWindows(enum_proc,0); return g_count; }\n"
            "static void pump(int ms){ DWORD s=GetTickCount(); MSG m;\n"
            "  while((int)(GetTickCount()-s)<ms){\n"
            "    while(PeekMessageA(&m,NULL,0,0,PM_REMOVE)){\n"
            "      TranslateMessage(&m); DispatchMessageA(&m);}\n"
            "    Sleep(5);} }\n"
            "int main(void){\n"
            "  setvbuf(stdout,NULL,_IONBF,0);\n"
            "  g_pid=GetCurrentProcessId();\n"
            "  HMODULE h=LoadLibraryA(kDll);\n"
            "  if(!h){printf(\"LOADFAIL %lu\\n\",GetLastError());"
            "return 3;}\n"
            "  printf(\"LOAD ok\\n\"); Sleep(300);\n"
            "  printf(\"AFTERLOAD wt=%d\\n\",count_wt());\n"
            "  textfn hello=(textfn)GetProcAddress(h,\"hello\");\n"
            "  if(hello) printf(\"HELLO %d\\n\",(int)(intptr_t)hello());\n"
            "  intfn show=(intfn)GetProcAddress(h,\"showwin\");\n"
            "  if(!show){ printf(\"NOSHOW\\n\"); Sleep(300);\n"
            "    printf(\"AFTERWAIT wt=%d\\n\",count_wt());\n"
            "    FreeLibrary(h); printf(\"FREE ok\\n\"); return 0; }\n"
            "  int r=show();\n"
            "  printf(\"SHOW r=%d\\n\",r);\n"
            "  printf(\"AFTERSHOW wt=%d\\n\",count_wt());\n"
            "  pump(500);\n"
            "  if(g_wt) PostMessageA(g_wt,WM_CLOSE,0,0);\n"
            "  pump(800);\n"
            "  printf(\"AFTERCLOSE wt=%d\\n\",count_wt());\n"
            "  FreeLibrary(h); printf(\"FREE ok\\n\"); return 0;\n"
            "}\n";
        if (auto status = w19_write_file(consumer_c, source);
            !status.ok()) {
            cleanup();
            return status;
        }
        int compile_code = -1;
        std::string compile_out;
        if (auto status = run_process_capture(
                gxx,
                {"-m32", "-O2", "-static", "-static-libgcc", "-o",
                 consumer_exe, consumer_c},
                compile_code, compile_out);
            !status.ok()) {
            cleanup();
            return status;
        }
        if (compile_code != 0) {
            cleanup();
            return fail("b85: 消费者编译失败: " + compile_out);
        }
        const auto run_dll = [&](const std::string& dll,
                                 const std::string& label,
                                 bool expect_window) -> Status {
            auto bytes = common::read_all(dll);
            if (!bytes.ok()) return bytes.status();
            if (auto status =
                    common::write_all(target_dll, bytes.value());
                !status.ok()) {
                return status;
            }
            int run_code = -1;
            std::string stdout_bytes;
            if (auto status = run_executable_capture(
                    consumer_exe, run_code, stdout_bytes);
                !status.ok()) {
                return status;
            }
            const auto has = [&stdout_bytes](const char* text) {
                return stdout_bytes.find(text) != std::string::npos;
            };
            if (!has("LOAD ok")) {
                return fail("b85 " + label + ": LoadLibrary 失败 out=" +
                            w18_escape(stdout_bytes));
            }
            if (!has("AFTERLOAD wt=0")) {
                return fail("b85 " + label +
                            ": LoadLibrary 后不应建窗 out=" +
                            w18_escape(stdout_bytes));
            }
            if (expect_window) {
                if (!has("SHOW r=1") || !has("AFTERSHOW wt=1") ||
                    !has("AFTERCLOSE wt=0")) {
                    return fail("b85 " + label +
                                ": 窗口创建/关闭行为不符 out=" +
                                w18_escape(stdout_bytes));
                }
            } else {
                if (!has("NOSHOW") || !has("AFTERWAIT wt=0")) {
                    return fail("b85 " + label +
                                ": noload/unreach 不应建窗 out=" +
                                w18_escape(stdout_bytes));
                }
            }
            if (!has("FREE ok")) {
                return fail("b85 " + label +
                            ": FreeLibrary 失败 out=" +
                            w18_escape(stdout_bytes));
            }
            if (run_code != 0) {
                return fail("b85 " + label + ": 消费者退出码 " +
                            std::to_string(run_code) + " out=" +
                            w18_escape(stdout_bytes));
            }
            return {};
        };
        if (auto status = run_dll(dyn_dll, "dynamic", true);
            !status.ok()) {
            cleanup();
            return status;
        }
        if (auto status = run_dll(static_dll, "static", true);
            !status.ok()) {
            cleanup();
            return status;
        }
        if (auto status = run_dll(indep_dll, "independent", true);
            !status.ok()) {
            cleanup();
            return status;
        }
        if (auto status = run_dll(noload_dll, "noload", false);
            !status.ok()) {
            cleanup();
            return status;
        }
        if (auto status = run_dll(unreach_dll, "unreach", false);
            !status.ok()) {
            cleanup();
            return status;
        }
    }

    cleanup();
    return {};
}

// 批 84（C84-1）：DLL 导出 `参考 通用型` 对齐 ECL。
//   ECL 1.2.5.7 边界：C 形参 = 4B 指针，指向调用方 12B MDATA
//   `{lo,hi,dt}`（lo@+0、hi@+4、dt@+8）；导出 thunk 只搬 1 dword 并
//   `ret 4`；被调方按指针读写 12B。ecxx 内部 `参考 通用型` 槽与 ECL
//   同构，因此映射为 kRef 即可，thunk 零改动。这里用 `置入代码` 直接写
//   `[ptr]/[ptr+4]/[ptr+8]`，C 消费者验证 12B 写回；静态与默认动态
//   （LinkImage loader）各一次。值参通用型/参考文本仍按原口径拒绝；
//   test2/dll.e 默认/静态 sha 基线不变（full-only：链接并运行 C 消费者）。
Status test_b84_dll_ref_generic_e2e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b84: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };

    const std::string config =
        "{\n"
        "    \"程序类型\": 2,\n"
        "    \"名称\": \"b84_dll\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const auto write_project = [&](const std::string& name,
                                   std::string_view body) -> Status {
        const std::string project = common::path_join(directory, name);
        auto status = w19_write_file(
            common::path_join(project, "配置.config.json"), config);
        if (!status.ok()) return status;
        return w19_write_file(
            common::path_join(
                project,
                common::path_join("代码", "程序集1.static.e.txt")),
            body);
    };
    // `置入代码` 字节与 tmp/r84/a/p10（ECL 静态黄金）逐字节相同：
    // mov eax,[ebp+8]; mov dword [eax],1; mov dword [eax+4],2;
    // mov dword [eax+8],0x80000003。
    const std::string body =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , DLL 初始化\n"
        "    返回 (0)\n"
        "\n"
        ".子程序 setall, 整数型, 公开\n"
        ".参数 a, 通用型, 参考\n"
        "    置入代码 ({ 139, 69, 8, 199, 0, 1, 0, 0, 0, 199, 64, 4, 2, "
        "0, 0, 0, 199, 64, 8, 3, 0, 0, 128 })\n"
        "    返回 (0)\n";
    if (auto status = write_project("proj", body); !status.ok()) {
        cleanup();
        return status;
    }
    const std::string project = common::path_join(directory, "proj");

    // 静态 DLL：`参考 通用型` 形参 4B（arg_dwords=1）→ 1 个导出。
    const std::string static_dll =
        common::path_join(directory, "b84_ref_generic_static.dll");
    auto static_build = run_cli({"exe", "--static", project, static_dll});
    if (static_build.code != 0 ||
        static_build.out.find("dll=on exports=1 names=setall") ==
            std::string::npos ||
        static_build.out.find("subsystem=windows") == std::string::npos) {
        cleanup();
        return fail("b84: 静态 DLL 编译失败/导出集合错误 code=" +
                    std::to_string(static_build.code) + " out=" +
                    static_build.out + " err=" + static_build.err);
    }
    if (!common::path_exists(static_dll)) {
        cleanup();
        return fail("b84: 静态 DLL 没有产物");
    }
    // 默认（不传模式）= 动态 LinkImage loader DLL，thunk 走 lodsd/stosd
    // 复制 1 dword + `ret 4`。
    const std::string dynamic_dll =
        common::path_join(directory, "b84_ref_generic_dynamic.dll");
    auto dynamic_build = run_cli({"exe", project, dynamic_dll});
    if (dynamic_build.code != 0 ||
        dynamic_build.out.find("dll=dynamic exports=1 names=setall") ==
            std::string::npos) {
        cleanup();
        return fail("b84: 动态 DLL 编译失败/导出集合错误 code=" +
                    std::to_string(dynamic_build.code) + " out=" +
                    dynamic_build.out + " err=" + dynamic_build.err);
    }
    if (!common::path_exists(dynamic_dll)) {
        cleanup();
        return fail("b84: 动态 DLL 没有产物");
    }

    // C 消费者（i686 MinGW）：初始化 12B MDATA 为与置入代码不同的值，
    // 调用后必须被写回为 {1,2,0x80000003}；同时 ret=0 证明 `ret 4` 栈
    // 平衡。DLL 路径由 argv 传入，同一消费者跑静态/动态两份产物。
    std::string gxx;
    if (const char* env = std::getenv("ECXX_GXX");
        env != nullptr && *env != '\0' && common::path_exists(env)) {
        gxx = env;
    }
    if (gxx.empty() &&
        common::path_exists("D:\\soft\\mingw32\\bin\\g++.exe")) {
        gxx = "D:\\soft\\mingw32\\bin\\g++.exe";
    }
    if (!gxx.empty()) {
        const auto c_literal = [](const std::string& text) {
            std::string out;
            for (const char ch : text) {
                if (ch == '\\' || ch == '"') out.push_back('\\');
                out.push_back(ch);
            }
            return out;
        };
        // 每个模式单独编译一个消费者（路径烘入源码），避免参数传递；
        // 静态与动态 DLL 各在独立进程加载，互不干扰。
        const auto build_and_run =
            [&](const std::string& dll_path, const char* mode) -> Status {
            const std::string suffix(mode);
            const std::string consumer_c =
                common::path_join(directory, "consumer_" + suffix + ".c");
            const std::string consumer_exe =
                common::path_join(directory, "consumer_" + suffix + ".exe");
            const std::string source =
                "#include <windows.h>\n"
                "#include <stdio.h>\n"
                "typedef int (__stdcall *setall_fn)(void*);\n"
                "struct mdata { int lo; unsigned hi; unsigned dt; };\n"
                "int main(void) {\n"
                "    HMODULE h = LoadLibraryA(\"" +
                c_literal(dll_path) +
                "\");\n"
                "    if (!h) { printf(\"LOADFAIL %lu\\n\","
                " (unsigned long)GetLastError()); return 3; }\n"
                "    setall_fn f = (setall_fn)GetProcAddress(h,"
                " \"setall\");\n"
                "    if (!f) { printf(\"PROCFAIL\\n\"); FreeLibrary(h);"
                " return 4; }\n"
                "    struct mdata m;\n"
                "    m.lo = 7; m.hi = 8; m.dt = 0x80000004u;\n"
                "    int r = f(&m);\n"
                "    printf(\"SETALL ret=%d lo=%d hi=%u dt=%08x\\n\", r,"
                " m.lo, m.hi, m.dt);\n"
                "    FreeLibrary(h);\n"
                "    return (r == 0 && m.lo == 1 && m.hi == 2 &&\n"
                "            m.dt == 0x80000003u) ? 0 : 5;\n"
                "}\n";
            if (auto status = w19_write_file(consumer_c, source);
                !status.ok()) {
                return status;
            }
            int compile_code = -1;
            std::string compile_out;
            if (auto status = run_process_capture(
                    gxx,
                    {"-m32", "-O2", "-static", "-static-libgcc", "-o",
                     consumer_exe, consumer_c},
                    compile_code, compile_out);
                !status.ok()) {
                return status;
            }
            if (compile_code != 0) {
                return fail(std::string("b84: ") + mode +
                            " 消费者编译失败: " + compile_out);
            }
            int run_code = -1;
            std::string stdout_bytes;
            if (auto status = run_executable_capture(
                    consumer_exe, run_code, stdout_bytes);
                !status.ok()) {
                return status;
            }
            const char* expect =
                "SETALL ret=0 lo=1 hi=2 dt=80000003";
            if (stdout_bytes.find(expect) == std::string::npos) {
                return fail(std::string("b84: ") + mode +
                            " 消费者输出缺少 " + expect +
                            " out=" + w18_escape(stdout_bytes));
            }
            if (run_code != 0) {
                return fail(std::string("b84: ") + mode +
                            " 消费者退出码 " + std::to_string(run_code) +
                            " out=" + w18_escape(stdout_bytes));
            }
            return {};
        };
        if (auto status = build_and_run(static_dll, "static");
            !status.ok()) {
            cleanup();
            return status;
        }
        if (auto status = build_and_run(dynamic_dll, "dynamic");
            !status.ok()) {
            cleanup();
            return status;
        }
    }

    // 负例：值参通用型仍 rc=3（ECL 4B/12B 缺陷，不复刻）；
    // `参考 文本型` 仍 10111。
    const std::string header =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , DLL 初始化\n"
        "    返回 (0)\n"
        "\n";
    const auto expect_error = [&](const std::string& name,
                                  const std::string& method_body,
                                  const char* needle) -> std::string {
        if (auto status = write_project(name, header + method_body);
            !status.ok()) {
            return "write:" + status.to_string();
        }
        const std::string out =
            common::path_join(directory, name + "_out.dll");
        auto result = run_cli(
            {"exe", "--static", common::path_join(directory, name), out});
        if (result.code != 3) {
            return name + ": rc=" + std::to_string(result.code) +
                   " err=" + result.err;
        }
        if (result.err.find(needle) == std::string::npos) {
            return name + ": 缺少诊断 " + needle + " err=" + result.err;
        }
        if (common::path_exists(out)) {
            return name + ": 拒绝后仍产出 DLL";
        }
        return {};
    };
    if (auto error = expect_error(
            "neg_value_generic",
            ".子程序 f, 整数型, 公开\n"
            ".参数 a, 通用型\n"
            "    返回 (0)\n",
            "ECL 1.2.5.7 导出 ABI");
        !error.empty()) {
        cleanup();
        return fail("b84: " + error);
    }
    if (auto error = expect_error(
            "neg_ref_text",
            ".子程序 f, 整数型, 公开\n"
            ".参数 a, 文本型, 参考\n"
            "    返回 (0)\n",
            "错误(10111)");
        !error.empty()) {
        cleanup();
        return fail("b84: " + error);
    }

    // 基线：既有 test2/dll.e 不含 `参考 通用型`，默认/静态 sha 必须不变
    // （只编译比对，不运行）。
    const std::string sample =
        test2_external_sample_path("dll.e");
    if (common::path_exists(sample)) {
        const std::string baseline_out =
            common::path_join(directory, "dll_default.dll");
        auto baseline = run_cli({"exe", sample, baseline_out});
        if (baseline.code != 0 ||
            baseline.out.find("dll=dynamic") == std::string::npos) {
            cleanup();
            return fail("b84: test2/dll.e 默认编译失败 code=" +
                        std::to_string(baseline.code) + " out=" +
                        baseline.out + " err=" + baseline.err);
        }
        auto bytes = common::read_all(baseline_out);
        if (!bytes.ok()) {
            cleanup();
            return bytes.status();
        }
        const std::string sha = codegen::sha256_hex(
            std::span<const std::uint8_t>(bytes.value()));
        if (bytes.value().size() != 6144 ||
            sha !=
                "231b805aac2c1214c96c172b08bc73030a0ca6774500ab0284142fea"
                "7d575b54") {
            cleanup();
            return fail("b84: test2/dll.e 默认动态产物基线变化 size=" +
                        std::to_string(bytes.value().size()) + " sha=" +
                        sha);
        }
        const std::string static_out = common::path_join(
            common::path_join(directory, "static_baseline"),
            "verify75_dll.dll");
        auto static_baseline =
            run_cli({"exe", "--static", sample, static_out});
        if (static_baseline.code != 0 ||
            static_baseline.out.find("dll=on") == std::string::npos) {
            cleanup();
            return fail("b84: test2/dll.e --static 编译失败 code=" +
                        std::to_string(static_baseline.code) + " err=" +
                        static_baseline.err);
        }
        auto static_bytes = common::read_all(static_out);
        if (!static_bytes.ok()) {
            cleanup();
            return static_bytes.status();
        }
        const std::string static_sha = codegen::sha256_hex(
            std::span<const std::uint8_t>(static_bytes.value()));
        if (static_bytes.value().size() != 745472 ||
            static_sha !=
                "7144b9358f750434fd698e0eb1114cff19b6b3d07ee1cfb36b20dc32f29ec"
                "e3b") {
            cleanup();
            return fail("b84: test2/dll.e --static 基线变化 size=" +
                        std::to_string(static_bytes.value().size()) +
                        " sha=" + static_sha);
        }
    }

    cleanup();
    return {};
}

namespace {

std::uint16_t b86_u16(const std::vector<std::uint8_t>& bytes,
                      std::size_t at) {
    return static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(bytes[at]) |
        (static_cast<std::uint16_t>(bytes[at + 1]) << 8));
}

std::uint32_t b86_u32(const std::vector<std::uint8_t>& bytes,
                      std::size_t at) {
    return static_cast<std::uint32_t>(bytes[at]) |
           (static_cast<std::uint32_t>(bytes[at + 1]) << 8) |
           (static_cast<std::uint32_t>(bytes[at + 2]) << 16) |
           (static_cast<std::uint32_t>(bytes[at + 3]) << 24);
}

// 批 86（C86-0b）：独立 exe 末尾还会追加 .rsrc（图标/清单/版本），
// LinkImage 并不在最后一节。按节名定位 .data（LinkImage 位于节首）。
Status b86_locate_data(const std::vector<std::uint8_t>& file,
                       std::size_t& image_offset, std::size_t& tail_size) {
    if (file.size() < 0x40 || file[0] != 'M' || file[1] != 'Z') {
        return fail("b86: 不是 MZ 文件");
    }
    const std::uint32_t pe = b86_u32(file, 0x3C);
    if (static_cast<std::uint64_t>(pe) + 24 > file.size()) {
        return fail("b86: PE 头越界");
    }
    const std::uint16_t section_count = b86_u16(file, pe + 6);
    const std::uint16_t optional_size = b86_u16(file, pe + 20);
    const std::size_t table =
        static_cast<std::size_t>(pe) + 24 + optional_size;
    if (table + static_cast<std::size_t>(section_count) * 40 >
        file.size()) {
        return fail("b86: 节表越界");
    }
    for (std::uint16_t i = 0; i < section_count; ++i) {
        const std::size_t at = table + static_cast<std::size_t>(i) * 40;
        std::string name;
        for (std::size_t c = 0; c < 8 && file[at + c] != 0; ++c) {
            name.push_back(static_cast<char>(file[at + c]));
        }
        if (name != ".data") continue;
        const std::uint32_t raw_pointer = b86_u32(file, at + 20);
        if (raw_pointer >= file.size()) {
            return fail("b86: .data 节越界");
        }
        image_offset = raw_pointer;
        tail_size = file.size() - raw_pointer;
        return {};
    }
    return fail("b86: 找不到 .data 节");
}

// 从独立 exe 中取出 LinkImage 的 code 记录数据（静态断言用）。
// file_bytes 由调用方持有，code 指向其中。
Status b86_scan_code_bytes(const std::string& exe_path,
                           std::vector<std::uint8_t>& file_bytes,
                           std::span<const std::uint8_t>& code) {
    auto bytes = common::read_all(exe_path);
    if (!bytes.ok()) return bytes.status();
    file_bytes = bytes.take();
    std::size_t image_offset = 0;
    std::size_t tail_size = 0;
    if (auto status = b86_locate_data(file_bytes, image_offset, tail_size);
        !status.ok()) {
        return status;
    }
    const std::span<const std::uint8_t> image(
        file_bytes.data() + image_offset, tail_size);
    auto parsed = codegen::parse_link_image(image);
    if (!parsed.ok()) return parsed.status();
    for (const codegen::LinkImageRecordInfo& record :
         parsed.value().records) {
        if (record.name == "code") {
            code = image.subspan(record.data_offset, record.data_size);
            return {};
        }
    }
    return fail("b86: LinkImage 缺少 code 记录");
}

bool b86_contains(std::span<const std::uint8_t> code,
                  std::span<const std::uint8_t> pattern) {
    return std::search(code.begin(), code.end(), pattern.begin(),
                       pattern.end()) != code.end();
}

// 调试版 642 安装序列 / 197 输出命令（两处均为 `push 1; mov ebx,N*4; call`）。
constexpr std::uint8_t k642Call[] = {0x6A, 0x01, 0xBB, 0x08,
                                     0x0A, 0x00, 0x00, 0xE8};
constexpr std::uint8_t k197Call[] = {0x6A, 0x01, 0xBB, 0x14,
                                     0x03, 0x00, 0x00, 0xE8};

}  // namespace

// 批 86（C86-0b）：--independent --debug-build 的 LinkImage 调试模式。
//   * 启动桩在 MOtherHelp(3) 后自动安装 krnln 642（lo kind3 指向回调）；
//   * 回调经 197 输出错误文本后返回 1 → 进程非模态退出 -1；
//   * 发布版（无 --debug-build）仍裁掉 642/197，产物路径不变；
//   * --static --debug-build 自 2026-12-04 起 rc=2（静态调试已移除）；
//   * 默认 loader 的 debug 变体失败路径追加 GetStdHandle/WriteFile，
//     发布版导入集合保持 11 个 API 不变（静态验证，不运行）。
// full-only：编译并各运行一次 console 样本（无窗口/无模态）。
Status test_b86_linkimage_debug_e2e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b86: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };

    // 1) 运行期错误样本：零长数组 a[1] → krnln MReportError。
    const std::string err_project = common::path_join(directory, "err");
    const std::string err_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        "    .局部变量 a, 整数型, , “0”\n"
        "    标准输出 (, “BEFORE” ＋ 字符 (10))\n"
        "    a [1] ＝ 1\n"
        "    标准输出 (, “AFTER” ＋ 字符 (10))\n"
        "    返回 (0)\n";
    if (auto status = b81_write_project(err_project, "[\"krnln\"]", err_code);
        !status.ok()) {
        cleanup();
        return status;
    }
    const std::string err_dbg = common::path_join(directory, "err_dbg.exe");
    const std::string err_rel = common::path_join(directory, "err_rel.exe");
    auto err_dbg_build = run_cli(
        {"exe", "--independent", "--debug-build", err_project, err_dbg});
    if (err_dbg_build.code != 0) {
        cleanup();
        return fail("b86: 错误样本 debug 编译失败 code=" +
                    std::to_string(err_dbg_build.code) + " err=" +
                    err_dbg_build.err);
    }
    auto err_rel_build =
        run_cli({"exe", "--independent", err_project, err_rel});
    if (err_rel_build.code != 0) {
        cleanup();
        return fail("b86: 错误样本发布版编译失败 code=" +
                    std::to_string(err_rel_build.code) + " err=" +
                    err_rel_build.err);
    }

    std::vector<std::uint8_t> dbg_file;
    std::vector<std::uint8_t> rel_file;
    std::span<const std::uint8_t> dbg_code;
    std::span<const std::uint8_t> rel_code;
    if (auto status = b86_scan_code_bytes(err_dbg, dbg_file, dbg_code);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (auto status = b86_scan_code_bytes(err_rel, rel_file, rel_code);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (!b86_contains(dbg_code, k642Call)) {
        cleanup();
        return fail("b86: debug 产物缺少 642 安装序列");
    }
    if (!b86_contains(dbg_code, k197Call)) {
        cleanup();
        return fail("b86: debug 产物缺少 197 回调");
    }
    if (b86_contains(rel_code, k642Call) ||
        b86_contains(rel_code, k197Call)) {
        cleanup();
        return fail("b86: 发布版产物不应含 642/197");
    }

    // 单次运行：非模态退出 -1；错误前 stdout 保留、错误后语句不执行。
    int exit_code = -1;
    std::string output;
    if (auto run = run_executable_capture(err_dbg, exit_code, output);
        !run.ok()) {
        cleanup();
        return run;
    }
    if (exit_code != -1) {
        cleanup();
        return fail("b86: 错误样本退出码=" + std::to_string(exit_code) +
                    "（期望 -1，非模态）out=" + w18_escape(output));
    }
    if (output.find("BEFORE") == std::string::npos ||
        output.find("AFTER") != std::string::npos) {
        cleanup();
        return fail("b86: 错误样本输出=" + w18_escape(output));
    }

    // 2) `输出调试文本("X")`：debug 不裁剪（走真实 krnln 197），
    //    发布版整条删除；各编译一次，只运行 debug 一次。
    const std::string out_project = common::path_join(directory, "out");
    const std::string out_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        "    输出调试文本 (“X”)\n"
        "    标准输出 (, “END” ＋ 字符 (10))\n"
        "    返回 (0)\n";
    if (auto status = b81_write_project(out_project, "[\"krnln\"]", out_code);
        !status.ok()) {
        cleanup();
        return status;
    }
    const std::string out_dbg = common::path_join(directory, "out_dbg.exe");
    const std::string out_rel = common::path_join(directory, "out_rel.exe");
    auto out_dbg_build = run_cli(
        {"exe", "--independent", "--debug-build", out_project, out_dbg});
    if (out_dbg_build.code != 0) {
        cleanup();
        return fail("b86: 输出样本 debug 编译失败 code=" +
                    std::to_string(out_dbg_build.code) + " err=" +
                    out_dbg_build.err);
    }
    auto out_rel_build =
        run_cli({"exe", "--independent", out_project, out_rel});
    if (out_rel_build.code != 0) {
        cleanup();
        return fail("b86: 输出样本发布版编译失败 code=" +
                    std::to_string(out_rel_build.code) + " err=" +
                    out_rel_build.err);
    }
    std::vector<std::uint8_t> out_dbg_file;
    std::vector<std::uint8_t> out_rel_file;
    std::span<const std::uint8_t> out_dbg_code;
    std::span<const std::uint8_t> out_rel_code;
    if (auto status = b86_scan_code_bytes(out_dbg, out_dbg_file, out_dbg_code);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (auto status = b86_scan_code_bytes(out_rel, out_rel_file, out_rel_code);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (!b86_contains(out_dbg_code, k197Call)) {
        cleanup();
        return fail("b86: debug 产物未发射 输出调试文本(197)");
    }
    if (b86_contains(out_rel_code, k197Call)) {
        cleanup();
        return fail("b86: 发布版仍发射了 输出调试文本(197)");
    }
    exit_code = -1;
    output.clear();
    if (auto run = run_executable_capture(out_dbg, exit_code, output);
        !run.ok()) {
        cleanup();
        return run;
    }
    // 2026-12-02 debug 可见性：LinkImage 调试版启动 DBWIN 转发，krnln 197
    // `输出调试文本("X")` 只写 ODS 的路径现在也会出现在 stdout（与 stderr
    // 合并捕获）。因此断言从“仅 END”改为“X 与 END 都出现”，不锁定线程
    // 调度决定的先后顺序（监听线程异步写 stdout）。
    if (exit_code != 0 || output.find("END") == std::string::npos ||
        output.find("X") == std::string::npos) {
        cleanup();
        return fail("b86: 调试输出样本 exit=" +
                    std::to_string(exit_code) + " out=" +
                    w18_escape(output) + "（期望 0 且含 X/END）");
    }

    // 3) 2026-12-04：静态调试已移除，`--static` 与 `--debug-build` 互斥，
    //    必须在 codegen/链接前 rc=2 且不产出。
    const std::string out_static =
        common::path_join(directory, "out_static_dbg.exe");
    auto static_build = run_cli(
        {"exe", "--static", "--debug-build", out_project, out_static});
    if (static_build.code != 2 ||
        static_build.err.find("STATIC_DEBUG_UNSUPPORTED") ==
            std::string::npos ||
        common::path_exists(out_static)) {
        cleanup();
        return fail("b86: --static --debug-build 应 rc=2 且无产物, code=" +
                    std::to_string(static_build.code) + " err=" +
                    static_build.err);
    }

    // 4) 默认 loader debug 变体：失败路径追加 stderr 导入，发布版不变。
    std::size_t image_offset = 0;
    std::size_t image_tail = 0;
    if (auto status = b86_locate_data(dbg_file, image_offset, image_tail);
        !status.ok()) {
        cleanup();
        return status;
    }
    const std::span<const std::uint8_t> image(
        dbg_file.data() + image_offset, image_tail);
    codegen::LoaderExeOptions debug_loader_options;
    debug_loader_options.debug_build = true;
    auto debug_loader =
        codegen::emit_loader_exe(image, debug_loader_options);
    auto release_loader = codegen::emit_loader_exe(image, {});
    if (!debug_loader.ok()) {
        cleanup();
        return fail("b86: debug loader 生成失败: " +
                    debug_loader.status().to_string());
    }
    if (!release_loader.ok()) {
        cleanup();
        return fail("b86: release loader 生成失败: " +
                    release_loader.status().to_string());
    }
    const codegen::LoaderExeInfo& debug_info = debug_loader.value().info;
    const codegen::LoaderExeInfo& release_info = release_loader.value().info;
    const auto has_import = [](const codegen::LoaderExeInfo& loader,
                               std::string_view name) {
        return std::find(loader.import_functions.begin(),
                         loader.import_functions.end(),
                         name) != loader.import_functions.end();
    };
    if (release_info.import_functions.size() != 11 ||
        has_import(release_info, "GetStdHandle") ||
        has_import(release_info, "WriteFile")) {
        cleanup();
        return fail("b86: 发布版 loader 导入集合变化 size=" +
                    std::to_string(release_info.import_functions.size()));
    }
    if (!has_import(debug_info, "GetStdHandle") ||
        !has_import(debug_info, "WriteFile")) {
        cleanup();
        return fail("b86: debug loader 缺少 GetStdHandle/WriteFile");
    }
    if (debug_info.import_dlls.size() !=
        release_info.import_dlls.size() + 1) {
        cleanup();
        return fail("b86: debug loader 未追加 kernel32 描述符 dlls=" +
                    std::to_string(debug_info.import_dlls.size()));
    }
    // 失败路径调用点：发布版 call IAT MessageBoxA（0x402020），
    // debug 版不弹模态，不应出现该调用。
    const std::span<const std::uint8_t> release_text(
        release_loader.value().bytes.data() + 0x400,
        release_info.image_offset - 0x400);
    const std::span<const std::uint8_t> debug_text(
        debug_loader.value().bytes.data() + 0x400,
        debug_info.image_offset - 0x400);
    constexpr std::uint8_t kMessageBoxCall[] = {0xFF, 0x15, 0x20,
                                                0x20, 0x40, 0x00};
    if (std::search(release_text.begin(), release_text.end(),
                    std::begin(kMessageBoxCall),
                    std::end(kMessageBoxCall)) == release_text.end()) {
        cleanup();
        return fail("b86: 发布版 loader 缺少 MessageBoxA 失败路径");
    }
    if (std::search(debug_text.begin(), debug_text.end(),
                    std::begin(kMessageBoxCall),
                    std::end(kMessageBoxCall)) != debug_text.end()) {
        cleanup();
        return fail("b86: debug loader 仍调用 MessageBoxA（应写 stderr）");
    }

    cleanup();
    return {};
}

// 2026-12-05：`--debug-build` 统一生成可运行 exe。
//   * 程序类型 1000/2 在 debug 下按控制台 exe 发射（入口 `_启动子程序`）；
//     非 debug 仍保留 EXE_MODULE_PROJECT / DLL 产物；
//   * `ec`/`epk --debug-build` 输出扩展名替换为 `.exe`，不写 `.ec`/`.epk`。
// 默认档：全部走 LinkImage，无外部 link.exe。
Status test_debug_unified_exe() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("debug_unified: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };
    const auto write_project = [&](std::string_view name, int program_type,
                                   std::string_view code) -> Status {
        const std::string project =
            common::path_join(directory, std::string(name));
        const std::string config =
            "{\n"
            "    \"程序类型\": " + std::to_string(program_type) + ",\n"
            "    \"名称\": \"" + std::string(name) + "\",\n"
            "    \"支持库\": [\"krnln\"],\n"
            "    \"模块\": []\n"
            "}\n";
        Status status = w19_write_file(
            common::path_join(project, "配置.config.json"), config);
        if (status.ok()) {
            status = w19_write_file(
                common::path_join(common::path_join(project, "代码"),
                                  "main.static.e.txt"),
                std::string(code));
        }
        return status;
    };
    const auto run_output = [&](const std::string& exe, int expected_rc,
                                std::string_view needle) -> Status {
        int exit_code = -1;
        std::string output;
        if (auto status = run_executable_capture(exe, exit_code, output);
            !status.ok()) {
            return status;
        }
        if (exit_code != expected_rc || output.find(needle) == std::string::npos) {
            return fail("debug_unified: " + exe + " exit=" +
                        std::to_string(exit_code) + " out=" +
                        w18_escape(output));
        }
        return {};
    };

    // 1) 类型 1000：debug 产出 exe（公开方法保根），非 debug 仍 rc=3。
    const std::string module_code =
        ".版本 2\n.支持库 krnln\n.程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    输出调试文本 (“MODDBG”)\n"
        "    返回 (0)\n"
        ".子程序 加法, 整数型, 公开\n"
        ".参数 a, 整数型\n.参数 b, 整数型\n"
        "    返回 (a ＋ b)\n";
    const std::string module_project =
        common::path_join(directory, "module_probe");
    if (auto status =
            write_project("module_probe", 1000, module_code);
        !status.ok()) {
        cleanup();
        return status;
    }
    const std::string module_exe =
        common::path_join(directory, "module_dbg.exe");
    CliResult built =
        run_cli({"exe", "--debug-build", module_project, module_exe});
    if (built.code != 0 || !common::path_exists(module_exe)) {
        cleanup();
        return fail("debug_unified: 模块 debug rc=" +
                    std::to_string(built.code) + " err=" + built.err);
    }
    auto module_map =
        common::read_all(module_exe + ".ecxxmap.json");
    if (!module_map.ok() ||
        std::string(reinterpret_cast<const char*>(module_map.value().data()),
                    module_map.value().size())
                .find("加法") == std::string::npos) {
        cleanup();
        return fail("debug_unified: 模块公开方法未保根");
    }
    if (auto status = run_output(module_exe, 0, "MODDBG"); !status.ok()) {
        cleanup();
        return status;
    }
    const std::string module_rel =
        common::path_join(directory, "module_rel.exe");
    built = run_cli({"exe", module_project, module_rel});
    if (built.code != 3 || common::path_exists(module_rel) ||
        built.err.find("EXE_MODULE_PROJECT") == std::string::npos) {
        cleanup();
        return fail("debug_unified: 非 debug 模块 exe 应 rc=3, code=" +
                    std::to_string(built.code) + " err=" + built.err);
    }

    // 2) 类型 2：debug 产出 CUI exe；非 debug 仍产出 DLL。
    const std::string dll_code =
        ".版本 2\n.支持库 krnln\n.程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    输出调试文本 (“DLLDBG”)\n"
        "    返回 (0)\n"
        ".子程序 加法, 整数型, 公开\n"
        ".参数 a, 整数型\n.参数 b, 整数型\n"
        "    返回 (a ＋ b)\n";
    const std::string dll_project = common::path_join(directory, "dll_probe");
    if (auto status = write_project("dll_probe", 2, dll_code);
        !status.ok()) {
        cleanup();
        return status;
    }
    const auto pe_flags = [](const std::string& path, int& subsystem,
                             bool& is_dll) -> Status {
        auto data = common::read_all(path);
        if (!data.ok()) return data.status();
        const auto& file = data.value();
        if (file.size() < 0x40) return fail("debug_unified: PE 过短");
        const std::uint32_t pe = b86_u32(file, 0x3C);
        if (pe + 24 + 70 > file.size()) {
            return fail("debug_unified: PE 越界");
        }
        is_dll = (b86_u16(file, pe + 4 + 18) & 0x2000u) != 0;
        subsystem = static_cast<int>(b86_u16(file, pe + 24 + 68));
        return {};
    };
    const std::string dll_dbg = common::path_join(directory, "dll_dbg.exe");
    built = run_cli({"exe", "--debug-build", dll_project, dll_dbg});
    if (built.code != 0 || !common::path_exists(dll_dbg)) {
        cleanup();
        return fail("debug_unified: DLL debug rc=" +
                    std::to_string(built.code) + " err=" + built.err);
    }
    int subsystem = 0;
    bool is_dll = true;
    if (auto status = pe_flags(dll_dbg, subsystem, is_dll); !status.ok()) {
        cleanup();
        return status;
    }
    if (is_dll || subsystem != 3) {
        cleanup();
        return fail("debug_unified: DLL debug 不是 CUI exe dll=" +
                    std::to_string(is_dll) + " sub=" +
                    std::to_string(subsystem));
    }
    if (auto status = run_output(dll_dbg, 0, "DLLDBG"); !status.ok()) {
        cleanup();
        return status;
    }
    const std::string dll_rel = common::path_join(directory, "dll_rel.dll");
    built = run_cli({"exe", dll_project, dll_rel});
    if (built.code != 0 || !common::path_exists(dll_rel)) {
        cleanup();
        return fail("debug_unified: 非 debug DLL rc=" +
                    std::to_string(built.code) + " err=" + built.err);
    }
    if (auto status = pe_flags(dll_rel, subsystem, is_dll); !status.ok()) {
        cleanup();
        return status;
    }
    if (!is_dll) {
        cleanup();
        return fail("debug_unified: 非 debug DLL 产物缺 DLL 位");
    }

    // 3) 类型 1：ec/epk debug 输出 .exe，不写 .ec/.epk。
    const std::string console_code =
        ".版本 2\n.支持库 krnln\n.程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    输出调试文本 (“CONDBG”)\n"
        "    返回 (0)\n";
    const std::string console_project =
        common::path_join(directory, "console_probe");
    if (auto status = write_project("console_probe", 1, console_code);
        !status.ok()) {
        cleanup();
        return status;
    }
    const std::string ec_out = common::path_join(directory, "from_ec.ec");
    const std::string ec_exe = common::path_join(directory, "from_ec.exe");
    built = run_cli({"ec", "--debug-build", console_project, ec_out});
    if (built.code != 0 || !common::path_exists(ec_exe) ||
        common::path_exists(ec_out)) {
        cleanup();
        return fail("debug_unified: ec debug 应写 .exe, code=" +
                    std::to_string(built.code) + " err=" + built.err);
    }
    if (auto status = run_output(ec_exe, 0, "CONDBG"); !status.ok()) {
        cleanup();
        return status;
    }
    const std::string epk_out = common::path_join(directory, "from_epk.epk");
    const std::string epk_exe = common::path_join(directory, "from_epk.exe");
    built = run_cli({"epk", "--debug-build", console_project, epk_out});
    if (built.code != 0 || !common::path_exists(epk_exe) ||
        common::path_exists(epk_out)) {
        cleanup();
        return fail("debug_unified: epk debug 应写 .exe, code=" +
                    std::to_string(built.code) + " err=" + built.err);
    }
    if (auto status = run_output(epk_exe, 0, "CONDBG"); !status.ok()) {
        cleanup();
        return status;
    }
    // 非 debug ec 仍按原规则拒绝非模块工程（rc=3、不产出）。
    const std::string ec_rel = common::path_join(directory, "rel.ec");
    built = run_cli({"ec", console_project, ec_rel});
    if (built.code != 3 || common::path_exists(ec_rel)) {
        cleanup();
        return fail("debug_unified: 非 debug ec 应拒绝类型 1, code=" +
                    std::to_string(built.code) + " err=" + built.err);
    }
    cleanup();
    return {};
}

// 2026-12-04：默认 LinkImage `--debug-build` 的 spec `调试输出`。
// loader 在进入 krnln 前预加载同目录 krnln.fne 并调 spec GetNewInf，
// 使 `g_GlobalDatas[0]` 指向可用的 krnln 197；随后 spec 按原生格式
// （全角引号、` | `、字节集）输出一行，经 DBWIN 转发到 stdout。
// 发布版仍按 state bit4 删除两条调试命令，无输出。
// full-only：链接并运行 debug/release 各一次。
Status test_debug_trace_spec_e2e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("dbg_trace: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };
    const std::string project = common::path_join(directory, "project");
    const std::string code_text =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".支持库 spec\n"
        "\n"
        ".程序集 程序集1\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        "    输出调试文本 (“KRNDBG”)\n"
        "    调试输出 (“TRACEDBG”)\n"
        "    调试输出 (“TXT”, 123, {1, 2, 3})\n"
        "    返回 (0)\n";
    if (auto status =
            b81_write_project(project, "[\"krnln\",\"spec\"]", code_text);
        !status.ok()) {
        cleanup();
        return status;
    }
    const std::string exe_dbg = common::path_join(directory, "dbg.exe");
    const std::string exe_rel = common::path_join(directory, "rel.exe");
    const CliResult dbg_build =
        run_cli({"exe", "--debug-build", project, exe_dbg});
    if (dbg_build.code != 0 || !exe_build_ok(dbg_build.out)) {
        cleanup();
        return fail("dbg_trace: debug 编译失败 rc=" +
                    std::to_string(dbg_build.code) + " out=" +
                    dbg_build.out + " err=" + dbg_build.err);
    }
    const CliResult rel_build = run_cli({"exe", project, exe_rel});
    if (rel_build.code != 0 || !exe_build_ok(rel_build.out)) {
        cleanup();
        return fail("dbg_trace: release 编译失败 rc=" +
                    std::to_string(rel_build.code) + " err=" +
                    rel_build.err);
    }
    // 静态调试已移除：同工程 `--static --debug-build` rc=2 且无产物。
    const std::string exe_static = common::path_join(directory, "st.exe");
    const CliResult static_build =
        run_cli({"exe", "--static", "--debug-build", project, exe_static});
    if (static_build.code != 2 ||
        static_build.err.find("STATIC_DEBUG_UNSUPPORTED") ==
            std::string::npos ||
        common::path_exists(exe_static)) {
        cleanup();
        return fail("dbg_trace: 静态调试应 rc=2 且无产物, rc=" +
                    std::to_string(static_build.code) + " err=" +
                    static_build.err);
    }

    int exit_code = -1;
    std::string output;
    if (auto status = run_executable_capture(exe_dbg, exit_code, output);
        !status.ok()) {
        cleanup();
        return status;
    }
    // GBK 全角引号 A1B0/A1B1；字节集前缀 GBK "字节集"。
    const std::string trace = "* \xA1\xB0TRACEDBG\xA1\xB1";
    const std::string binary =
        "* \xA1\xB0TXT\xA1\xB1 | 123 | \xD7\xD6\xBD\xDA\xBC\xAF:3{1,2,3}";
    if (exit_code != 0 || output.find("* KRNDBG") == std::string::npos ||
        output.find(trace) == std::string::npos ||
        output.find(binary) == std::string::npos) {
        cleanup();
        return fail("dbg_trace: debug 运行 exit=" +
                    std::to_string(exit_code) + " out=" +
                    w18_escape(output) +
                    "（期望 * KRNDBG 与 spec 原生格式行）");
    }
    exit_code = -1;
    output.clear();
    if (auto status = run_executable_capture(exe_rel, exit_code, output);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (exit_code != 0 || !output.empty()) {
        cleanup();
        return fail("dbg_trace: release 运行 exit=" +
                    std::to_string(exit_code) + " out=" +
                    w18_escape(output) + "（期望 0 且无调试输出）");
    }

    // 独立 debug：资产集额外打包 extract-only `krnln.fne`，解包目录同时
    // 有 krnln.fnr（运行期内核）+ krnln.fne（spec GetNewInf）+ spec.fne。
    const std::string outlib =
        "E_TRACE" + std::to_string(GetCurrentProcessId());
    const std::string ind_exe = common::path_join(directory, "ind.exe");
    const CliResult ind_build = run_cli(
        {"exe", "--independent", "--debug-build", "--outlibdir", outlib,
         project, ind_exe});
    if (ind_build.code != 0 || !common::path_exists(ind_exe)) {
        cleanup();
        return fail("dbg_trace: 独立 debug 编译失败 rc=" +
                    std::to_string(ind_build.code) + " err=" +
                    ind_build.err);
    }
    exit_code = -1;
    output.clear();
    if (auto status = run_executable_capture(ind_exe, exit_code, output);
        !status.ok()) {
        cleanup();
        return status;
    }
    if (exit_code != 0 || output.find("* KRNDBG") == std::string::npos ||
        output.find(trace) == std::string::npos ||
        output.find(binary) == std::string::npos) {
        cleanup();
        return fail("dbg_trace: 独立 debug 运行 exit=" +
                    std::to_string(exit_code) + " out=" +
                    w18_escape(output));
    }
    {
        wchar_t temp[1024] = {};
        const DWORD length = GetTempPathW(1024, temp);
        if (length != 0 && length < 1024) {
            auto temp_utf8 =
                common::wide_to_utf8(std::wstring_view(temp, length));
            if (temp_utf8.ok()) {
                remove_directory_tree(common::path_join(
                    temp_utf8.value(), outlib));
            }
        }
    }
    cleanup();
    return {};
}

// 2026-12-02 / 2026-12-04：调试模式可观测性（控制台工程，默认 LinkImage）：
//   * `--debug-build` 强制 console 子系统（PE subsystem=3）；
//   * `输出调试文本` 经 DBWIN 转发到 stdout（krnln 197 只写 ODS）；
//   * 发布版裁剪调试命令、不链接 DBWIN 桩，stdout 仅业务输出。
// 静态调试已移除（`--static --debug-build` rc=2），本用例只覆盖默认路径。
// full-only：链接并运行 debug/release 各一次。
Status test_debug_build_console_e2e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("dbg_console: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };
    const std::string project = common::path_join(directory, "project");
    const std::string code_text =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        "    输出调试文本 (“XDBG”)\n"
        "    标准输出 (, “MAIN” ＋ 字符 (10))\n"
        "    返回 (0)\n";
    if (auto status = b81_write_project(project, "[\"krnln\"]", code_text);
        !status.ok()) {
        cleanup();
        return status;
    }
    const auto pe_subsystem = [](const std::string& path,
                                 int& subsystem) -> Status {
        auto data = common::read_all(path);
        if (!data.ok()) return data.status();
        const std::vector<std::uint8_t>& file = data.value();
        if (file.size() < 0x40) return fail("dbg_console: PE 过短");
        const std::uint32_t pe = b86_u32(file, 0x3C);
        const std::size_t optional = static_cast<std::size_t>(pe) + 24;
        if (optional + 70 > file.size()) {
            return fail("dbg_console: PE 可选头越界");
        }
        subsystem = static_cast<int>(b86_u16(file, optional + 68));
        return {};
    };
    const auto has_marker = [](const std::string& path,
                               const char* marker) -> bool {
        auto data = common::read_all(path);
        if (!data.ok()) return false;
        const auto& file = data.value();
        return std::search(file.begin(), file.end(), marker,
                           marker + std::strlen(marker)) != file.end();
    };

    const std::string exe_dbg = common::path_join(directory, "dbg.exe");
    const std::string exe_rel = common::path_join(directory, "rel.exe");
    const CliResult dbg_build =
        run_cli({"exe", "--debug-build", project, exe_dbg});
    if (dbg_build.code != 0 || !exe_build_ok(dbg_build.out) ||
        dbg_build.out.find("exe: debug_build=on") == std::string::npos) {
        cleanup();
        return fail("dbg_console: debug 编译失败 rc=" +
                    std::to_string(dbg_build.code) + " out=" +
                    dbg_build.out + " err=" + dbg_build.err);
    }
    const CliResult rel_build = run_cli({"exe", project, exe_rel});
    if (rel_build.code != 0 || !exe_build_ok(rel_build.out)) {
        cleanup();
        return fail("dbg_console: release 编译失败 rc=" +
                    std::to_string(rel_build.code) + " err=" +
                    rel_build.err);
    }
    int dbg_subsystem = 0;
    int rel_subsystem = 0;
    Status status;
    if (auto check = pe_subsystem(exe_dbg, dbg_subsystem);
        !check.ok()) {
        status = check;
    } else if (auto check = pe_subsystem(exe_rel, rel_subsystem);
               !check.ok()) {
        status = check;
    } else if (dbg_subsystem != 3 || rel_subsystem != 3) {
        status = fail("dbg_console: subsystem debug=" +
                      std::to_string(dbg_subsystem) + " release=" +
                      std::to_string(rel_subsystem) + "（期望 3）");
    } else if (!has_marker(exe_dbg, "DBWIN_BUFFER")) {
        status = fail("dbg_console: debug 产物缺少 DBWIN 转发桩");
    } else if (has_marker(exe_rel, "DBWIN_BUFFER")) {
        status = fail("dbg_console: release 产物引入了 DBWIN 转发桩");
    }
    int exit_code = -1;
    std::string output;
    if (status.ok()) {
        status = run_executable_capture(exe_dbg, exit_code, output);
    }
    if (status.ok()) {
        if (exit_code != 0 ||
            output.find("XDBG") == std::string::npos ||
            output.find("MAIN") == std::string::npos) {
            status = fail("dbg_console: debug 运行 exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output) +
                          "（期望 0 且含 XDBG/MAIN）");
        }
    }
    if (status.ok()) {
        exit_code = -1;
        output.clear();
        status = run_executable_capture(exe_rel, exit_code, output);
    }
    if (status.ok()) {
        if (exit_code != 0 || output != "MAIN\r\n") {
            status = fail("dbg_console: release 运行 exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output) + "（期望 0/MAIN）");
        }
    }
    cleanup();
    return status;
}

// 批 99-B：DLL loader 失败路径的机器码字节断言（fast：只生成 PE，不运行）。
//   * 默认动态 DLL：发布版 .text 有 call [MessageBoxA]、无 WriteFile；
//     --debug-build 相反（GetStdHandle + WriteFile，无 MessageBoxA）。
//   * 独立 DLL（--independent）：debug 版 loader 机器码（合并 C 解包桩
//     之前）同样无 MessageBoxA，且有 GetStdHandle/WriteFile 调用；发布版
//     机器码保持 C 桩路径（loader 段三条 IAT 调用均为 0）。
Status test_b99_dll_loader_debug_bytes() {
    const std::vector<std::uint8_t> link_image(0x60, 0);

    const auto loader_text = [](const codegen::LoaderDll& loader)
        -> std::span<const std::uint8_t> {
        const auto& file = loader.bytes;
        const std::uint32_t pe = b86_u32(file, 0x3C);
        const std::uint16_t section_count = b86_u16(file, pe + 6);
        const std::uint16_t optional_size = b86_u16(file, pe + 20);
        const std::size_t table =
            static_cast<std::size_t>(pe) + 24 + optional_size;
        for (std::uint16_t i = 0; i < section_count; ++i) {
            const std::size_t at = table + static_cast<std::size_t>(i) * 40;
            if (std::memcmp(file.data() + at, ".text\0\0\0", 8) != 0) {
                continue;
            }
            const std::uint32_t raw = b86_u32(file, at + 20);
            return std::span<const std::uint8_t>(
                file.data() + raw, loader.info.loader_code_size);
        }
        return {};
    };
    const auto slot_va = [](const codegen::LoaderDll& loader,
                            std::string_view name) -> std::uint32_t {
        for (const codegen::LoaderDllImportSlot& slot :
             loader.info.import_slots) {
            if (slot.name == name) return slot.va;
        }
        return 0;
    };
    const auto count_calls = [](std::span<const std::uint8_t> text,
                                std::uint32_t va) -> std::size_t {
        if (va == 0) return 0;
        const std::uint8_t pattern[6] = {
            0xFF, 0x15,
            static_cast<std::uint8_t>(va & 0xFF),
            static_cast<std::uint8_t>((va >> 8) & 0xFF),
            static_cast<std::uint8_t>((va >> 16) & 0xFF),
            static_cast<std::uint8_t>((va >> 24) & 0xFF)};
        std::size_t count = 0;
        auto it = text.begin();
        for (;;) {
            it = std::search(it, text.end(), pattern, pattern + 6);
            if (it == text.end()) break;
            ++count;
            ++it;
        }
        return count;
    };

    // ---- 默认动态 DLL ----
    auto dynamic_release = codegen::emit_loader_dll(link_image, {});
    codegen::LoaderDllOptions dynamic_debug_options;
    dynamic_debug_options.debug_build = true;
    auto dynamic_debug =
        codegen::emit_loader_dll(link_image, dynamic_debug_options);
    if (!dynamic_release.ok() || !dynamic_debug.ok()) {
        return fail("b99: 动态 DLL loader 生成失败");
    }
    const std::span<const std::uint8_t> dyn_rel_text =
        loader_text(dynamic_release.value());
    const std::span<const std::uint8_t> dyn_dbg_text =
        loader_text(dynamic_debug.value());
    if (dyn_rel_text.empty() || dyn_dbg_text.empty()) {
        return fail("b99: 动态 DLL loader 缺少 .text");
    }
    const std::uint32_t dyn_rel_mb =
        slot_va(dynamic_release.value(), "MessageBoxA");
    const std::uint32_t dyn_dbg_mb =
        slot_va(dynamic_debug.value(), "MessageBoxA");
    const std::uint32_t dyn_dbg_std =
        slot_va(dynamic_debug.value(), "GetStdHandle");
    const std::uint32_t dyn_dbg_write =
        slot_va(dynamic_debug.value(), "WriteFile");
    if (count_calls(dyn_rel_text, dyn_rel_mb) != 1 ||
        count_calls(dyn_rel_text, dyn_dbg_write) != 0 ||
        count_calls(dyn_rel_text, dyn_dbg_std) != 0) {
        return fail("b99: 动态发布版 loader 失败路径不是单个 MessageBoxA");
    }
    if (count_calls(dyn_dbg_text, dyn_dbg_mb) != 0 ||
        count_calls(dyn_dbg_text, dyn_dbg_std) != 1 ||
        count_calls(dyn_dbg_text, dyn_dbg_write) != 1) {
        return fail("b99: 动态 debug loader 未走 GetStdHandle/WriteFile");
    }

    // ---- 独立 DLL（--independent） ----
    codegen::LoaderDllOptions indep_release_options;
    indep_release_options.independent = true;
    indep_release_options.outlib_dir = "E_N60005";
    indep_release_options.assets.push_back({"b99res", "krnln.fnr"});
    codegen::LoaderDllOptions indep_debug_options = indep_release_options;
    indep_debug_options.debug_build = true;
    auto indep_release =
        codegen::emit_loader_dll(link_image, indep_release_options);
    auto indep_debug =
        codegen::emit_loader_dll(link_image, indep_debug_options);
    if (!indep_release.ok() || !indep_debug.ok()) {
        return fail("b99: 独立 DLL loader 生成失败");
    }
    const auto indep_rel_text = loader_text(indep_release.value());
    const auto indep_dbg_text = loader_text(indep_debug.value());
    if (indep_rel_text.empty() || indep_dbg_text.empty()) {
        return fail("b99: 独立 DLL loader 缺少 .text");
    }
    const std::uint32_t indep_dbg_mb =
        slot_va(indep_debug.value(), "MessageBoxA");
    const std::uint32_t indep_dbg_std =
        slot_va(indep_debug.value(), "GetStdHandle");
    const std::uint32_t indep_dbg_write =
        slot_va(indep_debug.value(), "WriteFile");
    // 发布版 GetNewSock 失败走 C 桩（ecxx_loader_message→MessageBoxA），
    // loader 机器码本身三条 IAT 调用均为 0，字节与旧版保持一致。
    if (count_calls(indep_rel_text, slot_va(indep_release.value(),
                                            "MessageBoxA")) != 0 ||
        count_calls(indep_rel_text, slot_va(indep_release.value(),
                                            "GetStdHandle")) != 0 ||
        count_calls(indep_rel_text, slot_va(indep_release.value(),
                                            "WriteFile")) != 0) {
        return fail("b99: 独立发布版 loader 失败路径字节发生变化");
    }
    // 独立 debug 失败块有 iface/invalid 两个出口，各写一次 stderr。
    if (count_calls(indep_dbg_text, indep_dbg_mb) != 0 ||
        count_calls(indep_dbg_text, indep_dbg_std) == 0 ||
        count_calls(indep_dbg_text, indep_dbg_write) == 0) {
        return fail("b99: 独立 debug loader 未走 GetStdHandle/WriteFile");
    }
    return {};
}

// 批 99：LinkImage 调试错误管理器回调 blob 的静态回归（fast：只生成 PE）。
// b99 §1 已定位 b86「空串」是探针伪影：手写 blob 保留了原方法的 kind1
// fixup，装载期把 MDATA 的 disp/imm 改写。产品发射器必须保证：
//   * 642 安装序列的 lo（kind3 目标）指向回调 blob；
//   * blob 内 12B MDATA = {lo=[ebp+0xC] 文本指针, hi=0, dt=0x80000004}；
//   * code fixup 表中没有任何项落在 [blob_start, blob_end)。
Status test_b99_linkimage_debug_blob_fixups() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b99_blob: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };
    const std::string project = common::path_join(directory, "blob");
    const std::string code_text =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n";
    if (auto status = b81_write_project(project, "[\"krnln\"]", code_text);
        !status.ok()) {
        cleanup();
        return status;
    }
    const std::string exe_path = common::path_join(directory, "blob_dbg.exe");
    auto built =
        run_cli({"exe", "--independent", "--debug-build", project, exe_path});
    if (built.code != 0) {
        cleanup();
        return fail("b99_blob: 编译失败 code=" + std::to_string(built.code) +
                    " err=" + built.err);
    }

    auto bytes = common::read_all(exe_path);
    if (!bytes.ok()) {
        cleanup();
        return bytes.status();
    }
    const std::vector<std::uint8_t>& file = bytes.value();
    std::size_t image_offset = 0;
    std::size_t tail_size = 0;
    if (auto status = b86_locate_data(file, image_offset, tail_size);
        !status.ok()) {
        cleanup();
        return status;
    }
    const std::span<const std::uint8_t> image(file.data() + image_offset,
                                              tail_size);
    auto parsed = codegen::parse_link_image(image);
    if (!parsed.ok()) {
        cleanup();
        return fail("b99_blob: LinkImage 解析失败: " +
                    parsed.status().to_string());
    }
    const codegen::LinkImageSummary& summary = parsed.value();
    std::span<const std::uint8_t> code;
    for (const codegen::LinkImageRecordInfo& record : summary.records) {
        if (record.name == "code") {
            code = image.subspan(record.data_offset, record.data_size);
            break;
        }
    }
    if (code.empty()) {
        cleanup();
        return fail("b99_blob: LinkImage 缺少 code 记录");
    }
    const auto read_u32 = [&](std::span<const std::uint8_t> data,
                              std::size_t at) -> std::uint32_t {
        return static_cast<std::uint32_t>(data[at]) |
               (static_cast<std::uint32_t>(data[at + 1]) << 8) |
               (static_cast<std::uint32_t>(data[at + 2]) << 16) |
               (static_cast<std::uint32_t>(data[at + 3]) << 24);
    };

    // 642 安装序列：`... 68 <lo> 6A 01 BB 08 0A 00 00 E8`。
    const auto call = std::search(code.begin(), code.end(),
                                  std::begin(k642Call), std::end(k642Call));
    if (call == code.end()) {
        cleanup();
        return fail("b99_blob: 缺少 642 安装序列");
    }
    const std::size_t call_at = static_cast<std::size_t>(call - code.begin());
    if (call_at < 4) {
        cleanup();
        return fail("b99_blob: 642 序列过于靠前");
    }
    bool fixup_target = false;
    for (const codegen::LinkImageFixup& fixup : summary.fixups) {
        if (fixup.kind == 3 && fixup.code_offset == call_at - 4) {
            fixup_target = true;
            break;
        }
    }
    if (!fixup_target) {
        cleanup();
        return fail("b99_blob: 642 lo 不是 kind3 fixup 目标");
    }
    const std::uint32_t blob =
        read_u32(code, call_at - 4);
    if (blob >= code.size() || blob + 58 > code.size()) {
        cleanup();
        return fail("b99_blob: 回调 blob 偏移越界 " + std::to_string(blob));
    }
    // 序言 + `mov eax,[ebp+0xC]; mov [esp],eax` + hi/dt 两条 MDATA。
    constexpr std::uint8_t kBlobHead[] = {
        0x55, 0x8B, 0xEC, 0x53, 0x56, 0x57, 0x83, 0xEC,
        0x10, 0x8B, 0x45, 0x0C, 0x89, 0x04, 0x24, 0xC7,
        0x44, 0x24, 0x04, 0x00, 0x00, 0x00, 0x00, 0xC7,
        0x44, 0x24, 0x08, 0x04, 0x00, 0x00, 0x80};
    if (!std::equal(std::begin(kBlobHead), std::end(kBlobHead),
                    code.begin() + blob)) {
        cleanup();
        return fail("b99_blob: 回调 blob 序言/MDATA 形态变化");
    }
    if (read_u32(code, blob + 19) != 0u ||
        read_u32(code, blob + 27) != 0x80000004u) {
        cleanup();
        return fail("b99_blob: MDATA hi/dt 不是 {0, 0x80000004}");
    }
    if (!std::equal(std::begin(k197Call), std::end(k197Call),
                    code.begin() + blob + 31)) {
        cleanup();
        return fail("b99_blob: blob 内缺少 197 调用序列");
    }
    // 197 之后追加：mov eax,[_ecxx_dbg_location]（A1 + kind2 fixup）+
    // test/jz + 第二次 197。尾部落到原 58B 之后 50B。
    if (code[blob + 46] != 0xA1) {
        cleanup();
        return fail("b99_blob: 缺失调试位置读取 A1");
    }
    const bool location_fixup = [&] {
        for (const codegen::LinkImageFixup& fixup : summary.fixups) {
            if (fixup.kind == 2 && fixup.code_offset == blob + 47) {
                return true;
            }
        }
        return false;
    }();
    if (!location_fixup) {
        cleanup();
        return fail("b99_blob: `_ecxx_dbg_location` 不是 kind2 fixup 目标");
    }
    // 回调尾部固定为 `mov eax,1; ret 8`；前面可能包含调试位置查表/局部
    // 槽，长度不固定，按字节模式在 callback 附近定位。
    constexpr std::uint8_t kBlobTail[] = {0xB8, 0x01, 0x00, 0x00,
                                          0x00, 0xC2, 0x08, 0x00};
    const std::size_t tail_limit =
        std::min(code.size(), static_cast<std::size_t>(blob) + 1600);
    const auto tail = std::search(code.begin() + blob, code.begin() + tail_limit,
                                  std::begin(kBlobTail), std::end(kBlobTail));
    if (tail == code.begin() + tail_limit) {
        cleanup();
        return fail("b99_blob: blob 尾部不是 mov eax,1; ret 8");
    }
    cleanup();
    return {};
}

// 批 87（C87-0）：LinkImage（默认/--independent）`&方法`（SubPtr）的 ECL
// 适配 thunk。
//
// R86-2 实测：LinkImage 下 `&方法` 曾是裸方法偏移，交给 krnln 错误管理器
// （`置错误提示管理 (&错误处理)`）时文本实参是 `char*`、方法体按 4B 槽地址
// 二次解引用，且 LinkImage 方法用 `mov ebx,<help>; call` 不恢复 ebx →
// 0xC0000005。本用例验证修复：
//   1) 默认 / --independent 编译 rc=0，产物 code 记录含 ECL 同构 thunk
//      （push esi/edi/ebx + ret N）；默认与独立只运行**一次**（--independent，
//      修复前 AV 的模式）；
//   2) 回调收到 (1, 文本)，写到文件的内容以 `1|` + 错误文本开头，进程
//      exit -1（krnln 非模态退出），无 AV；
//   3) --static（COFF thunk）同工程运行一次，行为不变。
// full-only：编译并运行 console 样本（无窗口/无模态）。
Status test_b87_linkimage_subptr_e2e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b87: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };

    const std::string project = common::path_join(directory, "proj");
    const std::string out_file = common::path_join(directory, "err.txt");
    // 路径作为文本字面量嵌入工程；统一用 '/'（既有用例同口径）。
    std::string out_literal = out_file;
    std::replace(out_literal.begin(), out_literal.end(), '\\', '/');
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        "    置错误提示管理 (&错误处理)\n"
        "    触发越界 ()\n"
        "    标准输出 (, “AFTER” ＋ 字符 (10))\n"
        "    返回 (0)\n"
        "\n"
        ".子程序 触发越界,\n"
        ".局部变量 a, 整数型, , “0”\n"
        "    a [1] ＝ 1\n"
        "\n"
        ".子程序 错误处理, 逻辑型\n"
        ".参数 错误码, 整数型\n"
        ".参数 信息, 文本型\n"
        "    写到文件 (\"" + out_literal +
        "\", 到字节集 (到文本 (错误码) ＋ “|” ＋ 信息))\n"
        "    返回 (真)\n";
    if (auto status = b81_write_project(project, "[\"krnln\"]", code);
        !status.ok()) {
        cleanup();
        return status;
    }

    const std::string exe_default = common::path_join(directory, "b87_def.exe");
    const std::string exe_indep = common::path_join(directory, "b87_ind.exe");
    const std::string exe_static =
        common::path_join(directory, "b87_static.exe");
    auto def_build = run_cli({"exe", project, exe_default});
    if (def_build.code != 0) {
        cleanup();
        return fail("b87: 默认编译失败 code=" +
                    std::to_string(def_build.code) + " err=" +
                    def_build.err);
    }
    auto ind_build = run_cli({"exe", "--independent", project, exe_indep});
    if (ind_build.code != 0) {
        cleanup();
        return fail("b87: --independent 编译失败 code=" +
                    std::to_string(ind_build.code) + " err=" +
                    ind_build.err);
    }
    auto static_build = run_cli({"exe", "--static", project, exe_static});
    if (static_build.code != 0) {
        cleanup();
        return fail("b87: --static 编译失败 code=" +
                    std::to_string(static_build.code) + " err=" +
                    static_build.err);
    }

    // LinkImage 产物（默认/独立）必须含带 ebx 保存的适配 thunk：
    //   push ebp; mov ebp,esp; push esi; push edi; push ebx; lea esi,[ebp+8]
    //   ...
    //   lea esp,[ebp-12]; pop ebx; pop edi; pop esi; pop ebp; ret 8
    constexpr std::uint8_t kThunkPrologue[] = {0x55, 0x8B, 0xEC, 0x56, 0x57,
                                               0x53, 0x8D, 0x75, 0x08};
    constexpr std::uint8_t kThunkEpilogue[] = {0x5B, 0x5F, 0x5E, 0x5D,
                                               0xC2, 0x08, 0x00};
    for (const std::string& exe : {exe_default, exe_indep}) {
        std::vector<std::uint8_t> file_bytes;
        std::span<const std::uint8_t> code_bytes;
        if (auto status = b86_scan_code_bytes(exe, file_bytes, code_bytes);
            !status.ok()) {
            cleanup();
            return status;
        }
        if (!b86_contains(code_bytes, kThunkPrologue) ||
            !b86_contains(code_bytes, kThunkEpilogue)) {
            cleanup();
            return fail("b87: LinkImage 产物缺少 SubPtr 适配 thunk: " + exe);
        }
    }

    // 单次运行（--independent，修复前 0xC0000005 的模式）：回调把
    // (1, 错误文本) 写入文件，返回真 → krnln 非模态 exit -1。
    (void)common::remove_file(out_file);
    int exit_code = -1;
    std::string output;
    if (auto run = run_executable_capture(exe_indep, exit_code, output);
        !run.ok()) {
        cleanup();
        return run;
    }
    if (exit_code != -1) {
        cleanup();
        return fail("b87: --independent 产物 exit=" +
                    std::to_string(exit_code) +
                    "（期望 -1；0xC0000005=-1073741819 表示仍 AV）out=" +
                    w18_escape(output));
    }
    if (output.find("AFTER") != std::string::npos) {
        cleanup();
        return fail("b87: 越界错误后仍继续执行 out=" + w18_escape(output));
    }
    auto written = common::read_all(out_file);
    if (!written.ok()) {
        cleanup();
        return fail("b87: 回调未写文件（文本形参 ABI 可能仍不匹配）: " +
                    written.status().to_string());
    }
    const std::vector<std::uint8_t>& bytes = written.value();
    if (bytes.size() <= 2 || bytes[0] != '1' || bytes[1] != '|') {
        cleanup();
        return fail("b87: 回调文件不以 `1|` 开头 size=" +
                    std::to_string(bytes.size()));
    }
    // 注意：文件按字节读为 uint8_t，GBK 串是 char（x86 有符号），
    // 直接 std::search 比较 0x80+ 字节永远不相等；先转成 uint8_t 向量。
    auto gbk = common::utf8_to_gbk("数组成员引用下标超出定义范围");
    const std::string gbk_text = gbk.ok() ? gbk.value() : std::string();
    const std::vector<std::uint8_t> gbk_bytes(gbk_text.begin(),
                                              gbk_text.end());
    if (!gbk.ok() ||
        std::search(bytes.begin(), bytes.end(), gbk_bytes.begin(),
                    gbk_bytes.end()) == bytes.end()) {
        cleanup();
        return fail("b87: 回调文件缺少错误文本 size=" +
                    std::to_string(bytes.size()));
    }

    // 回归：--static（既有 COFF thunk 字节未改）同工程运行一次，行为不变。
    (void)common::remove_file(out_file);
    exit_code = -1;
    output.clear();
    if (auto run = run_executable_capture(exe_static, exit_code, output);
        !run.ok()) {
        cleanup();
        return run;
    }
    if (exit_code != -1) {
        cleanup();
        return fail("b87: --static 产物 exit=" + std::to_string(exit_code) +
                    "（期望 -1）out=" + w18_escape(output));
    }
    auto static_written = common::read_all(out_file);
    if (!static_written.ok() || static_written.value().size() <= 2 ||
        static_written.value()[0] != '1' ||
        static_written.value()[1] != '|') {
        cleanup();
        return fail("b87: --static 回调文件异常（COFF thunk 回归）");
    }

    cleanup();
    return {};
}

// 批 98（T18-A）：--debug-build 独立/动态 DLL 的调试路径。
//   * 调试命令（输出调试文本）在 DLL 内走 krnln 197（help 向量），
//     不出现 `_ecxx_debug_*` COFF 符号 / REL32 warning；
//   * 启动桩安装 krnln 642 错误提示管理（非模态，与同模式非 DLL 一致）；
//   * 发布版仍裁剪调试命令；C 消费者 LoadLibrary/调用/FreeLibrary 正常。
// full-only：编译并运行 C 消费者（不弹模态）。
namespace {

bool b98_contains(std::span<const std::uint8_t> bytes,
                  std::span<const std::uint8_t> pattern) {
    return std::search(bytes.begin(), bytes.end(), pattern.begin(),
                       pattern.end()) != bytes.end();
}

// 超长目录（> MAX_PATH）不能用 std::filesystem::remove_all：MinGW
// libstdc++ 在该路径上会卡住。解包目录只有顶层文件，直接 Win32 删除。
void b98_remove_long_directory(const std::string& utf8_dir) {
    auto wide = common::utf8_to_wide("\\\\?\\" + utf8_dir);
    if (!wide.ok()) return;
    WIN32_FIND_DATAW data{};
    const std::wstring pattern = wide.value() + L"\\*";
    HANDLE find = FindFirstFileW(pattern.c_str(), &data);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            const std::wstring name = data.cFileName;
            if (name == L"." || name == L"..") continue;
            if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                continue;  // 解包桩只写顶层文件
            }
            const std::wstring path = wide.value() + L"\\" + name;
            DeleteFileW(path.c_str());
        } while (FindNextFileW(find, &data));
        FindClose(find);
    }
    RemoveDirectoryW(wide.value().c_str());
}

}  // namespace

Status test_b98_debug_dll_e2e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b98: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };

    const std::string project = common::path_join(directory, "proj");
    const std::string config =
        "{\n"
        "    \"程序类型\": 2,\n"
        "    \"名称\": \"b98dbg\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"T18-A\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    if (auto status = w19_write_file(
            common::path_join(project, "配置.config.json"), config);
        !status.ok()) {
        cleanup();
        return status;
    }
    const std::string body =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , DLL 初始化\n"
        "    probe ()\n"
        "    返回 (0)\n"
        "\n"
        ".子程序 probe, 整数型, 公开\n"
        "    输出调试文本 (“B98-DLL-DEBUG”)\n"
        "    返回 (5)\n";
    if (auto status = w19_write_file(
            common::path_join(
                project,
                common::path_join("代码", "程序集1.static.e.txt")),
            body);
        !status.ok()) {
        cleanup();
        return status;
    }

    const auto check_debug_image = [&](const std::string& path,
                                       const char* label) -> std::string {
        auto bytes = common::read_all(path);
        if (!bytes.ok()) return std::string(label) + ": 读取失败";
        const std::span<const std::uint8_t> view(bytes.value());
        if (!b98_contains(view, k642Call)) {
            return std::string(label) + ": 缺少 642 错误提示管理安装序列";
        }
        if (!b98_contains(view, k197Call)) {
            return std::string(label) + ": 缺少 197 输出调试文本调用";
        }
        return {};
    };

    // 2026-12-05：DLL 工程 debug 统一产出 CUI exe（不是 DLL）。
    const std::string dynamic_dbg =
        common::path_join(directory, "b98_dynamic_dbg.exe");
    auto dynamic_build = run_cli(
        {"exe", "--dynamic", "--debug-build", project, dynamic_dbg});
    if (dynamic_build.code != 0 ||
        dynamic_build.out.find("dll=") != std::string::npos ||
        dynamic_build.out.find("debug_build=on") == std::string::npos) {
        cleanup();
        return fail("b98: --dynamic --debug-build 编译失败 code=" +
                    std::to_string(dynamic_build.code) + " out=" +
                    dynamic_build.out + " err=" + dynamic_build.err);
    }
    if (dynamic_build.err.find("warning") != std::string::npos ||
        dynamic_build.err.find("_ecxx_debug") != std::string::npos) {
        cleanup();
        return fail("b98: 动态调试 DLL 仍有调试桩/符号 warning: " +
                    dynamic_build.err);
    }
    if (auto error = check_debug_image(dynamic_dbg, "动态调试 DLL");
        !error.empty()) {
        cleanup();
        return fail("b98: " + error);
    }

    const std::string independent_dbg =
        common::path_join(directory, "b98_independent_dbg.exe");
    auto independent_build = run_cli(
        {"exe", "--independent", "--debug-build", "--outlibdir",
         "E_B98DBG", project, independent_dbg});
    if (independent_build.code != 0 ||
        independent_build.out.find("dll=") != std::string::npos ||
        independent_build.out.find("debug_build=on") == std::string::npos) {
        cleanup();
        return fail("b98: --independent --debug-build 编译失败 code=" +
                    std::to_string(independent_build.code) + " out=" +
                    independent_build.out + " err=" +
                    independent_build.err);
    }
    if (independent_build.err.find("warning") != std::string::npos ||
        independent_build.err.find("_ecxx_debug") != std::string::npos) {
        cleanup();
        return fail("b98: 独立调试 DLL 仍有调试桩/符号 warning: " +
                    independent_build.err);
    }
    if (auto error = check_debug_image(independent_dbg, "独立调试 DLL");
        !error.empty()) {
        cleanup();
        return fail("b98: " + error);
    }

    // 发布版仍裁剪调试命令（不安装 642、不发射 197）。
    const std::string release_dll =
        common::path_join(directory, "b98_release.dll");
    auto release_build =
        run_cli({"exe", "--dynamic", project, release_dll});
    if (release_build.code != 0) {
        cleanup();
        return fail("b98: 发布版 DLL 编译失败 code=" +
                    std::to_string(release_build.code) + " err=" +
                    release_build.err);
    }
    auto release_bytes = common::read_all(release_dll);
    if (!release_bytes.ok()) {
        cleanup();
        return release_bytes.status();
    }
    const std::span<const std::uint8_t> release_view(release_bytes.value());
    if (b98_contains(release_view, k642Call) ||
        b98_contains(release_view, k197Call)) {
        cleanup();
        return fail("b98: 发布版 DLL 仍含调试命令/642 安装序列");
    }

    // debug exe 各运行一次：启动桩显式调用公开 probe，`输出调试文本`
    // 经 197 → 同步 stdout 可见。
    for (const std::string* exe : {&dynamic_dbg, &independent_dbg}) {
        int exit_code = -1;
        std::string output;
        if (auto status =
                run_executable_capture(*exe, exit_code, output);
            !status.ok()) {
            cleanup();
            return status;
        }
        if (exit_code != 0 ||
            output.find("B98-DLL-DEBUG") == std::string::npos) {
            cleanup();
            return fail("b98: debug exe 运行 exit=" +
                        std::to_string(exit_code) + " out=" +
                        w18_escape(output));
        }
    }
    // 独立 DLL 的默认解包目录（--outlibdir E_B98DBG）。
    {
        wchar_t temp[1024] = {};
        const DWORD length = GetTempPathW(1024, temp);
        if (length != 0 && length < 1024) {
            auto temp_utf8 =
                common::wide_to_utf8(std::wstring_view(temp, length));
            if (temp_utf8.ok()) {
                remove_directory_tree(common::path_join(
                    temp_utf8.value(), "E_B98DBG"));
            }
        }
    }

    cleanup();
    return {};
}

// 批 98（T18-B）：独立编译边界校验。
//   * `.e` 0x6C 系统版本读取前校验首段签名/magic/头校验和/类型/长度
//     （异常容器 rc=3，不再把任意字节当版本）；
//   * `--outlibdir` 接近 MAX_PATH 时 `\\?\` 解包可用（C 桩 + 8.3
//     LoadLibrary），中文长目录样本可运行。
// full-only：编译并运行独立产物。
Status test_b98_independent_bounds_e2e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b98b: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };

    // ---- `.e` 首段校验 ----
    const std::string sample =
        test2_external_sample_path("dll.e");
    if (common::path_exists(sample)) {
        auto sample_bytes = common::read_all(sample);
        if (!sample_bytes.ok() || sample_bytes.value().size() <= 0x70) {
            cleanup();
            return fail("b98b: 样本读取失败");
        }
        const std::vector<std::uint8_t>& original = sample_bytes.value();

        std::vector<std::pair<std::string, std::vector<std::uint8_t>>>
            broken;
        {
            std::vector<std::uint8_t> bytes = original;
            bytes[0x10] = 0x19;
            bytes[0x11] = 0x73;
            bytes[0x12] = 0x00;
            bytes[0x13] = 0x01;  // 用户信息段，不是 0x02 系统信息
            broken.emplace_back("b98_bad_type.e", std::move(bytes));
        }
        {
            std::vector<std::uint8_t> bytes = original;
            bytes[0x08] = 0x00;
            bytes[0x09] = 0x00;
            bytes[0x0A] = 0x00;
            bytes[0x0B] = 0x00;  // 首段 magic 破坏
            broken.emplace_back("b98_bad_magic.e", std::move(bytes));
        }
        {
            std::vector<std::uint8_t> bytes = original;
            bytes[0] = 'X';  // 文件签名破坏
            broken.emplace_back("b98_bad_sig.e", std::move(bytes));
        }
        for (const auto& item : broken) {
            const std::string path =
                common::path_join(directory, item.first);
            if (auto status = common::write_all(path, item.second);
                !status.ok()) {
                cleanup();
                return status;
            }
            const std::string out = common::path_join(
                directory, item.first + ".out.dll");
            auto result =
                run_cli({"exe", "--independent", path, out});
            if (result.code != 3 ||
                result.err.find("独立编译读取系统版本失败") ==
                    std::string::npos) {
                cleanup();
                return fail("b98b: 异常 .e " + item.first +
                            " rc=" + std::to_string(result.code) +
                            " err=" + result.err +
                            "（期望 rc=3 + 明确诊断）");
            }
            if (common::path_exists(out)) {
                cleanup();
                return fail("b98b: 异常 .e " + item.first + " 仍产出文件");
            }
        }
        // 合法样本：缺省 outlibdir 仍取 E_N60005。
        const std::string valid_out =
            common::path_join(directory, "b98_valid_ind.dll");
        auto valid = run_cli(
            {"exe", "--independent", sample, valid_out});
        if (valid.code != 0 ||
            valid.out.find("outlibdir=E_N60005") == std::string::npos) {
            cleanup();
            return fail("b98b: 合法 .e 缺省 outlibdir 变化 code=" +
                        std::to_string(valid.code) + " out=" + valid.out +
                        " err=" + valid.err);
        }
    }

    // ---- MAX_PATH：中文长 outlibdir ----
    const std::string project = common::path_join(directory, "longproj");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b98long\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"T18-B\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    if (auto status = w19_write_file(
            common::path_join(project, "配置.config.json"), config);
        !status.ok()) {
        cleanup();
        return status;
    }
    const std::string body =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        "    标准输出 (, “B98-LONG-OK” ＋ 字符 (10))\n"
        "    返回 (0)\n";
    if (auto status = w19_write_file(
            common::path_join(
                project,
                common::path_join("代码", "程序集1.static.e.txt")),
            body);
        !status.ok()) {
        cleanup();
        return status;
    }
    std::string long_name;
    for (int i = 0; i < 250; ++i) long_name += "测";  // 250 个 UTF-16 单元
    const std::string long_exe =
        common::path_join(directory, "b98_long.exe");
    auto long_build = run_cli(
        {"exe", "--independent", "--debug-build", "--outlibdir", long_name,
         project, long_exe});
    if (long_build.code != 0) {
        cleanup();
        return fail("b98b: 长 outlibdir 编译失败 code=" +
                    std::to_string(long_build.code) + " err=" +
                    long_build.err);
    }
    int exit_code = -1;
    std::string output;
    if (auto run = run_executable_capture(long_exe, exit_code, output);
        !run.ok()) {
        cleanup();
        return run;
    }
    if (exit_code != 0 || output.find("B98-LONG-OK") == std::string::npos) {
        cleanup();
        return fail("b98b: 长 outlibdir 运行 exit=" +
                    std::to_string(exit_code) + " out=" +
                    w18_escape(output));
    }
    // 清理 %TEMP%\<250 中文>\（超过 MAX_PATH，需要 `\\?\` 前缀）。
    {
        wchar_t temp[1024] = {};
        const DWORD length = GetTempPathW(1024, temp);
        if (length != 0 && length < 1024) {
            auto temp_utf8 = common::wide_to_utf8(
                std::wstring_view(temp, length));
            if (temp_utf8.ok()) {
                const std::string dir_utf8 =
                    common::path_join(temp_utf8.value(), long_name);
                b98_remove_long_directory(dir_utf8);
            }
        }
    }

    cleanup();
    return {};
}

// B144：DLL `对象` 形参按 ECL ABI 压 4B 对象块指针（值参与 `参考` 相同，
// 不做深拷贝）。ECL OBJ 证据：tmp/b144/probe_ecl.dis 0x4012c1/0x40130a
// （`push DWORD PTR [对象槽]`，槽内是 MMalloc(8) 块指针）；类实例同构，
// tmp/b144/probe2_ecl.dis 0x401103（`push DWORD PTR [类槽]`）。
// 正向：对象局部实参可编译；反向：整数实参仍是类型不符硬错误。
Status test_b144_dll_object_argument() {
    constexpr std::uint32_t kObject = 0x00010030u;
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kObjLocal = 0x255E4401u;
    constexpr std::uint32_t kIntLocal = 0x255E4402u;
    constexpr std::uint32_t kParam = 0x255E4403u;
    constexpr std::uint32_t kUnknown = 0x00020001u;
    constexpr std::uint32_t kUnkLocal = 0x255E4404u;
    constexpr std::uint32_t kUnkParam = 0x255E4405u;
    constexpr std::uint32_t kDllTag = 0x0A5E4401u;
    constexpr std::uint32_t kUnkDllTag = 0x0A5E4402u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, kObjLocal, kObject, "o"));
    const std::uint32_t obj_local_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    program.vars.push_back(
        w17_var_decl(builder, kIntLocal, kInt, "n"));
    const std::uint32_t int_local_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    program.vars.push_back(
        w17_var_decl(builder, kParam, kObject, "p"));
    const std::uint32_t param_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("TakeObject");
    dll.dll_name = builder.intern("probe.dll");
    dll.func_name = builder.intern("@take_object");
    dll.params = ast::Range{param_index, 1};
    program.dlls.push_back(dll);

    // 真实不支持的类型（非对象/非类的高位类型码）必须继续硬错误。
    program.vars.push_back(
        w17_var_decl(builder, kUnkLocal, kInt, "u"));
    const std::uint32_t unk_local_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    program.vars.push_back(
        w17_var_decl(builder, kUnkParam, kUnknown, "q"));
    ast::DllDecl unk_dll;
    unk_dll.tag = kUnkDllTag;
    unk_dll.name = builder.intern("TakeUnknown");
    unk_dll.dll_name = builder.intern("probe.dll");
    unk_dll.func_name = builder.intern("@take_unknown");
    unk_dll.params =
        ast::Range{static_cast<std::uint32_t>(program.vars.size()) - 1, 1};
    program.dlls.push_back(unk_dll);

    ast::Method good;
    good.name = builder.intern("对象实参");
    good.tag = 0x045E4401u;
    good.locals = ast::Range{obj_local_index, 1};
    good.body = w17_block(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Dll, kDllTag,
                        {w17_variable(builder, kObjLocal)})});
    program.methods.push_back(good);

    ast::Method bad;
    bad.name = builder.intern("整数实参");
    bad.tag = 0x045E4402u;
    bad.locals = ast::Range{int_local_index, 1};
    bad.body = w17_block(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Dll, kDllTag,
                        {w17_variable(builder, kIntLocal)})});
    program.methods.push_back(bad);

    ast::Method unsupported;
    unsupported.name = builder.intern("不支持类型实参");
    unsupported.tag = 0x045E4403u;
    unsupported.locals = ast::Range{unk_local_index, 1};
    unsupported.body = w17_block(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Dll, kUnkDllTag,
                        {w17_variable(builder, kUnkLocal)})});
    program.methods.push_back(unsupported);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dlls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dlls;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) {
        return fail("b144_dll_object_argument: 对象实参被拒绝: " +
                    generated.status().message());
    }
    if (generated.value().dll_calls != 1) {
        return fail("b144_dll_object_argument: DLL 调用点计数不正确");
    }
    auto rejected = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), options);
    if (rejected.ok()) {
        return fail("b144_dll_object_argument: 整数实参被静默当作对象");
    }
    const std::string message = rejected.status().message();
    if (message.find("DLL object/class argument") == std::string::npos ||
        message.find("type mismatch") == std::string::npos) {
        return fail("b144_dll_object_argument: 负例诊断不明确: " + message);
    }
    auto unsupported_result = codegen::generate_method_ex(
        program, program.methods[2], layout.value(), options);
    if (unsupported_result.ok()) {
        return fail("b144_dll_object_argument: 未知类型实参被放行");
    }
    if (unsupported_result.status().message().find(
            "codegen not implemented for DLL object/class argument type") ==
        std::string::npos) {
        return fail("b144_dll_object_argument: 未知类型诊断丢失: " +
                    unsupported_result.status().message());
    }
    return {};
}

}  // namespace detail
}  // namespace ecxx::cli
