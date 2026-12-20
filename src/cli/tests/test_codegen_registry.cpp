// ecxx — test_codegen_registry.cpp 布局/成员/属性 + 注册表
// 批 51：自 src/cli/tests/test_codegen.cpp 纯移动拆分；测试名/注册顺序/full_only 不变。
#include "cli/tests/test_internal.h"

#include "codegen/data_layout.h"
#include "common/hex.h"

namespace ecxx::cli {
namespace detail {

// 批 51：注册表引用的用例定义分布在各拆分 TU，前置声明保持注册顺序。
Status test_w15_mov_add_ret();
Status test_w15_mem_lea_sib();
Status test_w15_labels_call();
Status test_w15_encoding_samples();
Status test_w15_coff_link_smoke();
// W9：link.exe 调用超时（参数解析 + fake linker 真实超时路径）。
Status test_link_timeout_parse();
Status test_link_timeout_kills_process_tree();
Status test_r15_vc6_cpp_predicate();
Status test_w16_ecode_bytes();
Status test_w16_unsupported_statement();
Status test_w9c_bin_econst();
Status test_b139_raw_ret_internal_helper();
Status test_w16_cli_empty();
Status test_w16_cli_console();
Status test_r13_slot0_destroy_wrapper();
Status test_r13_slot0_bare_ret();
Status test_r13_slot1_clone_helper();
Status test_r14_slot_ext_destroy();
Status test_r14_slot_ext_clone();
Status test_r14_slot_ext_bare_ret();
Status test_r15_epk_class_vtable_const();
Status test_r15_epk_slot0_runtime();
Status test_r15_link_image_vtable_unresolved_fails();
Status test_r24_epk_prune_class_stub();
Status test_r25c2_trimmed_silent_retained_warns();
Status test_r25c2_coff_keeps_full_warnings();
Status test_c95_all_user_text_return();
Status test_c95_all_text_param_check();
Status test_c95_all_concat_check();
Status test_c95_all_discard_release();
Status test_c95_all_numeric_dispatch();
Status test_c103_all_bin_assign_check();
Status test_c103_all_bin_concat_check();
Status test_c103_all_bin_param_check();
Status test_c103_all_chain_bin_check();
Status test_c103_all_chain_numeric_check();
Status test_c103_strict_all_return();
Status test_n51_select_mixed_text();
Status test_n51_select_mixed_numeric();
Status test_n51_select_all_all_dt();
Status test_n5b_clone_const_concrete_dt();
Status test_n5b_clone_const_all_passthrough();
Status test_n5b_clone_const_module_copy();
Status test_n5b_clone_const_discard_release();
Status test_c28_clone_const_class_statement_release();
Status test_c28_clone_const_class_statement_borrow();
Status test_n5b_clone_const_date_literal_dt();
Status test_n5b_clone_const_date_const_dt();
Status test_n5b_clone_const_date_variable_dt();
Status test_r27_clone_const_struct_transparent();
Status test_r27_clone_const_class_transparent();
Status test_r27_clone_const_variant_object_transparent();
Status test_r32_clone_const_module_struct();
Status test_r32_clone_const_module_class_variant_object();
Status test_r13_n5_select_inference();
Status test_r13_n5_select_mixed_double_release();
Status test_r13_n5_select_pure_float_long();
Status test_c23_select_mixed_float_long();
Status test_r13_n5_array_all_dispatch();
Status test_r13_n5_compat_double_keeps_edx();
Status test_r14_date_select_inference();
Status test_r14_date_select_emit();
Status test_r14_date_choose_emit();
Status test_r14_date_runtime_type_dt();
Status test_r14_date2_mixed_10084();
Status test_r14_date2_pure_dt();
Status test_r14_date2_pure_runtime_dt();
Status test_r26_date_literal_runtime_type_dt();
Status test_r26_select_date_literal_dt();
Status test_r14_narrow_expr_byte_short();
Status test_r14_narrow_runtime_type_dt();
Status test_r14_narrow_var_truncate();
Status test_r14_narrow_global_truncate();
Status test_r14_narrow_user_param_return();
Status test_r13_p2_dll_unknown_type_hex();
Status test_w17_constant_expression();
Status test_w17_locals();
Status test_w17_params();
Status test_w17_double_mixed();
Status test_w17_operators();
Status test_w17_globals();
Status test_w17_bench();
Status test_w22_support_object_member_element();
Status test_w22_support_object_member_component();
Status test_w22_component_field_layout();
Status test_w22_component_field_layout_krnln();
Status test_w22_component_field_member_command();
Status test_w22_component_arg_type_mismatch();
Status test_w22_component_field_property();
Status test_w22_component_array_layout();
Status test_w22_component_array_commands();
Status test_n1ub_append_owned_callee_saved();
Status test_array_1d_bounds_check_emit();
Status test_p0b_stale_member_rebind_unique_name();
Status test_p0b_stale_member_ambiguous_name();
Status test_p0b_stale_member_no_symbol_name();
Status test_r22r4_byteset_reference_argument();
Status test_r22r4_undeclared_local_array_diagnostic();
Status test_c28_typeinfo_used_entries();
Status test_c28_typeinfo_merge_existing();
Status test_c28_typeinfo_gate_relocations();
Status test_r34_typeinfo_property_flags();
Status test_r34_p2_typeinfos_extra_ecl();
Status test_w16a_coff_writer();
Status test_w16a_templates();
Status test_w16a_ecl_compare();
Status test_w16a_end_to_end();
Status test_w16a_nested_output();
// 批 74：DLL 模板（___eapp_info+4=1 / _DllMain@12 / 导出符号）。
Status test_b74_dll_template();

// ---------- 批 3a：用户方法对象参数 / 接收者归一化 ----------








// 组件型支持库对象（eDB 记录集 = LDT_WIN_UNIT）作为类方法形参，实参是
// 同类成员（裸 RefExpr）。此前只处理局部/参数/全局成员，类 self 字段
// 落入 `object parameter requires a window/control/menu object argument`。
Status test_w50_object_param_component_field() {
    if (auto loaded = libmeta::load_library("eDB"); !loaded.ok()) {
        return {};  // 本机缺少 eDB.fne：跳过。
    }
    constexpr std::uint32_t kRecordSetType = 0x00020002u;  // eDB 记录集
    constexpr std::uint32_t kClassTag = 0x49100001u;
    constexpr std::uint32_t kFieldTag = 0x03100001u;
    constexpr std::uint32_t kParamTag = 0x25100001u;
    constexpr std::uint32_t kTargetTag = 0x04100001u;
    constexpr std::uint32_t kCallerTag = 0x04100002u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("eDB"));
    program.vars.push_back(
        w17_var_decl(builder, kFieldTag, kRecordSetType, "集_记录集"));
    program.vars.push_back(
        w50_param(builder, kParamTag, kRecordSetType, "记录集"));
    ast::Assembly klass;
    klass.name = builder.intern("探针类");
    klass.tag = kClassTag;
    klass.members = ast::Range{0, 1};
    program.assemblies.push_back(klass);

    ast::Method target;
    target.name = builder.intern("接收记录集");
    target.tag = kTargetTag;
    target.owner = kClassTag;
    target.params = ast::Range{1, 1};
    target.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用方");
    caller.tag = kCallerTag;
    caller.owner = kClassTag;
    caller.body = w17_block(
        builder, {w50_user_call_stmt(builder, kTargetTag, 0,
                                     {w17_variable(builder, kFieldTag)})});
    program.methods.push_back(target);
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::ClassLayout* cls = layout.value().find_class(kClassTag);
    if (cls == nullptr) {
        return fail("w50_object_param_component_field: 类布局缺失");
    }
    const codegen::StructField* field = cls->field_by_tag(kFieldTag);
    if (field == nullptr || !field->is_component || field->size != 8) {
        return fail("w50_object_param_component_field: 组件成员不是 8B 槽");
    }
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    auto generated = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), options);
    if (!generated.ok()) return generated.status();
    return {};
}

// R21-R3 Fix C：按值组件对象实参的静态类型校验。ECL 实测
// `接收编辑框(组合框字段)` 报 10044；同类型实参仍应通过。
Status test_w22_component_arg_type_mismatch() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};
    }
    constexpr std::uint32_t kComboType = 0x0001000Eu;  // 组合框
    constexpr std::uint32_t kEditType = 0x00010005u;   // 编辑框
    constexpr std::uint32_t kStructTag = 0x04000601u;
    constexpr std::uint32_t kFieldTag = 0x03000B01u;
    constexpr std::uint32_t kLocalTag = 0x03000B02u;
    constexpr std::uint32_t kParamComboTag = 0x25000B01u;
    constexpr std::uint32_t kParamEditTag = 0x25000B02u;
    constexpr std::uint32_t kTargetComboTag = 0x04000B01u;
    constexpr std::uint32_t kTargetEditTag = 0x04000B02u;
    constexpr std::uint32_t kCallerComboTag = 0x04000B03u;
    constexpr std::uint32_t kCallerEditTag = 0x04000B04u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    w20c1_add_type(program, builder, kStructTag, "探针",
                   {{kFieldTag, kComboType, "框成员"}});
    const std::uint32_t param_begin =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w50_param(builder, kParamComboTag, kComboType, "组合框"));
    program.vars.push_back(
        w50_param(builder, kParamEditTag, kEditType, "编辑框"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, kLocalTag, kStructTag, "p"));

    ast::Method target_combo;
    target_combo.name = builder.intern("接收组合框");
    target_combo.tag = kTargetComboTag;
    target_combo.params = ast::Range{param_begin, 1};
    target_combo.body = w17_block(builder, {});
    ast::Method target_edit;
    target_edit.name = builder.intern("接收编辑框");
    target_edit.tag = kTargetEditTag;
    target_edit.params = ast::Range{param_begin + 1, 1};
    target_edit.body = w17_block(builder, {});
    const ast::ExprId field =
        w22_member_of(builder, w17_variable(builder, kLocalTag), kFieldTag);
    ast::Method caller_combo;
    caller_combo.name = builder.intern("调用组合框");
    caller_combo.tag = kCallerComboTag;
    caller_combo.locals = ast::Range{local_index, 1};
    caller_combo.body = w17_block(
        builder, {w50_user_call_stmt(builder, kTargetComboTag, 0, {field}),
                  w17_return(builder, w17_int_literal(builder, 1))});
    ast::Method caller_edit;
    caller_edit.name = builder.intern("调用编辑框");
    caller_edit.tag = kCallerEditTag;
    caller_edit.locals = ast::Range{local_index, 1};
    caller_edit.body = w17_block(
        builder, {w50_user_call_stmt(builder, kTargetEditTag, 0, {field}),
                  w17_return(builder, w17_int_literal(builder, 1))});
    program.methods.push_back(target_combo);
    program.methods.push_back(target_edit);
    program.methods.push_back(caller_combo);
    program.methods.push_back(caller_edit);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    auto same = codegen::generate_method_ex(
        program, program.methods[2], layout.value(), options);
    if (!same.ok()) {
        return fail("w22_component_arg_type_mismatch: 同类型实参被拒绝: " +
                    same.status().message());
    }
    auto mismatch = codegen::generate_method_ex(
        program, program.methods[3], layout.value(), options);
    if (mismatch.ok()) {
        return fail("w22_component_arg_type_mismatch: 组合框→编辑框未被拒绝");
    }
    if (mismatch.status().message().find("ECL_10044") ==
        std::string::npos) {
        return fail("w22_component_arg_type_mismatch: 诊断不是 ECL_10044: " +
                    mismatch.status().message());
    }
    return {};
}

// 控件（krnln LDT_WIN_UNIT）对象形参按值传 8B：调用方局部组件槽直接
// 压 {obj,unit}，不再报对象参数缺失。
Status test_w50_object_param_control_by_value() {
    constexpr std::uint32_t kButtonType = 0x0001000Bu;
    constexpr std::uint32_t kParamTag = 0x25100002u;
    constexpr std::uint32_t kLocalTag = 0x25100003u;
    constexpr std::uint32_t kTargetTag = 0x04100003u;
    constexpr std::uint32_t kCallerTag = 0x04100004u;
    constexpr std::uint32_t kOwner = 0x09000001u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w50_param(builder, kParamTag, kButtonType, "按钮"));
    program.vars.push_back(
        w17_var_decl(builder, kLocalTag, kButtonType, "local"));
    ast::Assembly assembly;
    assembly.name = builder.intern("程序集1");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);

    ast::Method target;
    target.name = builder.intern("接收按钮");
    target.tag = kTargetTag;
    target.owner = kOwner;
    target.params = ast::Range{0, 1};
    target.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用方");
    caller.tag = kCallerTag;
    caller.owner = kOwner;
    caller.locals = ast::Range{1, 1};
    caller.body = w17_block(
        builder, {w50_user_call_stmt(builder, kTargetTag, 0,
                                     {w17_variable(builder, kLocalTag)})});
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
    const codegen::VariableSlot* slot = generated.value().layout.find(kLocalTag);
    if (slot == nullptr || !slot->is_component || slot->size != 8) {
        return fail("w50_object_param_control_by_value: 局部控件不是 8B 槽");
    }
    return {};
}

// 对象形参转发：方法 A(按钮) 把自己的 8B 对象参数原样传给 B(按钮)。
Status test_w50_object_param_forward() {
    constexpr std::uint32_t kButtonType = 0x0001000Bu;
    constexpr std::uint32_t kParamA = 0x25100004u;
    constexpr std::uint32_t kParamB = 0x25100005u;
    constexpr std::uint32_t kTargetTag = 0x04100005u;
    constexpr std::uint32_t kCallerTag = 0x04100006u;
    constexpr std::uint32_t kOwner = 0x09000002u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w50_param(builder, kParamA, kButtonType, "a"));
    program.vars.push_back(
        w50_param(builder, kParamB, kButtonType, "b"));
    ast::Assembly assembly;
    assembly.name = builder.intern("程序集2");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);

    ast::Method target;
    target.name = builder.intern("下级");
    target.tag = kTargetTag;
    target.owner = kOwner;
    target.params = ast::Range{1, 1};
    target.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("上级");
    caller.tag = kCallerTag;
    caller.owner = kOwner;
    caller.params = ast::Range{0, 1};
    caller.body = w17_block(
        builder, {w50_user_call_stmt(builder, kTargetTag, 0,
                                     {w17_variable(builder, kParamA)})});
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
    return {};
}

// 接收者在实参首位、目标形参含可空尾部：`x.添加(a).添加(b)` 的外层调用
// 只有 `receiver + 1` 个实参（形参 2，第二个可空）。提升条件不能再要求
// args == params+1，否则报 class method call without receiver。
Status test_w50_receiver_optional_tail_args() {
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kClassTag = 0x49100002u;
    constexpr std::uint32_t kP0 = 0x25100006u;
    constexpr std::uint32_t kP1 = 0x25100007u;
    constexpr std::uint32_t kTargetTag = 0x04100007u;
    constexpr std::uint32_t kCallerTag = 0x04100008u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w50_param(builder, kP0, kText, "值"));
    program.vars.push_back(w50_param(builder, kP1, kText, "可选", 4));
    ast::Assembly klass;
    klass.name = builder.intern("链节点");
    klass.tag = kClassTag;
    program.assemblies.push_back(klass);

    ast::Method target;
    target.name = builder.intern("添加");
    target.tag = kTargetTag;
    target.owner = kClassTag;
    target.ret_type = kClassTag;
    target.params = ast::Range{0, 2};
    target.body = w17_block(builder, {});
    const ast::ExprId inner = w50_user_call(
        builder, kTargetTag, 0,
        {w25_text_literal(builder, "a"), w25_text_literal(builder, "b")});
    ast::Method caller;
    caller.name = builder.intern("链式调用");
    caller.tag = kCallerTag;
    caller.owner = kClassTag;
    caller.body = w17_block(
        builder, {w50_user_call_stmt(builder, kTargetTag, 0,
                                     {inner, w25_text_literal(builder, "c")})});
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
    return {};
}

// ---------- 批 3b：可空对象 ABI / 字节集上下文 / 通用型数组 ----------



// 数值数组字面量（.e 字节码在字节集形参位置保留的形态，hint=0）。




// 可空对象形参 ABI（tmp/b3b2/probe-opt ECL OBJ 实测）：
//   结构 4B 槽地址 + 4B 标志；窗口 8B {lo,hi} + 4B 标志。
// `是否为空(参数)` 读标志；调用方省略可空实参也必须成对压标志与零值。
Status test_w50b_optional_object_flags() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kWindow = 0x00010001u;
    constexpr std::uint32_t kStructTag = 0x0A500001u;
    constexpr std::uint32_t kStructParam = 0x25500001u;
    constexpr std::uint32_t kWindowParam = 0x25500002u;
    constexpr std::uint32_t kOwner = 0x09500001u;
    constexpr std::uint32_t kCheckStruct = 0x04500001u;
    constexpr std::uint32_t kCheckWindow = 0x04500002u;
    constexpr std::uint32_t kCallStruct = 0x04500003u;
    constexpr std::uint32_t kCallWindow = 0x04500004u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    w20c1_add_type(program, builder, kStructTag, "点",
                   {{0x0B500001u, kInt, "x"}});
    program.vars.push_back(
        w50_param(builder, kStructParam, kStructTag, "p", 4));
    program.vars.push_back(
        w50_param(builder, kWindowParam, kWindow, "w", 4));
    ast::Assembly assembly;
    assembly.name = builder.intern("可空探针");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);

    const auto return_is_missing = [&](std::uint32_t tag,
                                       std::uint32_t param_tag) {
        ast::Method method;
        method.name = builder.intern("检查");
        method.tag = tag;
        method.owner = kOwner;
        method.ret_type = 0x80000002u;  // 逻辑型
        method.body = w17_block(
            builder,
            {w17_return(builder,
                        w17_core_call(builder, 203,
                                      {w17_variable(builder, param_tag)}))});
        return method;
    };
    // program.vars[0] 是结构成员；参数紧随其后。
    ast::Method check_struct = return_is_missing(kCheckStruct, kStructParam);
    check_struct.params = ast::Range{1, 1};
    ast::Method check_window = return_is_missing(kCheckWindow, kWindowParam);
    check_window.params = ast::Range{2, 1};
    ast::Method call_struct;
    call_struct.name = builder.intern("调用结构");
    call_struct.tag = kCallStruct;
    call_struct.owner = kOwner;
    call_struct.body = w17_block(
        builder, {w50_user_call_stmt(builder, kCheckStruct, 0, {})});
    ast::Method call_window;
    call_window.name = builder.intern("调用窗口");
    call_window.tag = kCallWindow;
    call_window.owner = kOwner;
    call_window.body = w17_block(
        builder, {w50_user_call_stmt(builder, kCheckWindow, 0, {})});
    program.methods.push_back(check_struct);
    program.methods.push_back(check_window);
    program.methods.push_back(call_struct);
    program.methods.push_back(call_window);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    for (const std::uint32_t index : {0u, 1u, 2u, 3u}) {
        auto generated = codegen::generate_method_ex(
            program, program.methods[index], layout.value(), options);
        if (!generated.ok()) {
            return fail("w50b_optional_object_flags: method " +
                        std::to_string(index) + ": " +
                        generated.status().message());
        }
    }
    return {};
}

// 字节集上下文：`b ＝ 选择(c, {…}, {…})`、`b ＝ {…}` 与 DLL 字节集形参
// `{}`/`{…}`（tmp/b3b2/probe-dll/probe-select，ECL 产物 stdout 对拍）。
Status test_w50b_byteset_context_values() {
    constexpr std::uint32_t kBin = 0x80000005u;
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kLocal = 0x25500101u;
    constexpr std::uint32_t kDllParam = 0x25500102u;
    constexpr std::uint32_t kOwner = 0x09500101u;
    constexpr std::uint32_t kMethodTag = 0x04500101u;
    constexpr std::uint32_t kDllTag = 0x0A500101u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, kLocal, kBin, "b"));
    program.vars.push_back(
        w50_param(builder, kDllParam, kBin, "p"));
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("lstrlenA");
    dll.dll_name = builder.intern("kernel32");
    dll.func_name = builder.intern("lstrlenA");
    dll.ret_type = kInt;
    dll.params = ast::Range{1, 1};
    program.dlls.push_back(dll);
    ast::Assembly assembly;
    assembly.name = builder.intern("字节集探针");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);

    ast::Method method;
    method.name = builder.intern("测试");
    method.tag = kMethodTag;
    method.owner = kOwner;
    method.locals = ast::Range{0, 1};
    const ast::ExprId cond = w50b_bool_literal(builder, true);
    const ast::ExprId selected = w50b_select(
        builder, cond, w50b_array_literal(builder, {1, 2, 3}),
        w50b_array_literal(builder, {4}));
    ast::Stmt assign_select;
    assign_select.kind = ast::StmtKind::Assign;
    assign_select.expr_a = w17_variable(builder, kLocal);
    assign_select.expr_b = selected;
    ast::Stmt assign_literal;
    assign_literal.kind = ast::StmtKind::Assign;
    assign_literal.expr_a = w17_variable(builder, kLocal);
    assign_literal.expr_b = w50b_array_literal(builder, {9});
    ast::Stmt dll_empty;
    dll_empty.kind = ast::StmtKind::CallStmt;
    {
        ast::Ref ref;
        ref.kind = ast::RefKind::Dll;
        ref.tag = kDllTag;
        ref.name = builder.intern("lstrlenA");
        ref.bound = 1;
        dll_empty.ref = builder.add_ref(ref);
        const ast::ExprId empty = w50b_array_literal(builder, {});
        dll_empty.kids = builder.add_expr_children(std::vector<ast::ExprId>{empty});
    }
    ast::Stmt dll_literal;
    dll_literal.kind = ast::StmtKind::CallStmt;
    {
        ast::Ref ref;
        ref.kind = ast::RefKind::Dll;
        ref.tag = kDllTag;
        ref.name = builder.intern("lstrlenA");
        ref.bound = 1;
        dll_literal.ref = builder.add_ref(ref);
        const ast::ExprId literal = w50b_array_literal(builder, {65, 66, 0});
        dll_literal.kids = builder.add_expr_children(std::vector<ast::ExprId>{literal});
    }
    method.body = w17_block(
        builder, {builder.add_stmt(assign_select),
                  builder.add_stmt(assign_literal),
                  builder.add_stmt(dll_empty),
                  builder.add_stmt(dll_literal)});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dll_calls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dll_calls;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) {
        return fail("w50b_byteset_context_values: " +
                    generated.status().message());
    }
    return {};
}

// 通用型（0x80000000）元素数组参数接受任意元素数组（模块 .ec 的
// `取所有键(keys 数组 通用型)` 传文本数组，client 12 个方法依赖）。
Status test_w50b_generic_array_param() {
    constexpr std::uint32_t kText = 0x80000301u;
    constexpr std::uint32_t kAll = 0x80000000u;
    constexpr std::uint32_t kParamTag = 0x25500201u;
    constexpr std::uint32_t kLocalTag = 0x25500202u;
    constexpr std::uint32_t kOwner = 0x09500201u;
    constexpr std::uint32_t kTargetTag = 0x04500201u;
    constexpr std::uint32_t kCallerTag = 0x04500202u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    ast::VarDecl param = w50_param(builder, kParamTag, kAll, "keys", 0xAu);
    param.dims = 0;
    program.vars.push_back(param);
    ast::VarDecl local = w17_var_decl(builder, kLocalTag, kText, "arr");
    local.dims = 1;
    std::uint32_t lens[1] = {0};
    local.dim_lens = builder.add_dim_lens(lens);
    program.vars.push_back(local);
    ast::Assembly assembly;
    assembly.name = builder.intern("通用数组探针");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);

    ast::Method target;
    target.name = builder.intern("取所有键");
    target.tag = kTargetTag;
    target.owner = kOwner;
    target.ret_type = kText;
    target.params = ast::Range{0, 1};
    target.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用");
    caller.tag = kCallerTag;
    caller.owner = kOwner;
    caller.locals = ast::Range{1, 1};
    caller.body = w17_block(
        builder, {w50_user_call_stmt(builder, kTargetTag, 0,
                                     {w17_variable(builder, kLocalTag)})});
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
        return fail("w50b_generic_array_param: " +
                    generated.status().message());
    }
    return {};
}

// 结构元素数组赋值：右值是返回同类型结构的用户方法（模块 .ec
// `arr[i] ＝ 序列化(...)`）。此前 infer 把自定义结构返回类型当 Int，
// 报“结构数组元素赋值需要同类型结构值”。
Status test_w50b_struct_return_element_assign() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kStructTag = 0x0A500201u;
    constexpr std::uint32_t kArrTag = 0x25500301u;
    constexpr std::uint32_t kIndexTag = 0x25500302u;
    constexpr std::uint32_t kOwner = 0x09500301u;
    constexpr std::uint32_t kProducerTag = 0x04500301u;
    constexpr std::uint32_t kCallerTag = 0x04500302u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    w20c1_add_type(program, builder, kStructTag, "记录",
                   {{0x0B500201u, kInt, "x"}});
    ast::VarDecl array = w17_var_decl(builder, kArrTag, kStructTag, "arr");
    array.dims = 1;
    std::uint32_t lens[1] = {0};
    array.dim_lens = builder.add_dim_lens(lens);
    program.vars.push_back(array);
    program.vars.push_back(w17_var_decl(builder, kIndexTag, kInt, "i"));
    ast::Assembly assembly;
    assembly.name = builder.intern("结构返回探针");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);

    ast::Method producer;
    producer.name = builder.intern("序列化");
    producer.tag = kProducerTag;
    producer.owner = kOwner;
    producer.ret_type = kStructTag;
    producer.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用");
    caller.tag = kCallerTag;
    caller.owner = kOwner;
    // program.vars[0] 是结构成员；局部 arr/i 紧随其后。
    caller.locals = ast::Range{1, 2};
    ast::Stmt assign;
    assign.kind = ast::StmtKind::Assign;
    assign.expr_a = w50b_index(builder, w17_variable(builder, kArrTag),
                               w17_variable(builder, kIndexTag));
    assign.expr_b = w50_user_call(builder, kProducerTag, 0, {});
    caller.body = w17_block(builder, {builder.add_stmt(assign)});
    program.methods.push_back(producer);
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    auto generated = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), options);
    if (!generated.ok()) {
        return fail("w50b_struct_return_element_assign: " +
                    generated.status().message());
    }
    return {};
}

// ---------- 批 3d：8B 整数（长整数）/ 16B Variant 值模型 ----------





// DLL 返回长整数：局部槽必须是 8B，表达式按 EDX:EAX 接收（ECL OBJ 实测）。
Status test_w50d_dll_int64_return() {
    constexpr std::uint32_t kInt64 = 0x80000401u;
    constexpr std::uint32_t kLocal = 0x255D0101u;
    constexpr std::uint32_t kOwner = 0x095D0101u;
    constexpr std::uint32_t kMethodTag = 0x045D0101u;
    constexpr std::uint32_t kDllTag = 0x0A5D0101u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, kLocal, kInt64, "n"));
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("GetTickCount64");
    dll.dll_name = builder.intern("kernel32");
    dll.func_name = builder.intern("GetTickCount64");
    dll.ret_type = kInt64;
    program.dlls.push_back(dll);
    ast::Assembly assembly;
    assembly.name = builder.intern("长整数返回探针");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);

    ast::Method method;
    method.name = builder.intern("测试");
    method.tag = kMethodTag;
    method.owner = kOwner;
    method.locals = ast::Range{0, 1};
    ast::Stmt assign;
    assign.kind = ast::StmtKind::Assign;
    assign.expr_a = w17_variable(builder, kLocal);
    {
        ast::Ref ref;
        ref.kind = ast::RefKind::Dll;
        ref.tag = kDllTag;
        ref.name = builder.intern("GetTickCount64");
        ref.bound = 1;
        ast::Expr call;
        call.kind = ast::ExprKind::CallExpr;
        call.ref = builder.add_ref(ref);
        assign.expr_b = builder.add_expr(call);
    }
    method.body = w17_block(builder, {builder.add_stmt(assign)});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dll_calls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dll_calls;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) {
        return fail("w50d_dll_int64_return: " +
                    generated.status().message());
    }
    const codegen::VariableSlot* local =
        generated.value().layout.find(kLocal);
    if (local == nullptr || local->type != codegen::ValueType::Long ||
        local->size != 8) {
        return fail("w50d_dll_int64_return: 长整数局部不是 8B Long 槽");
    }
    if (generated.value().dll_calls != 1) {
        return fail("w50d_dll_int64_return: DLL 调用点计数不正确");
    }
    return {};
}

// DLL 长整数按值形参：8B 压栈（先 hi 后 lo）且不被当作 4B 整数。
Status test_w50d_dll_int64_argument() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kInt64 = 0x80000401u;
    constexpr std::uint32_t kLocal = 0x255D0102u;
    constexpr std::uint32_t kParam = 0x255D0103u;
    constexpr std::uint32_t kOwner = 0x095D0102u;
    constexpr std::uint32_t kMethodTag = 0x045D0102u;
    constexpr std::uint32_t kToLong = 632u;
    constexpr std::uint32_t kDllTag = 0x0A5D0102u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, kLocal, kInt64, "n"));
    program.vars.push_back(w50_param(builder, kParam, kInt64, "v"));
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("SetFilePointerEx");
    dll.dll_name = builder.intern("kernel32");
    dll.func_name = builder.intern("SetFilePointerEx");
    dll.ret_type = kInt;
    dll.params = ast::Range{1, 1};
    program.dlls.push_back(dll);
    ast::Assembly assembly;
    assembly.name = builder.intern("长整数参数探针");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);

    ast::Method method;
    method.name = builder.intern("测试");
    method.tag = kMethodTag;
    method.owner = kOwner;
    method.locals = ast::Range{0, 1};
    ast::Stmt init;
    init.kind = ast::StmtKind::Assign;
    init.expr_a = w17_variable(builder, kLocal);
    const ast::ExprId text = w25_text_literal(builder, "1234567890123");
    init.expr_b = w50d_core_call(builder, kToLong, 0, {text});
    ast::Stmt call_stmt;
    call_stmt.kind = ast::StmtKind::CallStmt;
    {
        ast::Ref ref;
        ref.kind = ast::RefKind::Dll;
        ref.tag = kDllTag;
        ref.name = builder.intern("SetFilePointerEx");
        ref.bound = 1;
        call_stmt.ref = builder.add_ref(ref);
        call_stmt.kids = builder.add_expr_children(
            std::vector<ast::ExprId>{w17_variable(builder, kLocal)});
    }
    method.body =
        w17_block(builder, {builder.add_stmt(init), builder.add_stmt(call_stmt)});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::DllCallTable dll_calls;
    codegen::MethodCodegenOptions options;
    options.dll_calls = &dll_calls;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) {
        return fail("w50d_dll_int64_argument: " +
                    generated.status().message());
    }
    if (generated.value().dll_calls != 1) {
        return fail("w50d_dll_int64_argument: DLL 调用点计数不正确");
    }
    return {};
}

// `到长整数` 作为表达式：返回 Long（EDX:EAX），可赋给 8B 局部并传入
// `到文本` 的 12B MDATA {lo,hi,dt=0x80000401}。
Status test_w50d_to_long_expression() {
    constexpr std::uint32_t kInt64 = 0x80000401u;
    constexpr std::uint32_t kLocal = 0x255D0104u;
    constexpr std::uint32_t kOwner = 0x095D0103u;
    constexpr std::uint32_t kMethodTag = 0x045D0103u;
    constexpr std::uint32_t kToLong = 632u;
    constexpr std::uint32_t kToText = 90u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, kLocal, kInt64, "n"));
    ast::Assembly assembly;
    assembly.name = builder.intern("到长整数探针");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);

    const ast::ExprId text = w25_text_literal(builder, "1234567890123");
    ast::Method method;
    method.name = builder.intern("测试");
    method.tag = kMethodTag;
    method.owner = kOwner;
    method.locals = ast::Range{0, 1};
    ast::Stmt assign;
    assign.kind = ast::StmtKind::Assign;
    assign.expr_a = w17_variable(builder, kLocal);
    assign.expr_b = w50d_core_call(builder, kToLong, 0, {text});
    ast::Stmt print;
    print.kind = ast::StmtKind::CallStmt;
    print.ref = w50d_core_ref(builder, kToText);
    print.kids = builder.add_expr_children(
        std::vector<ast::ExprId>{w17_variable(builder, kLocal)});
    method.body =
        w17_block(builder, {builder.add_stmt(assign), builder.add_stmt(print)});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), {});
    if (!generated.ok()) {
        return fail("w50d_to_long_expression: " +
                    generated.status().message());
    }
    if (!w25_has_fixup(generated.value(), "_krnln_fnToLong") ||
        !w25_has_fixup(generated.value(), "_krnln_fnStr")) {
        return fail("w50d_to_long_expression: 缺少 ToLong/Str 调用");
    }
    return {};
}

// `读属性`（0x10031 Variant）作为表达式并被 `取文本` 消费：两段成员命令
// 静态入口都要出现，接收者按 4B 指针传递。
Status test_w50d_variant_read_property() {
    constexpr std::uint32_t kComObject = 0x00010030u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kObjectTag = 0x255D0105u;
    constexpr std::uint32_t kLocalTag = 0x255D0106u;
    constexpr std::uint32_t kMethodTag = 0x045D0104u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, kObjectTag, kComObject, "obj"));
    program.vars.push_back(w17_var_decl(builder, kLocalTag, kText, "s"));
    const ast::ExprId property = w50d_core_call(
        builder, 593, w17_variable(builder, kObjectTag),
        {w25_text_literal(builder, "Value")});
    const ast::ExprId text = w50d_core_call(builder, 612, property, {});
    ast::Stmt assign;
    assign.kind = ast::StmtKind::Assign;
    assign.expr_a = w17_variable(builder, kLocalTag);
    assign.expr_b = text;
    ast::Method method;
    method.name = builder.intern("读属性");
    method.tag = kMethodTag;
    method.locals = ast::Range{0, 2};
    method.body = w17_block(builder, {builder.add_stmt(assign)});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), {});
    if (!generated.ok()) {
        return fail("w50d_variant_read_property: " +
                    generated.status().message());
    }
    if (!w25_has_fixup(generated.value(), "_krnln_fnObjGetProperty") ||
        !w25_has_fixup(generated.value(), "_krnln_fnVariantGetText")) {
        return fail("w50d_variant_read_property: 缺少 Variant 成员命令入口");
    }
    return {};
}

// ---------- 批 3c：成员命令链式接收者 / 成员数组实参 / 结构返回值成员 ----------


namespace {
ast::RefId w50c_core_ref(ast::AstBuilder& builder, std::uint32_t tag) {
    ast::Ref ref;
    ref.kind = ast::RefKind::Core;
    ref.tag = tag;
    ref.name = builder.intern("core#" + std::to_string(tag));
    ref.bound = 1;
    return builder.add_ref(ref);
}
}  // namespace

namespace {
ast::ExprId w50c_core_call(ast::AstBuilder& builder, std::uint32_t tag,
                           ast::ExprId receiver,
                           const std::vector<ast::ExprId>& args) {
    ast::Expr expr;
    expr.kind = ast::ExprKind::CallExpr;
    expr.ref = w50c_core_ref(builder, tag);
    expr.expr_a = receiver;
    expr.kids = builder.add_expr_children(args);
    return builder.add_expr(expr);
}
}  // namespace

namespace {
ast::ExprId w50c_placeholder_variable(ast::AstBuilder& builder) {
    return w17_variable(builder, 0x0500FFFEu);
}
}  // namespace


// 成员命令接收者是链式调用结果：`读属性(...).取文本(...)`（COM 链）。
// 接收者 CallExpr 的返回类型码（0x10030 ComObject）必须被识别为接收者，
// 而不是被当作普通首实参或落到隐式 self。
Status test_w50c_member_receiver_call_expr() {
    constexpr std::uint32_t kComObject = 0x00010030u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kObjectTag = 0x255C0401u;
    constexpr std::uint32_t kLocalTag = 0x255C0402u;
    constexpr std::uint32_t kMethodTag = 0x045C0401u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, kObjectTag, kComObject, "obj"));
    program.vars.push_back(w17_var_decl(builder, kLocalTag, kText, "s"));
    const ast::ExprId inner = w50c_core_call(
        builder, 592, w17_variable(builder, kObjectTag),
        {w25_text_literal(builder, "Item")});
    const ast::ExprId outer = w50c_core_call(
        builder, 588, 0, {inner, w25_text_literal(builder, "Value")});
    ast::Stmt assign;
    assign.kind = ast::StmtKind::Assign;
    assign.expr_a = w17_variable(builder, kLocalTag);
    assign.expr_b = outer;
    ast::Method method;
    method.name = builder.intern("链式接收者");
    method.tag = kMethodTag;
    method.locals = ast::Range{0, 2};
    method.body = w17_block(builder, {builder.add_stmt(assign)});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), {});
    if (!generated.ok()) {
        return fail("w50c_member_receiver_call_expr: " +
                    generated.status().message());
    }
    const codegen::GeneratedMethod& code = generated.value();
    if (!w25_has_fixup(code, "_krnln_fnObjGetObjectProperty") ||
        !w25_has_fixup(code, "_krnln_fnObjGetTextProperty")) {
        return fail(
            "w50c_member_receiver_call_expr: 缺少成员命令静态入口");
    }
    return {};
}

// 链式调用结果被 parse_e 包成 Index（占位基址 0x0500FFFE + ChainIndex 调用）：
// 该 Index 在类型推断/发射上都应等价于被包调用，可作为成员命令接收者。
Status test_w50c_chain_index_receiver() {
    constexpr std::uint32_t kComObject = 0x00010030u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kObjectTag = 0x255C0403u;
    constexpr std::uint32_t kLocalTag = 0x255C0404u;
    constexpr std::uint32_t kMethodTag = 0x045C0402u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, kObjectTag, kComObject, "obj"));
    program.vars.push_back(w17_var_decl(builder, kLocalTag, kText, "s"));
    const ast::ExprId call = w50c_core_call(
        builder, 592, w17_variable(builder, kObjectTag),
        {w25_text_literal(builder, "Item")});
    ast::Expr chain;
    chain.kind = ast::ExprKind::Index;
    chain.expr_a = w50c_placeholder_variable(builder);
    chain.expr_b = call;
    chain.u8a = static_cast<std::uint8_t>(ast::IndexKind::Call);
    const ast::ExprId index = builder.add_expr(chain);
    const ast::ExprId outer = w50c_core_call(
        builder, 588, 0, {index, w25_text_literal(builder, "Value")});
    ast::Stmt assign;
    assign.kind = ast::StmtKind::Assign;
    assign.expr_a = w17_variable(builder, kLocalTag);
    assign.expr_b = outer;
    ast::Method method;
    method.name = builder.intern("链式下标接收者");
    method.tag = kMethodTag;
    method.locals = ast::Range{0, 2};
    method.body = w17_block(builder, {builder.add_stmt(assign)});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), {});
    if (!generated.ok()) {
        return fail("w50c_chain_index_receiver: " +
                    generated.status().message());
    }
    const codegen::GeneratedMethod& code = generated.value();
    if (!w25_has_fixup(code, "_krnln_fnObjGetObjectProperty") ||
        !w25_has_fixup(code, "_krnln_fnObjGetTextProperty")) {
        return fail("w50c_chain_index_receiver: 缺少成员命令静态入口");
    }
    return {};
}

// 成员数组作为数组实参：`取数组 (p.a)`，传成员块指针槽地址 + 所有权 0。
Status test_w50c_member_array_argument() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kStructTag = 0x0A5C0401u;
    constexpr std::uint32_t kFieldTag = 0x0B5C0401u;
    constexpr std::uint32_t kLocalTag = 0x255C0405u;
    constexpr std::uint32_t kParamTag = 0x255C0406u;
    constexpr std::uint32_t kOwner = 0x095C0401u;
    constexpr std::uint32_t kTargetTag = 0x045C0403u;
    constexpr std::uint32_t kCallerTag = 0x045C0404u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    std::uint32_t lens[1] = {3};
    ast::VarDecl field =
        w17_var_decl(builder, kFieldTag, kInt, "a");
    field.dims = 1;
    field.dim_lens = builder.add_dim_lens(lens);
    program.vars.push_back(field);
    ast::TypeDecl decl;
    decl.tag = kStructTag;
    decl.name = builder.intern("点");
    decl.members = ast::Range{0, 1};
    program.types.push_back(decl);
    program.vars.push_back(
        w17_var_decl(builder, kLocalTag, kStructTag, "p"));
    const ast::ExprId member =
        w20c1_member(builder, kLocalTag, kFieldTag, "a");
    ast::VarDecl param = w50_param(builder, kParamTag, kInt, "arr", 8u);
    program.vars.push_back(param);
    ast::Assembly assembly;
    assembly.name = builder.intern("成员数组实参");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method target;
    target.name = builder.intern("取数组");
    target.tag = kTargetTag;
    target.owner = kOwner;
    target.params = ast::Range{2, 1};
    target.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用");
    caller.tag = kCallerTag;
    caller.owner = kOwner;
    caller.locals = ast::Range{1, 1};
    caller.body = w17_block(
        builder, {w50_user_call_stmt(builder, kTargetTag, 0, {member})});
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
        return fail("w50c_member_array_argument: " +
                    generated.status().message());
    }
    // R26-C4：成员数组块恒由容器拥有（构造期 MMalloc / 重定义堆块），
    // 隐藏 owner 实参必须是“指向值为 1 的 4B 栈槽的地址”，不能压 0。
    // 被调方 重定义/清除/加入成员 据此按 owned 释放旧成员块，否则每次
    // 泄漏一个旧块（docs/reference/b26-all-array-param.md §3.6）。
    // owner 槽在形参帧之上的预留区；单形参时槽地址 = esp + 0：
    //   lea ecx,[esp] → mov dword [ecx],1 → push ecx
    const std::vector<std::uint8_t> owner_marker = {
        0x8D, 0x0C, 0x24,                    // lea ecx, [esp]
        0xC7, 0x01, 0x01, 0x00, 0x00, 0x00,  // mov dword [ecx], 1
        0x51};                               // push ecx
    const auto& code = generated.value().code;
    if (std::search(code.begin(), code.end(), owner_marker.begin(),
                    owner_marker.end()) == code.end()) {
        return fail(
            "w50c_member_array_argument: 成员数组 owner=1 帧缺失"
            "（lea ecx,[esp] / mov [ecx],1 / push ecx）");
    }
    // owner 槽 4B 必须计入调用帧：本次调用只有 1 个数组形参，
    // 8B 声明帧 + 4B owner 预留槽 = 12B，调用后 add esp,12。
    const std::vector<std::uint8_t> cleanup = {0x83, 0xC4, 0x0C};
    if (std::search(code.begin(), code.end(), cleanup.begin(),
                    cleanup.end()) == code.end()) {
        return fail(
            "w50c_member_array_argument: 成员数组 owner 槽未计入实参帧"
            "（缺少 add esp,12）");
    }
    // owner 槽在形参帧之上，而非声明帧内部：形参 1 个时预留区紧贴帧顶。
    const std::vector<std::uint8_t> reserve = {0x83, 0xEC, 0x04};
    if (std::search(code.begin(), code.end(), reserve.begin(),
                    reserve.end()) == code.end()) {
        return fail(
            "w50c_member_array_argument: 成员数组 owner 预留区缺失"
            "（缺少 sub esp,4）");
    }
    return {};
}

// R26-C5：数组字面量实参的 4B 临时槽必须放在形参声明帧之上的预留区
// （否则索引更大的形参 [ebp+disp] 错位，p_lit_mix 输出 3,1 而非 3,3000），
// 且调用后对槽内“当前块”做 HeapValidate 门控释放（被调方 `重定义数组`
// 写回的新堆块；常量/静态块判假跳过）。只释放块、不释放元素。
Status test_r26_array_literal_temp_free() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kArrayParam = 0x255C0501u;
    constexpr std::uint32_t kTextParam = 0x255C0502u;
    constexpr std::uint32_t kOwner = 0x095C0501u;
    constexpr std::uint32_t kTargetTag = 0x045C0501u;
    constexpr std::uint32_t kCallerTag = 0x045C0502u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    // 形参：a 整数型 参考 数组（flags 2|8）、s 文本型。
    program.vars.push_back(w50_param(builder, kArrayParam, kInt, "a", 0x0Au));
    program.vars.push_back(w50_param(builder, kTextParam, kText, "s", 0u));
    ast::Assembly assembly;
    assembly.name = builder.intern("字面量临时槽");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method target;
    target.name = builder.intern("混1");
    target.tag = kTargetTag;
    target.owner = kOwner;
    target.params = ast::Range{0, 2};
    target.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用");
    caller.tag = kCallerTag;
    caller.owner = kOwner;
    caller.body = w17_block(
        builder,
        {w50_user_call_stmt(
            builder, kTargetTag, 0,
            {w50b_array_literal(builder, {1, 2, 3}),
             w25_text_literal(builder, "A")})});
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
        return fail("r26_array_literal_temp_free: " +
                    generated.status().message());
    }
    const auto& code = generated.value().code;
    const auto has_bytes = [&code](const std::vector<std::uint8_t>& marker) {
        return std::search(code.begin(), code.end(), marker.begin(),
                           marker.end()) != code.end();
    };
    // 1) 门控释放：_ecxx_safe_text_free helper（GetProcessHeap/HeapValidate）
    //    必须被发射（只有走到 gated free 才会需要）。
    if (!w25_has_fixup(generated.value(), "_GetProcessHeap@0") ||
        !w25_has_fixup(generated.value(), "_HeapValidate@12")) {
        return fail(
            "r26_array_literal_temp_free: 缺少 HeapValidate 门控释放"
            "（_GetProcessHeap@0 / _HeapValidate@12）");
    }
    // 2) 临时槽预留区：形参帧之上 sub esp,4。
    if (!has_bytes({0x83, 0xEC, 0x04})) {
        return fail(
            "r26_array_literal_temp_free: 缺少数组临时槽预留区"
            "（sub esp,4）");
    }
    // 3) 临时槽不再内插声明帧：槽地址 = esp + 高位形参(文本 4B)，
    //    即 lea edx,[esp+4]；旧实现是 mov edx,esp（槽内插在帧内）。
    if (!has_bytes({0x8D, 0x54, 0x24, 0x04})) {
        return fail(
            "r26_array_literal_temp_free: 临时槽地址不是形参帧之上"
            "（缺少 lea edx,[esp+4]）");
    }
    return {};
}

// R27-C4：非左值 `参考` 实参的 4B 临时槽必须放在调用方 temp spill 区
// （声明帧之上，静态偏移写入），不再 `sub esp` 内插声明帧；调用帧清理
// 仍按“声明帧 + 临时区”总字节数。
Status test_r27_coff_ref_temp_spill_frame() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kRefParam = 0x255C0701u;
    constexpr std::uint32_t kIntParam = 0x255C0702u;
    constexpr std::uint32_t kOwner = 0x095C0701u;
    constexpr std::uint32_t kTarget = 0x045C0701u;
    constexpr std::uint32_t kCaller = 0x045C0702u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w50_param(builder, kRefParam, kInt, "a", 2u));
    program.vars.push_back(w50_param(builder, kIntParam, kInt, "b", 0u));
    ast::Assembly assembly;
    assembly.name = builder.intern("C27Reference");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method target;
    target.name = builder.intern("混");
    target.tag = kTarget;
    target.owner = kOwner;
    target.params = ast::Range{0, 2};
    target.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用");
    caller.tag = kCaller;
    caller.owner = kOwner;
    caller.body = w17_block(
        builder,
        {w50_user_call_stmt(
            builder, kTarget, 0,
            {w17_binary(builder, 19, w17_int_literal(builder, 1),
                        w17_int_literal(builder, 2)),
             w17_int_literal(builder, 3000)})});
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
        return fail("r27_coff_ref_temp_spill_frame: " +
                    generated.status().message());
    }
    const std::vector<std::uint8_t>& code = generated.value().code;
    const auto has = [&code](const std::vector<std::uint8_t>& marker) {
        return std::search(code.begin(), code.end(), marker.begin(),
                           marker.end()) != code.end();
    };
    // b=3000 先压；a 的临时槽 = lea ecx,[esp+4]（b 声明帧 4B 之上），
    // 写值后压槽地址（mov [ecx],eax; push ecx）。
    if (!has({0x8D, 0x4C, 0x24, 0x04}) || !has({0x89, 0x01, 0x51})) {
        return fail(
            "r27_coff_ref_temp_spill_frame: 临时槽不在声明帧之上的 spill 区");
    }
    // 旧实现必须消失：sub esp,4; mov [esp],eax（内插声明帧）。
    if (has({0x83, 0xEC, 0x04, 0x89, 0x04, 0x24})) {
        return fail(
            "r27_coff_ref_temp_spill_frame: 仍在声明帧内插临时槽");
    }
    // 调用后清理：b(4) + a 槽地址(4) + temp spill(4) = 12B。
    if (!has({0x83, 0xC4, 0x0C})) {
        return fail("r27_coff_ref_temp_spill_frame: 调用帧清理不是 12B");
    }
    return {};
}

// R27-C4：可空结构省略/显式空实参的 4B 零槽放进 temp spill 区（声明帧
// 只有 [槽地址][存在标志]），与 ECL 的调用方帧布局一致。
Status test_r27_coff_struct_empty_temp_spill() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kStructTag = 0x0A5C0701u;
    constexpr std::uint32_t kField = 0x0B5C0701u;
    constexpr std::uint32_t kParam = 0x255C0703u;
    constexpr std::uint32_t kOwner = 0x095C0702u;
    constexpr std::uint32_t kTarget = 0x045C0703u;
    constexpr std::uint32_t kCaller = 0x045C0704u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    w20c1_add_type(program, builder, kStructTag, "点",
                   {{kField, kInt, "x"}});
    program.vars.push_back(
        w50_param(builder, kParam, kStructTag, "a", 4u));  // 可空
    ast::Assembly assembly;
    assembly.name = builder.intern("C27StructEmpty");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method target;
    target.name = builder.intern("混");
    target.tag = kTarget;
    target.owner = kOwner;
    target.params = ast::Range{1, 1};
    target.body = w17_block(builder, {});
    ast::Expr empty;
    empty.kind = ast::ExprKind::Literal;
    empty.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Empty);
    ast::Method caller;
    caller.name = builder.intern("调用");
    caller.tag = kCaller;
    caller.owner = kOwner;
    caller.body = w17_block(
        builder,
        {w50_user_call_stmt(builder, kTarget, 0,
                            {builder.add_expr(empty)})});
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
        return fail("r27_coff_struct_empty_temp_spill: " +
                    generated.status().message());
    }
    const std::vector<std::uint8_t>& code = generated.value().code;
    const auto has = [&code](const std::vector<std::uint8_t>& marker) {
        return std::search(code.begin(), code.end(), marker.begin(),
                           marker.end()) != code.end();
    };
    // 存在标志先压（4B），临时槽 = lea eax,[esp+4]; mov [eax],0; push eax。
    if (!has({0x68, 0x00, 0x00, 0x00, 0x00}) ||
        !has({0x8D, 0x44, 0x24, 0x04,
              0xC7, 0x00, 0x00, 0x00, 0x00, 0x00, 0x50})) {
        return fail(
            "r27_coff_struct_empty_temp_spill: 空槽不在声明帧之上的 spill 区");
    }
    // 旧实现必须消失：sub esp,4; mov [esp],0（内插声明帧）。
    if (has({0x83, 0xEC, 0x04,
             0xC7, 0x04, 0x24, 0x00, 0x00, 0x00, 0x00})) {
        return fail(
            "r27_coff_struct_empty_temp_spill: 仍在声明帧内插空槽");
    }
    return {};
}

// R27-C3：LinkImage 数组字面量临时槽也放进形参帧之上的 array extra 区
// （静态偏移 + 原始块指针副本），调用后按“当前块 != orig”比较门控走
// help+0x20 释放；不得引用 HeapValidate（LinkImage help 向量无此项）。
Status test_r27_linkimage_array_temp_extra() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kArrayParam = 0x255C0601u;
    constexpr std::uint32_t kTextParam = 0x255C0602u;
    constexpr std::uint32_t kOwner = 0x095C0601u;
    constexpr std::uint32_t kTargetTag = 0x045C0601u;
    constexpr std::uint32_t kCallerTag = 0x045C0602u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    // 形参：a 整数型 参考 数组（flags 2|8）、s 文本型。
    program.vars.push_back(w50_param(builder, kArrayParam, kInt, "a", 0x0Au));
    program.vars.push_back(w50_param(builder, kTextParam, kText, "s", 0u));
    ast::Assembly assembly;
    assembly.name = builder.intern("R27LinkImage");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method target;
    target.name = builder.intern("混1");
    target.tag = kTargetTag;
    target.owner = kOwner;
    target.params = ast::Range{0, 2};
    target.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用");
    caller.tag = kCallerTag;
    caller.owner = kOwner;
    caller.body = w17_block(
        builder,
        {w50_user_call_stmt(
            builder, kTargetTag, 0,
            {w50b_array_literal(builder, {1, 2, 3}),
             w25_text_literal(builder, "A")})});
    program.methods.push_back(target);
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    options.call_abi = codegen::CallAbi::kLinkImage;
    auto generated = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), options);
    if (!generated.ok()) {
        return fail("r27_linkimage_array_temp_extra: " +
                    generated.status().message());
    }
    const auto& code = generated.value().code;
    const auto has_bytes = [&code](const std::vector<std::uint8_t>& marker) {
        return std::search(code.begin(), code.end(), marker.begin(),
                           marker.end()) != code.end();
    };
    // 1) 临时槽与 orig 槽用静态偏移（文本形参 4B 已先压）：
    //    lea edx,[esp+4] / lea ecx,[esp+8]，不再 mov edx,esp。
    if (!has_bytes({0x8D, 0x54, 0x24, 0x04}) ||
        !has_bytes({0x8D, 0x4C, 0x24, 0x08})) {
        return fail(
            "r27_linkimage_array_temp_extra: 临时槽不是 array extra 静态偏移"
            "（缺少 lea edx,[esp+4] / lea ecx,[esp+8]）");
    }
    // 2) 比较门控释放走 help+0x20，不得引用 HeapValidate。
    if (w25_count_fixups(generated.value(), "__ecxx_help_0x20") < 1) {
        return fail(
            "r27_linkimage_array_temp_extra: 缺少 help+0x20 门控释放");
    }
    if (w25_has_fixup(generated.value(), "_HeapValidate@12")) {
        return fail(
            "r27_linkimage_array_temp_extra: LinkImage 不应引用 HeapValidate");
    }
    // 3) 字节平衡：物理压栈 8B 声明帧 + 4B 文本临时槽（C39-2 文本槽 ABI）
    //    + 8B array extra + 8B 保存槽 = 28B；被调方 ret 8 清声明帧，调用方
    //    add esp,20。
    if (!has_bytes({0x83, 0xC4, 0x14})) {
        return fail(
            "r27_linkimage_array_temp_extra: 调用后 ESP 补偿不是 20B"
            "（缺少 add esp,20）");
    }
    return {};
}

// R27-C3：EPK 外部派发的数组临时槽在 external extra 区，调用后复用
// COFF safe-free（GetProcessHeap/HeapValidate 门控）释放“当前块”。
Status test_r27_epk_array_temp_cleanup() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kArrayParam = 0x255C0701u;
    constexpr std::uint32_t kTextParam = 0x255C0702u;
    constexpr std::uint32_t kOwner = 0x095C0701u;
    constexpr std::uint32_t kTargetTag = 0x045C0701u;
    constexpr std::uint32_t kCallerTag = 0x045C0702u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w50_param(builder, kArrayParam, kInt, "a", 0x0Au));
    program.vars.push_back(w50_param(builder, kTextParam, kText, "s", 0u));
    ast::Assembly assembly;
    assembly.name = builder.intern("R27Epk");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method target;
    target.name = builder.intern("混1");
    target.tag = kTargetTag;
    target.owner = kOwner;
    target.params = ast::Range{0, 2};
    target.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用");
    caller.tag = kCallerTag;
    caller.owner = kOwner;
    caller.body = w17_block(
        builder,
        {w50_user_call_stmt(
            builder, kTargetTag, 0,
            {w50b_array_literal(builder, {1, 2, 3}),
             w25_text_literal(builder, "A")})});
    program.methods.push_back(target);
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::ExternalEpkDispatch dispatch;
    dispatch.epk_name = "modx";
    dispatch.key_utf8 = "MODX.MIX1@0x045C0701";
    dispatch.consumer_tag = kTargetTag;
    dispatch.consumer_index = 0;
    std::unordered_map<std::uint32_t, codegen::ExternalEpkDispatch> epk_map;
    epk_map.emplace(kTargetTag, dispatch);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    options.epk_dispatch = &epk_map;
    auto generated = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), options);
    if (!generated.ok()) {
        return fail("r27_epk_array_temp_cleanup: " +
                    generated.status().message());
    }
    const auto& code = generated.value().code;
    const auto has_bytes = [&code](const std::vector<std::uint8_t>& marker) {
        return std::search(code.begin(), code.end(), marker.begin(),
                           marker.end()) != code.end();
    };
    // 文本槽（external idx 0）在 [esp+0]，数组临时槽（idx 1，高位形参 4B）
    // 在 [esp+8]。
    if (!has_bytes({0x8D, 0x54, 0x24, 0x08})) {
        return fail(
            "r27_epk_array_temp_cleanup: 数组临时槽不在 external extra 区"
            "（缺少 lea edx,[esp+8]）");
    }
    if (!w25_has_fixup(generated.value(), "_GetProcessHeap@0") ||
        !w25_has_fixup(generated.value(), "_HeapValidate@12")) {
        return fail(
            "r27_epk_array_temp_cleanup: 缺少 safe-free 门控"
            "（_GetProcessHeap@0 / _HeapValidate@12）");
    }
    if (!w25_has_fixup(generated.value(), "_ecxx_epk_dispatch")) {
        return fail("r27_epk_array_temp_cleanup: 未走 EPK 派发");
    }
    return {};
}

// R32-C2：EPK 文本数组字面量实参。inline 指针块放在 external extra 区，
// 且必须排在全部 4B 临时槽之后（发射期降序分配槽位）。夹具 `混参(a 文本型
// 数组, s 文本型)` 调用 `混参({“aa”,“bbb”}, “A”)`：文本槽占 external[0]，
// 数组临时槽占 external[4]，inline 块（8+2*4=16B）从 external[8] 起。
// 运行时对应 fixture epk-args/{text-array,mixed}（ECL stdout 黄金）。
Status test_r32_epk_text_array_literal_arg() {
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kArrayParam = 0x255C0901u;
    constexpr std::uint32_t kTextParam = 0x255C0902u;
    constexpr std::uint32_t kOwner = 0x095C0901u;
    constexpr std::uint32_t kTargetTag = 0x045C0901u;
    constexpr std::uint32_t kCallerTag = 0x045C0902u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w50_param(builder, kArrayParam, kText, "a", 0x0Au));
    program.vars.push_back(w50_param(builder, kTextParam, kText, "s", 0u));
    ast::Assembly assembly;
    assembly.name = builder.intern("R32EpkArr");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method target;
    target.name = builder.intern("混参");
    target.tag = kTargetTag;
    target.owner = kOwner;
    target.params = ast::Range{0, 2};
    target.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用");
    caller.tag = kCallerTag;
    caller.owner = kOwner;
    std::vector<ast::ExprId> elements = {
        w25_text_literal(builder, "aa"), w25_text_literal(builder, "bbb")};
    ast::Expr array_expr;
    array_expr.kind = ast::ExprKind::Array;
    array_expr.u8a = 20;  // close byte（与 .e 一致，不参与语义）
    array_expr.u8b = 0;
    array_expr.kids = builder.add_expr_children(elements);
    const ast::ExprId array_literal = builder.add_expr(array_expr);
    caller.body = w17_block(
        builder,
        {w50_user_call_stmt(builder, kTargetTag, 0,
                            {array_literal, w25_text_literal(builder, "A")})});
    program.methods.push_back(target);
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::ExternalEpkDispatch dispatch;
    dispatch.epk_name = "modx";
    dispatch.key_utf8 = "MODX.MIX@0x045C0901";
    dispatch.consumer_tag = kTargetTag;
    dispatch.consumer_index = 0;
    std::unordered_map<std::uint32_t, codegen::ExternalEpkDispatch> epk_map;
    epk_map.emplace(kTargetTag, dispatch);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    options.epk_dispatch = &epk_map;
    auto generated = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), options);
    if (!generated.ok()) {
        return fail("r32_epk_text_array_literal_arg: " +
                    generated.status().message());
    }
    const auto& code = generated.value().code;
    const auto has_bytes = [&code](const std::vector<std::uint8_t>& marker) {
        return std::search(code.begin(), code.end(), marker.begin(),
                           marker.end()) != code.end();
    };
    if (!w25_has_fixup(generated.value(), "_ecxx_epk_dispatch")) {
        return fail("r32_epk_text_array_literal_arg: 未走 EPK 派发");
    }
    // 文本槽 external[0] → lea edx,[esp+0]（文本形参先发射）。
    // 数组临时槽 external[4]：已压文本形参 4B → lea edx,[esp+8]。
    // inline 块 external[8] → lea eax,[esp+12]（higher 4 + 块内偏移 8）。
    if (!has_bytes({0x8D, 0x54, 0x24, 0x08})) {
        return fail(
            "r32_epk_text_array_literal_arg: 数组临时槽不在 external 区"
            "（缺少 lea edx,[esp+8]）");
    }
    if (!has_bytes({0x8D, 0x44, 0x24, 0x0C})) {
        return fail(
            "r32_epk_text_array_literal_arg: inline 指针块不在 external 区"
            "（缺少 lea eax,[esp+12]）");
    }
    // nDims=1 写在块首 [esp+12]，元素数 2 写在 [esp+16]；与临时槽
    // [esp+8] 不重叠。
    if (!has_bytes({0xC7, 0x44, 0x24, 0x0C, 0x01, 0x00, 0x00, 0x00}) ||
        !has_bytes({0xC7, 0x44, 0x24, 0x10, 0x02, 0x00, 0x00, 0x00})) {
        return fail(
            "r32_epk_text_array_literal_arg: inline 块未按静态偏移写入"
            "（nDims/元素数）");
    }
    // 不得回退到内插 `sub esp,16`（16B 块内插会挤偏后续形参）。
    if (has_bytes({0x83, 0xEC, 0x10})) {
        return fail(
            "r32_epk_text_array_literal_arg: inline 块仍内插形参帧"
            "（出现 sub esp,16）");
    }
    return {};
}

// R32-C2（4a）：EPK owned 文本临时实参调用后释放。文本实参物化在 external
// 4B 槽，调用后从保存槽读最终指针并经 `_ecxx_epk_free` 释放（借用串不登记，
// EPK 映像 const 由门控跳过）。夹具 epk-args/loop 以 80×500KB 覆盖运行期。
Status test_r32_epk_owned_text_temp_cleanup() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机缺少 krnln.fne：跳过。
    }
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kTextParam = 0x255C0A01u;
    constexpr std::uint32_t kOwner = 0x095C0A01u;
    constexpr std::uint32_t kTargetTag = 0x045C0A01u;
    constexpr std::uint32_t kCallerTag = 0x045C0A02u;
    constexpr std::uint32_t kRepeatText = 98;  // krnln 取重复文本

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w50_param(builder, kTextParam, kText, "s", 0u));
    ast::Assembly assembly;
    assembly.name = builder.intern("R32EpkOwned");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method target;
    target.name = builder.intern("接收文本");
    target.tag = kTargetTag;
    target.owner = kOwner;
    target.params = ast::Range{0, 1};
    target.ret_type = kInt;
    target.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用");
    caller.tag = kCallerTag;
    caller.owner = kOwner;
    // Owned 文本临时：取重复文本(3000, "A") 返回新堆串。
    const ast::ExprId owned_text = w17_core_call(
        builder, kRepeatText,
        {w17_int_literal(builder, 3000), w25_text_literal(builder, "A")});
    caller.body = w17_block(
        builder, {w50_user_call_stmt(builder, kTargetTag, 0, {owned_text})});
    program.methods.push_back(target);
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::ExternalEpkDispatch dispatch;
    dispatch.epk_name = "modx";
    dispatch.key_utf8 = "MODX.RECV@0x045C0A01";
    dispatch.consumer_tag = kTargetTag;
    dispatch.consumer_index = 0;
    std::unordered_map<std::uint32_t, codegen::ExternalEpkDispatch> epk_map;
    epk_map.emplace(kTargetTag, dispatch);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    options.epk_dispatch = &epk_map;
    auto generated = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), options);
    if (!generated.ok()) {
        return fail("r32_epk_owned_text_temp_cleanup: " +
                    generated.status().message());
    }
    if (!w25_has_fixup(generated.value(), "_ecxx_epk_dispatch")) {
        return fail("r32_epk_owned_text_temp_cleanup: 未走 EPK 派发");
    }
    // 调用后清理：读保存槽里的槽地址 → 解引用读最终指针 → epk-aware free。
    // 唯一 free 点是 4a 的 slot_text 清理（无返回值丢弃/其他 owned 实参）。
    if (w25_count_fixups(generated.value(), "_ecxx_epk_free") != 1) {
        return fail(
            "r32_epk_owned_text_temp_cleanup: owned 文本临时实参未登记调用后"
            "释放（_ecxx_epk_free 引用数 != 1）");
    }
    if (w25_has_fixup(generated.value(), "_krnl_MFree")) {
        return fail(
            "r32_epk_owned_text_temp_cleanup: EPK 路径不应直接 MFree"
            "（应经 _ecxx_epk_free 门控）");
    }
    return {};
}

// C38-1（4b）：EPK 派发文本形参的左值实参直接压调用方 4B 槽地址——不再
// 物化 external 临时槽，也不登记调用后清理（所有权仍在调用方）。
Status test_r38_epk_text_lvalue_direct_slot() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kParam = 0x255D0A01u;
    constexpr std::uint32_t kLocal = 0x021D0A01u;
    constexpr std::uint32_t kOwner = 0x095D0A01u;
    constexpr std::uint32_t kTarget = 0x045D0A01u;
    constexpr std::uint32_t kCaller = 0x045D0A02u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w50_param(builder, kParam, kText, "s", 0u));
    program.vars.push_back(w17_var_decl(builder, kLocal, kText, "t"));
    ast::Assembly assembly;
    assembly.name = builder.intern("R38EpkLValue");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method target;
    target.name = builder.intern("接收文本");
    target.tag = kTarget;
    target.owner = kOwner;
    target.params = ast::Range{0, 1};
    target.ret_type = kInt;
    target.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用");
    caller.tag = kCaller;
    caller.owner = kOwner;
    caller.locals = ast::Range{1, 1};
    caller.body = w17_block(
        builder, {w50_user_call_stmt(builder, kTarget, 0,
                                     {w17_variable(builder, kLocal)})});
    program.methods.push_back(target);
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::ExternalEpkDispatch dispatch;
    dispatch.epk_name = "modx";
    dispatch.key_utf8 = "MODX.RECV@0x045D0A01";
    dispatch.consumer_tag = kTarget;
    dispatch.consumer_index = 0;
    std::unordered_map<std::uint32_t, codegen::ExternalEpkDispatch> epk_map;
    epk_map.emplace(kTarget, dispatch);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    options.epk_dispatch = &epk_map;
    auto generated = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), options);
    if (!generated.ok()) {
        return fail("r38_epk_text_lvalue_direct_slot: " +
                    generated.status().message());
    }
    if (!w25_has_fixup(generated.value(), "_ecxx_epk_dispatch")) {
        return fail("r38_epk_text_lvalue_direct_slot: 未走 EPK 派发");
    }
    // 左值不建 external 槽、不登记调用后释放。局部变量 epilogue 自身仍有
    // 一次 epk-aware 释放；若把左值误当 owned 临时，会多出一次。
    const std::size_t free_count =
        w25_count_fixups(generated.value(), "_ecxx_epk_free");
    if (free_count != 1) {
        return fail(
            "r38_epk_text_lvalue_direct_slot: 左值实参不应登记调用后释放"
            "（_ecxx_epk_free 引用数=" + std::to_string(free_count) +
            "，期望 1=局部变量析构）");
    }
    const auto& code = generated.value().code;
    const auto has_bytes = [&code](const std::vector<std::uint8_t>& marker) {
        return std::search(code.begin(), code.end(), marker.begin(),
                           marker.end()) != code.end();
    };
    // 形参 external 槽（index 0、higher=0）会发射 lea edx,[esp] /
    // lea edx,[esp+0]；左值直传时不应出现。
    if (has_bytes({0x8D, 0x14, 0x24}) ||
        has_bytes({0x8D, 0x54, 0x24, 0x00})) {
        return fail(
            "r38_epk_text_lvalue_direct_slot: 左值仍物化了 external 文本槽");
    }
    // 应压局部变量槽地址：lea eax,[ebp+disp8/disp32]。
    if (!has_bytes({0x8D, 0x45}) && !has_bytes({0x8D, 0x85})) {
        return fail(
            "r38_epk_text_lvalue_direct_slot: 未压左值槽地址"
            "（缺少 lea eax,[ebp+...]）");
    }
    return {};
}

// C38-1（4b/4c）：模块编译单元（EPK/LinkImage module）的私有方法也使用
// ECL 外部文本槽 ABI；被调方写槽前释放旧值并带比较门控。
Status test_r38_module_text_slot_private_method() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kParam = 0x255D0B01u;
    constexpr std::uint32_t kLocal = 0x021D0B01u;
    constexpr std::uint32_t kOwner = 0x095D0B01u;
    constexpr std::uint32_t kPrivate = 0x045D0B01u;
    constexpr std::uint32_t kCaller = 0x045D0B02u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w50_param(builder, kParam, kText, "s", 0u));
    program.vars.push_back(w17_var_decl(builder, kLocal, kText, "t"));
    ast::Assembly assembly;
    assembly.name = builder.intern("R38ModuleSlot");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method target;
    target.name = builder.intern("改文本");
    target.tag = kPrivate;
    target.owner = kOwner;
    target.params = ast::Range{0, 1};
    target.ret_type = kInt;
    const ast::ExprId s = w17_variable(builder, kParam);
    target.body = w17_block(
        builder, {w17_assign(builder, s, w25_text_literal(builder, "NEWCONST")),
                  w17_return(builder, w17_int_literal(builder, 0))});
    ast::Method caller;
    caller.name = builder.intern("调用");
    caller.tag = kCaller;
    caller.owner = kOwner;
    caller.locals = ast::Range{1, 1};
    caller.body = w17_block(
        builder, {w50_user_call_stmt(builder, kPrivate, 0,
                                     {w17_variable(builder, kLocal)})});
    program.methods.push_back(target);
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    std::unordered_set<std::uint32_t> export_tags;  // 私有方法不在导出集
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    options.call_abi = codegen::CallAbi::kLinkImage;
    options.module_mode = true;
    options.link_image_export_tags = &export_tags;

    // 调用方：私有目标也必须按模块 ABI 直接传左值槽地址。
    auto caller_code = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), options);
    if (!caller_code.ok()) {
        return fail("r38_module_text_slot_private_method: " +
                    caller_code.status().message());
    }
    const auto caller_has = [&caller_code](
                                const std::vector<std::uint8_t>& marker) {
        const auto& code = caller_code.value().code;
        return std::search(code.begin(), code.end(), marker.begin(),
                           marker.end()) != code.end();
    };
    if (caller_has({0x8D, 0x14, 0x24}) ||
        caller_has({0x8D, 0x54, 0x24, 0x00})) {
        return fail(
            "r38_module_text_slot_private_method: 私有目标仍物化 external"
            " 文本槽（应直接传左值槽地址）");
    }
    if (!caller_has({0x8D, 0x45}) && !caller_has({0x8D, 0x85})) {
        return fail(
            "r38_module_text_slot_private_method: 未压左值槽地址");
    }

    // 被调方：文本形参按槽地址寻址；4c 写槽前释放旧值（test/cmp 门控）。
    auto callee_code = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!callee_code.ok()) {
        return fail("r38_module_text_slot_private_method: callee " +
                    callee_code.status().message());
    }
    const auto& code = callee_code.value().code;
    const auto has_bytes = [&code](const std::vector<std::uint8_t>& marker) {
        return std::search(code.begin(), code.end(), marker.begin(),
                           marker.end()) != code.end();
    };
    if (!has_bytes({0x8B, 0x0A})) {  // mov ecx,[edx] = 槽内旧值
        return fail(
            "r38_module_text_slot_private_method: 外部槽写入未读取旧值");
    }
    if (!has_bytes({0x85, 0xC9}) || !has_bytes({0x39, 0xC1})) {
        return fail(
            "r38_module_text_slot_private_method: 缺少旧值/新值比较门控");
    }
    // LinkImage 下 `_krnl_MFree` 经 help 向量（MFree = help+0x20）解析。
    const std::size_t callee_frees =
        w25_count_fixups(callee_code.value(), "__ecxx_help_0x20");
    if (callee_frees != 1) {
        return fail(
            "r38_module_text_slot_private_method: 外部槽旧值未释放"
            "（help+0x20 引用数=" + std::to_string(callee_frees) +
            "，期望 1）");
    }
    return {};
}

// C38-1（4c）：`s = s`（同槽别名，调用方会把同一变量地址传给两个形参）
// 时新旧指针相等，必须跳过释放（防 double-free）。
Status test_r38_external_slot_self_assign_guard() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kParam = 0x255D0C01u;
    constexpr std::uint32_t kOwner = 0x095D0C01u;
    constexpr std::uint32_t kTarget = 0x045D0C01u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w50_param(builder, kParam, kText, "s", 0u));
    ast::Assembly assembly;
    assembly.name = builder.intern("R38SelfAssign");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method target;
    target.name = builder.intern("同槽赋值");
    target.tag = kTarget;
    target.owner = kOwner;
    target.params = ast::Range{0, 1};
    target.ret_type = kInt;
    const ast::ExprId s = w17_variable(builder, kParam);
    target.body = w17_block(
        builder, {w17_assign(builder, s, s),
                  w17_return(builder, w17_int_literal(builder, 0))});
    program.methods.push_back(target);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    std::unordered_set<std::uint32_t> export_tags{kTarget};
    codegen::MethodCodegenOptions options;
    options.call_abi = codegen::CallAbi::kLinkImage;
    options.module_mode = true;
    options.link_image_export_tags = &export_tags;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) {
        return fail("r38_external_slot_self_assign_guard: " +
                    generated.status().message());
    }
    const auto& code = generated.value().code;
    const auto has_bytes = [&code](const std::vector<std::uint8_t>& marker) {
        return std::search(code.begin(), code.end(), marker.begin(),
                           marker.end()) != code.end();
    };
    if (!has_bytes({0x85, 0xC9}) || !has_bytes({0x39, 0xC1})) {
        return fail(
            "r38_external_slot_self_assign_guard: 自赋值缺少旧值 NULL/"
            "新旧相等比较（可能 double-free）");
    }
    // 唯一释放点仍保留（非自赋值路径需要释放旧值）；LinkImage 下走
    // help+0x20（MFree）。
    if (w25_count_fixups(generated.value(), "__ecxx_help_0x20") != 1) {
        return fail(
            "r38_external_slot_self_assign_guard: 释放点数量异常");
    }
    return {};
}

// C38-1（4b 回归）：右值/字面量文本实参仍物化 external 4B 槽（4a 路径
// 保留），不会被误判为左值直传。
Status test_r38_epk_text_rvalue_external_slot() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kParam = 0x255D0D01u;
    constexpr std::uint32_t kOwner = 0x095D0D01u;
    constexpr std::uint32_t kTarget = 0x045D0D01u;
    constexpr std::uint32_t kProducer = 0x045D0D02u;
    constexpr std::uint32_t kCaller = 0x045D0D03u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w50_param(builder, kParam, kText, "s", 0u));
    ast::Assembly assembly;
    assembly.name = builder.intern("R38EpkRValue");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method target;
    target.name = builder.intern("接收文本");
    target.tag = kTarget;
    target.owner = kOwner;
    target.params = ast::Range{0, 1};
    target.ret_type = kInt;
    target.body = w17_block(builder, {});
    // 产生文本：返回 owned 临时串（调用方持有），用于验证 4a 路径仍在。
    ast::Method producer;
    producer.name = builder.intern("产生文本");
    producer.tag = kProducer;
    producer.owner = kOwner;
    producer.ret_type = kText;
    producer.body = w17_block(
        builder, {w17_return(builder, w25_text_literal(builder, "ABCDEFGH"))});
    ast::Method caller;
    caller.name = builder.intern("调用");
    caller.tag = kCaller;
    caller.owner = kOwner;
    caller.body = w17_block(
        builder,
        {w50_user_call_stmt(builder, kTarget, 0,
                            {w50_user_call(builder, kProducer, 0, {})})});
    program.methods.push_back(target);
    program.methods.push_back(producer);
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::ExternalEpkDispatch dispatch;
    dispatch.epk_name = "modx";
    dispatch.key_utf8 = "MODX.RECV@0x045D0D01";
    dispatch.consumer_tag = kTarget;
    dispatch.consumer_index = 0;
    std::unordered_map<std::uint32_t, codegen::ExternalEpkDispatch> epk_map;
    epk_map.emplace(kTarget, dispatch);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    options.epk_dispatch = &epk_map;
    auto generated = codegen::generate_method_ex(
        program, program.methods[2], layout.value(), options);
    if (!generated.ok()) {
        return fail("r38_epk_text_rvalue_external_slot: " +
                    generated.status().message());
    }
    const auto& code = generated.value().code;
    const auto has_bytes = [&code](const std::vector<std::uint8_t>& marker) {
        return std::search(code.begin(), code.end(), marker.begin(),
                           marker.end()) != code.end();
    };
    // external 槽偏移 0：lea edx,[esp]（无 disp）或 lea edx,[esp+0]。
    if (!has_bytes({0x8D, 0x14, 0x24}) &&
        !has_bytes({0x8D, 0x54, 0x24, 0x00})) {
        return fail(
            "r38_epk_text_rvalue_external_slot: owned 右值实参未物化"
            " external 文本槽");
    }
    // 4a 保留：调用后从保存槽读最终指针并经 epk-aware free 释放（1 次）。
    if (w25_count_fixups(generated.value(), "_ecxx_epk_free") != 1) {
        return fail(
            "r38_epk_text_rvalue_external_slot: owned 右值实参未登记"
            "调用后释放");
    }
    return {};
}

// R27-C5：LinkImage（ECL 外部 4B 帧 + callee-clean `ret N`）的非左值
// `参考` 临时槽同样放进 temp spill 区（静态偏移），不再 sub esp 内插
// 声明帧；调用方只补偿 `ret N` 之外的部分。
Status test_r27_linkimage_ref_temp_spill() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kRefParam = 0x255C0801u;
    constexpr std::uint32_t kIntParam = 0x255C0802u;
    constexpr std::uint32_t kOwner = 0x095C0801u;
    constexpr std::uint32_t kTarget = 0x045C0801u;
    constexpr std::uint32_t kCaller = 0x045C0802u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w50_param(builder, kRefParam, kInt, "a", 2u));
    program.vars.push_back(w50_param(builder, kIntParam, kInt, "b", 0u));
    ast::Assembly assembly;
    assembly.name = builder.intern("C27LinkRef");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method target;
    target.name = builder.intern("混");
    target.tag = kTarget;
    target.owner = kOwner;
    target.params = ast::Range{0, 2};
    target.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用");
    caller.tag = kCaller;
    caller.owner = kOwner;
    caller.body = w17_block(
        builder,
        {w50_user_call_stmt(
            builder, kTarget, 0,
            {w17_binary(builder, 19, w17_int_literal(builder, 1),
                        w17_int_literal(builder, 2)),
             w17_int_literal(builder, 3000)})});
    program.methods.push_back(target);
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    options.call_abi = codegen::CallAbi::kLinkImage;
    auto generated = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), options);
    if (!generated.ok()) {
        return fail("r27_linkimage_ref_temp_spill: " +
                    generated.status().message());
    }
    const auto& code = generated.value().code;
    const auto has_bytes = [&code](const std::vector<std::uint8_t>& marker) {
        return std::search(code.begin(), code.end(), marker.begin(),
                           marker.end()) != code.end();
    };
    // b=3000 先压（声明帧 4B）；a 的临时槽 = lea ecx,[esp+4] → 写值 → 压槽地址。
    if (!has_bytes({0x8D, 0x4C, 0x24, 0x04, 0x89, 0x01, 0x51})) {
        return fail(
            "r27_linkimage_ref_temp_spill: 临时槽不在声明帧之上的 spill 区");
    }
    if (has_bytes({0x83, 0xEC, 0x04, 0x89, 0x04, 0x24})) {
        return fail(
            "r27_linkimage_ref_temp_spill: 仍在声明帧内插临时槽");
    }
    // 物理压栈 = 声明帧 8B + T 4B + 保存槽 8B = 20B；被调方 ret 8，
    // 调用方剩余 12B（add esp,12）。
    if (!has_bytes({0x83, 0xC4, 0x0C})) {
        return fail(
            "r27_linkimage_ref_temp_spill: 调用后 ESP 补偿不是 12B");
    }
    return {};
}

// C39-2：LinkImage 的 `参考 文本型` 非左值临时块（取文() 返回值）沿用
// 统一文本槽 ABI：T 区 4B 槽 + 调用后读槽当前值走 help+0x20 释放
// （LinkImage help 向量无 HeapValidate）。orig 比较门控已随统一 ABI 移除。
Status test_r27_linkimage_ref_text_temp_gate() {
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kRefParam = 0x255C0803u;
    constexpr std::uint32_t kOwner = 0x095C0802u;
    constexpr std::uint32_t kTarget = 0x045C0803u;
    constexpr std::uint32_t kProducer = 0x045C0804u;
    constexpr std::uint32_t kCaller = 0x045C0805u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w50_param(builder, kRefParam, kText, "s", 2u));
    ast::Assembly assembly;
    assembly.name = builder.intern("C27LinkText");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method target;
    target.name = builder.intern("混");
    target.tag = kTarget;
    target.owner = kOwner;
    target.params = ast::Range{0, 1};
    target.body = w17_block(builder, {});
    ast::Method producer;
    producer.name = builder.intern("取文");
    producer.tag = kProducer;
    producer.owner = kOwner;
    producer.ret_type = kText;
    producer.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用");
    caller.tag = kCaller;
    caller.owner = kOwner;
    caller.body = w17_block(
        builder,
        {w50_user_call_stmt(builder, kTarget, 0,
                            {w50_user_call(builder, kProducer, 0, {})})});
    program.methods.push_back(target);
    program.methods.push_back(producer);
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    options.call_abi = codegen::CallAbi::kLinkImage;
    auto generated = codegen::generate_method_ex(
        program, program.methods[2], layout.value(), options);
    if (!generated.ok()) {
        return fail("r27_linkimage_ref_text_temp_gate: " +
                    generated.status().message());
    }
    const auto& code = generated.value().code;
    const auto has_bytes = [&code](const std::vector<std::uint8_t>& marker) {
        return std::search(code.begin(), code.end(), marker.begin(),
                           marker.end()) != code.end();
    };
    // C39-2：统一文本槽 ABI 后，`参考 文本型` 右值与普通文本形参相同：
    // 值槽 [esp+0]（T 区静态偏移），lea ecx,[esp]; mov [ecx],eax; push ecx。
    // 不再另存 orig 指针（调用后直接释放槽当前值，与 ECL 一致）。
    if (!has_bytes({0x8D, 0x0C, 0x24, 0x89, 0x01, 0x51})) {
        return fail(
            "r27_linkimage_ref_text_temp_gate: 文本临时槽不是 T 区静态偏移");
    }
    if (w25_count_fixups(generated.value(), "__ecxx_help_0x20") < 1) {
        return fail(
            "r27_linkimage_ref_text_temp_gate: 缺少 help+0x20 释放");
    }
    if (w25_has_fixup(generated.value(), "_HeapValidate@12")) {
        return fail(
            "r27_linkimage_ref_text_temp_gate: LinkImage 不应引用 HeapValidate");
    }
    if (has_bytes({0x83, 0xEC, 0x04, 0x89, 0x04, 0x24})) {
        return fail(
            "r27_linkimage_ref_text_temp_gate: 仍在声明帧内插临时槽");
    }
    return {};
}

// C39-2：EPK 外部派发的文本形参（含 `参考`）统一使用 external 区 4B 槽，
// 调用后经 `_ecxx_epk_free` 门控释放槽当前值（不再使用 T 区参考临时槽）。
Status test_r27_epk_ref_temp_spill() {
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kRefParam = 0x255C0804u;
    constexpr std::uint32_t kOwner = 0x095C0803u;
    constexpr std::uint32_t kTarget = 0x045C0806u;
    constexpr std::uint32_t kProducer = 0x045C0807u;
    constexpr std::uint32_t kCaller = 0x045C0808u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w50_param(builder, kRefParam, kText, "s", 2u));
    ast::Assembly assembly;
    assembly.name = builder.intern("C27EpkRef");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method target;
    target.name = builder.intern("混");
    target.tag = kTarget;
    target.owner = kOwner;
    target.params = ast::Range{0, 1};
    target.body = w17_block(builder, {});
    ast::Method producer;
    producer.name = builder.intern("取文");
    producer.tag = kProducer;
    producer.owner = kOwner;
    producer.ret_type = kText;
    producer.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用");
    caller.tag = kCaller;
    caller.owner = kOwner;
    caller.body = w17_block(
        builder,
        {w50_user_call_stmt(builder, kTarget, 0,
                            {w50_user_call(builder, kProducer, 0, {})})});
    program.methods.push_back(target);
    program.methods.push_back(producer);
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    std::unordered_map<std::uint32_t, codegen::ExternalEpkDispatch> epk_map;
    for (const std::uint32_t tag : {kTarget, kProducer}) {
        codegen::ExternalEpkDispatch dispatch;
        dispatch.epk_name = "modx";
        dispatch.key_utf8 = "MODX.MIX@0x" + std::to_string(tag);
        dispatch.consumer_tag = tag;
        dispatch.consumer_index = 0;
        epk_map.emplace(tag, dispatch);
    }
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    options.epk_dispatch = &epk_map;
    auto generated = codegen::generate_method_ex(
        program, program.methods[2], layout.value(), options);
    if (!generated.ok()) {
        return fail("r27_epk_ref_temp_spill: " +
                    generated.status().message());
    }
    const auto& code = generated.value().code;
    const auto has_bytes = [&code](const std::vector<std::uint8_t>& marker) {
        return std::search(code.begin(), code.end(), marker.begin(),
                           marker.end()) != code.end();
    };
    // C39-2：EPK 文本形参（含 `参考`）统一走 external 4B 槽：lea edx,[esp]；
    // mov [edx],eax；push edx。不再占用 T 区槽。
    if (!has_bytes({0x8D, 0x14, 0x24, 0x89, 0x02, 0x52})) {
        return fail(
            "r27_epk_ref_temp_spill: 参考文本未使用 external 4B 槽");
    }
    if (has_bytes({0x83, 0xEC, 0x04, 0x89, 0x04, 0x24})) {
        return fail("r27_epk_ref_temp_spill: 仍在声明帧内插临时槽");
    }
    // 调用后清理统一经 `_ecxx_epk_free` 门控（不再引用 HeapValidate）。
    if (!w25_has_fixup(generated.value(), "_ecxx_epk_free")) {
        return fail(
            "r27_epk_ref_temp_spill: EPK 文本临时槽未登记 epk-aware 释放");
    }
    if (w25_has_fixup(generated.value(), "_GetProcessHeap@0") ||
        w25_has_fixup(generated.value(), "_HeapValidate@12")) {
        return fail(
            "r27_epk_ref_temp_spill: EPK 路径不应引用 HeapValidate");
    }
    if (!w25_has_fixup(generated.value(), "_ecxx_epk_dispatch")) {
        return fail("r27_epk_ref_temp_spill: 未走 EPK 派发");
    }
    return {};
}

// b104：EPK/外部派发“省略”或“显式空值 `()`”的可空数组实参必须传
// econst 空数组块 {nDims=1, dim[0]=0} 的地址，而非 NULL。ECL/EPK 被调方
// 的取数组成员数 helper 无判空（`mov (%ebx),%ecx`），NULL 槽会
// 0xC0000005（docs/reference/client-loaddata-crash.md）。两条分支
// （i>=args.count / Empty 字面量）都必须各写一次共享块地址。
Status test_b104_epk_omitted_array_empty_block() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kParamTag = 0x255C1001u;
    constexpr std::uint32_t kOwner = 0x095C1001u;
    constexpr std::uint32_t kTargetTag = 0x045C1001u;
    constexpr std::uint32_t kCallerTag = 0x045C1002u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    // flags 12 = 数组(8) | 可空(4)。
    program.vars.push_back(
        w50_param(builder, kParamTag, kInt, "数据", 12u));
    ast::Assembly assembly;
    assembly.name = builder.intern("B104EmptyArray");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method target;
    target.name = builder.intern("取数组数");
    target.tag = kTargetTag;
    target.owner = kOwner;
    target.params = ast::Range{0, 1};
    target.ret_type = kInt;
    target.body = w17_block(builder, {});
    ast::Expr empty;
    empty.kind = ast::ExprKind::Literal;
    empty.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Empty);
    const ast::ExprId empty_id = builder.add_expr(empty);
    ast::Method caller;
    caller.name = builder.intern("调用");
    caller.tag = kCallerTag;
    caller.owner = kOwner;
    caller.body = w17_block(
        builder,
        {w50_user_call_stmt(builder, kTargetTag, 0, {}),           // 省略
         w50_user_call_stmt(builder, kTargetTag, 0, {empty_id})});  // 显式 ()
    program.methods.push_back(target);
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    std::unordered_map<std::uint32_t, codegen::ExternalEpkDispatch> epk_map;
    codegen::ExternalEpkDispatch dispatch;
    dispatch.epk_name = "other_tool";
    dispatch.key_utf8 = "OTHER_TOOL.ARR@0x0";
    dispatch.consumer_tag = kTargetTag;
    dispatch.consumer_index = 0;
    epk_map.emplace(kTargetTag, dispatch);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    options.epk_dispatch = &epk_map;
    auto generated = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), options);
    if (!generated.ok()) {
        return fail("b104_epk_omitted_array_empty_block: " +
                    generated.status().message());
    }
    const codegen::GeneratedMethod& code = generated.value();
    std::size_t empty_fixups = 0;
    for (const codegen::GlobalFixup& fixup : code.fixups) {
        if (fixup.symbol.rfind("__ecxx_bin_empty_array_m", 0) == 0) {
            ++empty_fixups;
        }
    }
    if (empty_fixups < 2) {
        return fail(
            "b104_epk_omitted_array_empty_block: 省略/显式空值未各写一次"
            " econst 空数组块（fixups=" + std::to_string(empty_fixups) +
            "）");
    }
    bool block_ok = false;
    for (const codegen::StaticBlock& block : code.static_blocks) {
        if (block.symbol.rfind("__ecxx_bin_empty_array_m", 0) != 0) continue;
        if (block.bytes.size() != 12 || block.bytes[0] != 1) continue;
        bool trailing_zero = true;
        for (std::size_t i = 1; i < block.bytes.size(); ++i) {
            if (block.bytes[i] != 0) trailing_zero = false;
        }
        if (trailing_zero) block_ok = true;
    }
    if (!block_ok) {
        return fail(
            "b104_epk_omitted_array_empty_block: 共享空数组块不是"
            " {nDims=1, dim[0]=0}");
    }
    return {};
}

// 结构返回值直接取成员：`f().x`（`.e`/模块字节码的 ChainMember 形态）。
// 临时结构块在成员值取回后析构释放（生成码必须有 _krnl_MFree）。
Status test_w50c_struct_return_member() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kStructTag = 0x0A5C0402u;
    constexpr std::uint32_t kFieldTag = 0x0B5C0402u;
    constexpr std::uint32_t kLocalTag = 0x255C0407u;
    constexpr std::uint32_t kOwner = 0x095C0402u;
    constexpr std::uint32_t kProducerTag = 0x045C0405u;
    constexpr std::uint32_t kCallerTag = 0x045C0406u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    w20c1_add_type(program, builder, kStructTag, "记录",
                   {{kFieldTag, kInt, "x"}});
    program.vars.push_back(w17_var_decl(builder, kLocalTag, kInt, "v"));
    ast::Assembly assembly;
    assembly.name = builder.intern("结构返回成员");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method producer;
    producer.name = builder.intern("取记录");
    producer.tag = kProducerTag;
    producer.owner = kOwner;
    producer.ret_type = kStructTag;
    producer.body = w17_block(builder, {});
    ast::ExprId call = w50_user_call(builder, kProducerTag, 0, {});
    const ast::ExprId member = w22_member_of(builder, call, kFieldTag);
    ast::Stmt assign;
    assign.kind = ast::StmtKind::Assign;
    assign.expr_a = w17_variable(builder, kLocalTag);
    assign.expr_b = member;
    ast::Method caller;
    caller.name = builder.intern("调用");
    caller.tag = kCallerTag;
    caller.owner = kOwner;
    // program.vars[0] 是结构成员；局部 v 紧随其后。
    caller.locals = ast::Range{1, 1};
    caller.body = w17_block(builder, {builder.add_stmt(assign)});
    program.methods.push_back(producer);
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    auto generated = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), options);
    if (!generated.ok()) {
        return fail("w50c_struct_return_member: " +
                    generated.status().message());
    }
    const codegen::GeneratedMethod& code = generated.value();
    if (!w25_has_fixup(code, "_krnl_MFree")) {
        return fail("w50c_struct_return_member: 临时结构块未释放");
    }
    return {};
}

// B133：结构返回值成员被 parse_e 包成链式下标（占位基址 0x0500FFFE +
// ChainIndex 调用）。`f().x` 的根是调用返回的结构值，`emit_struct_root_address`
// 的 Index 分支必须先识别 chain_index_is_call，再按 CallExpr 求址；否则会
// 误把占位基址当数组，报 `array variable not in layout`（关检融合
// `_按钮_编辑转关提前申报单_被单击` 的阻断）。
Status test_b133_chain_index_struct_member() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kStructTag = 0x0A5C0409u;
    constexpr std::uint32_t kFieldTag = 0x0B5C0409u;
    constexpr std::uint32_t kLocalTag = 0x255C0409u;
    constexpr std::uint32_t kOwner = 0x095C0409u;
    constexpr std::uint32_t kProducerTag = 0x045C0409u;
    constexpr std::uint32_t kCallerTag = 0x045C040Au;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    w20c1_add_type(program, builder, kStructTag, "记录",
                   {{kFieldTag, kInt, "x"}});
    program.vars.push_back(w17_var_decl(builder, kLocalTag, kInt, "v"));
    ast::Assembly assembly;
    assembly.name = builder.intern("链式下标结构返回");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method producer;
    producer.name = builder.intern("取记录");
    producer.tag = kProducerTag;
    producer.owner = kOwner;
    producer.ret_type = kStructTag;
    producer.body = w17_block(builder, {});
    ast::ExprId call = w50_user_call(builder, kProducerTag, 0, {});
    // parse_e 形态：Index(占位基址 0x0500FFFE, ChainIndex 调用)。
    ast::Expr chain;
    chain.kind = ast::ExprKind::Index;
    chain.expr_a = w50c_placeholder_variable(builder);
    chain.expr_b = call;
    chain.u8a = static_cast<std::uint8_t>(ast::IndexKind::Call);
    const ast::ExprId index = builder.add_expr(chain);
    const ast::ExprId member = w22_member_of(builder, index, kFieldTag);
    ast::Stmt assign;
    assign.kind = ast::StmtKind::Assign;
    assign.expr_a = w17_variable(builder, kLocalTag);
    assign.expr_b = member;
    ast::Method caller;
    caller.name = builder.intern("调用");
    caller.tag = kCallerTag;
    caller.owner = kOwner;
    caller.locals = ast::Range{1, 1};
    caller.body = w17_block(builder, {builder.add_stmt(assign)});
    program.methods.push_back(producer);
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    auto generated = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), options);
    if (!generated.ok()) {
        return fail("b133_chain_index_struct_member: " +
                    generated.status().message());
    }
    const codegen::GeneratedMethod& code = generated.value();
    if (!w25_has_fixup(code, "_krnl_MFree")) {
        return fail("b133_chain_index_struct_member: 临时结构块未释放");
    }
    return {};
}

// W24：成员命令（category=-1）接收者 MDATA 编组。
//   隐式 self `销毁 ()`       → {对象 TAG, 自身 TAG, 0x00010001} + 1 声明参数
//   控件接收者 `标签1.调用反馈事件 (…)` → {窗口对象 TAG, 控件 TAG, 0x0001000A}
// 断言生成码里同时出现接收者立即数与正确的静态入口符号。
Status test_w24_member_commands() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    constexpr std::uint32_t kObjectTag = 0x52000001u;
    constexpr std::uint32_t kSelfTag = 0x06000002u;
    constexpr std::uint32_t kLabelTag = 0x16000001u;

    auto empty_literal = [&builder]() {
        ast::Expr expr;
        expr.kind = ast::ExprKind::Literal;
        expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Empty);
        return builder.add_expr(expr);
    };
    auto core_ref = [&builder](std::uint32_t tag) {
        ast::Ref ref;
        ref.kind = ast::RefKind::Core;
        ref.tag = tag;
        ref.name = builder.intern("core#" + std::to_string(tag));
        ref.bound = 1;
        return builder.add_ref(ref);
    };
    auto call_stmt = [&builder](ast::RefId ref, ast::ExprId receiver,
                                const std::vector<ast::ExprId>& args) {
        ast::Stmt stmt;
        stmt.kind = ast::StmtKind::CallStmt;
        stmt.ref = ref;
        stmt.expr_a = receiver;
        stmt.kids = builder.add_expr_children(args);
        return builder.add_stmt(stmt);
    };

    // `销毁 ()`：隐式 self，声明参数 1（立即销毁，缺省 Empty）。
    const ast::StmtId destroy = call_stmt(core_ref(216), 0, {empty_literal()});
    // `标签1.调用反馈事件 (1, 2, )`：控件接收者 + 3 个声明参数。
    const ast::ExprId label = w17_variable(builder, kLabelTag);
    const ast::StmtId feedback = call_stmt(
        core_ref(623), label,
        {w17_int_literal(builder, 1), w17_int_literal(builder, 2),
         empty_literal()});
    const ast::StmtId body = w17_block(builder, {destroy, feedback});

    ast::Method method;
    method.name = builder.intern("窗口方法");
    method.tag = 0x04000001u;
    method.ret_type = 0;
    method.body = body;
    program.methods.push_back(method);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    std::vector<window::WindowVariableRef> windows(1);
    windows[0].tag = kObjectTag;
    windows[0].object_tag = kObjectTag;
    windows[0].self_tag = kSelfTag;
    windows[0].name = "窗口1";
    codegen::MethodCodegenOptions options;
    options.windows = &windows;
    auto generated = codegen::generate_method_ex(program, program.methods[0],
                                                 built.value(), options);
    if (!generated.ok()) return generated.status();
    const codegen::GeneratedMethod& code = generated.value();

    const auto has_u32 = [&code](std::uint32_t value) {
        const std::uint8_t bytes[4] = {
            static_cast<std::uint8_t>(value & 0xFFu),
            static_cast<std::uint8_t>((value >> 8) & 0xFFu),
            static_cast<std::uint8_t>((value >> 16) & 0xFFu),
            static_cast<std::uint8_t>((value >> 24) & 0xFFu)};
        return std::search(code.code.begin(), code.code.end(), bytes,
                           bytes + 4) != code.code.end();
    };
    bool destroy_symbol = false;
    bool feedback_symbol = false;
    for (const codegen::GlobalFixup& fixup : code.fixups) {
        if (fixup.symbol == "_krnln_fnDestroy") destroy_symbol = true;
        if (fixup.symbol == "_krnln_fnSendLabelMsg") feedback_symbol = true;
    }
    if (!destroy_symbol) {
        return fail("w24_member_commands: 缺少 _krnln_fnDestroy 调用");
    }
    if (!feedback_symbol) {
        return fail("w24_member_commands: 缺少 _krnln_fnSendLabelMsg 调用");
    }
    if (!has_u32(kObjectTag) || !has_u32(kSelfTag) ||
        !has_u32(0x00010001u)) {
        return fail("w24_member_commands: 窗口接收者 MDATA 不完整");
    }
    if (!has_u32(kLabelTag) || !has_u32(0x0001000Au)) {
        return fail("w24_member_commands: Label 接收者 MDATA 不完整");
    }
    return {};
}

// ---------- P0b：预编译体过期成员按名唯一回退 ----------

// 构造“旧 owner + 旧成员 TAG + 0x500 成员名”的 Member 表达式；基址是
// 已推断为当前结构类型的变量。
ast::ExprId p0b_stale_member(ast::AstBuilder& builder,
                             std::uint32_t base_tag,
                             std::uint32_t old_owner,
                             std::uint32_t member_tag,
                             std::string_view name,
                             bool symbol_named = true) {
    ast::Ref ref;
    ref.kind = ast::RefKind::Variable;
    ref.tag = member_tag;
    ref.name = name.empty() ? 0 : builder.intern(name);
    ref.symbol_named = symbol_named ? 1 : 0;
    ref.bound = 1;
    ast::Expr expr;
    expr.kind = ast::ExprKind::Member;
    expr.expr_a = w17_variable(builder, base_tag);
    expr.ref = builder.add_ref(ref);
    expr.u32a = old_owner;
    return builder.add_expr(expr);
}

constexpr std::uint32_t kP0bInt = 0x80000301u;
constexpr std::uint32_t kP0bType = 0x0A000401u;
constexpr std::uint32_t kP0bMember = 0x0B000401u;
constexpr std::uint32_t kP0bSecondMember = 0x0B000402u;
constexpr std::uint32_t kP0bOldOwner = 0x41C9F100u;
constexpr std::uint32_t kP0bOldMember = 0x35C9F6AAu;
constexpr std::uint32_t kP0bLocal = 0x02000401u;
constexpr std::uint32_t kP0bMethod = 0x01000401u;

// 旧 owner 不在当前类型表、基类型已解析为当前结构、成员名唯一 → 采用。
Status test_p0b_stale_member_rebind_unique_name() {
    if (sizeof(void*) != 4) return {};  // 非 32 位构建跳过 JIT。

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    w20c1_add_type(program, builder, kP0bType,
                   "数据类型_ContactsData_查询数据",
                   {{kP0bMember, kP0bInt, "need_DestCode"}});
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, kP0bLocal, kP0bType, "o"));

    const ast::ExprId member =
        p0b_stale_member(builder, kP0bLocal, kP0bOldOwner, kP0bOldMember,
                         "need_DestCode");
    ast::Method method;
    method.name = builder.intern("main");
    method.tag = kP0bMethod;
    method.ret_type = kP0bInt;
    method.locals = ast::Range{local_index, 1};
    method.body = w17_block(
        builder, {w17_assign(builder, member, w17_int_literal(builder, 42)),
                  w17_return(builder, member)});
    program.methods.push_back(method);

    int result = -1;
    if (auto status = w17_run_int(program, result); !status.ok()) {
        return status;
    }
    if (result != 42) {
        return fail("p0b_stale_member_unique: 期望 42，实际 " +
                    std::to_string(result));
    }
    return {};
}

Status p0b_expect_stale_diagnostic(ast::Program& program) {
    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], built.value());
    if (generated.ok()) {
        return fail("p0b: 歧义/无名成员不应回绑，但 codegen 成功");
    }
    if (generated.status().message().find("预编译体成员引用过期") ==
        std::string::npos) {
        return fail("p0b: 未保留原诊断，实际 " +
                    generated.status().message());
    }
    return {};
}

// 当前类型内有两个同名成员 → 仍报原诊断（不猜）。
Status test_p0b_stale_member_ambiguous_name() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    w20c1_add_type(program, builder, kP0bType, "歧义类型",
                   {{kP0bMember, kP0bInt, "need_DestCode"},
                    {kP0bSecondMember, kP0bInt, "need_DestCode"}});
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, kP0bLocal, kP0bType, "o"));

    const ast::ExprId member =
        p0b_stale_member(builder, kP0bLocal, kP0bOldOwner, kP0bOldMember,
                         "need_DestCode");
    ast::Method method;
    method.name = builder.intern("main");
    method.tag = kP0bMethod;
    method.ret_type = kP0bInt;
    method.locals = ast::Range{local_index, 1};
    method.body = w17_block(builder, {w17_return(builder, member)});
    program.methods.push_back(method);
    return p0b_expect_stale_diagnostic(program);
}

// symbol_named=0（没有 0x500 名字）→ 不回退，保留原诊断。
Status test_p0b_stale_member_no_symbol_name() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    w20c1_add_type(program, builder, kP0bType,
                   "数据类型_ContactsData_查询数据",
                   {{kP0bMember, kP0bInt, "need_DestCode"}});
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, kP0bLocal, kP0bType, "o"));

    const ast::ExprId member =
        p0b_stale_member(builder, kP0bLocal, kP0bOldOwner, kP0bOldMember,
                         "", false);
    ast::Method method;
    method.name = builder.intern("main");
    method.tag = kP0bMethod;
    method.ret_type = kP0bInt;
    method.locals = ast::Range{local_index, 1};
    method.body = w17_block(builder, {w17_return(builder, member)});
    program.methods.push_back(method);
    return p0b_expect_stale_diagnostic(program);
}

// R15-7：合成 COFF ar 归档（单个 I386 目标，含一个长名符号），验证
// “输入库引用 VC6 专属 C++ 运行库符号”的预判。不依赖 D:\e 下的真实库。
std::vector<std::uint8_t> r15_make_symbol_archive(std::string_view symbol,
                                                  bool defined) {
    const std::size_t symbol_table = 20;
    const std::size_t string_table = symbol_table + 18;
    std::vector<std::uint8_t> object(20 + 18 + 4 + symbol.size() + 1, 0);
    object[0] = 0x4C;  // IMAGE_FILE_MACHINE_I386
    object[1] = 0x01;
    auto put32 = [&object](std::size_t offset, std::uint32_t value) {
        object[offset] = static_cast<std::uint8_t>(value & 0xFF);
        object[offset + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
        object[offset + 2] = static_cast<std::uint8_t>((value >> 16) & 0xFF);
        object[offset + 3] = static_cast<std::uint8_t>((value >> 24) & 0xFF);
    };
    put32(8, static_cast<std::uint32_t>(symbol_table));   // PointerToSymbolTable
    put32(12, 1);                                         // NumberOfSymbols
    put32(symbol_table, 0);                               // 长名：前 4 字节 0
    put32(symbol_table + 4, 4);                           // 字符串表偏移
    object[symbol_table + 12] = defined ? 1 : 0;          // SectionNumber
    object[symbol_table + 13] = 0;
    object[symbol_table + 16] = 2;                        // IMAGE_SYM_CLASS_EXTERNAL
    object[symbol_table + 17] = 0;                        // 无 aux 记录
    put32(string_table, static_cast<std::uint32_t>(4 + symbol.size() + 1));
    std::memcpy(object.data() + string_table + 4, symbol.data(), symbol.size());

    std::vector<std::uint8_t> archive;
    static constexpr char kMagic[] = "!<arch>\n";
    archive.insert(archive.end(), kMagic, kMagic + 8);
    std::string header(60, ' ');
    const std::string name = "synthetic.obj/";
    std::memcpy(header.data(), name.data(), name.size());
    const std::string size = std::to_string(object.size());
    std::memcpy(header.data() + 48, size.data(), size.size());
    header[58] = '`';
    header[59] = '\n';
    archive.insert(archive.end(), header.begin(), header.end());
    archive.insert(archive.end(), object.begin(), object.end());
    if ((object.size() & 1u) != 0) archive.push_back(0);  // 偶数对齐
    return archive;
}

Status test_r15_vc6_cpp_predicate() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r15 vc6 predicate: cannot create temp directory");
    }
    const std::string referenced =
        common::path_join(directory, "referenced.lib");
    const std::string defined = common::path_join(directory, "defined.lib");
    const std::string unrelated = common::path_join(directory, "other.lib");
    auto write_archive = [&](const std::string& path,
                             std::string_view symbol, bool is_defined) {
        return common::write_all(path,
                                 r15_make_symbol_archive(symbol, is_defined));
    };
    Status status = {};

    if (auto written = write_archive(referenced, "?_Xran@std@@YAXXZ", false);
        !written.ok()) {
        status = written;
    } else if (!link::libraries_reference_vc6_cpp_runtime({referenced})) {
        status = fail("r15 vc6 predicate: 未识别 VC6 专属符号引用");
    } else if (auto written = write_archive(defined, "?_Xran@std@@YAXXZ", true);
               !written.ok()) {
        status = written;
    } else if (link::libraries_reference_vc6_cpp_runtime({defined})) {
        status = fail("r15 vc6 predicate: 输入库自身定义的符号被误判");
    } else if (auto written =
                   write_archive(unrelated, "?_Zzz@std@@YAXXZ", false);
               !written.ok()) {
        status = written;
    } else if (link::libraries_reference_vc6_cpp_runtime({unrelated})) {
        status = fail("r15 vc6 predicate: 无关符号被误判");
    } else if (link::libraries_reference_vc6_cpp_runtime(
                   {common::path_join(directory, "missing.lib")})) {
        status = fail("r15 vc6 predicate: 不存在的库被误判");
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- W18：krnln 静态库命令调用（标准输出） ----------
constexpr TestCase kW15Tests[] = {
    {"mov_add_ret", TestGroup::kCodegen, &test_w15_mov_add_ret},
    {"mem_lea_sib", TestGroup::kCodegen, &test_w15_mem_lea_sib},
    {"labels_call", TestGroup::kCodegen, &test_w15_labels_call},
    {"encoding_samples", TestGroup::kCodegen, &test_w15_encoding_samples},
    {"coff_link_smoke", TestGroup::kCodegen, &test_w15_coff_link_smoke, true},
    // W9：ECXX_LINK_TIMEOUT_SEC 解析（默认 300s）与真实超时终止进程树。
    {"link_timeout_parse", TestGroup::kCodegen, &test_link_timeout_parse},
    {"link_timeout_kill", TestGroup::kCodegen,
     &test_link_timeout_kills_process_tree, true},
    {"r15_vc6_cpp_predicate", TestGroup::kCodegen,
     &test_r15_vc6_cpp_predicate},
};

constexpr TestCase kW16Tests[] = {
    {"ecode_bytes", TestGroup::kCodegen, &test_w16_ecode_bytes},
    {"unsupported_statement", TestGroup::kCodegen,
     &test_w16_unsupported_statement},
    {"w9c_bin_econst", TestGroup::kCodegen, &test_w9c_bin_econst},
    // B139：相邻内联段（注释分隔）尾部 raw ret 冲突按形参帧取清理字节
    // （内部 `call` 辅助块放行）；清理值都不等于形参帧时仍硬错误。
    {"b139_raw_ret_internal_helper", TestGroup::kCodegen,
     &test_b139_raw_ret_internal_helper},
    {"cli_empty", TestGroup::kCodegen, &test_w16_cli_empty, true},
    {"cli_console", TestGroup::kCodegen, &test_w16_cli_console, true},
};

// C9-5：通用型（ALL, 0x80000000）运行期类型码（实现见文件末）。
Status test_c95_all_user_text_return();
Status test_c95_all_text_param_check();
Status test_c95_all_concat_check();
Status test_c95_all_discard_release();
Status test_c95_all_numeric_dispatch();
Status test_c103_all_bin_assign_check();
Status test_c103_all_bin_concat_check();
Status test_c103_all_bin_param_check();
Status test_c103_all_chain_bin_check();
Status test_c103_all_chain_numeric_check();
Status test_c103_strict_all_return();
// N5-1：`选择`/`多项选择` 混合分支与 ALL→ALL（ECL tmp/n5-all 证据）。
Status test_n51_select_mixed_text();
Status test_n51_select_mixed_numeric();
Status test_n51_select_all_all_dt();
// N5-2：复制易包常量（krnln 662，CloneConstData）专用内联。
Status test_n5b_clone_const_concrete_dt();
Status test_n5b_clone_const_all_passthrough();
Status test_n5b_clone_const_module_copy();
Status test_n5b_clone_const_discard_release();
// C28-1：语句位置 662 的 owned 类块按 `_销毁`+字段+MFree 清理；借用不释放。
Status test_c28_clone_const_class_statement_release();
Status test_c28_clone_const_class_statement_borrow();
// B26：662 日期实参保持 kDtDate（字面量/常量/变量）。
Status test_n5b_clone_const_date_literal_dt();
Status test_n5b_clone_const_date_const_dt();
Status test_n5b_clone_const_date_variable_dt();
// B27-R3：662 对聚合类型是透明节点（普通 exe）。
Status test_r27_clone_const_struct_transparent();
Status test_r27_clone_const_class_transparent();
Status test_r27_clone_const_variant_object_transparent();
// R32-1：模块/EPK 模式 662 只对 Struct/Class/Variant/Object 透明解包；
// 文本/字节集仍走模块深拷贝（n5b_clone_const_module_copy）。
Status test_r32_clone_const_module_struct();
Status test_r32_clone_const_module_class_variant_object();
// R13-1：N5 残余（Float/Long 混合分支、数组元素 ALL、compat EDX）。
Status test_r13_n5_select_inference();
Status test_r13_n5_select_mixed_double_release();
Status test_r13_n5_select_pure_float_long();
// C23-5：混合 Float/Long 选择静态归一 Double、通用型消费点 dt=0x80000601
// （R23-R2 ECL OBJ 实测，无实现改动）。
Status test_c23_select_mixed_float_long();
Status test_r13_n5_array_all_dispatch();
Status test_r13_n5_compat_double_keeps_edx();
// R14-1：选择/多项选择 的 Date 混合 ALL（静态 dt 保持 0x80000003）。
Status test_r14_date_select_inference();
Status test_r14_date_select_emit();
Status test_r14_date_choose_emit();
Status test_r14_date_runtime_type_dt();
// R14-1b：Date 的 Date+Double 10084 与纯 Date+Date 静态 dt。
Status test_r14_date2_mixed_10084();
Status test_r14_date2_pure_dt();
Status test_r14_date2_pure_runtime_dt();
// B26：日期字面量在通用型消费点（取运行时数据类型/选择）的 dt。
Status test_r26_date_literal_runtime_type_dt();
Status test_r26_select_date_literal_dt();
// R14-2：窄整数（字节/短整数）转换作表达式与截断/扩展。
Status test_r14_narrow_expr_byte_short();
Status test_r14_narrow_runtime_type_dt();
Status test_r14_narrow_var_truncate();
Status test_r14_narrow_global_truncate();
Status test_r14_narrow_user_param_return();
// R13-6 P2：未知 DLL 形参类型回退诊断使用十六进制 TAG。
Status test_r13_p2_dll_unknown_type_hex();
// R22-R4：字节集元素作参考实参；未声明局部变量数组的精确诊断。
Status test_r22r4_byteset_reference_argument();
Status test_r22r4_undeclared_local_array_diagnostic();

// ---------- R13-4：类 vtable slot0 销毁 wrapper / slot1 克隆 helper ----------

namespace {
constexpr std::uint32_t kR13Int = 0x80000301u;
constexpr std::uint32_t kR13Text = 0x80000004u;
constexpr std::uint32_t kR13Class = 0x49D30001u;
constexpr std::uint32_t kR13FieldN = 0x03D30001u;
constexpr std::uint32_t kR13FieldT = 0x03D30002u;
constexpr std::uint32_t kR13Local = 0x25D30001u;
constexpr std::uint32_t kR13Ctor = 0x04D30001u;
constexpr std::uint32_t kR13Dtor = 0x04D30002u;
constexpr std::uint32_t kR13Startup = 0x04D30003u;
}  // namespace

// 最小类工程：启动方法有类局部变量（拉起 _初始化/_销毁），类含 `n`
// 与可选 `t`（文本）成员。COFF 路径自动生成 vtable slot0/slot1。
namespace {
common::Result<codegen::ProgramObject> r13_generate_class_object(
    bool with_dtor, bool with_text_field) {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, kR13FieldN, kR13Int, "n"));
    std::uint32_t member_count = 1;
    if (with_text_field) {
        program.vars.push_back(
            w17_var_decl(builder, kR13FieldT, kR13Text, "t"));
        ++member_count;
    }
    ast::Assembly klass;
    klass.name = builder.intern("槽类");
    klass.tag = kR13Class;
    klass.members = ast::Range{0, member_count};
    program.assemblies.push_back(klass);

    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, kR13Local, kR13Class, "c"));

    ast::Method startup;
    startup.name = builder.intern("_启动子程序");
    startup.tag = kR13Startup;
    startup.locals = ast::Range{local_index, 1};
    startup.body = w17_block(
        builder, {w17_return(builder, w17_int_literal(builder, 0))});
    program.methods.push_back(startup);

    ast::Method ctor;
    ctor.name = builder.intern("_初始化");
    ctor.tag = kR13Ctor;
    ctor.owner = kR13Class;
    ctor.body = w17_block(builder, {});
    program.methods.push_back(ctor);
    if (with_dtor) {
        ast::Method dtor;
        dtor.name = builder.intern("_销毁");
        dtor.tag = kR13Dtor;
        dtor.owner = kR13Class;
        dtor.body = w17_block(builder, {});
        program.methods.push_back(dtor);
    }
    codegen::ProgramObjectOptions options;
    options.startup_tag = kR13Startup;
    return codegen::generate_program_object(program, options);
}
}  // namespace

namespace {
struct R13VTableInfo {
    const ParsedCoffSection* vtable = nullptr;
    std::uint32_t vtable_offset = 0;
    const ParsedCoffSection* ecode = nullptr;
};
}  // namespace

namespace {
common::Result<R13VTableInfo> r13_locate_vtable(const ParsedCoff& coff,
                                                std::uint32_t type_code) {
    R13VTableInfo info;
    const std::size_t vtable_symbol =
        coff_find_symbol(coff, codegen::class_vtable_symbol(type_code));
    if (vtable_symbol == static_cast<std::size_t>(-1)) {
        return common::Status::failure("r13: vtable 数据符号缺失");
    }
    const ParsedCoffSymbol& symbol = coff.symbols[vtable_symbol];
    if (symbol.section_number <= 0 ||
        static_cast<std::size_t>(symbol.section_number) >
            coff.sections.size()) {
        return common::Status::failure("r13: vtable 符号节号非法");
    }
    info.vtable = &coff.sections[symbol.section_number - 1];
    info.vtable_offset = symbol.value;
    const std::size_t ecode_symbol = coff_find_symbol(coff, "ecode");
    if (ecode_symbol == static_cast<std::size_t>(-1)) {
        return common::Status::failure("r13: ecode 节符号缺失");
    }
    const ParsedCoffSymbol& ecode = coff.symbols[ecode_symbol];
    if (ecode.section_number <= 0 ||
        static_cast<std::size_t>(ecode.section_number) >
            coff.sections.size()) {
        return common::Status::failure("r13: ecode 符号节号非法");
    }
    info.ecode = &coff.sections[ecode.section_number - 1];
    return info;
}
}  // namespace

namespace {
bool r13_has_section_relocation(const ParsedCoff& coff,
                                const ParsedCoffSection& section,
                                std::string_view symbol, std::uint32_t begin,
                                std::uint32_t end) {
    for (const ParsedCoffRelocation& relocation : section.relocations) {
        if (relocation.offset < begin || relocation.offset >= end) continue;
        if (relocation_target_name(coff, relocation) == symbol) return true;
    }
    return false;
}
}  // namespace

namespace {
std::size_t r13_count_section_relocation(const ParsedCoff& coff,
                                         const ParsedCoffSection& section,
                                         std::string_view symbol,
                                         std::uint32_t begin,
                                         std::uint32_t end) {
    std::size_t count = 0;
    for (const ParsedCoffRelocation& relocation : section.relocations) {
        if (relocation.offset < begin || relocation.offset >= end) continue;
        if (relocation_target_name(coff, relocation) == symbol) ++count;
    }
    return count;
}
}  // namespace

// slot0：销毁 wrapper 形状 + 释放路径。类含文本成员与 `_销毁`：
//   push ebx; mov ebx,[esp+4]; call <_销毁>; 释放文本; pop ebx; ret
Status test_r13_slot0_destroy_wrapper() {
    auto generated = r13_generate_class_object(true, true);
    if (!generated.ok()) {
        return fail("r13_slot0: generate: " +
                    generated.status().message());
    }
    auto parsed = parse_coff_object(generated.value().object);
    if (!parsed.ok()) {
        return fail("r13_slot0: parse coff: " + parsed.status().message());
    }
    const ParsedCoff& coff = parsed.value();
    auto located = r13_locate_vtable(coff, kR13Class);
    if (!located.ok()) return fail(located.status().message());
    const R13VTableInfo& info = located.value();
    std::uint32_t slot0 = 0;
    std::uint32_t slot1 = 0;
    if (!read_u32_at(std::span<const std::uint8_t>(info.vtable->data),
                     info.vtable_offset, slot0) ||
        !read_u32_at(std::span<const std::uint8_t>(info.vtable->data),
                     info.vtable_offset + 4, slot1)) {
        return fail("r13_slot0: vtable 槽读取越界");
    }
    if (slot0 == 0) {
        return fail("r13_slot0: slot0 仍为 0（销毁 wrapper 未生成）");
    }
    if (slot0 == slot1) {
        return fail("r13_slot0: slot0/slot1 相同");
    }
    // 表项本身必须是对 ecode 的 DIR32 重定位（addend = wrapper 偏移）。
    if (!r13_has_section_relocation(coff, *info.vtable, "ecode",
                                    info.vtable_offset,
                                    info.vtable_offset + 4)) {
        return fail("r13_slot0: slot0 缺少 ecode DIR32 重定位");
    }
    if (slot0 + 5 > info.ecode->data.size()) {
        return fail("r13_slot0: wrapper 偏移越界");
    }
    const std::uint8_t* code = info.ecode->data.data();
    // push ebx; mov ebx,[esp+8]（`push obj; call` 进入后 obj 在返回地址之上）
    const std::uint8_t expected_head[] = {0x53, 0x8B, 0x5C, 0x24, 0x08};
    for (std::size_t i = 0; i < sizeof(expected_head); ++i) {
        if (code[slot0 + i] != expected_head[i]) {
            return fail("r13_slot0: wrapper 头不是 push ebx; mov ebx,[esp+8]");
        }
    }
    // wrapper 体结束于 `pop ebx; ret`（不弹对象）；helper 体在其后。
    std::uint32_t wrapper_end = 0;
    const std::uint32_t scan_end = std::min<std::uint32_t>(
        slot0 + 128, static_cast<std::uint32_t>(info.ecode->data.size()));
    for (std::uint32_t i = slot0; i + 1 < scan_end; ++i) {
        if (code[i] == 0x5B && code[i + 1] == 0xC3) {
            wrapper_end = i + 2;
            break;
        }
    }
    if (wrapper_end == 0) {
        return fail("r13_slot0: wrapper 未以 pop ebx; ret 结束");
    }
    // 必须调用 `_销毁`（REL32 直接回填到方法偏移）。
    std::uint32_t dtor_offset = 0xFFFFFFFFu;
    for (const codegen::ProgramMethodInfo& method :
         generated.value().methods) {
        if (method.tag == kR13Dtor) dtor_offset = method.offset;
    }
    if (dtor_offset == 0xFFFFFFFFu) {
        return fail("r13_slot0: _销毁 方法未发射");
    }
    bool calls_dtor = false;
    for (std::uint32_t i = slot0; i + 4 < wrapper_end; ++i) {
        if (code[i] != 0xE8) continue;
        std::uint32_t disp = 0;
        read_u32_at(std::span<const std::uint8_t>(info.ecode->data), i + 1,
                    disp);
        const std::int64_t target = static_cast<std::int64_t>(i) + 5 +
                                    static_cast<std::int32_t>(disp);
        if (target == static_cast<std::int64_t>(dtor_offset)) {
            calls_dtor = true;
            break;
        }
    }
    if (!calls_dtor) {
        return fail("r13_slot0: wrapper 未调用 _销毁");
    }
    // 文本成员释放走 _krnl_MFree。
    if (!r13_has_section_relocation(coff, *info.ecode, "_krnl_MFree", slot0,
                                    wrapper_end)) {
        return fail("r13_slot0: wrapper 未释放拥有型文本成员");
    }
    return {};
}

// slot0：无 `_销毁` 且无拥有型字段 → 共享裸 `ret`（C3）。
Status test_r13_slot0_bare_ret() {
    auto generated = r13_generate_class_object(false, false);
    if (!generated.ok()) {
        return fail("r13_bare_ret: generate: " +
                    generated.status().message());
    }
    auto parsed = parse_coff_object(generated.value().object);
    if (!parsed.ok()) return parsed.status();
    const ParsedCoff& coff = parsed.value();
    auto located = r13_locate_vtable(coff, kR13Class);
    if (!located.ok()) return fail(located.status().message());
    const R13VTableInfo& info = located.value();
    std::uint32_t slot0 = 0;
    if (!read_u32_at(std::span<const std::uint8_t>(info.vtable->data),
                     info.vtable_offset, slot0)) {
        return fail("r13_bare_ret: vtable 槽读取越界");
    }
    if (slot0 == 0) {
        return fail("r13_bare_ret: 无拥有字段类的 slot0 仍为 0");
    }
    if (slot0 >= info.ecode->data.size() ||
        info.ecode->data[slot0] != 0xC3) {
        return fail("r13_bare_ret: slot0 不是裸 ret（C3）");
    }
    return {};
}

// slot1：克隆 helper 形状 + 深拷贝。EAX 入 / EAX 出；MMalloc(size)、
// rep movsd 复制整块（含 +0 vtable 指针）、文本成员走 textcopy helper。
Status test_r13_slot1_clone_helper() {
    auto generated = r13_generate_class_object(true, true);
    if (!generated.ok()) {
        return fail("r13_slot1: generate: " +
                    generated.status().message());
    }
    auto parsed = parse_coff_object(generated.value().object);
    if (!parsed.ok()) {
        return fail("r13_slot1: parse coff: " + parsed.status().message());
    }
    const ParsedCoff& coff = parsed.value();
    auto located = r13_locate_vtable(coff, kR13Class);
    if (!located.ok()) return fail(located.status().message());
    const R13VTableInfo& info = located.value();
    std::uint32_t slot1 = 0;
    if (!read_u32_at(std::span<const std::uint8_t>(info.vtable->data),
                     info.vtable_offset + 4, slot1)) {
        return fail("r13_slot1: vtable 槽读取越界");
    }
    if (slot1 == 0) {
        return fail("r13_slot1: slot1 仍为 0（克隆 helper 未生成）");
    }
    if (!r13_has_section_relocation(coff, *info.vtable, "ecode",
                                    info.vtable_offset + 4,
                                    info.vtable_offset + 8)) {
        return fail("r13_slot1: slot1 缺少 ecode DIR32 重定位");
    }
    if (slot1 + 8 > info.ecode->data.size()) {
        return fail("r13_slot1: helper 偏移越界");
    }
    const std::uint8_t* code = info.ecode->data.data();
    // push esi; push edi; push ebx; mov esi,eax（EAX 入）
    const std::uint8_t expected_head[] = {0x56, 0x57, 0x53, 0x8B, 0xF0};
    for (std::size_t i = 0; i < sizeof(expected_head); ++i) {
        if (code[slot1 + i] != expected_head[i]) {
            return fail("r13_slot1: helper 头不是保存 esi/edi/ebx 并取 EAX");
        }
    }
    const std::uint32_t scan_end = std::min<std::uint32_t>(
        slot1 + 256, static_cast<std::uint32_t>(info.ecode->data.size()));
    // push imm32(cls.size)：类 {u32 头, n, t} = 12B。
    bool pushes_size = false;
    for (std::uint32_t i = slot1; i + 4 < scan_end; ++i) {
        if (code[i] != 0x68) continue;
        std::uint32_t value = 0;
        read_u32_at(std::span<const std::uint8_t>(info.ecode->data), i + 1,
                    value);
        if (value == 12) {
            pushes_size = true;
            break;
        }
    }
    if (!pushes_size) {
        return fail("r13_slot1: helper 未按类大小 12B 分配新块");
    }
    // mov ecx, size/4 + rep movsd（整块复制，含 +0 vtable 指针）。
    bool copies_block = false;
    for (std::uint32_t i = slot1; i + 6 < scan_end; ++i) {
        if (code[i] != 0xB9) continue;
        std::uint32_t value = 0;
        read_u32_at(std::span<const std::uint8_t>(info.ecode->data), i + 1,
                    value);
        if (value == 3 && code[i + 5] == 0xF3 && code[i + 6] == 0xA5) {
            copies_block = true;
            break;
        }
    }
    if (!copies_block) {
        return fail("r13_slot1: helper 未 rep movsd 复制整块（+0 表指针）");
    }
    // helper 体以 pop eax(new); pop ebx; pop edi; pop esi; ret 结束。
    bool tail_ok = false;
    const std::uint8_t expected_tail[] = {0x58, 0x5B, 0x5F, 0x5E, 0xC3};
    for (std::uint32_t i = slot1; i + sizeof(expected_tail) <= scan_end; ++i) {
        bool match = true;
        for (std::size_t k = 0; k < sizeof(expected_tail); ++k) {
            if (code[i + k] != expected_tail[k]) {
                match = false;
                break;
            }
        }
        if (match) {
            tail_ok = true;
            break;
        }
    }
    if (!tail_ok) {
        return fail("r13_slot1: helper 未以 pop eax/new; 恢复 callee-saved; ret"
                    " 结束");
    }
    // 新块分配 + 文本深拷贝 helper 各一次 MMalloc。
    if (r13_count_section_relocation(coff, *info.ecode, "_krnl_MMalloc", slot1,
                                     scan_end) < 2) {
        return fail("r13_slot1: 缺少文本深拷贝（helper 内仅一次 MMalloc）");
    }
    return {};
}

// ---------- R14-5：slot0/slot1 外部运行期调用探针 ----------
// 复用 R13 最小类工程，但 `_销毁` 把 n 写成 777，使外部直接调用 slot0
// 的效果可在对象块上观测（R13 只做 COFF 结构断言，不执行代码）。
namespace {
constexpr std::int32_t kR14DtorMarker = 777;
}  // namespace

namespace {
common::Result<codegen::ProgramObject> r14_generate_class_object(
    bool with_dtor, bool with_text_field) {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, kR13FieldN, kR13Int, "n"));
    std::uint32_t member_count = 1;
    if (with_text_field) {
        program.vars.push_back(
            w17_var_decl(builder, kR13FieldT, kR13Text, "t"));
        ++member_count;
    }
    ast::Assembly klass;
    klass.name = builder.intern("槽类");
    klass.tag = kR13Class;
    klass.members = ast::Range{0, member_count};
    program.assemblies.push_back(klass);

    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, kR13Local, kR13Class, "c"));

    ast::Method startup;
    startup.name = builder.intern("_启动子程序");
    startup.tag = kR13Startup;
    startup.locals = ast::Range{local_index, 1};
    startup.body = w17_block(
        builder, {w17_return(builder, w17_int_literal(builder, 0))});
    program.methods.push_back(startup);

    ast::Method ctor;
    ctor.name = builder.intern("_初始化");
    ctor.tag = kR13Ctor;
    ctor.owner = kR13Class;
    ctor.body = w17_block(builder, {});
    program.methods.push_back(ctor);
    if (with_dtor) {
        ast::Method dtor;
        dtor.name = builder.intern("_销毁");
        dtor.tag = kR13Dtor;
        dtor.owner = kR13Class;
        dtor.body = w17_block(
            builder,
            {w17_assign(builder, w17_variable(builder, kR13FieldN),
                        w17_int_literal(builder, kR14DtorMarker))});
        program.methods.push_back(dtor);
    }
    codegen::ProgramObjectOptions options;
    options.startup_tag = kR13Startup;
    return codegen::generate_program_object(program, options);
}
}  // namespace

// ecode 节搬入可执行内存：只解析探针会执行到的重定位。
//   * DIR32 → `ecode`：符号地址 = ecode 基址，保留原 addend；
//   * REL32 → `_krnl_MMalloc`/`_krnl_MFree`：映射到测试进程的 malloc/free
//     替身，与 w17 JIT 的约定一致。
// 其余重定位（其他方法/未执行路径）保持原样，不会被执行。
namespace {
struct R14JitCode {
    void* code = nullptr;
    ~R14JitCode() {
        if (code != nullptr) VirtualFree(code, 0, MEM_RELEASE);
    }
};
}  // namespace

namespace {
Status r14_prepare_ecode(const ParsedCoff& coff,
                         const ParsedCoffSection& ecode, R14JitCode& out) {
    const std::uint32_t size =
        static_cast<std::uint32_t>(ecode.data.size());
    if (size == 0) return fail("r14_slot_ext: ecode 节为空");
    out.code = VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE,
                            PAGE_EXECUTE_READWRITE);
    if (out.code == nullptr) {
        return fail("r14_slot_ext: VirtualAlloc(ecode) 失败");
    }
    std::memcpy(out.code, ecode.data.data(), size);
    auto* bytes = static_cast<std::uint8_t*>(out.code);
    const std::uintptr_t base =
        reinterpret_cast<std::uintptr_t>(out.code);
    for (const ParsedCoffRelocation& relocation : ecode.relocations) {
        if (static_cast<std::uint64_t>(relocation.offset) + 4 > size) {
            return fail("r14_slot_ext: ecode 重定位越界");
        }
        const std::string target =
            relocation_target_name(coff, relocation);
        if (relocation.type == codegen::kCoffRelDir32) {
            if (target == "ecode") {
                std::uint32_t addend = 0;
                std::memcpy(&addend, bytes + relocation.offset, 4);
                const std::uint32_t address = static_cast<std::uint32_t>(
                    base + static_cast<std::uintptr_t>(addend));
                std::memcpy(bytes + relocation.offset, &address, 4);
            }
            continue;
        }
        if (relocation.type != codegen::kCoffRelRel32) continue;
        std::uintptr_t stub = 0;
        if (target == "_krnl_MMalloc") {
            stub = reinterpret_cast<std::uintptr_t>(&ecxx_jit_malloc);
        } else if (target == "_krnl_MFree") {
            stub = reinterpret_cast<std::uintptr_t>(&ecxx_jit_free);
        } else if (target == "__ecxx_help_0x18") {
            // C93-1：LinkImage 方法码把 `_krnl_MMalloc` 写成 help 符号；
            // JIT 复用同一 malloc 替身，才能执行 LinkImage 文本所有权路径。
            stub = reinterpret_cast<std::uintptr_t>(&ecxx_jit_malloc);
        } else if (target == "__ecxx_help_0x20") {
            stub = reinterpret_cast<std::uintptr_t>(&ecxx_jit_free);
        } else {
            continue;
        }
        const std::int32_t displacement = static_cast<std::int32_t>(
            stub - (base + relocation.offset + 4));
        std::memcpy(bytes + relocation.offset, &displacement, 4);
    }
    FlushInstructionCache(GetCurrentProcess(), out.code, size);
    return {};
}
}  // namespace

namespace {
struct R14VTableSlots {
    std::uint32_t slot0 = 0;
    std::uint32_t slot1 = 0;
};
}  // namespace

namespace {
common::Result<R14VTableSlots> r14_vtable_slots(const ParsedCoff& coff,
                                                const R13VTableInfo& info) {
    R14VTableSlots slots;
    if (!read_u32_at(std::span<const std::uint8_t>(info.vtable->data),
                     info.vtable_offset, slots.slot0) ||
        !read_u32_at(std::span<const std::uint8_t>(info.vtable->data),
                     info.vtable_offset + 4, slots.slot1)) {
        return common::Status::failure("r14_slot_ext: vtable 槽读取越界");
    }
    if (slots.slot0 == 0) {
        return common::Status::failure(
            "r14_slot_ext: slot0 为 0（销毁 wrapper 未生成）");
    }
    if (slots.slot1 == 0) {
        return common::Status::failure(
            "r14_slot_ext: slot1 为 0（克隆 helper 未生成）");
    }
    return slots;
}
}  // namespace

// 对象块布局与 ClassLayout 一致：+0 vtable、+4 n、+8 t。
namespace {
struct R14ProbeObject {
    std::uint32_t vtable = 0;
    std::int32_t number = 0;
    char* text = nullptr;
};
}  // namespace

namespace {
R14ProbeObject* r14_make_object(const char* text) {
    auto* object = static_cast<R14ProbeObject*>(
        std::calloc(1, sizeof(R14ProbeObject)));
    if (object == nullptr) return nullptr;
    object->vtable = 0x5A5A5A5Au;  // 外部调用不读 +0；仅验证克隆保留
    object->number = 7;
    if (text != nullptr) {
        const std::size_t length = std::strlen(text);
        object->text = static_cast<char*>(ecxx_jit_malloc(
            static_cast<std::uint32_t>(length + 1)));
        if (object->text == nullptr) {
            std::free(object);
            return nullptr;
        }
        std::memcpy(object->text, text, length + 1);
    }
    return object;
}
}  // namespace

// slot0 外部调用（ECL ABI）：调用方 `push obj; call [[obj]+0]`，wrapper 不
// 弹对象；随后调用方 `push obj; call _krnl_MFree`。这里用
// ecxx_jit_invoke1 复刻 `push obj; call`，对象块由测试用 free 释放。
Status test_r14_slot_ext_destroy() {
    auto generated = r14_generate_class_object(true, true);
    if (!generated.ok()) {
        return fail("r14_slot_ext_destroy: generate: " +
                    generated.status().message());
    }
    auto parsed = parse_coff_object(generated.value().object);
    if (!parsed.ok()) return parsed.status();
    const ParsedCoff& coff = parsed.value();
    auto located = r13_locate_vtable(coff, kR13Class);
    if (!located.ok()) return fail(located.status().message());
    auto slots = r14_vtable_slots(coff, located.value());
    if (!slots.ok()) return fail(slots.status().message());
    R14JitCode memory;
    if (auto status =
            r14_prepare_ecode(coff, *located.value().ecode, memory);
        !status.ok()) {
        return status;
    }
    R14ProbeObject* object = r14_make_object("hi");
    if (object == nullptr) return fail("r14_slot_ext_destroy: 对象分配失败");
    char* const text = object->text;
    const std::int32_t frees_before = g_w17_free_count;
    g_w17_last_free_pointer = nullptr;
    const void* slot0 = reinterpret_cast<const void*>(
        reinterpret_cast<std::uintptr_t>(memory.code) + slots.value().slot0);
    ecxx_jit_invoke1(const_cast<void*>(slot0),
                     static_cast<int>(reinterpret_cast<std::intptr_t>(
                         object)));
    if (object->number != kR14DtorMarker) {
        const std::string message =
            "r14_slot_ext_destroy: _销毁 未被调用（n=" +
            std::to_string(object->number) + "）";
        std::free(object);
        return fail(message);
    }
    if (g_w17_free_count - frees_before != 1 ||
        g_w17_last_free_pointer != text) {
        std::free(object);
        return fail("r14_slot_ext_destroy: 文本成员旧串未释放 (frees=" +
                    std::to_string(g_w17_free_count - frees_before) + ")");
    }
    // 对象块本身仍由调用方释放；slot0 wrapper 不得弹栈/释放对象。
    std::free(object);
    return {};
}

// slot1 外部克隆（ECL ABI）：EAX=源对象，`call [[obj]+4]`，EAX=新块；
// 新块 +0 与源一致、文本成员深拷贝（改克隆不影响源）、新块可独立销毁。
Status test_r14_slot_ext_clone() {
    auto generated = r14_generate_class_object(true, true);
    if (!generated.ok()) {
        return fail("r14_slot_ext_clone: generate: " +
                    generated.status().message());
    }
    auto parsed = parse_coff_object(generated.value().object);
    if (!parsed.ok()) return parsed.status();
    const ParsedCoff& coff = parsed.value();
    auto located = r13_locate_vtable(coff, kR13Class);
    if (!located.ok()) return fail(located.status().message());
    auto slots = r14_vtable_slots(coff, located.value());
    if (!slots.ok()) return fail(slots.status().message());
    R14JitCode memory;
    if (auto status =
            r14_prepare_ecode(coff, *located.value().ecode, memory);
        !status.ok()) {
        return status;
    }
    R14ProbeObject* source = r14_make_object("hi");
    if (source == nullptr) return fail("r14_slot_ext_clone: 对象分配失败");
    const void* slot1 = reinterpret_cast<const void*>(
        reinterpret_cast<std::uintptr_t>(memory.code) + slots.value().slot1);
    auto* clone = static_cast<R14ProbeObject*>(ecxx_jit_invoke_eax(
        const_cast<void*>(slot1), source));
    if (clone == nullptr) {
        std::free(source);
        return fail("r14_slot_ext_clone: slot1 未返回新块");
    }
    if (clone == source) {
        std::free(source);
        return fail("r14_slot_ext_clone: slot1 返回了源对象");
    }
    if (clone->vtable != source->vtable) {
        std::free(clone);
        std::free(source);
        return fail("r14_slot_ext_clone: 克隆 +0 与源不一致");
    }
    if (clone->number != source->number) {
        std::free(clone);
        std::free(source);
        return fail("r14_slot_ext_clone: 标量成员未复制");
    }
    if (clone->text == nullptr || clone->text == source->text ||
        std::strcmp(clone->text, "hi") != 0) {
        std::free(clone);
        std::free(source);
        return fail("r14_slot_ext_clone: 文本成员未深拷贝");
    }
    clone->text[0] = 'H';
    if (std::strcmp(source->text, "hi") != 0) {
        std::free(clone);
        std::free(source);
        return fail("r14_slot_ext_clone: 修改克隆影响了源对象");
    }
    const void* slot0 = reinterpret_cast<const void*>(
        reinterpret_cast<std::uintptr_t>(memory.code) + slots.value().slot0);
    // 销毁会清空对象里的文本槽，释放指针需先快照。
    char* const clone_text = clone->text;
    const std::int32_t frees_before = g_w17_free_count;
    g_w17_last_free_pointer = nullptr;
    ecxx_jit_invoke1(const_cast<void*>(slot0),
                     static_cast<int>(reinterpret_cast<std::intptr_t>(clone)));
    // R14-9：先把诊断值取出来再 free；原实现 free(clone) 后还在 fail
    // 消息里读 clone->number，是 use-after-free（-O3 下 GCC 直接告警）。
    const std::int32_t clone_number_after_dtor = clone->number;
    const std::int32_t clone_frees_after_dtor = g_w17_free_count - frees_before;
    if (clone_number_after_dtor != kR14DtorMarker ||
        clone_frees_after_dtor != 1 ||
        g_w17_last_free_pointer != static_cast<void*>(clone_text)) {
        std::free(clone);
        std::free(source);
        return fail("r14_slot_ext_clone: 克隆块不能独立销毁 (n=" +
                    std::to_string(clone_number_after_dtor) + " frees=" +
                    std::to_string(clone_frees_after_dtor) + ")");
    }
    std::free(clone);
    if (source->number != 7 || std::strcmp(source->text, "hi") != 0) {
        std::free(source);
        return fail("r14_slot_ext_clone: 克隆销毁影响了源对象");
    }
    char* const source_text = source->text;
    g_w17_last_free_pointer = nullptr;
    const std::int32_t source_frees = g_w17_free_count;
    ecxx_jit_invoke1(const_cast<void*>(slot0),
                     static_cast<int>(reinterpret_cast<std::intptr_t>(source)));
    if (source->number != kR14DtorMarker ||
        g_w17_free_count - source_frees != 1 ||
        g_w17_last_free_pointer != static_cast<void*>(source_text)) {
        std::free(source);
        return fail("r14_slot_ext_clone: 源对象销毁路径异常");
    }
    std::free(source);
    return {};
}

// slot0 无 `_销毁`/无拥有字段：共享裸 `ret`；外部调用不崩溃、不释放字段。
Status test_r14_slot_ext_bare_ret() {
    auto generated = r14_generate_class_object(false, false);
    if (!generated.ok()) {
        return fail("r14_slot_ext_bare_ret: generate: " +
                    generated.status().message());
    }
    auto parsed = parse_coff_object(generated.value().object);
    if (!parsed.ok()) return parsed.status();
    const ParsedCoff& coff = parsed.value();
    auto located = r13_locate_vtable(coff, kR13Class);
    if (!located.ok()) return fail(located.status().message());
    auto slots = r14_vtable_slots(coff, located.value());
    if (!slots.ok()) return fail(slots.status().message());
    if (slots.value().slot0 >= located.value().ecode->data.size() ||
        located.value().ecode->data[slots.value().slot0] != 0xC3) {
        return fail("r14_slot_ext_bare_ret: slot0 不是裸 ret");
    }
    R14JitCode memory;
    if (auto status =
            r14_prepare_ecode(coff, *located.value().ecode, memory);
        !status.ok()) {
        return status;
    }
    R14ProbeObject* object = r14_make_object(nullptr);
    if (object == nullptr) {
        return fail("r14_slot_ext_bare_ret: 对象分配失败");
    }
    const std::int32_t frees_before = g_w17_free_count;
    const void* slot0 = reinterpret_cast<const void*>(
        reinterpret_cast<std::uintptr_t>(memory.code) + slots.value().slot0);
    ecxx_jit_invoke1(const_cast<void*>(slot0),
                     static_cast<int>(reinterpret_cast<std::intptr_t>(
                         object)));
    if (g_w17_free_count != frees_before || object->number != 7) {
        std::free(object);
        return fail("r14_slot_ext_bare_ret: 裸 ret 仍触碰了对象/堆");
    }
    std::free(object);
    return {};
}

// ---------- C92-0：vtable/COM stdcall thunk 的文本形参所有权 ----------
//
// 与 C91-1 的 `&方法` SubPtr thunk 同一缺陷：COM/vtable 外部调用者传文本
// 4B 指针值；类方法内部接收“调用方槽地址”，赋值形参时会释放槽内旧值。
// thunk 必须先把外部 char* 复制成自有堆块（NULL → econst 空串）再入槽，
// 方法返回后按槽当前值 MFree；外部指针永不释放。证据：
// docs/reference/b91-subptr-text-ownership.md §2.1/§5（ECL 黄金行为）。
namespace {
constexpr std::uint32_t kC92Class = 0x49C92001u;
constexpr std::uint32_t kC92FieldN = 0x03C92001u;
constexpr std::uint32_t kC92Local = 0x25C92001u;
constexpr std::uint32_t kC92Ctor = 0x04C92001u;
constexpr std::uint32_t kC92Dtor = 0x04C92002u;
constexpr std::uint32_t kC92Copy = 0x04C92003u;
constexpr std::uint32_t kC92Get = 0x04C92004u;
constexpr std::uint32_t kC92Startup = 0x04C92005u;
constexpr std::uint32_t kC92ParamA = 0x25C92011u;
constexpr std::uint32_t kC92ParamB = 0x25C92012u;
constexpr std::uint32_t kC92GlobalA = 0x25C92021u;
constexpr std::uint32_t kC92GlobalB = 0x25C92022u;
constexpr std::uint32_t kC92Text = 0x80000004u;
constexpr std::uint32_t kC92Int = 0x80000301u;

common::Result<codegen::ProgramObject> c92_generate_class_object() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    // 0：类成员 n；1：启动局部类对象；2/3：启动实参文本局部；
    // 4/5：类方法 `覆盖` 的文本形参 a/b。
    program.vars.push_back(w17_var_decl(builder, kC92FieldN, kC92Int, "n"));
    program.vars.push_back(w17_var_decl(builder, kC92Local, kC92Class, "c"));
    program.vars.push_back(w17_var_decl(builder, kC92GlobalA, kC92Text, "ga"));
    program.vars.push_back(w17_var_decl(builder, kC92GlobalB, kC92Text, "gb"));
    program.vars.push_back(
        w50_param(builder, kC92ParamA, kC92Text, "a"));
    program.vars.push_back(
        w50_param(builder, kC92ParamB, kC92Text, "b"));

    ast::Assembly klass;
    klass.name = builder.intern("回调类");
    klass.tag = kC92Class;
    klass.members = ast::Range{0, 1};
    program.assemblies.push_back(klass);

    // 启动方法：`c.覆盖(ga, gb)` + `c.取n()`，使两个类方法可达并占槽。
    const ast::ExprId receiver = w17_variable(builder, kC92Local);
    ast::Method startup;
    startup.name = builder.intern("_启动子程序");
    startup.tag = kC92Startup;
    startup.locals = ast::Range{1, 3};
    startup.body = w17_block(
        builder,
        {w50_user_call_stmt(builder, kC92Copy, receiver,
                            {w17_variable(builder, kC92GlobalA),
                             w17_variable(builder, kC92GlobalB)}),
         w50_user_call_stmt(builder, kC92Get, receiver, {}),
         w17_return(builder, w17_int_literal(builder, 0))});
    program.methods.push_back(startup);

    ast::Method ctor;
    ctor.name = builder.intern("_初始化");
    ctor.tag = kC92Ctor;
    ctor.owner = kC92Class;
    ctor.body = w17_block(builder, {});
    program.methods.push_back(ctor);

    ast::Method dtor;
    dtor.name = builder.intern("_销毁");
    dtor.tag = kC92Dtor;
    dtor.owner = kC92Class;
    dtor.body = w17_block(
        builder, {w17_assign(builder, w17_variable(builder, kC92FieldN),
                             w17_int_literal(builder, 777))});
    program.methods.push_back(dtor);

    // `a ＝ b`：值语义先深拷贝 b，再释放槽 a 的旧值。修复前旧值就是外部
    // char*，方法体会释放调用方内存（UAF）。
    ast::Method copy;
    copy.name = builder.intern("覆盖");
    copy.tag = kC92Copy;
    copy.owner = kC92Class;
    copy.params = ast::Range{4, 2};
    copy.body = w17_block(
        builder, {w17_assign(builder, w17_variable(builder, kC92ParamA),
                             w17_variable(builder, kC92ParamB))});
    program.methods.push_back(copy);

    ast::Method get;
    get.name = builder.intern("取n");
    get.tag = kC92Get;
    get.owner = kC92Class;
    get.ret_type = kC92Int;
    get.body =
        w17_block(builder, {w17_return(builder, w17_int_literal(builder, 7))});
    program.methods.push_back(get);

    codegen::ProgramObjectOptions options;
    options.startup_tag = kC92Startup;
    return codegen::generate_program_object(program, options);
}
}  // namespace

Status test_vtable_stdcall_thunk_text_copy() {
    auto generated = c92_generate_class_object();
    if (!generated.ok()) {
        return fail("vtable_stdcall_thunk_text_copy: generate: " +
                    generated.status().message());
    }
    const codegen::ProgramObject& object = generated.value();
    auto parsed = parse_coff_object(object.object);
    if (!parsed.ok()) return parsed.status();
    const ParsedCoff& coff = parsed.value();
    auto located = r13_locate_vtable(coff, kC92Class);
    if (!located.ok()) {
        return fail("vtable_stdcall_thunk_text_copy: " +
                    located.status().message());
    }
    const R13VTableInfo& info = located.value();
    std::uint32_t slot0 = 0;
    std::uint32_t slot1 = 0;
    std::uint32_t copy_slot = 0;
    std::uint32_t get_slot = 0;
    if (!read_u32_at(std::span<const std::uint8_t>(info.vtable->data),
                     info.vtable_offset, slot0) ||
        !read_u32_at(std::span<const std::uint8_t>(info.vtable->data),
                     info.vtable_offset + 4, slot1) ||
        !read_u32_at(std::span<const std::uint8_t>(info.vtable->data),
                     info.vtable_offset + 8, copy_slot) ||
        !read_u32_at(std::span<const std::uint8_t>(info.vtable->data),
                     info.vtable_offset + 12, get_slot)) {
        return fail("vtable_stdcall_thunk_text_copy: vtable 槽读取越界");
    }
    // 槽序/裁剪/隐藏 self 偏移不变：slot0/1 仍是 wrapper/clone。
    if (slot0 == 0 || slot1 == 0 || copy_slot == 0 || get_slot == 0) {
        return fail("vtable_stdcall_thunk_text_copy: vtable 槽为 0");
    }
    if (copy_slot >= info.ecode->data.size() ||
        get_slot >= info.ecode->data.size()) {
        return fail("vtable_stdcall_thunk_text_copy: thunk 偏移越界");
    }
    const std::uint8_t* code = info.ecode->data.data();
    if (code[slot0] != 0x53 /* push ebx */ ||
        code[slot1] != 0x56 /* push esi */) {
        return fail("vtable_stdcall_thunk_text_copy: slot0/1 wrapper 形状变化");
    }
    // 两个槽都必须是 stdcall thunk（已登记 subptr_thunks），不是裸方法。
    const codegen::ProgramMethodInfo* copy_thunk = nullptr;
    const codegen::ProgramMethodInfo* get_thunk = nullptr;
    for (const codegen::ProgramMethodInfo& thunk : object.subptr_thunks) {
        if (thunk.tag == kC92Copy) copy_thunk = &thunk;
        if (thunk.tag == kC92Get) get_thunk = &thunk;
    }
    if (copy_thunk == nullptr || get_thunk == nullptr) {
        return fail("vtable_stdcall_thunk_text_copy: 缺少 vtable stdcall thunk");
    }
    if (copy_thunk->offset != copy_slot || get_thunk->offset != get_slot) {
        return fail("vtable_stdcall_thunk_text_copy: 槽值未指向 thunk");
    }
    const auto thunk_has = [&](const codegen::ProgramMethodInfo& thunk,
                               const std::vector<std::uint8_t>& marker) {
        const auto begin = info.ecode->data.begin() + thunk.offset;
        const auto end = begin + thunk.size;
        return std::search(begin, end, marker.begin(), marker.end()) != end;
    };
    // 文本复制：mov eax,[esp+4]（外部 self 之后第一形参）; call helper;
    // mov [esp+12],eax（槽 = 副本）; lea eax,[esp+12]; mov [esp+4],eax。
    if (!thunk_has(*copy_thunk, {0x8B, 0x44, 0x24, 0x04, 0xE8})) {
        return fail(
            "vtable_stdcall_thunk_text_copy: 缺少形参 a 的复制 helper 调用");
    }
    if (!thunk_has(*copy_thunk, {0x8B, 0x44, 0x24, 0x08, 0xE8})) {
        return fail(
            "vtable_stdcall_thunk_text_copy: 缺少形参 b 的复制 helper 调用");
    }
    if (!thunk_has(*copy_thunk, {0x89, 0x44, 0x24, 0x0C, 0x8D, 0x44, 0x24,
                                 0x0C, 0x89, 0x44, 0x24, 0x04})) {
        return fail("vtable_stdcall_thunk_text_copy: 缺少形参 a 槽地址桥接");
    }
    if (!thunk_has(*copy_thunk, {0x89, 0x44, 0x24, 0x10, 0x8D, 0x44, 0x24,
                                 0x10, 0x89, 0x44, 0x24, 0x08})) {
        return fail("vtable_stdcall_thunk_text_copy: 缺少形参 b 槽地址桥接");
    }
    // 调用后按槽当前值释放：槽基址 = ebp-(8 已压 + 8 文本槽) = ebp-16，
    // 逐项 mov eax,[ebp-16/ebp-12]; push eax; call _krnl_MFree; add esp,4。
    if (!thunk_has(*copy_thunk, {0x8B, 0x45, 0xF0, 0x50, 0xE8})) {
        return fail(
            "vtable_stdcall_thunk_text_copy: 缺少形参 a 槽当前值释放");
    }
    if (!thunk_has(*copy_thunk, {0x8B, 0x45, 0xF4, 0x50, 0xE8})) {
        return fail(
            "vtable_stdcall_thunk_text_copy: 缺少形参 b 槽当前值释放");
    }
    // 外部 stdcall 帧不变：2 形参 + hidden self = 12B → ret 12。
    if (!thunk_has(*copy_thunk, {0xC2, 0x0C, 0x00})) {
        return fail("vtable_stdcall_thunk_text_copy: ret N 不是 12");
    }
    // 无文本形参的 vtable thunk 字节不变：只有 self 4B → ret 4，且无
    // _krnl_MFree/复制 helper 调用。
    if (!thunk_has(*get_thunk, {0xC2, 0x04, 0x00})) {
        return fail("vtable_stdcall_thunk_text_copy: 无文本 thunk ret N 不是 4");
    }
    if (thunk_has(*get_thunk, {0x8B, 0x44, 0x24, 0x04, 0xE8})) {
        return fail(
            "vtable_stdcall_thunk_text_copy: 无文本 thunk 出现复制 helper");
    }
    const auto count_reloc = [&](std::string_view symbol,
                                 const codegen::ProgramMethodInfo& thunk) {
        return r13_count_section_relocation(
            coff, *info.ecode, symbol, thunk.offset,
            thunk.offset + thunk.size);
    };
    if (count_reloc("_krnl_MFree", *copy_thunk) != 2) {
        return fail("vtable_stdcall_thunk_text_copy: MFree 重定位数不是 2");
    }
    if (count_reloc("_krnl_MFree", *get_thunk) != 0) {
        return fail("vtable_stdcall_thunk_text_copy: 无文本 thunk 出现 MFree");
    }
    if (count_reloc("_krnl_MMalloc", *copy_thunk) != 0 ||
        count_reloc("_krnl_MMalloc", *get_thunk) != 0) {
        return fail("vtable_stdcall_thunk_text_copy: thunk 内不应直接 MMalloc");
    }
    // 复制 helper（含 MMalloc 与 NULL→econst）必须在 thunk 之前发射一次。
    bool helper_malloc = false;
    bool helper_empty_text = false;
    for (const ParsedCoffRelocation& relocation : info.ecode->relocations) {
        if (relocation.offset >= copy_thunk->offset) continue;
        const std::string target = relocation_target_name(coff, relocation);
        if (target == "_krnl_MMalloc") helper_malloc = true;
        if (target == "__ecxx_subptr_empty_text" &&
            relocation.type == codegen::kCoffRelDir32) {
            helper_empty_text = true;
        }
    }
    if (!helper_malloc || !helper_empty_text) {
        return fail(
            "vtable_stdcall_thunk_text_copy: 缺少复制 helper（MMalloc/econst）");
    }
    // W9：NULL 分支在压 callee-saved 之前跳转，必须 `mov eax,econst; ret`
    // 直接返回；修复前会落到非 NULL 路径的 pop edi/esi/ebx 序列 → 多弹
    // 12B。helper 位于 thunk 之前：寻找 `B8 <imm32> C3 5F 5E 5B C3`。
    {
        const auto& bytes = info.ecode->data;
        bool null_returns = false;
        for (std::size_t i = 0; i + 10 <= copy_thunk->offset; ++i) {
            if (bytes[i] != 0xB8 || bytes[i + 5] != 0xC3) continue;
            if (bytes[i + 6] == 0x5F && bytes[i + 7] == 0x5E &&
                bytes[i + 8] == 0x5B && bytes[i + 9] == 0xC3) {
                null_returns = true;
                break;
            }
        }
        if (!null_returns) {
            return fail(
                "vtable_stdcall_thunk_text_copy: 复制 helper NULL 分支未独立"
                "返回（栈失衡）");
        }
    }

    // 运行级探针：外部 stdcall 调用 slot2，传两个外部缓冲；修复前方法会
    // 释放外部 a（free 计数=1 且最后释放指针=外部 a）；修复后 thunk 副本
    // 承担全部释放（free 计数=3，外部指针未被释放）。
    R14JitCode memory;
    if (auto status = r14_prepare_ecode(coff, *info.ecode, memory);
        !status.ok()) {
        return fail("vtable_stdcall_thunk_text_copy: " +
                    status.message());
    }
    char* external_a = static_cast<char*>(ecxx_jit_malloc(5));
    char* external_b = static_cast<char*>(ecxx_jit_malloc(5));
    if (external_a == nullptr || external_b == nullptr) {
        std::free(external_a);
        std::free(external_b);
        return fail("vtable_stdcall_thunk_text_copy: 外部缓冲分配失败");
    }
    std::memcpy(external_a, "AAAA", 5);
    std::memcpy(external_b, "BBBB", 5);
    const std::int32_t frees_before = g_w17_free_count;
    g_w17_last_free_pointer = nullptr;
    void* const entry = static_cast<std::uint8_t*>(memory.code) + copy_slot;
    ecxx_jit_invoke3i(
        entry, 0x1234, static_cast<int>(reinterpret_cast<std::intptr_t>(
                           external_a)),
        static_cast<int>(reinterpret_cast<std::intptr_t>(external_b)));
    const std::int32_t freed = g_w17_free_count - frees_before;
    const bool external_a_intact = std::strcmp(external_a, "AAAA") == 0;
    const bool external_b_intact = std::strcmp(external_b, "BBBB") == 0;
    const bool freed_external =
        g_w17_last_free_pointer == external_a ||
        g_w17_last_free_pointer == external_b;
    std::free(external_a);
    std::free(external_b);
    if (freed != 3 || freed_external || !external_a_intact ||
        !external_b_intact) {
        return fail(
            "vtable_stdcall_thunk_text_copy: 文本形参所有权不符（free=" +
            std::to_string(freed) + "，外部 a/b 完好=" +
            (external_a_intact ? "y" : "n") + "/" +
            (external_b_intact ? "y" : "n") + "，释放了外部指针=" +
            (freed_external ? "y" : "n") + "；期望 free=3 且外部指针不释放）");
    }
    return {};
}

// ---------- C93-1：LinkImage/EPK vtable 槽的文本形参适配 thunk ----------
//
// COFF vtable 槽（C92-0）已把外部 char* 复制成自有堆块并在调用后 MFree。
// LinkImage/EPK 原先直接用裸方法偏移：外部 4B 文本指针被当作“槽地址”
// 传递，方法体赋值时会释放调用方内存（b91 §3.2 UAF）。本用例验证：
//   * 含文本形参的槽指向适配 thunk（复制 → 调用 → 按槽 MFree → ret N），
//     thunk 保存 ebx（LinkImage 方法会破坏它）；
//   * 无文本形参的槽仍是裸方法偏移（字节不变）。
namespace {
constexpr std::uint32_t kC93Class = 0x49C93001u;
constexpr std::uint32_t kC93FieldN = 0x03C93001u;
constexpr std::uint32_t kC93Local = 0x25C93001u;
constexpr std::uint32_t kC93Ctor = 0x04C93001u;
constexpr std::uint32_t kC93Dtor = 0x04C93002u;
constexpr std::uint32_t kC93Copy = 0x04C93003u;
constexpr std::uint32_t kC93Get = 0x04C93004u;
constexpr std::uint32_t kC93Startup = 0x04C93005u;
constexpr std::uint32_t kC93ParamA = 0x25C93011u;
constexpr std::uint32_t kC93ParamB = 0x25C93012u;
constexpr std::uint32_t kC93GlobalA = 0x25C93021u;
constexpr std::uint32_t kC93GlobalB = 0x25C93022u;
constexpr std::uint32_t kC93Text = 0x80000004u;
constexpr std::uint32_t kC93Int = 0x80000301u;

common::Result<codegen::ProgramObject> c93_generate_link_image_class_object(
    ast::Program& program) {
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, kC93FieldN, kC93Int, "n"));
    program.vars.push_back(w17_var_decl(builder, kC93Local, kC93Class, "c"));
    program.vars.push_back(w17_var_decl(builder, kC93GlobalA, kC93Text, "ga"));
    program.vars.push_back(w17_var_decl(builder, kC93GlobalB, kC93Text, "gb"));
    program.vars.push_back(w50_param(builder, kC93ParamA, kC93Text, "a"));
    program.vars.push_back(w50_param(builder, kC93ParamB, kC93Text, "b"));

    ast::Assembly klass;
    klass.name = builder.intern("回调类");
    klass.tag = kC93Class;
    klass.members = ast::Range{0, 1};
    program.assemblies.push_back(klass);

    const ast::ExprId receiver = w17_variable(builder, kC93Local);
    ast::Method startup;
    startup.name = builder.intern("_启动子程序");
    startup.tag = kC93Startup;
    startup.locals = ast::Range{1, 3};
    startup.body = w17_block(
        builder,
        {w50_user_call_stmt(builder, kC93Copy, receiver,
                            {w17_variable(builder, kC93GlobalA),
                             w17_variable(builder, kC93GlobalB)}),
         w50_user_call_stmt(builder, kC93Get, receiver, {}),
         w17_return(builder, w17_int_literal(builder, 0))});
    program.methods.push_back(startup);

    ast::Method ctor;
    ctor.name = builder.intern("_初始化");
    ctor.tag = kC93Ctor;
    ctor.owner = kC93Class;
    ctor.body = w17_block(builder, {});
    program.methods.push_back(ctor);

    ast::Method dtor;
    dtor.name = builder.intern("_销毁");
    dtor.tag = kC93Dtor;
    dtor.owner = kC93Class;
    dtor.body = w17_block(
        builder, {w17_assign(builder, w17_variable(builder, kC93FieldN),
                             w17_int_literal(builder, 777))});
    program.methods.push_back(dtor);

    ast::Method copy;
    copy.name = builder.intern("覆盖");
    copy.tag = kC93Copy;
    copy.owner = kC93Class;
    copy.params = ast::Range{4, 2};
    copy.body = w17_block(
        builder, {w17_assign(builder, w17_variable(builder, kC93ParamA),
                             w17_variable(builder, kC93ParamB))});
    program.methods.push_back(copy);

    ast::Method get;
    get.name = builder.intern("取n");
    get.tag = kC93Get;
    get.owner = kC93Class;
    get.ret_type = kC93Int;
    get.body =
        w17_block(builder, {w17_return(builder, w17_int_literal(builder, 7))});
    program.methods.push_back(get);

    codegen::ProgramObjectOptions options;
    options.startup_tag = kC93Startup;
    // LinkImage/EPK 通路：kLinkImage ABI + LinkImage 视图导出。
    options.export_link_image_data = true;
    options.link_image_module = true;
    return codegen::generate_program_object(program, options);
}
}  // namespace

Status test_vtable_link_image_text_thunk() {
    ast::Program program;
    auto generated = c93_generate_link_image_class_object(program);
    if (!generated.ok()) {
        return fail("vtable_link_image_text_thunk: generate: " +
                    generated.status().message());
    }
    const codegen::ProgramObject& object = generated.value();
    const codegen::ProgramMethodInfo* copy_thunk = nullptr;
    for (const codegen::ProgramMethodInfo& thunk : object.subptr_thunks) {
        if (thunk.tag == kC93Copy) copy_thunk = &thunk;
        if (thunk.tag == kC93Get) {
            return fail(
                "vtable_link_image_text_thunk: 无文本方法不应生成 thunk");
        }
    }
    if (copy_thunk == nullptr) {
        return fail(
            "vtable_link_image_text_thunk: 含文本形参的槽未生成适配 thunk");
    }
    std::uint32_t getter_offset = 0xFFFFFFFFu;
    for (const codegen::ProgramMethodInfo& method : object.methods) {
        if (method.tag == kC93Get) getter_offset = method.offset;
    }
    if (getter_offset == 0xFFFFFFFFu) {
        return fail("vtable_link_image_text_thunk: `取n` 未发射");
    }
    std::uint32_t base = 0xFFFFFFFFu;
    for (const codegen::ProgramConstantFixup& fixup : object.const_fixups) {
        if (fixup.kind == 3 && fixup.offset < base) base = fixup.offset;
    }
    if (base == 0xFFFFFFFFu) {
        return fail("vtable_link_image_text_thunk: 缺少 vtable const kind3");
    }
    const auto const_u32 = [&](std::uint32_t offset) {
        std::uint32_t value = 0;
        for (int i = 3; i >= 0; --i) {
            value = (value << 8) |
                    object.const_data[offset + static_cast<std::size_t>(i)];
        }
        return value;
    };
    const std::uint32_t slot0 = const_u32(base);
    const std::uint32_t slot1 = const_u32(base + 4);
    const std::uint32_t slot2 = const_u32(base + 8);   // 覆盖(a,b:文本)
    const std::uint32_t slot3 = const_u32(base + 12);  // 取n()
    if (slot0 == 0 || slot1 == 0) {
        return fail("vtable_link_image_text_thunk: slot0/1 wrapper 为 0");
    }
    if (slot2 != copy_thunk->offset) {
        return fail("vtable_link_image_text_thunk: 文本槽未指向 thunk（槽=" +
                    std::to_string(slot2) + " thunk=" +
                    std::to_string(copy_thunk->offset) + "）");
    }
    if (slot3 != getter_offset) {
        return fail("vtable_link_image_text_thunk: 无文本槽不是裸方法偏移（槽=" +
                    std::to_string(slot3) + " 方法=" +
                    std::to_string(getter_offset) + "）");
    }

    // LinkImage 映像：4 个非 0 槽（slot0/1 + 覆盖 + 取n）都是 kind3；文本
    // 复制 helper 的 MMalloc/MFree 走 help 向量、空串常量走 const kind1，
    // 不能留下未解析符号。
    auto image = codegen::emit_link_image(program, object);
    if (!image.ok()) {
        return fail("vtable_link_image_text_thunk: emit_link_image: " +
                    image.status().message());
    }
    const codegen::LinkImageSummary& summary = image.value().summary;
    if (!summary.unresolved_symbols.empty()) {
        return fail("vtable_link_image_text_thunk: LinkImage 未解析符号 " +
                    summary.unresolved_symbols.front());
    }
    if (summary.const_fixups.size() != 4) {
        return fail(
            "vtable_link_image_text_thunk: const kind3 槽数 " +
            std::to_string(summary.const_fixups.size()) + " != 4");
    }
    std::uint32_t image_base = 0xFFFFFFFFu;
    for (const codegen::LinkImageFixup& fixup : summary.const_fixups) {
        if (fixup.kind != 3) {
            return fail(
                "vtable_link_image_text_thunk: vtable 槽 kind 不是 3");
        }
        if (fixup.code_offset < image_base) image_base = fixup.code_offset;
    }
    const codegen::LinkImageRecordInfo* const_record = nullptr;
    for (const codegen::LinkImageRecordInfo& record : summary.records) {
        if (record.name == "const") const_record = &record;
    }
    if (const_record == nullptr) {
        return fail("vtable_link_image_text_thunk: LinkImage 缺少 const 记录");
    }
    const auto image_const_u32 = [&](std::uint32_t offset) {
        std::uint32_t value = 0;
        for (int i = 3; i >= 0; --i) {
            value = (value << 8) |
                    image.value()
                        .bytes[const_record->data_offset + offset +
                               static_cast<std::size_t>(i)];
        }
        return value;
    };
    if (image_const_u32(image_base + 8) != copy_thunk->offset) {
        return fail(
            "vtable_link_image_text_thunk: LinkImage 文本槽未指向 thunk");
    }
    if (image_const_u32(image_base + 12) != getter_offset) {
        return fail(
            "vtable_link_image_text_thunk: LinkImage 无文本槽不是裸方法");
    }

    auto parsed = parse_coff_object(object.object);
    if (!parsed.ok()) return parsed.status();
    const ParsedCoff& coff = parsed.value();
    const std::size_t ecode_symbol = coff_find_symbol(coff, "ecode");
    if (ecode_symbol == static_cast<std::size_t>(-1)) {
        return fail("vtable_link_image_text_thunk: ecode 节符号缺失");
    }
    const ParsedCoffSymbol& ecode_info = coff.symbols[ecode_symbol];
    if (ecode_info.section_number <= 0 ||
        static_cast<std::size_t>(ecode_info.section_number) >
            coff.sections.size()) {
        return fail("vtable_link_image_text_thunk: ecode 节号非法");
    }
    const ParsedCoffSection& ecode =
        coff.sections[static_cast<std::size_t>(ecode_info.section_number - 1)];
    if (copy_thunk->offset + copy_thunk->size > ecode.data.size()) {
        return fail("vtable_link_image_text_thunk: thunk 偏移越界");
    }
    const auto thunk_has =
        [&](const std::vector<std::uint8_t>& marker) {
        const auto begin = ecode.data.begin() + copy_thunk->offset;
        const auto end = begin + copy_thunk->size;
        return std::search(begin, end, marker.begin(), marker.end()) != end;
    };
    // LinkImage thunk 额外保存 ebx（方法内 `mov ebx,<help/cmd>` 不恢复）。
    if (!thunk_has({0x55, 0x8B, 0xEC, 0x56, 0x57, 0x53})) {
        return fail("vtable_link_image_text_thunk: thunk 未保存 ebx");
    }
    // 文本形参复制：外部 [esp+4]/[esp+8] → helper → 槽 [esp+12]/[esp+16]。
    if (!thunk_has({0x8B, 0x44, 0x24, 0x04, 0xE8}) ||
        !thunk_has({0x8B, 0x44, 0x24, 0x08, 0xE8})) {
        return fail("vtable_link_image_text_thunk: 缺少文本复制 helper 调用");
    }
    if (!thunk_has({0x89, 0x44, 0x24, 0x0C, 0x8D, 0x44, 0x24, 0x0C, 0x89,
                    0x44, 0x24, 0x04}) ||
        !thunk_has({0x89, 0x44, 0x24, 0x10, 0x8D, 0x44, 0x24, 0x10, 0x89,
                    0x44, 0x24, 0x08})) {
        return fail("vtable_link_image_text_thunk: 缺少槽地址桥接");
    }
    // 调用后按槽当前值释放：槽基址 = ebp-(12 已压 + 8 文本槽) = ebp-20。
    if (!thunk_has({0x8B, 0x45, 0xEC, 0x50, 0xE8}) ||
        !thunk_has({0x8B, 0x45, 0xF0, 0x50, 0xE8})) {
        return fail("vtable_link_image_text_thunk: 缺少槽当前值 MFree");
    }
    // 尾声：lea esp,[ebp-12]; pop ebx/edi/esi/ebp; ret 12（外部帧）。
    if (!thunk_has({0x8D, 0x65, 0xF4, 0x5B, 0x5F, 0x5E, 0x5D})) {
        return fail("vtable_link_image_text_thunk: 尾声未恢复 ebx/callee-saved");
    }
    if (!thunk_has({0xC2, 0x0C, 0x00})) {
        return fail("vtable_link_image_text_thunk: 外部 ret N 不是 12");
    }
    const auto count_reloc = [&](std::string_view symbol) {
        return r13_count_section_relocation(coff, ecode, symbol,
                                            copy_thunk->offset,
                                            copy_thunk->offset +
                                                copy_thunk->size);
    };
    if (count_reloc("_krnl_MFree") != 2) {
        return fail("vtable_link_image_text_thunk: MFree 重定位数不是 2");
    }
    if (count_reloc("_krnl_MMalloc") != 0) {
        return fail("vtable_link_image_text_thunk: thunk 内不应直接 MMalloc");
    }
    bool helper_malloc = false;
    bool helper_empty_text = false;
    for (const ParsedCoffRelocation& relocation : ecode.relocations) {
        if (relocation.offset >= copy_thunk->offset) continue;
        const std::string target = relocation_target_name(coff, relocation);
        if (target == "_krnl_MMalloc") helper_malloc = true;
        if (target == "__ecxx_subptr_empty_text" &&
            relocation.type == codegen::kCoffRelDir32) {
            helper_empty_text = true;
        }
    }
    if (!helper_malloc || !helper_empty_text) {
        return fail(
            "vtable_link_image_text_thunk: 缺少复制 helper（MMalloc/econst）");
    }
    // W9：NULL 分支必须独立 `mov eax,econst; ret`，不得落入 pop 序列。
    {
        bool null_returns = false;
        for (std::size_t i = 0; i + 10 <= copy_thunk->offset; ++i) {
            if (ecode.data[i] != 0xB8 || ecode.data[i + 5] != 0xC3) continue;
            if (ecode.data[i + 6] == 0x5F && ecode.data[i + 7] == 0x5E &&
                ecode.data[i + 8] == 0x5B &&
                ecode.data[i + 9] == 0xC3) {
                null_returns = true;
                break;
            }
        }
        if (!null_returns) {
            return fail(
                "vtable_link_image_text_thunk: 复制 helper NULL 分支未独立"
                "返回（栈失衡）");
        }
    }

    // 运行级探针（LinkImage ecode JIT）：外部 stdcall 调用槽，传两个外部
    // 缓冲；方法 `a ＝ b` 会释放槽 a 的旧值（= thunk 副本）。修复前旧值
    // 是外部 a；修复后 free 计数=3 且外部指针未被释放。
    R14JitCode memory;
    if (auto status = r14_prepare_ecode(coff, ecode, memory); !status.ok()) {
        return fail("vtable_link_image_text_thunk: " + status.message());
    }
    char* external_a = static_cast<char*>(ecxx_jit_malloc(5));
    char* external_b = static_cast<char*>(ecxx_jit_malloc(5));
    if (external_a == nullptr || external_b == nullptr) {
        std::free(external_a);
        std::free(external_b);
        return fail("vtable_link_image_text_thunk: 外部缓冲分配失败");
    }
    std::memcpy(external_a, "AAAA", 5);
    std::memcpy(external_b, "BBBB", 5);
    const std::int32_t frees_before = g_w17_free_count;
    g_w17_last_free_pointer = nullptr;
    void* const entry =
        static_cast<std::uint8_t*>(memory.code) + copy_thunk->offset;
    ecxx_jit_invoke3i(
        entry, 0x1234,
        static_cast<int>(
            reinterpret_cast<std::intptr_t>(external_a)),
        static_cast<int>(
            reinterpret_cast<std::intptr_t>(external_b)));
    const std::int32_t freed = g_w17_free_count - frees_before;
    const bool external_a_intact = std::strcmp(external_a, "AAAA") == 0;
    const bool external_b_intact = std::strcmp(external_b, "BBBB") == 0;
    const bool freed_external =
        g_w17_last_free_pointer == external_a ||
        g_w17_last_free_pointer == external_b;
    std::free(external_a);
    std::free(external_b);
    if (freed != 3 || freed_external || !external_a_intact ||
        !external_b_intact) {
        return fail(
            "vtable_link_image_text_thunk: 文本形参所有权不符（free=" +
            std::to_string(freed) + "，外部 a/b 完好=" +
            (external_a_intact ? "y" : "n") + "/" +
            (external_b_intact ? "y" : "n") + "，释放了外部指针=" +
            (freed_external ? "y" : "n") + "；期望 free=3 且外部指针不释放）");
    }
    return {};
}

// ---------- C98-1：vtable/COM 槽的字节集形参所有权 ----------
//
// ECL 的 vtable 槽直接指向裸方法，形参是 4B 槽地址；ecxx 为外部 COM/krnl
// 调用者保留“外部 4B 块基址 → 本地槽地址”扩展。修复前 thunk 只把外部
// 指针写进本地槽、不复制也不释放：方法赋值的“释放槽旧值”即 MFree 了
// 外部块（b98-ownership §1c：HeapValidate 1→0，调用方随后读取 = UAF）。
// 修复后与文本形参同构：外部块按 len+8 深拷贝（ref=1 自有块；NULL →
// econst 空字节集块），槽只装自有副本；调用后按槽当前值 MFree 一次，
// 外部原始块永不释放。块布局依据 batch64 §2.6 / b98 §2.1。
namespace {
// C96 的“整 COFF 节 JIT”（含 .data）供 C98 字节集形参用例复用；定义在
// C96 用例之前，C96 用例直接引用同一匿名命名空间实体。
struct C96JitMemory {
    void* text = nullptr;
    std::vector<void*> sections;
    ~C96JitMemory() {
        for (void* pointer : sections) {
            if (pointer != nullptr) VirtualFree(pointer, 0, MEM_RELEASE);
        }
        sections.clear();
        text = nullptr;
    }
};

// 把全部 COFF 节搬入可写内存；DIR32 按符号所属节基址 + 符号值 + addend
// 解析（覆盖 ecode 方法/全局 .data/返回槽 .data），REL32 的 krnln
// MMalloc/MFree/help 复用 w17 JIT 替身。
Status c96_prepare_jit(const ParsedCoff& coff, C96JitMemory& out) {
    const std::size_t count = coff.sections.size();
    out.sections.assign(count, nullptr);
    std::size_t text_index = count;
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t size =
            std::max<std::size_t>(coff.sections[i].data.size(), 16);
        void* memory = VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE,
                                    PAGE_EXECUTE_READWRITE);
        if (memory == nullptr) return fail("c96: VirtualAlloc 失败");
        out.sections[i] = memory;
        if (!coff.sections[i].data.empty()) {
            std::memcpy(memory, coff.sections[i].data.data(),
                        coff.sections[i].data.size());
        }
        if (coff.sections[i].name == ".text") text_index = i;
    }
    if (text_index == count) return fail("c96: 缺少 .text 节");
    auto* text = static_cast<std::uint8_t*>(out.sections[text_index]);
    out.text = text;
    const std::size_t text_size = coff.sections[text_index].data.size();
    const std::uintptr_t text_base =
        reinterpret_cast<std::uintptr_t>(text);
    for (const ParsedCoffRelocation& relocation :
         coff.sections[text_index].relocations) {
        if (static_cast<std::uint64_t>(relocation.offset) + 4 > text_size) {
            return fail("c96: ecode 重定位越界");
        }
        if (relocation.symbol_index >= coff.symbols.size()) {
            return fail("c96: 重定位符号越界");
        }
        const ParsedCoffSymbol& symbol = coff.symbols[relocation.symbol_index];
        std::uint32_t addend = 0;
        std::memcpy(&addend, text + relocation.offset, 4);
        if (relocation.type == codegen::kCoffRelRel32) {
            std::uintptr_t stub = 0;
            if (symbol.name == "_krnl_MMalloc") {
                stub = reinterpret_cast<std::uintptr_t>(&ecxx_jit_malloc);
            } else if (symbol.name == "_krnl_MFree") {
                stub = reinterpret_cast<std::uintptr_t>(&ecxx_jit_free);
            } else if (symbol.name == "__ecxx_help_0x18") {
                stub = reinterpret_cast<std::uintptr_t>(&ecxx_jit_malloc);
            } else if (symbol.name == "__ecxx_help_0x20") {
                stub = reinterpret_cast<std::uintptr_t>(&ecxx_jit_free);
            } else {
                continue;
            }
            const std::int32_t displacement = static_cast<std::int32_t>(
                stub - (text_base + relocation.offset + 4));
            std::memcpy(text + relocation.offset, &displacement, 4);
            continue;
        }
        if (relocation.type != codegen::kCoffRelDir32) continue;
        std::uintptr_t address = 0;
        if (symbol.name == "ecode") {
            address = text_base + static_cast<std::uintptr_t>(addend);
        } else if (symbol.section_number > 0 &&
                   static_cast<std::size_t>(symbol.section_number) <= count) {
            auto* base = static_cast<std::uint8_t*>(
                out.sections[static_cast<std::size_t>(
                    symbol.section_number - 1)]);
            address = reinterpret_cast<std::uintptr_t>(base) +
                      static_cast<std::uintptr_t>(symbol.value) +
                      static_cast<std::uintptr_t>(addend);
        } else {
            continue;
        }
        const std::uint32_t value = static_cast<std::uint32_t>(address);
        std::memcpy(text + relocation.offset, &value, 4);
    }
    FlushInstructionCache(GetCurrentProcess(), out.text, text_size);
    return {};
}

std::uint8_t* c96_symbol_address(const ParsedCoff& coff,
                                 const C96JitMemory& memory,
                                 std::string_view name) {
    for (const ParsedCoffSymbol& symbol : coff.symbols) {
        const bool matches =
            symbol.name == name ||
            (symbol.name.size() == name.size() + 1 &&
             symbol.name[0] == '_' && symbol.name.substr(1) == name);
        if (!matches) continue;
        if (symbol.section_number <= 0 ||
            static_cast<std::size_t>(symbol.section_number) >
                memory.sections.size()) {
            return nullptr;
        }
        auto* base = static_cast<std::uint8_t*>(
            memory.sections[static_cast<std::size_t>(
                symbol.section_number - 1)]);
        return base + symbol.value;
    }
    return nullptr;
}

// ---------- W9：文本复制 helper 的 NULL 分支（`&方法` 与 vtable） ----------
//
// W9 缺陷：复制 helper 用 `test eax,eax; je null` 跳过 push ebx/esi/edi，
// 但 NULL 分支随后落到非 NULL 路径统一的 pop edi/esi/ebx 序列，每次外部
// 传 NULL 文本多弹 12B → ESP 失衡/崩溃。修复后 NULL 分支
// `mov eax,econst空串; ret` 独立返回。
// 本用例 JIT 执行两条路径（`&方法` COFF、vtable LinkImage）：
//   * 外部 NULL 连续调用 → 方法看到空文本（比较 `s ＝ ""` 为真）；
//   * 每次调用 0 次 MMalloc、0 次堆 free，且 thunk 的槽 MFree 命中 econst
//     常量区（krnln MFree 对常量区的跳过由 JIT 替身模拟）；
//   * 非 NULL 控制：仍复制成自有副本（1 次 MMalloc + 1 次 free），外部
//     缓冲完好。
namespace {
constexpr std::uint32_t kW9Text = 0x80000004u;
constexpr std::uint32_t kW9Bool = 0x80000002u;
constexpr std::uint32_t kW9SubPtr = 0x80000006u;
constexpr std::uint32_t kW9Int = 0x80000301u;
constexpr std::uint32_t kW9Target = 0x04D90001u;
constexpr std::uint32_t kW9Startup = 0x04D90002u;
constexpr std::uint32_t kW9Class = 0x49D90101u;
constexpr std::uint32_t kW9FieldN = 0x03D90101u;
constexpr std::uint32_t kW9Local = 0x25D90101u;
constexpr std::uint32_t kW9Ctor = 0x04D90101u;
constexpr std::uint32_t kW9Dtor = 0x04D90102u;
constexpr std::uint32_t kW9Probe = 0x04D90103u;
constexpr std::uint32_t kW9ClassStartup = 0x04D90104u;
constexpr std::uint32_t kW9Param = 0x25D90111u;
constexpr std::uint32_t kW9GlobalText = 0x25D90121u;

// 方法体 `返回 (s ＝ "")`：文本比较内联生成（NULL 也按空串比较），无需
// 支持库命令，JIT 可直接执行。
ast::ExprId w9_empty_compare(ast::AstBuilder& builder,
                             std::uint32_t variable_tag) {
    return w17_binary(builder, 38, w17_variable(builder, variable_tag),
                      w25_text_literal(builder, ""));
}

// `&方法`（COFF）：`探空(s 文本) 逻辑型 = (s ＝ "")` + 启动取地址。
common::Result<codegen::ProgramObject> w9_generate_subptr_object() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w50_param(builder, kW9Param, kW9Text, "s"));
    program.vars.push_back(w17_var_decl(builder, kW9Local, kW9SubPtr, "p"));
    ast::Assembly assembly;
    assembly.name = builder.intern("探空集");
    assembly.tag = 0x09D90001u;
    program.assemblies.push_back(assembly);

    ast::Method target;
    target.name = builder.intern("探空");
    target.tag = kW9Target;
    target.ret_type = kW9Bool;
    target.params = ast::Range{0, 1};
    target.body =
        w17_block(builder,
                  {w17_return(builder, w9_empty_compare(builder, kW9Param))});
    program.methods.push_back(target);

    ast::Ref sub;
    sub.kind = ast::RefKind::SubPtr;
    sub.tag = kW9Target;
    sub.name = builder.intern("探空");
    sub.bound = 1;
    ast::Expr literal;
    literal.kind = ast::ExprKind::Literal;
    literal.lit_kind = static_cast<std::uint8_t>(ast::LitKind::SubPtr);
    literal.ref = builder.add_ref(sub);

    ast::Method startup;
    startup.name = builder.intern("_启动子程序");
    startup.tag = kW9Startup;
    startup.locals = ast::Range{1, 1};
    startup.body = w17_block(
        builder,
        {w17_assign(builder, w17_variable(builder, kW9Local),
                    builder.add_expr(literal)),
         w17_return(builder, w17_int_literal(builder, 0))});
    program.methods.push_back(startup);

    codegen::ProgramObjectOptions options;
    options.startup_tag = kW9Startup;
    return codegen::generate_program_object(program, options);
}

// vtable/EPK：类 `空探类` 的 `探空(a 文本) 逻辑型`（LinkImage ABI）。
common::Result<codegen::ProgramObject> w9_generate_vtable_object() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, kW9FieldN, kW9Int, "n"));
    program.vars.push_back(w17_var_decl(builder, kW9Local, kW9Class, "c"));
    program.vars.push_back(
        w17_var_decl(builder, kW9GlobalText, kW9Text, "g"));
    program.vars.push_back(w50_param(builder, kW9Param, kW9Text, "a"));
    ast::Assembly klass;
    klass.name = builder.intern("空探类");
    klass.tag = kW9Class;
    klass.members = ast::Range{0, 1};
    program.assemblies.push_back(klass);

    ast::Method startup;
    startup.name = builder.intern("_启动子程序");
    startup.tag = kW9ClassStartup;
    startup.locals = ast::Range{1, 2};
    startup.body = w17_block(
        builder,
        {w50_user_call_stmt(builder, kW9Probe,
                            w17_variable(builder, kW9Local),
                            {w17_variable(builder, kW9GlobalText)}),
         w17_return(builder, w17_int_literal(builder, 0))});
    program.methods.push_back(startup);

    ast::Method ctor;
    ctor.name = builder.intern("_初始化");
    ctor.tag = kW9Ctor;
    ctor.owner = kW9Class;
    ctor.body = w17_block(builder, {});
    program.methods.push_back(ctor);

    ast::Method dtor;
    dtor.name = builder.intern("_销毁");
    dtor.tag = kW9Dtor;
    dtor.owner = kW9Class;
    dtor.body = w17_block(builder, {});
    program.methods.push_back(dtor);

    ast::Method probe;
    probe.name = builder.intern("探空");
    probe.tag = kW9Probe;
    probe.owner = kW9Class;
    probe.ret_type = kW9Bool;
    probe.params = ast::Range{3, 1};
    probe.body =
        w17_block(builder,
                  {w17_return(builder, w9_empty_compare(builder, kW9Param))});
    program.methods.push_back(probe);

    codegen::ProgramObjectOptions options;
    options.startup_tag = kW9ClassStartup;
    options.export_link_image_data = true;
    options.link_image_module = true;
    return codegen::generate_program_object(program, options);
}

// NULL 连续调用 → 空文本；断言 MMalloc/free/常量区命中计数。
Status w9_exercise_null_thunk(void* entry, int args, bool vtable_self) {
    const std::int32_t malloc_before = g_w17_malloc_count;
    const std::int32_t free_before = g_w17_free_count;
    const std::int32_t const_before = g_w17_constant_free_hits;
    if (args == 1) {
        using StdCall1 = int(__stdcall*)(int);
        auto call = reinterpret_cast<StdCall1>(entry);
        for (int iteration = 0; iteration < 50; ++iteration) {
            const int result = call(0);  // 外部文本 = NULL
            if (result != 1) {
                return fail("w9_text_copy_null: `&方法` 第 " +
                            std::to_string(iteration + 1) +
                            " 次 NULL 调用未得到空文本（result=" +
                            std::to_string(result) + "）");
            }
        }
    } else {
        using StdCall2 = int(__stdcall*)(int, int);
        auto call = reinterpret_cast<StdCall2>(entry);
        for (int iteration = 0; iteration < 50; ++iteration) {
            const int result =
                call(vtable_self ? 0x1234 : 0, 0);  // self + NULL 文本
            if (result != 1) {
                return fail("w9_text_copy_null: vtable 第 " +
                            std::to_string(iteration + 1) +
                            " 次 NULL 调用未得到空文本（result=" +
                            std::to_string(result) + "）");
            }
        }
    }
    if (g_w17_malloc_count != malloc_before) {
        return fail("w9_text_copy_null: NULL 分支不应 MMalloc（" +
                    std::to_string(g_w17_malloc_count - malloc_before) +
                    " 次）");
    }
    if (g_w17_free_count != free_before) {
        return fail("w9_text_copy_null: NULL 分支不应堆 free（" +
                    std::to_string(g_w17_free_count - free_before) +
                    " 次）");
    }
    const std::int32_t hits = g_w17_constant_free_hits - const_before;
    if (hits != 50) {
        return fail("w9_text_copy_null: 槽 MFree 命中 econst 常量区 " +
                    std::to_string(hits) + " 次（期望 50）");
    }
    return {};
}

// 非 NULL 控制：helper 仍复制自有副本并释放；外部缓冲不被释放/改写。
Status w9_exercise_non_null_thunk(void* entry, int args) {
    char* external = static_cast<char*>(std::malloc(4));
    if (external == nullptr) return fail("w9_text_copy_null: 外部缓冲分配失败");
    std::memcpy(external, "hi", 3);
    const std::int32_t malloc_before = g_w17_malloc_count;
    const std::int32_t free_before = g_w17_free_count;
    const std::int32_t const_before = g_w17_constant_free_hits;
    int result = 0;
    if (args == 1) {
        using StdCall1 = int(__stdcall*)(int);
        result = reinterpret_cast<StdCall1>(entry)(
            static_cast<int>(reinterpret_cast<std::intptr_t>(external)));
    } else {
        using StdCall2 = int(__stdcall*)(int, int);
        result = reinterpret_cast<StdCall2>(entry)(
            0x1234,
            static_cast<int>(reinterpret_cast<std::intptr_t>(external)));
    }
    const bool intact = std::strcmp(external, "hi") == 0;
    std::free(external);
    if (result != 0) {
        return fail("w9_text_copy_null: 非 NULL 文本被误判为空");
    }
    if (!intact) {
        return fail("w9_text_copy_null: 外部非 NULL 文本被改写/释放");
    }
    if (g_w17_malloc_count - malloc_before != 1 ||
        g_w17_free_count - free_before != 1 ||
        g_w17_constant_free_hits != const_before) {
        return fail(
            "w9_text_copy_null: 非 NULL 路径复制/释放不符（alloc=" +
            std::to_string(g_w17_malloc_count - malloc_before) + " free=" +
            std::to_string(g_w17_free_count - free_before) + " const=" +
            std::to_string(g_w17_constant_free_hits - const_before) + "）");
    }
    return {};
}

// 把 `__ecxx_subptr_empty_text` 注册为常量区（JIT MFree 跳过）。
Status w9_register_empty_constant(const ParsedCoff& coff,
                                  const C96JitMemory& memory) {
    std::uint8_t* empty =
        c96_symbol_address(coff, memory, "__ecxx_subptr_empty_text");
    if (empty == nullptr) {
        return fail("w9_text_copy_null: 缺少 econst 空串符号");
    }
    w17_jit_add_constant_zone(empty, 1);
    return {};
}
}  // namespace（W9 私有 helper）
}  // namespace（关闭 C96/C98 外层匿名命名空间，测试函数必须外部链接）

Status test_subptr_text_copy_null_branch() {
    // ---- 1) `&方法`（COFF SubPtr thunk）----
    auto generated = w9_generate_subptr_object();
    if (!generated.ok()) {
        return fail("w9_text_copy_null: generate: " +
                    generated.status().message());
    }
    const codegen::ProgramMethodInfo* thunk = nullptr;
    for (const codegen::ProgramMethodInfo& item :
         generated.value().subptr_thunks) {
        if (item.tag == kW9Target) thunk = &item;
    }
    if (thunk == nullptr) {
        return fail("w9_text_copy_null: `&方法` 未生成 SubPtr thunk");
    }
    auto parsed = parse_coff_object(generated.value().object);
    if (!parsed.ok()) return parsed.status();
    const ParsedCoff& coff = parsed.value();
    C96JitMemory memory;
    if (auto status = c96_prepare_jit(coff, memory); !status.ok()) {
        return status;
    }
    w17_jit_clear_constant_zones();
    w17_jit_clear_external();
    if (auto status = w9_register_empty_constant(coff, memory);
        !status.ok()) {
        w17_jit_clear_constant_zones();
        return status;
    }
    void* const subptr_entry =
        static_cast<std::uint8_t*>(memory.text) + thunk->offset;
    Status status = w9_exercise_null_thunk(subptr_entry, 1, false);
    if (status.ok()) status = w9_exercise_non_null_thunk(subptr_entry, 1);
    w17_jit_clear_constant_zones();
    if (!status.ok()) return status;

    // ---- 2) vtable（LinkImage ABI，emit_stdcall_thunk）----
    auto class_generated = w9_generate_vtable_object();
    if (!class_generated.ok()) {
        return fail("w9_text_copy_null: vtable generate: " +
                    class_generated.status().message());
    }
    const codegen::ProgramMethodInfo* vtable_thunk = nullptr;
    for (const codegen::ProgramMethodInfo& item :
         class_generated.value().subptr_thunks) {
        if (item.tag == kW9Probe) vtable_thunk = &item;
    }
    if (vtable_thunk == nullptr) {
        return fail("w9_text_copy_null: vtable 槽未生成适配 thunk");
    }
    auto class_parsed = parse_coff_object(class_generated.value().object);
    if (!class_parsed.ok()) return class_parsed.status();
    const ParsedCoff& class_coff = class_parsed.value();
    // LinkImage/EPK：vtable 槽是 const 区 kind3 fixup（C93 同口径），
    // 不是 COFF .rdata 符号节；最小 kind3 偏移即 vtable 基址，slot2 = +8。
    std::uint32_t vtable_base = 0xFFFFFFFFu;
    for (const codegen::ProgramConstantFixup& fixup :
         class_generated.value().const_fixups) {
        if (fixup.kind == 3 && fixup.offset < vtable_base) {
            vtable_base = fixup.offset;
        }
    }
    if (vtable_base == 0xFFFFFFFFu) {
        return fail("w9_text_copy_null: 缺少 vtable const kind3 fixup");
    }
    std::uint32_t slot2 = 0;
    for (int i = 3; i >= 0; --i) {
        slot2 = (slot2 << 8) |
                class_generated.value()
                    .const_data[vtable_base + 8 +
                                static_cast<std::size_t>(i)];
    }
    if (slot2 != vtable_thunk->offset) {
        return fail("w9_text_copy_null: 文本槽未指向适配 thunk");
    }
    C96JitMemory class_memory;
    if (auto jit = c96_prepare_jit(class_coff, class_memory); !jit.ok()) {
        return jit;
    }
    w17_jit_clear_constant_zones();
    w17_jit_clear_external();
    if (auto empty = w9_register_empty_constant(class_coff, class_memory);
        !empty.ok()) {
        w17_jit_clear_constant_zones();
        return empty;
    }
    void* const vtable_entry =
        static_cast<std::uint8_t*>(class_memory.text) +
        vtable_thunk->offset;
    status = w9_exercise_null_thunk(vtable_entry, 2, true);
    if (status.ok()) status = w9_exercise_non_null_thunk(vtable_entry, 2);
    w17_jit_clear_constant_zones();
    return status;
}

namespace {
constexpr std::uint32_t kC98Class = 0x49C98001u;
constexpr std::uint32_t kC98FieldN = 0x03C98001u;
constexpr std::uint32_t kC98Local = 0x25C98001u;
constexpr std::uint32_t kC98Ctor = 0x04C98001u;
constexpr std::uint32_t kC98Dtor = 0x04C98002u;
constexpr std::uint32_t kC98Cover = 0x04C98003u;
constexpr std::uint32_t kC98Read = 0x04C98004u;
constexpr std::uint32_t kC98Get = 0x04C98005u;
constexpr std::uint32_t kC98Startup = 0x04C98006u;
constexpr std::uint32_t kC98ParamA = 0x25C98011u;
constexpr std::uint32_t kC98ParamB = 0x25C98012u;
constexpr std::uint32_t kC98GlobalB = 0x25C98021u;
constexpr std::uint32_t kC98Binary = 0x80000005u;
constexpr std::uint32_t kC98Int = 0x80000301u;

common::Result<codegen::ProgramObject> c98_generate_class_object(
    ast::Program& program, bool link_image) {
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    // 0：类成员 n；1：启动局部类对象；2：全局字节集 gb；
    // 3/4：类方法的字节集形参 a/b。
    program.vars.push_back(w17_var_decl(builder, kC98FieldN, kC98Int, "n"));
    program.vars.push_back(w17_var_decl(builder, kC98Local, kC98Class, "c"));
    program.vars.push_back(
        w17_var_decl(builder, kC98GlobalB, kC98Binary, "gb"));
    program.vars.push_back(w50_param(builder, kC98ParamA, kC98Binary, "a"));
    program.vars.push_back(w50_param(builder, kC98ParamB, kC98Binary, "b"));
    program.globals = ast::Range{2, 1};

    ast::Assembly klass;
    klass.name = builder.intern("字节类");
    klass.tag = kC98Class;
    klass.members = ast::Range{0, 1};
    program.assemblies.push_back(klass);

    // 启动方法：三个公开方法各调用一次，使 vtable 槽全部可达。
    const ast::ExprId receiver = w17_variable(builder, kC98Local);
    const ast::ExprId global_b = w17_variable(builder, kC98GlobalB);
    ast::Method startup;
    startup.name = builder.intern("_启动子程序");
    startup.tag = kC98Startup;
    startup.locals = ast::Range{1, 1};
    startup.body = w17_block(
        builder,
        {w50_user_call_stmt(builder, kC98Cover, receiver,
                            {global_b, global_b}),
         w50_user_call_stmt(builder, kC98Read, receiver, {global_b, global_b}),
         w50_user_call_stmt(builder, kC98Get, receiver, {}),
         w17_return(builder, w17_int_literal(builder, 0))});
    program.methods.push_back(startup);

    ast::Method ctor;
    ctor.name = builder.intern("_初始化");
    ctor.tag = kC98Ctor;
    ctor.owner = kC98Class;
    ctor.body = w17_block(builder, {});
    program.methods.push_back(ctor);

    ast::Method dtor;
    dtor.name = builder.intern("_销毁");
    dtor.tag = kC98Dtor;
    dtor.owner = kC98Class;
    dtor.body = w17_block(builder, {});
    program.methods.push_back(dtor);

    // 整体赋值形态：`a ＝ b`（先深拷贝 b，再释放槽 a 的旧值）。
    ast::Method cover;
    cover.name = builder.intern("覆盖");
    cover.tag = kC98Cover;
    cover.owner = kC98Class;
    cover.params = ast::Range{3, 2};
    cover.body = w17_block(
        builder, {w17_assign(builder, w17_variable(builder, kC98ParamA),
                             w17_variable(builder, kC98ParamB))});
    program.methods.push_back(cover);

    // 只读形态：`gb ＝ b`（读取形参槽、存全局深拷贝；不写形参）。
    ast::Method read;
    read.name = builder.intern("读取");
    read.tag = kC98Read;
    read.owner = kC98Class;
    read.params = ast::Range{3, 2};
    read.body = w17_block(
        builder, {w17_assign(builder, w17_variable(builder, kC98GlobalB),
                             w17_variable(builder, kC98ParamB))});
    program.methods.push_back(read);

    ast::Method get;
    get.name = builder.intern("取n");
    get.tag = kC98Get;
    get.owner = kC98Class;
    get.ret_type = kC98Int;
    get.body =
        w17_block(builder, {w17_return(builder, w17_int_literal(builder, 7))});
    program.methods.push_back(get);

    codegen::ProgramObjectOptions options;
    options.startup_tag = kC98Startup;
    if (link_image) {
        options.export_link_image_data = true;
        options.link_image_module = true;
    }
    return codegen::generate_program_object(program, options);
}

// 外部字节集块（HeapAlloc：HeapValidate 可验证），[+0]=ref、[+4]=len、
// [+8]=数据。
struct C98External {
    std::uint8_t* block = nullptr;
    std::uint32_t len = 0;
};

C98External c98_make_external(const char* data, std::uint32_t len) {
    C98External external;
    external.block = static_cast<std::uint8_t*>(
        HeapAlloc(GetProcessHeap(), 0, len + 8));
    if (external.block == nullptr) return {};
    external.len = len;
    const std::uint32_t ref = 1;
    std::memcpy(external.block, &ref, 4);
    std::memcpy(external.block + 4, &len, 4);
    std::memcpy(external.block + 8, data, len);
    return external;
}

// HeapValidate 参数顺序必须是 (heap, flags, block)；内容/长度不变才算
// “外部原始块从未被释放、也未被改写”。
bool c98_external_intact(const C98External& external, const char* data) {
    if (external.block == nullptr) return false;
    if (HeapValidate(GetProcessHeap(), 0, external.block) != 1) return false;
    std::uint32_t len = 0;
    std::memcpy(&len, external.block + 4, 4);
    return len == external.len &&
           std::memcmp(external.block + 8, data, external.len) == 0;
}

void c98_free_external(C98External& external) {
    if (external.block != nullptr) {
        HeapFree(GetProcessHeap(), 0, external.block);
        external.block = nullptr;
    }
}
}  // namespace

Status test_vtable_stdcall_thunk_binary_copy() {
    ast::Program program;
    auto generated = c98_generate_class_object(program, false);
    if (!generated.ok()) {
        return fail("vtable_stdcall_thunk_binary_copy: generate: " +
                    generated.status().message());
    }
    const codegen::ProgramObject& object = generated.value();
    auto parsed = parse_coff_object(object.object);
    if (!parsed.ok()) return parsed.status();
    const ParsedCoff& coff = parsed.value();
    auto located = r13_locate_vtable(coff, kC98Class);
    if (!located.ok()) {
        return fail("vtable_stdcall_thunk_binary_copy: " +
                    located.status().message());
    }
    const R13VTableInfo& info = located.value();
    std::uint32_t slots[5] = {0, 0, 0, 0, 0};
    for (std::size_t i = 0; i < 5; ++i) {
        if (!read_u32_at(std::span<const std::uint8_t>(info.vtable->data),
                         info.vtable_offset + 4 * i, slots[i])) {
            return fail(
                "vtable_stdcall_thunk_binary_copy: vtable 槽读取越界");
        }
    }
    const codegen::ProgramMethodInfo* cover_thunk = nullptr;
    const codegen::ProgramMethodInfo* read_thunk = nullptr;
    const codegen::ProgramMethodInfo* get_thunk = nullptr;
    for (const codegen::ProgramMethodInfo& thunk : object.subptr_thunks) {
        if (thunk.tag == kC98Cover) cover_thunk = &thunk;
        if (thunk.tag == kC98Read) read_thunk = &thunk;
        if (thunk.tag == kC98Get) get_thunk = &thunk;
    }
    if (cover_thunk == nullptr || read_thunk == nullptr ||
        get_thunk == nullptr) {
        return fail(
            "vtable_stdcall_thunk_binary_copy: 缺少 vtable stdcall thunk");
    }
    if (slots[0] == 0 || slots[1] == 0) {
        return fail("vtable_stdcall_thunk_binary_copy: slot0/1 为 0");
    }
    if (slots[2] != cover_thunk->offset || slots[3] != read_thunk->offset) {
        return fail("vtable_stdcall_thunk_binary_copy: 字节集槽未指向 thunk"
                    "（覆盖=" + std::to_string(slots[2]) + " thunk=" +
                    std::to_string(cover_thunk->offset) + " 读取=" +
                    std::to_string(slots[3]) + " thunk=" +
                    std::to_string(read_thunk->offset) + "）");
    }
    // 无桥接形参的槽：thunk 字节不变（只有 self 4B → ret 4，无复制/无
    // MFree），与 C92 的 `取n` 同形。
    if (slots[4] != get_thunk->offset) {
        return fail("vtable_stdcall_thunk_binary_copy: 无桥接槽未指向 thunk");
    }
    if (cover_thunk->offset + cover_thunk->size > info.ecode->data.size() ||
        read_thunk->offset + read_thunk->size > info.ecode->data.size()) {
        return fail("vtable_stdcall_thunk_binary_copy: thunk 偏移越界");
    }
    const auto thunk_has = [&](const codegen::ProgramMethodInfo& thunk,
                               std::vector<std::uint8_t> marker) {
        const auto begin = info.ecode->data.begin() + thunk.offset;
        const auto end = begin + thunk.size;
        return std::search(begin, end, marker.begin(), marker.end()) != end;
    };
    // 形参 a/b：mov eax,[esp+4]/[esp+8]; call 深拷贝 helper → 槽
    // [esp+0c]/[esp+10]；实参改写为槽地址。
    for (const codegen::ProgramMethodInfo* thunk :
         {cover_thunk, read_thunk}) {
        if (!thunk_has(*thunk, {0x8B, 0x44, 0x24, 0x04, 0xE8}) ||
            !thunk_has(*thunk, {0x8B, 0x44, 0x24, 0x08, 0xE8})) {
            return fail(
                "vtable_stdcall_thunk_binary_copy: 缺少字节集深拷贝 helper 调用");
        }
        if (!thunk_has(*thunk, {0x89, 0x44, 0x24, 0x0C, 0x8D, 0x44, 0x24,
                                0x0C, 0x89, 0x44, 0x24, 0x04}) ||
            !thunk_has(*thunk, {0x89, 0x44, 0x24, 0x10, 0x8D, 0x44, 0x24,
                                0x10, 0x89, 0x44, 0x24, 0x08})) {
            return fail(
                "vtable_stdcall_thunk_binary_copy: 缺少槽地址桥接");
        }
        // 调用后按槽当前值释放：槽基址 = ebp-(8 已压 + 8 槽) = ebp-16。
        if (!thunk_has(*thunk, {0x8B, 0x45, 0xF0, 0x50, 0xE8}) ||
            !thunk_has(*thunk, {0x8B, 0x45, 0xF4, 0x50, 0xE8})) {
            return fail(
                "vtable_stdcall_thunk_binary_copy: 缺少字节集槽当前值 MFree");
        }
        if (!thunk_has(*thunk, {0xC2, 0x0C, 0x00})) {
            return fail(
                "vtable_stdcall_thunk_binary_copy: 外部 ret N 不是 12");
        }
        if (r13_count_section_relocation(coff, *info.ecode, "_krnl_MFree",
                                         thunk->offset,
                                         thunk->offset + thunk->size) != 2) {
            return fail(
                "vtable_stdcall_thunk_binary_copy: MFree 重定位数不是 2");
        }
        if (r13_count_section_relocation(coff, *info.ecode, "_krnl_MMalloc",
                                         thunk->offset,
                                         thunk->offset + thunk->size) != 0) {
            return fail(
                "vtable_stdcall_thunk_binary_copy: thunk 内不应直接 MMalloc");
        }
    }
    // 无字节集桥接形参的槽字节不变（C92 同款：ret 4，无复制/MFree）。
    if (!thunk_has(*get_thunk, {0xC2, 0x04, 0x00}) ||
        thunk_has(*get_thunk, {0x8B, 0x44, 0x24, 0x04, 0xE8}) ||
        r13_count_section_relocation(coff, *info.ecode, "_krnl_MFree",
                                     get_thunk->offset,
                                     get_thunk->offset +
                                         get_thunk->size) != 0) {
        return fail(
            "vtable_stdcall_thunk_binary_copy: 无桥接 thunk 字节变化");
    }
    // 深拷贝 helper（thunk 之前发射一次）：_krnl_MMalloc + NULL 分支的
    // econst 空字节集块。
    bool helper_malloc = false;
    bool helper_empty_bin = false;
    for (const ParsedCoffRelocation& relocation : info.ecode->relocations) {
        if (relocation.offset >= cover_thunk->offset) continue;
        const std::string target = relocation_target_name(coff, relocation);
        if (target == "_krnl_MMalloc") helper_malloc = true;
        if (target == "__ecxx_bin_subptr_empty" &&
            relocation.type == codegen::kCoffRelDir32) {
            helper_empty_bin = true;
        }
    }
    if (!helper_malloc || !helper_empty_bin) {
        return fail("vtable_stdcall_thunk_binary_copy: 缺少字节集深拷贝 "
                    "helper（MMalloc/econst 空块）");
    }

    // 运行级探针：外部堆块 → 方法只读/整体赋值 → HeapValidate + 内容 +
    // 释放计数。
    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    std::string global_binary_symbol;
    for (const codegen::DataVariable& variable : layout.value().variables) {
        if (variable.tag == kC98GlobalB) global_binary_symbol = variable.symbol;
    }
    if (global_binary_symbol.empty()) {
        return fail("vtable_stdcall_thunk_binary_copy: 全局 gb 符号缺失");
    }
    C96JitMemory memory;
    if (auto jit = c96_prepare_jit(coff, memory); !jit.ok()) return jit;
    auto* global_slot = c96_symbol_address(coff, memory, global_binary_symbol);
    if (global_slot == nullptr) {
        return fail("vtable_stdcall_thunk_binary_copy: gb 符号地址缺失");
    }
    // 预置全局旧值（方法 `gb ＝ b` 会释放它 → 每次调用多 1 次 free）。
    auto* seed = static_cast<std::uint8_t*>(ecxx_jit_malloc(11));
    if (seed == nullptr) {
        return fail("vtable_stdcall_thunk_binary_copy: 种子块分配失败");
    }
    const std::uint32_t ref = 1;
    const std::uint32_t seed_len = 3;
    std::memcpy(seed, &ref, 4);
    std::memcpy(seed + 4, &seed_len, 4);
    std::memcpy(seed + 8, "old", 3);
    const std::uint32_t seed_address = static_cast<std::uint32_t>(
        reinterpret_cast<std::uintptr_t>(seed));
    std::memcpy(global_slot, &seed_address, 4);

    C98External external_a = c98_make_external("AAA", 3);
    C98External external_b = c98_make_external("XYZ", 3);
    if (external_a.block == nullptr || external_b.block == nullptr) {
        c98_free_external(external_a);
        c98_free_external(external_b);
        return fail("vtable_stdcall_thunk_binary_copy: 外部块分配失败");
    }
    w17_jit_clear_external();
    w17_jit_protect_external(external_a.block);
    w17_jit_protect_external(external_b.block);
    void* const cover_entry =
        static_cast<std::uint8_t*>(memory.text) + cover_thunk->offset;
    void* const read_entry =
        static_cast<std::uint8_t*>(memory.text) + read_thunk->offset;
    const auto invoke = [&](void* entry) {
        g_w17_last_free_pointer = nullptr;
        ecxx_jit_invoke3i(
            entry, 0x1234,
            static_cast<int>(
                reinterpret_cast<std::intptr_t>(external_a.block)),
            static_cast<int>(
                reinterpret_cast<std::intptr_t>(external_b.block)));
    };
    Status status;
    // 只读形态连续 3 次：每次 free = 2 个自有副本 + 1 个旧全局；全局换成
    // b 的深拷贝（内容不变），外部块始终有效。
    for (int iteration = 0; iteration < 3 && status.ok(); ++iteration) {
        const std::int32_t frees_before = g_w17_free_count;
        invoke(read_entry);
        const std::int32_t freed = g_w17_free_count - frees_before;
        std::uint32_t current = 0;
        std::memcpy(&current, global_slot, 4);
        std::uint32_t current_len = 0;
        bool current_ok = current != 0 &&
                          current != static_cast<std::uint32_t>(
                                           reinterpret_cast<std::uintptr_t>(
                                               external_b.block));
        if (current_ok) {
            std::memcpy(&current_len,
                        reinterpret_cast<const void*>(
                            static_cast<std::uintptr_t>(current) + 4),
                        4);
            current_ok = current_len == external_b.len &&
                         std::memcmp(reinterpret_cast<const void*>(
                                         static_cast<std::uintptr_t>(current) +
                                         8),
                                     "XYZ", external_b.len) == 0;
        }
        if (freed != 3 || !current_ok ||
            g_w17_freed_external_pointer != nullptr ||
            !c98_external_intact(external_a, "AAA") ||
            !c98_external_intact(external_b, "XYZ")) {
            status = fail(
                "vtable_stdcall_thunk_binary_copy: 只读形态第 " +
                std::to_string(iteration + 1) + " 次调用不符（free=" +
                std::to_string(freed) + "，gb 副本=" +
                (current_ok ? "y" : "n") + "，外部被释放=" +
                (g_w17_freed_external_pointer != nullptr ? "y" : "n") +
                "，外部 HeapValidate=" +
                std::to_string(HeapValidate(GetProcessHeap(), 0,
                                            external_a.block)) +
                "/" +
                std::to_string(HeapValidate(GetProcessHeap(), 0,
                                            external_b.block)) +
                "；期望 free=3 且外部块完好）");
        }
    }
    // 整体赋值形态连续 3 次：每次 free = a 的旧副本（方法赋值）+ 2 个
    // 槽当前值（thunk）。
    for (int iteration = 0; iteration < 3 && status.ok(); ++iteration) {
        const std::int32_t frees_before = g_w17_free_count;
        invoke(cover_entry);
        const std::int32_t freed = g_w17_free_count - frees_before;
        const bool last_is_external =
            g_w17_last_free_pointer == external_a.block ||
            g_w17_last_free_pointer == external_b.block;
        if (freed != 3 || last_is_external ||
            g_w17_freed_external_pointer != nullptr ||
            !c98_external_intact(external_a, "AAA") ||
            !c98_external_intact(external_b, "XYZ")) {
            status = fail(
                "vtable_stdcall_thunk_binary_copy: 赋值形态第 " +
                std::to_string(iteration + 1) + " 次调用不符（free=" +
                std::to_string(freed) + "，最后释放外部=" +
                (last_is_external ? "y" : "n") + "，外部被释放=" +
                (g_w17_freed_external_pointer != nullptr ? "y" : "n") +
                "；期望 free=3、外部块完好且内容不变）");
        }
    }
    // 清掉最后一次只读调用留在全局槽的副本。
    std::uint32_t leftover = 0;
    std::memcpy(&leftover, global_slot, 4);
    if (leftover != 0) {
        std::free(reinterpret_cast<void*>(
            static_cast<std::uintptr_t>(leftover)));
    }
    w17_jit_clear_external();
    c98_free_external(external_a);
    c98_free_external(external_b);
    return status;
}

// ---------- B99：`参考`/`可空 字节集` 的 vtable 槽地址直通 ----------
//
// 黄金证据（2026-11-20，Desktop\code\test2\样本1.e + ECL 1.2.5.7 静态
// OBJ，tmp/b99bin/ecl3/out.dis）：`参考 字节集` 的外部调用约定不是“块
// 基址”，而是**调用方 4B 槽地址**；`可空 字节集` 再追加 4B 存在标志。
// 方法内部 `[ebp+disp]` 就是该槽地址、`[[ebp+disp]]` 是块指针，写回直接
// 改外部槽（先 MFree 槽内旧块）。因此 vtable/COM thunk 必须原样直通，
// 不能像文本/值字节集那样再包一层 `&本地槽`（否则方法把外部槽地址当块
// 指针，读写/UAF）。
namespace {
constexpr std::uint32_t kB99Class = 0x49B9D001u;
constexpr std::uint32_t kB99FieldN = 0x03B9D001u;
constexpr std::uint32_t kB99Local = 0x25B9D001u;
constexpr std::uint32_t kB99Ctor = 0x04B9D001u;
constexpr std::uint32_t kB99Dtor = 0x04B9D002u;
constexpr std::uint32_t kB99RefWrite = 0x04B9D003u;
constexpr std::uint32_t kB99NullableWrite = 0x04B9D004u;
constexpr std::uint32_t kB99Startup = 0x04B9D005u;
constexpr std::uint32_t kB99ParamA = 0x25B9D011u;
constexpr std::uint32_t kB99ParamB = 0x25B9D012u;
constexpr std::uint32_t kB99ParamNA = 0x25B9D013u;
constexpr std::uint32_t kB99ParamNB = 0x25B9D014u;
constexpr std::uint32_t kB99GlobalB = 0x25B9D021u;
constexpr std::uint32_t kB99Binary = 0x80000005u;
constexpr std::uint32_t kB99Int = 0x80000301u;

common::Result<codegen::ProgramObject> b99_generate_class_object(
    ast::Program& program) {
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    // 0：类成员 n；1：启动局部类对象；2：全局字节集 gb；
    // 3/4：`参考 字节集` 形参 a/b；5/6：`可空 字节集` 形参 na/nb。
    program.vars.push_back(w17_var_decl(builder, kB99FieldN, kB99Int, "n"));
    program.vars.push_back(w17_var_decl(builder, kB99Local, kB99Class, "c"));
    program.vars.push_back(
        w17_var_decl(builder, kB99GlobalB, kB99Binary, "gb"));
    program.vars.push_back(
        w50_param(builder, kB99ParamA, kB99Binary, "a", 2));
    program.vars.push_back(
        w50_param(builder, kB99ParamB, kB99Binary, "b", 2));
    program.vars.push_back(
        w50_param(builder, kB99ParamNA, kB99Binary, "na", 4));
    program.vars.push_back(
        w50_param(builder, kB99ParamNB, kB99Binary, "nb", 4));
    program.globals = ast::Range{2, 1};

    ast::Assembly klass;
    klass.name = builder.intern("参考类");
    klass.tag = kB99Class;
    klass.members = ast::Range{0, 1};
    program.assemblies.push_back(klass);

    // 启动方法：调用两个类方法，使 vtable 槽可达（JIT 不实际执行它）。
    ast::Method startup;
    startup.name = builder.intern("_启动子程序");
    startup.tag = kB99Startup;
    startup.locals = ast::Range{1, 1};
    const ast::ExprId receiver = w17_variable(builder, kB99Local);
    const ast::ExprId global_b = w17_variable(builder, kB99GlobalB);
    startup.body = w17_block(
        builder,
        {w50_user_call_stmt(builder, kB99RefWrite, receiver,
                            {global_b, global_b}),
         w50_user_call_stmt(builder, kB99NullableWrite, receiver,
                            {global_b, global_b}),
         w17_return(builder, w17_int_literal(builder, 0))});
    program.methods.push_back(startup);

    ast::Method ctor;
    ctor.name = builder.intern("_初始化");
    ctor.tag = kB99Ctor;
    ctor.owner = kB99Class;
    ctor.body = w17_block(builder, {});
    program.methods.push_back(ctor);

    ast::Method dtor;
    dtor.name = builder.intern("_销毁");
    dtor.tag = kB99Dtor;
    dtor.owner = kB99Class;
    dtor.body = w17_block(builder, {});
    program.methods.push_back(dtor);

    ast::Method ref_write;
    ref_write.name = builder.intern("参考写");
    ref_write.tag = kB99RefWrite;
    ref_write.owner = kB99Class;
    ref_write.params = ast::Range{3, 2};
    ref_write.body = w17_block(
        builder, {w17_assign(builder, w17_variable(builder, kB99ParamA),
                             w17_variable(builder, kB99ParamB))});
    program.methods.push_back(ref_write);

    ast::Method nullable_write;
    nullable_write.name = builder.intern("可空写");
    nullable_write.tag = kB99NullableWrite;
    nullable_write.owner = kB99Class;
    nullable_write.params = ast::Range{5, 2};
    nullable_write.body = w17_block(
        builder, {w17_assign(builder, w17_variable(builder, kB99ParamNA),
                             w17_variable(builder, kB99ParamNB))});
    program.methods.push_back(nullable_write);

    codegen::ProgramObjectOptions options;
    options.startup_tag = kB99Startup;
    return codegen::generate_program_object(program, options);
}

std::uint32_t b99_make_jit_block(const char* data, std::uint32_t len) {
    auto* block = static_cast<std::uint8_t*>(
        ecxx_jit_malloc(len + 8));
    if (block == nullptr) return 0;
    const std::uint32_t ref = 1;
    std::memcpy(block, &ref, 4);
    std::memcpy(block + 4, &len, 4);
    std::memcpy(block + 8, data, len);
    return static_cast<std::uint32_t>(
        reinterpret_cast<std::uintptr_t>(block));
}

bool b99_block_matches(std::uint32_t block, const char* data,
                       std::uint32_t len) {
    if (block == 0) return false;
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(
        static_cast<std::uintptr_t>(block));
    std::uint32_t actual_len = 0;
    std::memcpy(&actual_len, bytes + 4, 4);
    return actual_len == len && std::memcmp(bytes + 8, data, len) == 0;
}
}  // namespace

Status test_vtable_reference_binary_slot_passthrough() {
    ast::Program program;
    auto generated = b99_generate_class_object(program);
    if (!generated.ok()) {
        return fail("vtable_reference_binary_slot_passthrough: generate: " +
                    generated.status().message());
    }
    const codegen::ProgramObject& object = generated.value();
    auto parsed = parse_coff_object(object.object);
    if (!parsed.ok()) return parsed.status();
    const ParsedCoff& coff = parsed.value();
    auto located = r13_locate_vtable(coff, kB99Class);
    if (!located.ok()) {
        return fail("vtable_reference_binary_slot_passthrough: " +
                    located.status().message());
    }
    const R13VTableInfo& info = located.value();
    std::uint32_t ref_slot = 0;
    std::uint32_t nullable_slot = 0;
    if (!read_u32_at(std::span<const std::uint8_t>(info.vtable->data),
                     info.vtable_offset + 8, ref_slot) ||
        !read_u32_at(std::span<const std::uint8_t>(info.vtable->data),
                     info.vtable_offset + 12, nullable_slot)) {
        return fail(
            "vtable_reference_binary_slot_passthrough: vtable 槽读取越界");
    }
    const codegen::ProgramMethodInfo* ref_thunk = nullptr;
    const codegen::ProgramMethodInfo* nullable_thunk = nullptr;
    for (const codegen::ProgramMethodInfo& thunk : object.subptr_thunks) {
        if (thunk.tag == kB99RefWrite) ref_thunk = &thunk;
        if (thunk.tag == kB99NullableWrite) nullable_thunk = &thunk;
    }
    if (ref_thunk == nullptr || nullable_thunk == nullptr) {
        return fail("vtable_reference_binary_slot_passthrough: 缺少 vtable "
                    "stdcall thunk");
    }
    if (ref_slot != ref_thunk->offset ||
        nullable_slot != nullable_thunk->offset) {
        return fail("vtable_reference_binary_slot_passthrough: 槽值未指向"
                    " thunk");
    }
    if (ref_thunk->offset + ref_thunk->size > info.ecode->data.size() ||
        nullable_thunk->offset + nullable_thunk->size >
            info.ecode->data.size()) {
        return fail(
            "vtable_reference_binary_slot_passthrough: thunk 偏移越界");
    }
    const auto thunk_has = [&](const codegen::ProgramMethodInfo& thunk,
                               std::vector<std::uint8_t> marker) {
        const auto begin = info.ecode->data.begin() + thunk.offset;
        const auto end = begin + thunk.size;
        return std::search(begin, end, marker.begin(), marker.end()) != end;
    };
    for (const codegen::ProgramMethodInfo* thunk :
         {ref_thunk, nullable_thunk}) {
        // 形参循环必须完全跳过：无“mov eax,[esp+disp]; call helper”，
        // 也无“mov [esp+slot],eax / lea eax,[esp+slot] / mov [esp+disp],eax”。
        if (thunk_has(*thunk, {0x8B, 0x44, 0x24, 0x04, 0xE8}) ||
            thunk_has(*thunk, {0x8B, 0x44, 0x24, 0x08, 0xE8}) ||
            thunk_has(*thunk, {0x89, 0x44, 0x24}) ||
            thunk_has(*thunk, {0x8D, 0x44, 0x24})) {
            return fail(
                "vtable_reference_binary_slot_passthrough: 参考/可空字节集"
                "形参仍被桥接（多一层 &本地槽）");
        }
        // 帧复制后直接调用方法：rep movsd; call rel32。
        if (!thunk_has(*thunk, {0xF3, 0xA5, 0xE8})) {
            return fail(
                "vtable_reference_binary_slot_passthrough: 缺少"
                "“帧复制后直接 call”形态");
        }
        if (r13_count_section_relocation(
                coff, *info.ecode, "_krnl_MFree", thunk->offset,
                thunk->offset + thunk->size) != 0 ||
            r13_count_section_relocation(
                coff, *info.ecode, "_krnl_MMalloc", thunk->offset,
                thunk->offset + thunk->size) != 0) {
            return fail(
                "vtable_reference_binary_slot_passthrough: thunk 不应复制/"
                "释放（无 MFree/MMalloc）");
        }
    }
    // `参考写(a,b)`：self + 2×4B = ret 12；`可空写(na,nb)`：
    // self + 2×(4B 槽 + 4B flag) = ret 20。
    if (!thunk_has(*ref_thunk, {0xC2, 0x0C, 0x00})) {
        return fail(
            "vtable_reference_binary_slot_passthrough: 参考写 ret N 不是 12");
    }
    if (!thunk_has(*nullable_thunk, {0xC2, 0x14, 0x00})) {
        return fail(
            "vtable_reference_binary_slot_passthrough: 可空写 ret N 不是 20");
    }

    // 运行级探针：外部调用者给“4B 槽地址”（可空再加 flag），方法读块、
    // 赋值时 MFree 槽内旧块并写回新块。
    C96JitMemory memory;
    if (auto jit = c96_prepare_jit(coff, memory); !jit.ok()) return jit;
    w17_jit_clear_constant_zones();
    w17_jit_clear_external();
    using RefFn = int(__stdcall*)(int, int, int);
    using NullableFn = int(__stdcall*)(int, int, int, int, int);
    auto* ref_entry = static_cast<std::uint8_t*>(memory.text) +
                      ref_thunk->offset;
    auto* nullable_entry = static_cast<std::uint8_t*>(memory.text) +
                           nullable_thunk->offset;

    Status status;
    // ---- 1) `参考 字节集`：两个调用方 4B 槽 ----
    const std::uint32_t old_a = b99_make_jit_block("OLD", 3);
    C98External new_b = c98_make_external("NEW!", 4);
    if (old_a == 0 || new_b.block == nullptr) {
        c98_free_external(new_b);
        if (old_a != 0) std::free(reinterpret_cast<void*>(
            static_cast<std::uintptr_t>(old_a)));
        return fail("vtable_reference_binary_slot_passthrough: 参考写块"
                    "分配失败");
    }
    std::uint32_t slot_a = old_a;
    std::uint32_t slot_b = static_cast<std::uint32_t>(
        reinterpret_cast<std::uintptr_t>(new_b.block));
    {
        const std::int32_t frees_before = g_w17_free_count;
        reinterpret_cast<RefFn>(ref_entry)(
            0x1234, static_cast<int>(reinterpret_cast<std::intptr_t>(&slot_a)),
            static_cast<int>(reinterpret_cast<std::intptr_t>(&slot_b)));
        const std::int32_t freed = g_w17_free_count - frees_before;
        const bool old_freed = g_w17_last_free_pointer ==
                               reinterpret_cast<void*>(
                                   static_cast<std::uintptr_t>(old_a));
        if (freed != 1 || !old_freed) {
            status = fail(
                "vtable_reference_binary_slot_passthrough: 参考写未按 ECL "
                "释放外部槽旧块（free=" + std::to_string(freed) + "）");
        } else if (slot_b != static_cast<std::uint32_t>(
                                 reinterpret_cast<std::uintptr_t>(
                                     new_b.block)) ||
                   !c98_external_intact(new_b, "NEW!")) {
            status = fail(
                "vtable_reference_binary_slot_passthrough: 参考写改写了"
                "源槽 b / 外部块");
        } else if (slot_a == old_a ||
                   slot_a == static_cast<std::uint32_t>(
                                 reinterpret_cast<std::uintptr_t>(
                                     new_b.block)) ||
                   !b99_block_matches(slot_a, "NEW!", 4)) {
            status = fail(
                "vtable_reference_binary_slot_passthrough: 参考写未把新块"
                "写回外部槽（或方法未读到源块长度）");
        }
    }
    if (status.ok()) {
        std::free(reinterpret_cast<void*>(
            static_cast<std::uintptr_t>(slot_a)));
    }
    c98_free_external(new_b);
    if (!status.ok()) return status;

    // ---- 2) `可空 字节集` 提供：`{槽, flag=1}` ----
    const std::uint32_t old_na = b99_make_jit_block("OLD", 3);
    C98External new_nb = c98_make_external("NEW!", 4);
    if (old_na == 0 || new_nb.block == nullptr) {
        c98_free_external(new_nb);
        if (old_na != 0) std::free(reinterpret_cast<void*>(
            static_cast<std::uintptr_t>(old_na)));
        return fail("vtable_reference_binary_slot_passthrough: 可空写块"
                    "分配失败");
    }
    std::uint32_t slot_na = old_na;
    std::uint32_t slot_nb = static_cast<std::uint32_t>(
        reinterpret_cast<std::uintptr_t>(new_nb.block));
    {
        const std::int32_t frees_before = g_w17_free_count;
        reinterpret_cast<NullableFn>(nullable_entry)(
            0x1234,
            static_cast<int>(reinterpret_cast<std::intptr_t>(&slot_na)), 1,
            static_cast<int>(reinterpret_cast<std::intptr_t>(&slot_nb)), 1);
        const std::int32_t freed = g_w17_free_count - frees_before;
        if (freed != 1 || slot_nb != static_cast<std::uint32_t>(
                                        reinterpret_cast<std::uintptr_t>(
                                            new_nb.block)) ||
            !c98_external_intact(new_nb, "NEW!")) {
            status = fail(
                "vtable_reference_binary_slot_passthrough: 可空写提供分支"
                "不符（free=" + std::to_string(freed) + "）");
        } else if (slot_na == old_na ||
                   slot_na == static_cast<std::uint32_t>(
                                  reinterpret_cast<std::uintptr_t>(
                                      new_nb.block)) ||
                   !b99_block_matches(slot_na, "NEW!", 4)) {
            status = fail(
                "vtable_reference_binary_slot_passthrough: 可空写未把新块"
                "写回外部槽（或方法未读到源块长度）");
        }
    }
    if (status.ok()) {
        std::free(reinterpret_cast<void*>(
            static_cast<std::uintptr_t>(slot_na)));
    }
    c98_free_external(new_nb);
    if (!status.ok()) return status;

    // ---- 3) `可空 字节集` 省略：`{槽=0, flag=0}`（调用方物化清零槽）----
    std::uint32_t zero_a = 0;
    std::uint32_t zero_b = 0;
    const std::int32_t malloc_before = g_w17_malloc_count;
    const std::int32_t frees_before = g_w17_free_count;
    reinterpret_cast<NullableFn>(nullable_entry)(
        0x1234, static_cast<int>(reinterpret_cast<std::intptr_t>(&zero_a)), 0,
        static_cast<int>(reinterpret_cast<std::intptr_t>(&zero_b)), 0);
    const std::int32_t freed = g_w17_free_count - frees_before;
    if (zero_a != 0 || zero_b != 0 ||
        g_w17_malloc_count != malloc_before || freed > 1 ||
        g_w17_freed_external_pointer != nullptr) {
        return fail(
            "vtable_reference_binary_slot_passthrough: 可空写省略分支不符"
            "（槽=" + std::to_string(zero_a) + "/" +
            std::to_string(zero_b) + "，alloc=" +
            std::to_string(g_w17_malloc_count - malloc_before) +
            "，free=" + std::to_string(freed) + "）");
    }
    return {};
}

Status test_vtable_link_image_binary_thunk() {
    ast::Program program;
    auto generated = c98_generate_class_object(program, true);
    if (!generated.ok()) {
        return fail("vtable_link_image_binary_thunk: generate: " +
                    generated.status().message());
    }
    const codegen::ProgramObject& object = generated.value();
    const codegen::ProgramMethodInfo* cover_thunk = nullptr;
    for (const codegen::ProgramMethodInfo& thunk : object.subptr_thunks) {
        if (thunk.tag == kC98Cover) cover_thunk = &thunk;
        if (thunk.tag == kC98Read) {
            // 两个方法都有字节集形参，都应生成 thunk；这里只记录。
            continue;
        }
        if (thunk.tag == kC98Get) {
            return fail("vtable_link_image_binary_thunk: 无桥接形参的 "
                        "`取n` 不应生成 thunk");
        }
    }
    if (cover_thunk == nullptr) {
        return fail(
            "vtable_link_image_binary_thunk: 字节集桥接槽未生成 thunk");
    }
    std::uint32_t get_offset = 0xFFFFFFFFu;
    for (const codegen::ProgramMethodInfo& method : object.methods) {
        if (method.tag == kC98Get) get_offset = method.offset;
    }
    if (get_offset == 0xFFFFFFFFu) {
        return fail("vtable_link_image_binary_thunk: `取n` 未发射");
    }
    std::uint32_t base = 0xFFFFFFFFu;
    for (const codegen::ProgramConstantFixup& fixup : object.const_fixups) {
        if (fixup.kind == 3 && fixup.offset < base) base = fixup.offset;
    }
    if (base == 0xFFFFFFFFu) {
        return fail("vtable_link_image_binary_thunk: 缺少 vtable const kind3");
    }
    const auto const_u32 = [&](std::uint32_t offset) {
        std::uint32_t value = 0;
        for (int i = 3; i >= 0; --i) {
            value = (value << 8) |
                    object.const_data[offset + static_cast<std::size_t>(i)];
        }
        return value;
    };
    if (const_u32(base + 8) != cover_thunk->offset) {
        return fail("vtable_link_image_binary_thunk: 字节集槽未指向 thunk");
    }
    if (const_u32(base + 16) != get_offset) {
        return fail(
            "vtable_link_image_binary_thunk: 无桥接槽不是裸方法偏移");
    }

    auto image = codegen::emit_link_image(program, object);
    if (!image.ok()) {
        return fail("vtable_link_image_binary_thunk: emit_link_image: " +
                    image.status().message());
    }
    const codegen::LinkImageSummary& summary = image.value().summary;
    if (!summary.unresolved_symbols.empty()) {
        return fail("vtable_link_image_binary_thunk: LinkImage 未解析符号 " +
                    summary.unresolved_symbols.front());
    }
    // slot0/1 + 覆盖/读取适配 thunk + 取n 裸方法 = 5 个非 0 槽。
    if (summary.const_fixups.size() != 5) {
        return fail("vtable_link_image_binary_thunk: const kind3 槽数 " +
                    std::to_string(summary.const_fixups.size()) + " != 5");
    }
    for (const codegen::LinkImageFixup& fixup : summary.const_fixups) {
        if (fixup.kind != 3) {
            return fail(
                "vtable_link_image_binary_thunk: vtable 槽 kind 不是 3");
        }
    }

    auto parsed = parse_coff_object(object.object);
    if (!parsed.ok()) return parsed.status();
    const ParsedCoff& coff = parsed.value();
    const std::size_t ecode_symbol = coff_find_symbol(coff, "ecode");
    if (ecode_symbol == static_cast<std::size_t>(-1)) {
        return fail("vtable_link_image_binary_thunk: ecode 节符号缺失");
    }
    const ParsedCoffSymbol& ecode_info = coff.symbols[ecode_symbol];
    if (ecode_info.section_number <= 0 ||
        static_cast<std::size_t>(ecode_info.section_number) >
            coff.sections.size()) {
        return fail("vtable_link_image_binary_thunk: ecode 节号非法");
    }
    const ParsedCoffSection& ecode =
        coff.sections[static_cast<std::size_t>(ecode_info.section_number - 1)];
    if (cover_thunk->offset + cover_thunk->size > ecode.data.size()) {
        return fail("vtable_link_image_binary_thunk: thunk 偏移越界");
    }
    const auto thunk_has = [&](std::vector<std::uint8_t> marker) {
        const auto begin = ecode.data.begin() + cover_thunk->offset;
        const auto end = begin + cover_thunk->size;
        return std::search(begin, end, marker.begin(), marker.end()) != end;
    };
    if (!thunk_has({0x55, 0x8B, 0xEC, 0x56, 0x57, 0x53})) {
        return fail("vtable_link_image_binary_thunk: thunk 未保存 ebx");
    }
    if (!thunk_has({0x8B, 0x44, 0x24, 0x04, 0xE8}) ||
        !thunk_has({0x8B, 0x44, 0x24, 0x08, 0xE8})) {
        return fail(
            "vtable_link_image_binary_thunk: 缺少字节集深拷贝 helper 调用");
    }
    if (!thunk_has({0x89, 0x44, 0x24, 0x0C, 0x8D, 0x44, 0x24, 0x0C, 0x89,
                    0x44, 0x24, 0x04}) ||
        !thunk_has({0x89, 0x44, 0x24, 0x10, 0x8D, 0x44, 0x24, 0x10, 0x89,
                    0x44, 0x24, 0x08})) {
        return fail("vtable_link_image_binary_thunk: 缺少槽地址桥接");
    }
    // LinkImage 槽基址 = ebp-(12 已压 + 8 槽) = ebp-20。
    if (!thunk_has({0x8B, 0x45, 0xEC, 0x50, 0xE8}) ||
        !thunk_has({0x8B, 0x45, 0xF0, 0x50, 0xE8})) {
        return fail(
            "vtable_link_image_binary_thunk: 缺少字节集槽当前值 MFree");
    }
    if (!thunk_has({0x8D, 0x65, 0xF4, 0x5B, 0x5F, 0x5E, 0x5D})) {
        return fail(
            "vtable_link_image_binary_thunk: 尾声未恢复 ebx/callee-saved");
    }
    if (!thunk_has({0xC2, 0x0C, 0x00})) {
        return fail("vtable_link_image_binary_thunk: 外部 ret N 不是 12");
    }
    if (r13_count_section_relocation(coff, ecode, "_krnl_MFree",
                                     cover_thunk->offset,
                                     cover_thunk->offset +
                                         cover_thunk->size) != 2) {
        return fail("vtable_link_image_binary_thunk: MFree 重定位数不是 2");
    }
    bool helper_malloc = false;
    bool helper_empty_bin = false;
    for (const ParsedCoffRelocation& relocation : ecode.relocations) {
        if (relocation.offset >= cover_thunk->offset) continue;
        const std::string target = relocation_target_name(coff, relocation);
        if (target == "_krnl_MMalloc") helper_malloc = true;
        if (target == "__ecxx_bin_subptr_empty" &&
            relocation.type == codegen::kCoffRelDir32) {
            helper_empty_bin = true;
        }
    }
    if (!helper_malloc || !helper_empty_bin) {
        return fail("vtable_link_image_binary_thunk: 缺少字节集深拷贝 helper");
    }

    // 运行级探针（LinkImage ecode JIT）：整体赋值形态，外部块 HeapAlloc，
    // 其副本承担全部释放。
    R14JitCode memory;
    if (auto jit = r14_prepare_ecode(coff, ecode, memory); !jit.ok()) {
        return fail("vtable_link_image_binary_thunk: " + jit.message());
    }
    C98External external_a = c98_make_external("AAA", 3);
    C98External external_b = c98_make_external("BBB", 3);
    if (external_a.block == nullptr || external_b.block == nullptr) {
        c98_free_external(external_a);
        c98_free_external(external_b);
        return fail("vtable_link_image_binary_thunk: 外部块分配失败");
    }
    w17_jit_clear_external();
    w17_jit_protect_external(external_a.block);
    w17_jit_protect_external(external_b.block);
    void* const entry =
        static_cast<std::uint8_t*>(memory.code) + cover_thunk->offset;
    Status status;
    for (int iteration = 0; iteration < 3 && status.ok(); ++iteration) {
        const std::int32_t frees_before = g_w17_free_count;
        g_w17_last_free_pointer = nullptr;
        ecxx_jit_invoke3i(
            entry, 0x1234,
            static_cast<int>(
                reinterpret_cast<std::intptr_t>(external_a.block)),
            static_cast<int>(
                reinterpret_cast<std::intptr_t>(external_b.block)));
        const std::int32_t freed = g_w17_free_count - frees_before;
        const bool last_is_external =
            g_w17_last_free_pointer == external_a.block ||
            g_w17_last_free_pointer == external_b.block;
        if (freed != 3 || last_is_external ||
            g_w17_freed_external_pointer != nullptr ||
            !c98_external_intact(external_a, "AAA") ||
            !c98_external_intact(external_b, "BBB")) {
            status = fail(
                "vtable_link_image_binary_thunk: 第 " +
                std::to_string(iteration + 1) + " 次调用不符（free=" +
                std::to_string(freed) + "，最后释放外部=" +
                (last_is_external ? "y" : "n") + "，外部被释放=" +
                (g_w17_freed_external_pointer != nullptr ? "y" : "n") +
                "；期望 free=3 且外部块完好）");
        }
    }
    w17_jit_clear_external();
    c98_free_external(external_a);
    c98_free_external(external_b);
    return status;
}

// ---------- C96-1：`&方法`/vtable thunk 的每方法“上次返回”槽 ----------
//
// ECL 为每个被 `&` 取址且返回文本/字节集的方法分配一个 4B 槽；thunk 在
// 释放形参槽之后 `MFree(上次返回)` → 保存本次返回（字节集存块基址，对外
// 返回 block+8），进程退出清理逐槽释放。ecxx 槽追加在全部全局之后，不复刻
// ECL `var+4` 起排覆盖第 2 个全局的缺陷。
// 证据：docs/reference/b95-thunk-byteset-return.md §2.3/§2.4/§2.6。
namespace {
std::string c96_slot_symbol(std::uint32_t tag) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string name = "__ecxx_ret_slot_";
    for (int shift = 28; shift >= 0; shift -= 4) {
        name.push_back(kHex[(tag >> static_cast<unsigned>(shift)) & 0x0Fu]);
    }
    return name;
}

}  // namespace

// 批 98（b98 §A.3/A.4）：LinkImage 头 +0x34 的 ECL 模块 ID 种子。
// 全部 0x0C 模块文件与记录（size + LastWriteTime FILETIME）一致时
// flags = head0 + 2*Σ(Σ space.count + 1)；任一陈旧时保持 head0 并告警。
Status test_linkimage_module_flags_formula() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("linkimage_module_flags: 无法创建临时目录");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"linkimage_module_flags\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string body =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n";
    Status status = w13b_write_project(
        directory, {{"配置.config.json", config}, {"代码/main.e.txt", body}});
    ast::Program program;
    if (status.ok()) status = w16_load_txt_probe(directory, program);

    // 实际模块文件：fresh 判定只比较 size + LastWriteTime（100ns tick）。
    const std::string module_path = common::path_join(directory, "mod.ec");
    const std::vector<std::uint8_t> module_bytes = {2, 0, 0, 0, 1, 2, 3, 4,
                                                    5, 6, 7, 8};
    if (status.ok()) status = common::write_all(module_path, module_bytes);
    std::uint64_t actual_size = 0;
    std::uint64_t actual_time = 0;
    if (status.ok()) {
        auto size = common::file_size(module_path);
        auto time = common::file_time(module_path);
        if (!size.ok() || !time.ok()) {
            status = common::Status::failure(
                "linkimage_module_flags: 无法读取模块文件元数据");
        } else {
            actual_size = size.value();
            actual_time = time.value();
        }
    }
    codegen::ProgramObjectOptions options;
    options.head0 = 0x10001;
    auto generated = status.ok()
                         ? codegen::generate_program_object(program, options)
                         : common::Result<codegen::ProgramObject>(status);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    if (!generated.ok()) {
        remove_directory_tree(directory);
        return generated.status();
    }
    const codegen::ProgramObject& object = generated.value();

    const auto make_feature = [&](std::uint32_t space_count) {
        codegen::LinkImageModuleFeature feature;
        feature.name = "mod";
        feature.file_path = module_path;
        feature.space_count = space_count;
        feature.record_file_size = static_cast<std::uint32_t>(actual_size);
        feature.record_file_time = actual_time;
        return feature;
    };
    const auto emit_flags = [&](const codegen::LinkImageOptions& li,
                                codegen::LinkImageSummary* summary)
        -> common::Status {
        auto image = codegen::emit_link_image(program, object, li);
        if (!image.ok()) return image.status();
        *summary = image.value().summary;
        return {};
    };

    const auto run_checks = [&]() -> Status {
    // 无模块：保持 head0。
    {
        codegen::LinkImageOptions li;
        codegen::LinkImageSummary summary;
        if (auto s = emit_flags(li, &summary); !s.ok()) return s;
        if (summary.flags != 0x10001u) {
            return fail("linkimage_module_flags: 无模块 flags=0x" +
                        common::format_hex_u32(summary.flags, 8));
        }
    }
    // 1 模块 fresh（space 5）：0x10001 + 2*(5+1) = 0x1000D。
    {
        codegen::LinkImageOptions li;
        li.modules.push_back(make_feature(5));
        codegen::LinkImageSummary summary;
        if (auto s = emit_flags(li, &summary); !s.ok()) return s;
        if (summary.flags != 0x1000Du) {
            return fail("linkimage_module_flags: 1 fresh flags=0x" +
                        common::format_hex_u32(summary.flags, 8));
        }
        if (!summary.warnings.empty()) {
            return fail("linkimage_module_flags: fresh 模块不应告警");
        }
    }
    // 2 模块 fresh（8+5）：0x10001 + 2*(9+6) = 0x1001F（R4 mm 实测）。
    {
        codegen::LinkImageOptions li;
        li.modules.push_back(make_feature(8));
        li.modules.push_back(make_feature(5));
        codegen::LinkImageSummary summary;
        if (auto s = emit_flags(li, &summary); !s.ok()) return s;
        if (summary.flags != 0x1001Fu) {
            return fail("linkimage_module_flags: 2 fresh flags=0x" +
                        common::format_hex_u32(summary.flags, 8));
        }
    }
    // 2 模块陈旧（LWT 差 1 tick）：保持 head0，且输出诊断。
    {
        codegen::LinkImageOptions li;
        li.modules.push_back(make_feature(8));
        codegen::LinkImageModuleFeature stale = make_feature(5);
        stale.record_file_time = actual_time + 1;
        li.modules.push_back(stale);
        codegen::LinkImageSummary summary;
        if (auto s = emit_flags(li, &summary); !s.ok()) return s;
        if (summary.flags != 0x10001u) {
            return fail("linkimage_module_flags: stale flags=0x" +
                        common::format_hex_u32(summary.flags, 8));
        }
        if (summary.warnings.empty()) {
            return fail("linkimage_module_flags: 陈旧模块缺少诊断");
        }
    }
    return {};
    };
    const Status result = run_checks();
    remove_directory_tree(directory);
    return result;
}

Status test_subptr_return_slot() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("subptr_return_slot: cannot create temp directory");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"subptr_return_slot\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"SubPtr return slot\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string body =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".全局变量 gt, 文本型\n"
        ".全局变量 gb, 字节集\n"
        "\n"
        ".程序集 程序集1, , SubPtr return slot\n"
        "\n"
        ".子程序 取文本, 文本型\n"
        "    返回 (gt)\n"
        "\n"
        ".子程序 取字节, 字节集\n"
        "    返回 (gb)\n"
        "\n"
        ".子程序 取整数, 整数型\n"
        "    返回 (7)\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 p1, 子程序指针\n"
        ".局部变量 p2, 子程序指针\n"
        ".局部变量 p3, 子程序指针\n"
        "    p1 ＝ &取文本\n"
        "    p2 ＝ &取字节\n"
        "    p3 ＝ &取整数\n"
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

    // 只有文本/字节集返回目标获得槽（整数目标无槽）。
    if (object.subptr_return_slot_symbols.size() != 2) {
        return fail("subptr_return_slot: 槽数=" +
                    std::to_string(object.subptr_return_slot_symbols.size()) +
                    "（期望 2：文本+字节集）");
    }
    std::uint32_t text_tag = 0;
    std::uint32_t binary_tag = 0;
    std::uint32_t int_tag = 0;
    for (const ast::Method& method : program.methods) {
        const std::string name = std::string(ast::string_at(program, method.name));
        if (name == "取文本") text_tag = method.tag;
        if (name == "取字节") binary_tag = method.tag;
        if (name == "取整数") int_tag = method.tag;
    }
    if (text_tag == 0 || binary_tag == 0 || int_tag == 0) {
        return fail("subptr_return_slot: 目标方法 TAG 缺失");
    }
    const auto slot_listed = [&](std::uint32_t tag) {
        const std::string expected = c96_slot_symbol(tag);
        return std::find(object.subptr_return_slot_symbols.begin(),
                         object.subptr_return_slot_symbols.end(),
                         expected) != object.subptr_return_slot_symbols.end();
    };
    if (!slot_listed(text_tag) || !slot_listed(binary_tag)) {
        return fail("subptr_return_slot: 文本/字节集槽符号缺失");
    }
    if (slot_listed(int_tag)) {
        return fail("subptr_return_slot: 整数返回目标不应分配槽");
    }

    auto parsed = parse_coff_object(object.object);
    if (!parsed.ok()) return parsed.status();
    const ParsedCoff& coff = parsed.value();

    // 整数 thunk：无槽访问、无 MFree，字节形状不变。
    const codegen::ProgramMethodInfo* int_thunk = nullptr;
    const codegen::ProgramMethodInfo* text_thunk = nullptr;
    const codegen::ProgramMethodInfo* binary_thunk = nullptr;
    for (const codegen::ProgramMethodInfo& thunk : object.subptr_thunks) {
        if (thunk.tag == int_tag) int_thunk = &thunk;
        if (thunk.tag == text_tag) text_thunk = &thunk;
        if (thunk.tag == binary_tag) binary_thunk = &thunk;
    }
    if (int_thunk == nullptr || text_thunk == nullptr ||
        binary_thunk == nullptr) {
        return fail("subptr_return_slot: 缺少 SubPtr thunk");
    }
    const ParsedCoffSection* text = nullptr;
    for (const ParsedCoffSection& section : coff.sections) {
        if (section.name == ".text") text = &section;
    }
    if (text == nullptr) return fail("subptr_return_slot: 缺少 .text 节");
    const auto count_slot_accesses = [&](const codegen::ProgramMethodInfo& thunk) {
        std::size_t count = 0;
        for (const ParsedCoffRelocation& relocation : text->relocations) {
            if (relocation.offset < thunk.offset ||
                relocation.offset >= thunk.offset + thunk.size) {
                continue;
            }
            const std::string target =
                relocation_target_name(coff, relocation);
            if (target.rfind("__ecxx_ret_slot_", 0) == 0) ++count;
        }
        return count;
    };
    if (count_slot_accesses(*int_thunk) != 0) {
        return fail("subptr_return_slot: 整数 thunk 出现返回槽访问");
    }
    if (count_slot_accesses(*text_thunk) != 2 ||
        count_slot_accesses(*binary_thunk) != 2) {
        return fail("subptr_return_slot: 文本/字节集 thunk 槽访问不是 2 次");
    }
    const auto count_mfree = [&](const codegen::ProgramMethodInfo& thunk) {
        return r13_count_section_relocation(coff, *text, "_krnl_MFree",
                                            thunk.offset,
                                            thunk.offset + thunk.size);
    };
    if (count_mfree(*int_thunk) != 0) {
        return fail("subptr_return_slot: 整数 thunk 出现 MFree");
    }

    // JIT：全局槽由测试写入，thunk 直接调用；文本/字节集返回深拷贝
    // （MMalloc），thunk 保存并释放“上次返回”。
    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    std::string global_text_symbol;
    std::string global_binary_symbol;
    for (const codegen::DataVariable& variable : layout.value().variables) {
        if (variable.type == codegen::ValueType::Text) {
            global_text_symbol = variable.symbol;
        } else if (variable.type == codegen::ValueType::Binary) {
            global_binary_symbol = variable.symbol;
        }
    }
    if (global_text_symbol.empty() || global_binary_symbol.empty()) {
        return fail("subptr_return_slot: 全局符号缺失");
    }
    C96JitMemory memory;
    if (auto jit = c96_prepare_jit(coff, memory); !jit.ok()) return jit;
    auto* global_text =
        c96_symbol_address(coff, memory, global_text_symbol);
    auto* global_binary =
        c96_symbol_address(coff, memory, global_binary_symbol);
    auto* text_slot = c96_symbol_address(
        coff, memory, c96_slot_symbol(text_tag));
    auto* binary_slot = c96_symbol_address(
        coff, memory, c96_slot_symbol(binary_tag));
    if (global_text == nullptr || global_binary == nullptr ||
        text_slot == nullptr || binary_slot == nullptr) {
        return fail("subptr_return_slot: JIT 符号地址缺失");
    }

    char* external_text = static_cast<char*>(ecxx_jit_malloc(4));
    if (external_text == nullptr) {
        return fail("subptr_return_slot: 外部文本分配失败");
    }
    std::memcpy(external_text, "ABC", 4);
    std::memcpy(global_text, &external_text, 4);
    // 字节集块：[+0] 引用计数、[+4] 长度、[+8] 数据。
    auto* external_binary =
        static_cast<std::uint8_t*>(ecxx_jit_malloc(11));
    if (external_binary == nullptr) {
        std::free(external_text);
        return fail("subptr_return_slot: 外部字节集分配失败");
    }
    const std::uint32_t ref_count = 1;
    const std::uint32_t binary_len = 3;
    std::memcpy(external_binary, &ref_count, 4);
    std::memcpy(external_binary + 4, &binary_len, 4);
    std::memcpy(external_binary + 8, "xyz", 3);
    const std::uint32_t external_binary_address =
        static_cast<std::uint32_t>(
            reinterpret_cast<std::uintptr_t>(external_binary));
    std::memcpy(global_binary, &external_binary_address, 4);

    auto* text_entry =
        static_cast<std::uint8_t*>(memory.text) + text_thunk->offset;
    const std::int32_t frees_before = g_w17_free_count;
    g_w17_last_free_pointer = nullptr;
    auto* first_text = reinterpret_cast<char*>(static_cast<std::uintptr_t>(
        static_cast<std::uint32_t>(ecxx_jit_invoke0(text_entry))));
    std::uint32_t stored = 0;
    std::memcpy(&stored, text_slot, 4);
    const bool first_matches = stored == static_cast<std::uint32_t>(
                                           reinterpret_cast<std::uintptr_t>(
                                               first_text));
    const bool first_content =
        first_text != nullptr && std::strcmp(first_text, "ABC") == 0;
    const std::int32_t frees_after_first = g_w17_free_count;
    g_w17_last_free_pointer = nullptr;
    auto* second_text = reinterpret_cast<char*>(static_cast<std::uintptr_t>(
        static_cast<std::uint32_t>(ecxx_jit_invoke0(text_entry))));
    const bool second_freed_previous =
        g_w17_free_count == frees_after_first + 1 &&
        g_w17_last_free_pointer == first_text;
    std::memcpy(&stored, text_slot, 4);
    const bool second_matches =
        stored == static_cast<std::uint32_t>(
                      reinterpret_cast<std::uintptr_t>(second_text));
    const bool second_content =
        second_text != nullptr && std::strcmp(second_text, "ABC") == 0;
    g_w17_last_free_pointer = nullptr;
    auto* third_text = reinterpret_cast<char*>(static_cast<std::uintptr_t>(
        static_cast<std::uint32_t>(ecxx_jit_invoke0(text_entry))));
    const bool third_freed_previous =
        g_w17_free_count == frees_after_first + 2 &&
        g_w17_last_free_pointer == second_text;
    const bool third_content =
        third_text != nullptr && std::strcmp(third_text, "ABC") == 0;
    const bool external_text_intact =
        std::strcmp(external_text, "ABC") == 0;
    if (frees_after_first != frees_before || !first_matches ||
        !first_content || !second_freed_previous || !second_matches ||
        !second_content || !third_freed_previous || !third_content ||
        !external_text_intact) {
        return fail(
            "subptr_return_slot: 文本返回槽不符（free=" +
            std::to_string(frees_after_first - frees_before) + "/" +
            std::to_string(g_w17_free_count - frees_after_first) +
            "，槽/内容=" + (first_matches ? "y" : "n") + "/" +
            (first_content ? "y" : "n") + "，外部文本完好=" +
            (external_text_intact ? "y" : "n") + "）");
    }

    auto* binary_entry =
        static_cast<std::uint8_t*>(memory.text) + binary_thunk->offset;
    const std::int32_t binary_frees_before = g_w17_free_count;
    auto* first_binary = reinterpret_cast<std::uint8_t*>(
        static_cast<std::uintptr_t>(static_cast<std::uint32_t>(
            ecxx_jit_invoke0(binary_entry))));
    std::uint32_t first_binary_len_read = 0;
    if (first_binary != nullptr) {
        std::memcpy(&first_binary_len_read, first_binary - 4, 4);
    }
    auto* first_binary_base =
        first_binary != nullptr ? first_binary - 8 : nullptr;
    std::memcpy(&stored, binary_slot, 4);
    const bool binary_slot_base =
        stored == static_cast<std::uint32_t>(
                      reinterpret_cast<std::uintptr_t>(first_binary_base));
    const bool binary_content =
        first_binary != nullptr && first_binary_len_read == binary_len &&
        std::memcmp(first_binary, "xyz", 3) == 0;
    const std::int32_t binary_frees_after_first = g_w17_free_count;
    g_w17_last_free_pointer = nullptr;
    auto* second_binary = reinterpret_cast<std::uint8_t*>(
        static_cast<std::uintptr_t>(static_cast<std::uint32_t>(
            ecxx_jit_invoke0(binary_entry))));
    const bool binary_freed_previous =
        g_w17_free_count == binary_frees_after_first + 1 &&
        g_w17_last_free_pointer == first_binary_base;
    const bool binary_second_valid =
        second_binary != nullptr && second_binary != first_binary;
    const bool external_binary_intact =
        std::memcmp(external_binary + 8, "xyz", 3) == 0 &&
        *reinterpret_cast<const std::uint32_t*>(external_binary + 4) ==
            binary_len;
    if (binary_frees_after_first != binary_frees_before ||
        !binary_slot_base || !binary_content || !binary_freed_previous ||
        !binary_second_valid || !external_binary_intact) {
        return fail(
            "subptr_return_slot: 字节集返回槽不符（free=" +
            std::to_string(binary_frees_after_first - binary_frees_before) +
            "/" + std::to_string(g_w17_free_count -
                                 binary_frees_after_first) +
            "，槽=块基址 " + (binary_slot_base ? "y" : "n") + "，长度=" +
            std::to_string(first_binary_len_read) + "，外部完好=" +
            (external_binary_intact ? "y" : "n") + "）");
    }

    // first_text/second_text 已由后一次调用的槽 MFree 释放；只回收最后
    // 一次返回（槽仍持有，进程退出时由清理片/OS 回收）。
    if (third_text != nullptr) std::free(third_text);
    if (second_binary != nullptr) std::free(second_binary - 8);
    std::free(external_text);
    std::free(external_binary);
    return {};
}

// LinkImage：返回槽追加在全部全局之后（var size = 全局 + 4*N），退出清理
// 片段逐槽 MFree 并注册给 MOtherHelp(3)。
Status test_linkimage_subptr_return_slot() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("linkimage_subptr_return_slot: cannot create temp dir");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"linkimage_return_slot\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"LinkImage return slot\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string body =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".全局变量 gt, 文本型\n"
        "\n"
        ".程序集 程序集1, , LinkImage return slot\n"
        "\n"
        ".子程序 取文本, 文本型\n"
        "    返回 (gt)\n"
        "\n"
        ".子程序 取整数, 整数型\n"
        "    返回 (7)\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 p1, 子程序指针\n"
        ".局部变量 p2, 子程序指针\n"
        "    p1 ＝ &取文本\n"
        "    p2 ＝ &取整数\n"
        "    返回 (0)\n";
    Status status = w13b_write_project(
        directory, {{"配置.config.json", config},
                    {"代码/main.e.txt", body}});
    ast::Program program;
    if (status.ok()) status = w16_load_txt_probe(directory, program);
    codegen::ProgramObjectOptions options;
    options.export_link_image_data = true;
    auto generated =
        status.ok() ? codegen::generate_program_object(program, options)
                    : common::Result<codegen::ProgramObject>(status);
    remove_directory_tree(directory);
    if (!status.ok()) return status;
    if (!generated.ok()) return generated.status();
    const codegen::ProgramObject& object = generated.value();
    if (object.subptr_return_slot_symbols.size() != 1) {
        return fail("linkimage_subptr_return_slot: 槽数=" +
                    std::to_string(object.subptr_return_slot_symbols.size()) +
                    "（期望 1）");
    }
    const std::string slot_symbol = object.subptr_return_slot_symbols.front();
    bool slot_in_var = false;
    for (const codegen::ProgramDataSymbol& symbol : object.data_symbols) {
        if (symbol.symbol == slot_symbol) {
            slot_in_var = true;
            if (symbol.offset != object.data_size) {
                return fail(
                    "linkimage_subptr_return_slot: 槽偏移=" +
                    std::to_string(symbol.offset) + "（期望全局之后 " +
                    std::to_string(object.data_size) + "）");
            }
        }
    }
    if (!slot_in_var) {
        return fail("linkimage_subptr_return_slot: 槽未进入 var 符号表");
    }
    auto image = codegen::emit_link_image(program, object);
    if (!image.ok()) {
        return fail("linkimage_subptr_return_slot: emit_link_image: " +
                    image.status().message());
    }
    const codegen::LinkImageSummary& summary = image.value().summary;
    if (summary.var_size != object.data_size + 4u) {
        return fail("linkimage_subptr_return_slot: var_size=" +
                    std::to_string(summary.var_size) + "（期望 " +
                    std::to_string(object.data_size + 4u) + "）");
    }
    for (const std::string& warning : summary.warnings) {
        if (warning.find(slot_symbol) != std::string::npos) {
            return fail("linkimage_subptr_return_slot: 槽重定位未解析: " +
                        warning);
        }
    }
    const codegen::LinkImageRecordInfo* code_record = nullptr;
    for (const codegen::LinkImageRecordInfo& record : summary.records) {
        if (record.name == "code") code_record = &record;
    }
    if (code_record == nullptr) {
        return fail("linkimage_subptr_return_slot: 缺少 code 记录");
    }
    const std::vector<std::uint8_t>& bytes = image.value().bytes;
    // 启动桩 `push <cleanup>` 的立即数即第一个 kind3 fixup（code 数据偏移）。
    std::uint32_t cleanup_operand = 0xFFFFFFFFu;
    for (const codegen::LinkImageFixup& fixup : summary.fixups) {
        if (fixup.kind != 3 || fixup.code_offset < summary.startup_offset) {
            continue;
        }
        if (cleanup_operand == 0xFFFFFFFFu ||
            fixup.code_offset < cleanup_operand) {
            cleanup_operand = fixup.code_offset;
        }
    }
    if (cleanup_operand == 0xFFFFFFFFu) {
        return fail("linkimage_subptr_return_slot: 缺少清理片段 push fixup");
    }
    const std::size_t push_operand =
        static_cast<std::size_t>(code_record->data_offset) +
        cleanup_operand;
    std::uint32_t cleanup_offset = 0;
    if (push_operand + 4 > bytes.size()) {
        return fail("linkimage_subptr_return_slot: 启动桩越界");
    }
    std::memcpy(&cleanup_offset, bytes.data() + push_operand, 4);
    if (cleanup_offset == 0 ||
        static_cast<std::size_t>(code_record->data_offset) +
                cleanup_offset + 1 >
            bytes.size()) {
        return fail("linkimage_subptr_return_slot: 清理片段偏移非法");
    }
    if (bytes[code_record->data_offset + cleanup_offset] != 0xA1) {
        return fail("linkimage_subptr_return_slot: 清理片段不以 mov eax,[slot] 开头");
    }
    bool slot_kind2 = false;
    for (const codegen::LinkImageFixup& fixup : summary.fixups) {
        if (fixup.kind == 2 &&
            fixup.code_offset == cleanup_offset + 1u) {
            slot_kind2 = true;
        }
    }
    if (!slot_kind2) {
        return fail("linkimage_subptr_return_slot: 清理片段槽访问不是 kind2");
    }
    return {};
}

// B98-3：DLL 文本/字节集返回槽按导出独立（ECL 实测每导出一个 4B 槽），
// 不再使用单一全局 `ecxx_dll_text_ret`。COFF 断言 relocation 符号互异且
// 无全局名；LinkImage 断言 var 追加 4*N 字节、thunk push 的槽偏移互异、
// 清理片段逐槽释放。
Status test_b98_dll_per_export_return_slots() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b98_dll_per_export_slots: cannot create temp dir");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 2,\n"
        "    \"名称\": \"b98_slots\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"per export return slots\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string body =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        "\n"
        ".子程序 A, 文本型, 公开\n"
        "    返回 (“abc”)\n"
        "\n"
        ".子程序 B, 字节集, 公开\n"
        "    返回 (到字节集 (“xy”))\n"
        "\n"
        ".子程序 C, 整数型, 公开\n"
        "    返回 (1)\n";
    Status status = w13b_write_project(
        directory, {{"配置.config.json", config},
                    {"代码/main.e.txt", body}});
    ast::Program program;
    if (status.ok()) status = w16_load_txt_probe(directory, program);
    remove_directory_tree(directory);
    if (!status.ok()) return status;

    const auto find_tag = [&](std::string_view name,
                              std::uint32_t& tag) -> bool {
        for (const ast::Method& method : program.methods) {
            if (ast::string_at(program, method.name) == name) {
                tag = method.tag;
                return true;
            }
        }
        return false;
    };
    std::uint32_t tag_a = 0, tag_b = 0, tag_c = 0;
    if (!find_tag("A", tag_a) || !find_tag("B", tag_b) ||
        !find_tag("C", tag_c)) {
        return fail("b98_dll_per_export_slots: 方法 TAG 缺失");
    }
    std::vector<codegen::DllExportSpec> specs;
    specs.push_back({tag_a, 0, "A", codegen::DllExportKind::kText, {}});
    specs.push_back({tag_b, 0, "B", codegen::DllExportKind::kBinary, {}});
    specs.push_back({tag_c, 0, "C", codegen::DllExportKind::kInt32, {}});

    // ---- COFF 静态 DLL：无全局槽符号，每导出一个 ecxx_dll_text_ret_<i> ----
    codegen::ProgramObjectOptions coff_options;
    coff_options.dll_output = true;
    coff_options.prune_methods = false;  // 公开导出未被启动方法引用
    coff_options.dll_exports = specs;
    auto coff = codegen::generate_program_object(program, coff_options);
    if (!coff.ok()) {
        return fail("b98_dll_per_export_slots: COFF codegen: " +
                    coff.status().message());
    }
    // COFF 产物直接解析：每导出槽符号存在且 `.data` 偏移互异（4*i）；
    // 旧单一全局符号必须消失。
    auto parsed_coff = parse_coff_object(coff.value().object);
    if (!parsed_coff.ok()) return parsed_coff.status();
    const std::size_t slot0 =
        coff_find_symbol(parsed_coff.value(), "ecxx_dll_text_ret_0");
    const std::size_t slot1 =
        coff_find_symbol(parsed_coff.value(), "ecxx_dll_text_ret_1");
    if (slot0 == static_cast<std::size_t>(-1) ||
        slot1 == static_cast<std::size_t>(-1)) {
        return fail("b98_dll_per_export_slots: COFF 缺少每导出返回槽符号");
    }
    if (coff_find_symbol(parsed_coff.value(), "ecxx_dll_text_ret") !=
        static_cast<std::size_t>(-1)) {
        return fail("b98_dll_per_export_slots: COFF 仍定义单一全局槽");
    }
    const ParsedCoffSymbol& symbol0 = parsed_coff.value().symbols[slot0];
    const ParsedCoffSymbol& symbol1 = parsed_coff.value().symbols[slot1];
    if (symbol0.section_number != symbol1.section_number ||
        symbol0.value == symbol1.value) {
        return fail("b98_dll_per_export_slots: COFF 返回槽地址相同/异节");
    }

    // ---- LinkImage（动态/独立 DLL）：var 尾追加 4*N，push 偏移互异 ----
    codegen::ProgramObjectOptions image_object_options;
    image_object_options.export_link_image_data = true;
    image_object_options.prune_methods = false;
    auto image_object =
        codegen::generate_program_object(program, image_object_options);
    if (!image_object.ok()) {
        return fail("b98_dll_per_export_slots: LinkImage object: " +
                    image_object.status().message());
    }
    codegen::LinkImageOptions image_options;
    image_options.dll = true;
    image_options.dll_exports = specs;
    auto image = codegen::emit_link_image(program, image_object.value(),
                                          image_options);
    if (!image.ok()) {
        return fail("b98_dll_per_export_slots: emit_link_image: " +
                    image.status().message());
    }
    const codegen::LinkImageSummary& summary = image.value().summary;
    const std::uint32_t expected_var =
        static_cast<std::uint32_t>(image_object.value().data_size) + 8u;
    if (summary.var_size != expected_var) {
        return fail("b98_dll_per_export_slots: LinkImage var_size=" +
                    std::to_string(summary.var_size) + "（期望 " +
                    std::to_string(expected_var) + "）");
    }
    const codegen::LinkImageRecordInfo* code_record = nullptr;
    for (const codegen::LinkImageRecordInfo& record : summary.records) {
        if (record.name == "code") code_record = &record;
    }
    if (code_record == nullptr) {
        return fail("b98_dll_per_export_slots: 缺少 code 记录");
    }
    const std::uint8_t* code_bytes =
        image.value().bytes.data() + code_record->data_offset;
    std::vector<std::uint32_t> push_slots;
    std::vector<std::uint32_t> cleanup_slots;
    const auto note_slot = [&](std::vector<std::uint32_t>& out,
                               std::uint32_t value) {
        if (value < image_object.value().data_size ||
            value >= summary.var_size) {
            return;
        }
        if (std::find(out.begin(), out.end(), value) == out.end()) {
            out.push_back(value);
        }
    };
    for (std::uint32_t i = 0; i + 6 <= code_record->data_size; ++i) {
        std::uint32_t operand = 0;
        if (code_bytes[i] == 0xFF && code_bytes[i + 1] == 0x35) {
            // FF 35 disp32：ModRM 之后的 4B 位移。
            std::memcpy(&operand, code_bytes + i + 2, 4);
            note_slot(push_slots, operand);
        } else if (code_bytes[i] == 0xA1) {
            // A1 moffs32：操作码后直接是 4B 线性地址（无 ModRM）。
            std::memcpy(&operand, code_bytes + i + 1, 4);
            note_slot(cleanup_slots, operand);
        }
    }
    if (push_slots.size() != 2) {
        return fail("b98_dll_per_export_slots: LinkImage 返回槽引用数=" +
                    std::to_string(push_slots.size()) + "（期望 2）");
    }
    if (push_slots[0] == push_slots[1]) {
        return fail("b98_dll_per_export_slots: LinkImage 返回槽偏移重复");
    }
    if (cleanup_slots.size() != 2 ||
        cleanup_slots[0] == cleanup_slots[1]) {
        return fail("b98_dll_per_export_slots: 清理片段未逐槽释放 n=" +
                    std::to_string(cleanup_slots.size()));
    }
    return {};
}

// C96-1 退出清理缺口：COFF `--static`（含静态 DLL）与 LinkImage DLL。
//
// ECL 1.2.5.7 实测：
//   * 静态 exe/DLL 的 `_EStartup` 把 ecode 内清理桩注册给 MOtherHelp(3)，
//     桩逐槽 `mov ebx,[evar]; test; je; push; MFree`（tmp/w2 ECL OBJ）；
//     静态 exe 的桩在正常退出时被 krnln 调用（gdb 断点命中）。
//   * 动态 DLL 启动桩 `mov eax,<cleanup>; ret` 返回槽清理桩，loader 在
//     PROCESS_DETACH 调用（ECL dll_ecl_dyn.dll 0x1000645a；ecxx
//     loader.cpp DllMain detach `[state+4]`）。
// 本用例验证 ecxx 两处都不再泄漏：COFF 启动桩注册清理桩并可 JIT 逐槽
// 释放；LinkImage DLL 的启动桩返回值指向槽清理片段（不是空 `C3`）。
Status test_subptr_return_slot_exit_cleanup() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("subptr_return_slot_exit_cleanup: cannot create temp dir");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"subptr_return_slot_exit_cleanup\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"return slot exit cleanup\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string body =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".全局变量 gt, 文本型\n"
        ".全局变量 gb, 字节集\n"
        "\n"
        ".程序集 程序集1, , SubPtr exit cleanup\n"
        "\n"
        ".子程序 取文本, 文本型\n"
        "    返回 (gt)\n"
        "\n"
        ".子程序 取字节, 字节集\n"
        "    返回 (gb)\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 p1, 子程序指针\n"
        ".局部变量 p2, 子程序指针\n"
        "    p1 ＝ &取文本\n"
        "    p2 ＝ &取字节\n"
        "    返回 (0)\n";
    Status status = w13b_write_project(
        directory, {{"配置.config.json", config},
                    {"代码/main.e.txt", body}});
    ast::Program program;
    if (status.ok()) status = w16_load_txt_probe(directory, program);

    // ---- COFF（静态 exe / 静态 DLL 同一 _EStartup 模板） ----
    codegen::ProgramObjectOptions coff_options;
    auto coff_generated =
        status.ok() ? codegen::generate_program_object(program, coff_options)
                    : common::Result<codegen::ProgramObject>(status);
    // ---- LinkImage（DLL 视图需要 var/code/重定位） ----
    codegen::ProgramObjectOptions li_options;
    li_options.export_link_image_data = true;
    auto li_generated =
        status.ok() ? codegen::generate_program_object(program, li_options)
                    : common::Result<codegen::ProgramObject>(status);
    remove_directory_tree(directory);
    if (!status.ok()) return status;
    if (!coff_generated.ok()) return coff_generated.status();
    if (!li_generated.ok()) return li_generated.status();
    const codegen::ProgramObject& coff_object = coff_generated.value();
    const codegen::ProgramObject& li_object = li_generated.value();
    if (coff_object.subptr_return_slot_symbols.size() != 2 ||
        li_object.subptr_return_slot_symbols.size() != 2) {
        return fail("subptr_return_slot_exit_cleanup: 槽数不是 2");
    }

    auto parsed = parse_coff_object(coff_object.object);
    if (!parsed.ok()) return parsed.status();
    const ParsedCoff& coff = parsed.value();
    const std::size_t startup_index = coff_find_symbol(coff, "_EStartup");
    if (startup_index == static_cast<std::size_t>(-1)) {
        return fail("subptr_return_slot_exit_cleanup: 缺少 _EStartup");
    }
    const ParsedCoffSymbol& startup_symbol = coff.symbols[startup_index];
    if (startup_symbol.section_number <= 0 ||
        static_cast<std::size_t>(startup_symbol.section_number) >
            coff.sections.size()) {
        return fail("subptr_return_slot_exit_cleanup: _EStartup 节非法");
    }
    const ParsedCoffSection& text =
        coff.sections[static_cast<std::size_t>(
            startup_symbol.section_number - 1)];
    const std::uint32_t startup_offset = startup_symbol.value;
    if (startup_offset + 24 > text.data.size()) {
        return fail("subptr_return_slot_exit_cleanup: 启动桩越界");
    }
    std::uint32_t cleanup_offset = 0;
    std::memcpy(&cleanup_offset, text.data.data() + startup_offset + 19, 4);
    if (cleanup_offset == startup_offset - 1) {
        return fail("subptr_return_slot_exit_cleanup: COFF 仍注册 E-1 空桩");
    }
    bool ecode_relocation = false;
    for (const ParsedCoffRelocation& relocation : text.relocations) {
        if (relocation.offset == startup_offset + 19 &&
            relocation_target_name(coff, relocation) == "ecode") {
            ecode_relocation = true;
        }
    }
    if (!ecode_relocation) {
        return fail("subptr_return_slot_exit_cleanup: 清理桩缺 ecode 重定位");
    }
    // 布局：用户方法 | 清理桩 | C3 C3 | 启动桩。桩以 A1 开头、C3 结尾，
    // 两槽各三次重定位（A1 读槽 DIR32 + REL32 _krnl_MFree + C7 05 清零
    // DIR32；释放后清零使清理幂等）。
    const std::uint32_t stub_end = startup_offset - 2;
    if (stub_end > text.data.size() || cleanup_offset >= stub_end ||
        text.data[cleanup_offset] != 0xA1 ||
        text.data[stub_end - 1] != 0xC3) {
        return fail("subptr_return_slot_exit_cleanup: COFF 清理桩形状不符");
    }
    std::size_t slot_loads = 0;
    std::size_t mfree_calls = 0;
    for (const ParsedCoffRelocation& relocation : text.relocations) {
        if (relocation.offset < cleanup_offset ||
            relocation.offset >= stub_end) {
            continue;
        }
        const std::string target = relocation_target_name(coff, relocation);
        if (target.rfind("__ecxx_ret_slot_", 0) == 0) ++slot_loads;
        if (target == "_krnl_MFree") ++mfree_calls;
    }
    if (slot_loads != 4 || mfree_calls != 2) {
        return fail("subptr_return_slot_exit_cleanup: COFF 桩槽访问/MFree=" +
                    std::to_string(slot_loads) + "/" +
                    std::to_string(mfree_calls) + "（期望 2/2）");
    }
    // JIT 直调清理桩：两槽各放一个块，调用后都 MFree；空槽跳过。
    C96JitMemory memory;
    if (auto jit = c96_prepare_jit(coff, memory); !jit.ok()) return jit;
    std::vector<std::uint8_t*> slot_targets;
    for (const std::string& symbol : coff_object.subptr_return_slot_symbols) {
        auto* slot = c96_symbol_address(coff, memory, symbol);
        if (slot == nullptr) {
            return fail("subptr_return_slot_exit_cleanup: 槽符号地址缺失");
        }
        slot_targets.push_back(slot);
    }
    auto* block0 = static_cast<std::uint8_t*>(ecxx_jit_malloc(8));
    auto* block1 = static_cast<std::uint8_t*>(ecxx_jit_malloc(8));
    if (block0 == nullptr || block1 == nullptr) {
        return fail("subptr_return_slot_exit_cleanup: JIT 分配失败");
    }
    const std::uint32_t address0 = static_cast<std::uint32_t>(
        reinterpret_cast<std::uintptr_t>(block0));
    const std::uint32_t address1 = static_cast<std::uint32_t>(
        reinterpret_cast<std::uintptr_t>(block1));
    std::memcpy(slot_targets[0], &address0, 4);
    std::memcpy(slot_targets[1], &address1, 4);
    auto* cleanup_entry =
        static_cast<std::uint8_t*>(memory.text) + cleanup_offset;
    g_w17_last_free_pointer = nullptr;
    const std::int32_t before = g_w17_free_count;
    ecxx_jit_invoke0(cleanup_entry);
    const bool freed_both =
        g_w17_free_count == before + 2 && g_w17_last_free_pointer == block1;
    if (!freed_both) {
        return fail("subptr_return_slot_exit_cleanup: COFF 清理桩未逐槽释放");
    }
    // 槽清空后再调一次：test/je 分支跳过，不再 MFree。
    const std::uint32_t zero = 0;
    std::memcpy(slot_targets[0], &zero, 4);
    std::memcpy(slot_targets[1], &zero, 4);
    const std::int32_t after_first = g_w17_free_count;
    ecxx_jit_invoke0(cleanup_entry);
    if (g_w17_free_count != after_first) {
        return fail("subptr_return_slot_exit_cleanup: 空槽未跳过 MFree");
    }

    // ---- LinkImage DLL：启动桩返回值 = 槽清理片段的 kind3 偏移 ----
    codegen::LinkImageOptions dll_options;
    dll_options.dll = true;
    auto image = codegen::emit_link_image(program, li_object, dll_options);
    if (!image.ok()) {
        return fail("subptr_return_slot_exit_cleanup: emit_link_image DLL: " +
                    image.status().message());
    }
    const codegen::LinkImageSummary& summary = image.value().summary;
    const codegen::LinkImageRecordInfo* code_record = nullptr;
    for (const codegen::LinkImageRecordInfo& record : summary.records) {
        if (record.name == "code") code_record = &record;
    }
    if (code_record == nullptr) {
        return fail("subptr_return_slot_exit_cleanup: DLL 缺少 code 记录");
    }
    const std::vector<std::uint8_t>& bytes = image.value().bytes;
    const std::size_t code_start = code_record->data_offset;
    const std::uint32_t startup = summary.startup_offset;
    if (code_start + startup + 18 > bytes.size() ||
        bytes[code_start + startup] != 0xFC) {
        return fail("subptr_return_slot_exit_cleanup: DLL 启动桩形状不符");
    }
    // cld;fninit(3) + call first C3(5) + call _启动子程序(5) + B8 + imm32。
    // （该工程全局无初始值，没有 init 片段调用。）
    const std::size_t mov_operand = code_start + startup + 14;
    if (bytes[mov_operand - 1] != 0xB8) {
        return fail("subptr_return_slot_exit_cleanup: DLL 启动桩缺 mov eax");
    }
    std::uint32_t dll_cleanup = 0;
    std::memcpy(&dll_cleanup, bytes.data() + mov_operand, 4);
    if (dll_cleanup == startup - 1) {
        return fail("subptr_return_slot_exit_cleanup: DLL 仍返回空 C3 桩");
    }
    if (code_start + dll_cleanup + 1 > bytes.size() ||
        bytes[code_start + dll_cleanup] != 0xA1) {
        return fail("subptr_return_slot_exit_cleanup: DLL 清理片段非法");
    }
    bool dll_kind3 = false;
    std::size_t dll_slot_sites = 0;
    for (const codegen::LinkImageFixup& fixup : summary.fixups) {
        if (fixup.kind == 3 &&
            fixup.code_offset == mov_operand - code_start) {
            dll_kind3 = true;
        }
        if (fixup.kind == 2 && fixup.code_offset >= dll_cleanup &&
            fixup.code_offset < code_record->data_size) {
            ++dll_slot_sites;
        }
    }
    if (!dll_kind3) {
        return fail("subptr_return_slot_exit_cleanup: DLL 清理桩缺 kind3");
    }
    // 每槽两个 kind2：读槽（A1）+ 释放后清零（C7 05），共 2 槽 = 4。
    if (dll_slot_sites != 4) {
        return fail("subptr_return_slot_exit_cleanup: DLL 清理片段槽数=" +
                    std::to_string(dll_slot_sites) + "（期望 4）");
    }
    return {};
}

// ---------- C97-2：LinkImage/EPK 裸 vtable 槽的“上次返回”槽 ----------
//
// C96-1 只覆盖“已生成适配 thunk”的 vtable 槽。无文本/字节集桥接形参的槽
// 在 LinkImage/EPK 里原本直接指向裸方法：方法体自身不释放上次返回，字节集
// 也不 +8（外部 COM 调用者拿不到正确 ABI）。ECL 本身对裸 vtable 槽就是
// 裸方法（b95 §2.2），但 ECL 内部调用者按自己的临时槽约定释放返回块；
// ecxx 的 vtable 槽只服务外部调用者，与 `&方法` thunk 语义一致。本用例验证：
//   * 文本/字节集返回的裸槽改指适配 thunk，整数/无返回槽仍为裸方法偏移；
//   * 文本连续调用释放旧值；字节集对外 block+8、槽存块基址；
//   * LinkImage var 区在全部全局之后追加 2 个 4B 槽。
namespace {
constexpr std::uint32_t kC97Class = 0x49C97001u;
constexpr std::uint32_t kC97Local = 0x25C97001u;
constexpr std::uint32_t kC97GlobalT = 0x25C97002u;
constexpr std::uint32_t kC97GlobalB = 0x25C97003u;
constexpr std::uint32_t kC97Ctor = 0x04C97001u;
constexpr std::uint32_t kC97Dtor = 0x04C97002u;
constexpr std::uint32_t kC97Text = 0x04C97003u;
constexpr std::uint32_t kC97Binary = 0x04C97004u;
constexpr std::uint32_t kC97Startup = 0x04C97005u;
constexpr std::uint32_t kC97TextType = 0x80000004u;
constexpr std::uint32_t kC97BinaryType = 0x80000005u;
}  // namespace

Status test_vtable_bare_return_slot() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, kC97GlobalT, kC97TextType, "gt"));
    program.vars.push_back(
        w17_var_decl(builder, kC97GlobalB, kC97BinaryType, "gb"));
    program.globals = ast::Range{0, 2};
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, kC97Local, kC97Class, "c"));
    program.vars.push_back(
        w17_var_decl(builder, kC97Local + 1, kC97TextType, "t"));
    program.vars.push_back(
        w17_var_decl(builder, kC97Local + 2, kC97BinaryType, "b"));

    ast::Assembly klass;
    klass.name = builder.intern("裸槽类");
    klass.tag = kC97Class;
    program.assemblies.push_back(klass);

    const ast::ExprId receiver = w17_variable(builder, kC97Local);
    ast::Method startup;
    startup.name = builder.intern("_启动子程序");
    startup.tag = kC97Startup;
    startup.locals = ast::Range{local_index, 3};
    startup.body = w17_block(
        builder,
        {w17_assign(
             builder, w17_variable(builder, kC97Local + 1),
             w50_user_call(builder, kC97Text, receiver, {})),
         w17_assign(
             builder, w17_variable(builder, kC97Local + 2),
             w50_user_call(builder, kC97Binary, receiver, {})),
         w17_return(builder, w17_int_literal(builder, 0))});
    program.methods.push_back(startup);

    ast::Method ctor;
    ctor.name = builder.intern("_初始化");
    ctor.tag = kC97Ctor;
    ctor.owner = kC97Class;
    ctor.body = w17_block(builder, {});
    program.methods.push_back(ctor);

    ast::Method dtor;
    dtor.name = builder.intern("_销毁");
    dtor.tag = kC97Dtor;
    dtor.owner = kC97Class;
    dtor.body = w17_block(builder, {});
    program.methods.push_back(dtor);

    ast::Method get_text;
    get_text.name = builder.intern("取文本");
    get_text.tag = kC97Text;
    get_text.owner = kC97Class;
    get_text.ret_type = kC97TextType;
    get_text.body =
        w17_block(builder,
                  {w17_return(builder, w17_variable(builder, kC97GlobalT))});
    program.methods.push_back(get_text);

    ast::Method get_binary;
    get_binary.name = builder.intern("取字节");
    get_binary.tag = kC97Binary;
    get_binary.owner = kC97Class;
    get_binary.ret_type = kC97BinaryType;
    get_binary.body = w17_block(
        builder, {w17_return(builder, w17_variable(builder, kC97GlobalB))});
    program.methods.push_back(get_binary);

    codegen::ProgramObjectOptions options;
    options.startup_tag = kC97Startup;
    // LinkImage/EPK 通路（kLinkImage + 视图导出 + 模块模式）。
    options.export_link_image_data = true;
    options.link_image_module = true;
    auto generated = codegen::generate_program_object(program, options);
    if (!generated.ok()) return generated.status();
    const codegen::ProgramObject& object = generated.value();

    const std::uint32_t text_tag = kC97Text;
    const std::uint32_t binary_tag = kC97Binary;
    const std::uint32_t ctor_tag = kC97Ctor;
    const std::uint32_t dtor_tag = kC97Dtor;

    // 只有 owned 返回方法分配返回槽，且槽在全部全局之后。
    if (object.subptr_return_slot_symbols.size() != 2) {
        return fail(
            "vtable_bare_return_slot: 槽数=" +
            std::to_string(object.subptr_return_slot_symbols.size()) +
            "（期望 2：文本+字节集）");
    }
    const std::string text_slot_name = c96_slot_symbol(text_tag);
    const std::string binary_slot_name = c96_slot_symbol(binary_tag);
    const auto slot_listed = [&](const std::string& name) {
        return std::find(object.subptr_return_slot_symbols.begin(),
                         object.subptr_return_slot_symbols.end(),
                         name) != object.subptr_return_slot_symbols.end();
    };
    if (!slot_listed(text_slot_name) || !slot_listed(binary_slot_name)) {
        return fail("vtable_bare_return_slot: 文本/字节集槽符号缺失");
    }
    const auto data_symbol_offset = [&](std::string_view name) {
        for (const codegen::ProgramDataSymbol& symbol : object.data_symbols) {
            if (symbol.symbol == name) return symbol.offset;
        }
        return std::uint32_t{0xFFFFFFFFu};
    };
    if (data_symbol_offset(text_slot_name) != object.data_size ||
        data_symbol_offset(binary_slot_name) != object.data_size + 4u) {
        return fail(
            "vtable_bare_return_slot: 槽未追加在全局之后（data_size=" +
            std::to_string(object.data_size) + " text=" +
            std::to_string(data_symbol_offset(text_slot_name)) + " binary=" +
            std::to_string(data_symbol_offset(binary_slot_name)) + "）");
    }

    // 适配 thunk：文本/字节集槽生成，构造/销毁（无 owned 返回）不生成。
    const codegen::ProgramMethodInfo* text_thunk = nullptr;
    const codegen::ProgramMethodInfo* binary_thunk = nullptr;
    for (const codegen::ProgramMethodInfo& thunk : object.subptr_thunks) {
        if (thunk.tag == text_tag) text_thunk = &thunk;
        if (thunk.tag == binary_tag) binary_thunk = &thunk;
        if (thunk.tag == ctor_tag || thunk.tag == dtor_tag) {
            return fail(
                "vtable_bare_return_slot: 无返回槽的槽不应生成适配 thunk");
        }
    }
    if (text_thunk == nullptr || binary_thunk == nullptr) {
        return fail(
            "vtable_bare_return_slot: 裸 vtable 槽未生成返回槽适配 thunk");
    }
    std::uint32_t text_method_offset = 0xFFFFFFFFu;
    std::uint32_t binary_method_offset = 0xFFFFFFFFu;
    for (const codegen::ProgramMethodInfo& method : object.methods) {
        if (method.tag == text_tag) text_method_offset = method.offset;
        if (method.tag == binary_tag) binary_method_offset = method.offset;
    }
    if (text_method_offset == 0xFFFFFFFFu ||
        binary_method_offset == 0xFFFFFFFFu) {
        return fail("vtable_bare_return_slot: 目标方法未发射");
    }
    if (text_thunk->offset == text_method_offset ||
        binary_thunk->offset == binary_method_offset) {
        return fail("vtable_bare_return_slot: thunk 偏移与裸方法重合");
    }

    // LinkImage const 池：slot2/slot3 必须指向适配 thunk（不是裸方法）。
    std::uint32_t const_base = 0xFFFFFFFFu;
    for (const codegen::ProgramConstantFixup& fixup : object.const_fixups) {
        if (fixup.kind == 3 && fixup.offset < const_base) {
            const_base = fixup.offset;
        }
    }
    if (const_base == 0xFFFFFFFFu) {
        return fail("vtable_bare_return_slot: 缺少 vtable const kind3");
    }
    const auto const_u32 = [&](std::uint32_t offset) {
        std::uint32_t value = 0;
        for (int i = 3; i >= 0; --i) {
            value = (value << 8) |
                    object.const_data[offset + static_cast<std::size_t>(i)];
        }
        return value;
    };
    const std::uint32_t slot_text = const_u32(const_base + 8);
    const std::uint32_t slot_binary = const_u32(const_base + 12);
    if (slot_text != text_thunk->offset ||
        slot_binary != binary_thunk->offset) {
        return fail(
            "vtable_bare_return_slot: 裸槽未指向 thunk（文本 " +
            std::to_string(slot_text) + "/" + std::to_string(text_thunk->offset) +
            "，字节集 " + std::to_string(slot_binary) + "/" +
            std::to_string(binary_thunk->offset) + "）");
    }

    // LinkImage 映像：var 区 = 全局 + 2 槽，且无未解析符号。
    auto image = codegen::emit_link_image(program, object);
    if (!image.ok()) {
        return fail("vtable_bare_return_slot: emit_link_image: " +
                    image.status().message());
    }
    const codegen::LinkImageSummary& summary = image.value().summary;
    if (!summary.unresolved_symbols.empty()) {
        return fail("vtable_bare_return_slot: LinkImage 未解析符号 " +
                    summary.unresolved_symbols.front());
    }
    const std::uint32_t expected_var =
        static_cast<std::uint32_t>(object.data_size) + 8u;
    if (summary.var_size != expected_var) {
        return fail("vtable_bare_return_slot: var_size=" +
                    std::to_string(summary.var_size) + "（期望 " +
                    std::to_string(expected_var) + "）");
    }

    // JIT：全局文本/字节集由测试写入；外部 stdcall 直接调用 thunk。
    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    std::string global_text_symbol;
    std::string global_binary_symbol;
    for (const codegen::DataVariable& variable : layout.value().variables) {
        if (variable.type == codegen::ValueType::Text) {
            global_text_symbol = variable.symbol;
        } else if (variable.type == codegen::ValueType::Binary) {
            global_binary_symbol = variable.symbol;
        }
    }
    if (global_text_symbol.empty() || global_binary_symbol.empty()) {
        return fail("vtable_bare_return_slot: 全局符号缺失");
    }
    auto parsed = parse_coff_object(object.object);
    if (!parsed.ok()) return parsed.status();
    const ParsedCoff& coff = parsed.value();
    C96JitMemory memory;
    if (auto jit = c96_prepare_jit(coff, memory); !jit.ok()) return jit;
    auto* global_text =
        c96_symbol_address(coff, memory, global_text_symbol);
    auto* global_binary =
        c96_symbol_address(coff, memory, global_binary_symbol);
    auto* text_slot = c96_symbol_address(coff, memory, text_slot_name);
    auto* binary_slot = c96_symbol_address(coff, memory, binary_slot_name);
    if (global_text == nullptr || global_binary == nullptr ||
        text_slot == nullptr || binary_slot == nullptr) {
        return fail("vtable_bare_return_slot: JIT 符号地址缺失");
    }
    // 外部帧的 self 是“对象指针槽”地址；方法本身不访问成员，给合法块即可。
    std::uint32_t object_block[2] = {0, 0};
    std::uint32_t self_slot = static_cast<std::uint32_t>(
        reinterpret_cast<std::uintptr_t>(object_block));

    char* external_text = static_cast<char*>(ecxx_jit_malloc(4));
    if (external_text == nullptr) {
        return fail("vtable_bare_return_slot: 外部文本分配失败");
    }
    std::memcpy(external_text, "ABC", 4);
    std::memcpy(global_text, &external_text, 4);
    auto* external_binary =
        static_cast<std::uint8_t*>(ecxx_jit_malloc(11));
    if (external_binary == nullptr) {
        std::free(external_text);
        return fail("vtable_bare_return_slot: 外部字节集分配失败");
    }
    const std::uint32_t ref_count = 1;
    const std::uint32_t binary_len = 3;
    std::memcpy(external_binary, &ref_count, 4);
    std::memcpy(external_binary + 4, &binary_len, 4);
    std::memcpy(external_binary + 8, "xyz", 3);
    const std::uint32_t external_binary_address =
        static_cast<std::uint32_t>(
            reinterpret_cast<std::uintptr_t>(external_binary));
    std::memcpy(global_binary, &external_binary_address, 4);

    // 外部调用者是 stdcall（thunk `ret N` 自行弹帧），不能用 cdecl 的
    // ecxx_jit_invoke_eax（参数在 EAX、且调用后 add esp）。
    using C97StdCall1 = void* (__stdcall*)(std::uint32_t);
    auto* text_entry =
        static_cast<std::uint8_t*>(memory.text) + text_thunk->offset;
    auto* const text_call = reinterpret_cast<C97StdCall1>(text_entry);
    const std::int32_t frees_before = g_w17_free_count;
    g_w17_last_free_pointer = nullptr;
    auto* first_text = static_cast<char*>(text_call(self_slot));
    std::uint32_t stored = 0;
    std::memcpy(&stored, text_slot, 4);
    const bool first_matches =
        stored == static_cast<std::uint32_t>(
                      reinterpret_cast<std::uintptr_t>(first_text));
    const bool first_content =
        first_text != nullptr && std::strcmp(first_text, "ABC") == 0;
    const std::int32_t frees_after_first = g_w17_free_count;
    g_w17_last_free_pointer = nullptr;
    auto* second_text = static_cast<char*>(text_call(self_slot));
    const bool second_freed_previous =
        g_w17_free_count == frees_after_first + 1 &&
        g_w17_last_free_pointer == first_text;
    std::memcpy(&stored, text_slot, 4);
    const bool second_matches =
        stored == static_cast<std::uint32_t>(
                      reinterpret_cast<std::uintptr_t>(second_text));
    const bool second_content =
        second_text != nullptr && std::strcmp(second_text, "ABC") == 0;
    const bool external_text_intact = std::strcmp(external_text, "ABC") == 0;
    if (frees_after_first != frees_before || !first_matches ||
        !first_content || !second_freed_previous || !second_matches ||
        !second_content || !external_text_intact) {
        return fail(
            "vtable_bare_return_slot: 文本返回槽不符（free=" +
            std::to_string(frees_after_first - frees_before) + "/" +
            std::to_string(g_w17_free_count - frees_after_first) +
            "，槽/内容=" + (first_matches ? "y" : "n") + "/" +
            (first_content ? "y" : "n") + "，旧值释放=" +
            (second_freed_previous ? "y" : "n") + "，外部文本完好=" +
            (external_text_intact ? "y" : "n") + "）");
    }

    auto* binary_entry =
        static_cast<std::uint8_t*>(memory.text) + binary_thunk->offset;
    auto* const binary_call = reinterpret_cast<C97StdCall1>(binary_entry);
    const std::int32_t binary_frees_before = g_w17_free_count;
    g_w17_last_free_pointer = nullptr;
    auto* first_binary = static_cast<std::uint8_t*>(binary_call(self_slot));
    std::uint32_t first_binary_len = 0;
    if (first_binary != nullptr) {
        std::memcpy(&first_binary_len, first_binary - 4, 4);
    }
    auto* first_binary_base =
        first_binary != nullptr ? first_binary - 8 : nullptr;
    std::memcpy(&stored, binary_slot, 4);
    const bool binary_slot_base =
        stored == static_cast<std::uint32_t>(
                      reinterpret_cast<std::uintptr_t>(first_binary_base));
    const bool binary_plus_eight =
        first_binary != nullptr &&
        first_binary ==
            reinterpret_cast<std::uint8_t*>(
                static_cast<std::uintptr_t>(stored)) + 8;
    const bool binary_content =
        first_binary != nullptr && first_binary_len == binary_len &&
        std::memcmp(first_binary, "xyz", 3) == 0;
    const std::int32_t binary_frees_after_first = g_w17_free_count;
    g_w17_last_free_pointer = nullptr;
    auto* second_binary = static_cast<std::uint8_t*>(binary_call(self_slot));
    const bool binary_freed_previous =
        g_w17_free_count == binary_frees_after_first + 1 &&
        g_w17_last_free_pointer == first_binary_base;
    std::uint32_t second_binary_len = 0;
    if (second_binary != nullptr) {
        std::memcpy(&second_binary_len, second_binary - 4, 4);
    }
    const bool binary_second_valid =
        second_binary != nullptr && second_binary_len == binary_len &&
        std::memcmp(second_binary, "xyz", 3) == 0;
    const bool external_binary_intact =
        std::memcmp(external_binary + 8, "xyz", 3) == 0 &&
        *reinterpret_cast<const std::uint32_t*>(external_binary + 4) ==
            binary_len;
    if (binary_frees_after_first != binary_frees_before || !binary_slot_base ||
        !binary_plus_eight || !binary_content || !binary_freed_previous ||
        !binary_second_valid || !external_binary_intact) {
        return fail(
            "vtable_bare_return_slot: 字节集返回槽不符（free=" +
            std::to_string(binary_frees_after_first - binary_frees_before) +
            "/" + std::to_string(g_w17_free_count -
                                 binary_frees_after_first) +
            "，槽=块基址 " + (binary_slot_base ? "y" : "n") + "，+8=" +
            (binary_plus_eight ? "y" : "n") + "，长度=" +
            std::to_string(first_binary_len) + "，外部完好=" +
            (external_binary_intact ? "y" : "n") + "）");
    }
    return {};
}

// ---------- R15-4：LinkImage/EPK 类 vtable（const kind3 / 对象头 kind1） ----------
//
// 目标（docs/reference/linkimage-vtable-plan.md §4.1 M1）：
//   * vtable 块进 const 池，非 0 槽登记 (const_off<<3)|3；
//   * slot0 = 销毁 wrapper、slot1 = 克隆 helper、slot2.. = 裸方法 code 偏移
//     （LinkImage 方法已是 `ret N`，不生成 stdcall thunk）；
//   * 对象头 DIR32 解析成 const kind1；
//   * `__ecxx_vt_*` 未解析必须硬错误，不得静默 0。
namespace {
constexpr std::uint32_t kR15Class = 0x49D50001u;
constexpr std::uint32_t kR15FieldN = 0x03D50001u;
constexpr std::uint32_t kR15Local = 0x25D50001u;
constexpr std::uint32_t kR15Ctor = 0x04D50001u;
constexpr std::uint32_t kR15Dtor = 0x04D50002u;
constexpr std::uint32_t kR15Get = 0x04D50003u;
constexpr std::uint32_t kR15Startup = 0x04D50004u;
}  // namespace

namespace {
common::Result<codegen::ProgramObject> r15_generate_epk_class_object(
    ast::Program& program) {
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, kR15FieldN, kR13Int, "n"));
    ast::Assembly klass;
    klass.name = builder.intern("槽类");
    klass.tag = kR15Class;
    klass.members = ast::Range{0, 1};
    program.assemblies.push_back(klass);

    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, kR15Local, kR15Class, "c"));

    // 启动方法构造局部类对象并调用类方法 `取n`（使其可达并占 vtable 槽）。
    ast::Ref call_ref;
    call_ref.kind = ast::RefKind::Method;
    call_ref.tag = kR15Get;
    call_ref.name = builder.intern("取n");
    call_ref.bound = 1;
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.ref = builder.add_ref(call_ref);
    call.expr_a = w17_variable(builder, kR15Local);

    ast::Method startup;
    startup.name = builder.intern("_启动子程序");
    startup.tag = kR15Startup;
    startup.locals = ast::Range{local_index, 1};
    startup.body = w17_block(
        builder, {builder.add_stmt(call),
                  w17_return(builder, w17_int_literal(builder, 0))});
    program.methods.push_back(startup);

    ast::Method ctor;
    ctor.name = builder.intern("_初始化");
    ctor.tag = kR15Ctor;
    ctor.owner = kR15Class;
    ctor.body = w17_block(builder, {});
    program.methods.push_back(ctor);

    ast::Method dtor;
    dtor.name = builder.intern("_销毁");
    dtor.tag = kR15Dtor;
    dtor.owner = kR15Class;
    // 写成员 777：EPK slot0 外部调用后可在对象块上观测到（R14 同款探针）。
    dtor.body = w17_block(
        builder, {w17_assign(builder, w17_variable(builder, kR15FieldN),
                             w17_int_literal(builder, 777))});
    program.methods.push_back(dtor);

    ast::Method getter;
    getter.name = builder.intern("取n");
    getter.tag = kR15Get;
    getter.owner = kR15Class;
    getter.ret_type = kR13Int;
    getter.body =
        w17_block(builder, {w17_return(builder, w17_int_literal(builder, 7))});
    program.methods.push_back(getter);

    codegen::ProgramObjectOptions options;
    options.startup_tag = kR15Startup;
    // 模拟 EPK/易模块通路：kLinkImage ABI + LinkImage 视图导出。
    options.export_link_image_data = true;
    options.link_image_module = true;
    return codegen::generate_program_object(program, options);
}
}  // namespace

Status test_r15_epk_class_vtable_const() {
    ast::Program program;
    auto generated = r15_generate_epk_class_object(program);
    if (!generated.ok()) {
        return fail("r15_epk_class_vtable_const: generate: " +
                    generated.status().message());
    }
    const codegen::ProgramObject& object = generated.value();
    auto image = codegen::emit_link_image(program, object);
    if (!image.ok()) {
        return fail("r15_epk_class_vtable_const: emit_link_image: " +
                    image.status().message());
    }
    const codegen::LinkImageSummary& summary = image.value().summary;
    if (summary.const_record == 0xFFFFFFFFu) {
        return fail("r15_epk_class_vtable_const: 缺少 const 记录");
    }
    // 类 vtable = slot0 wrapper + slot1 clone + `取n` = 3 个非 0 槽。
    if (summary.const_fixups.size() != 3) {
        return fail("r15_epk_class_vtable_const: const 槽数 " +
                    std::to_string(summary.const_fixups.size()) +
                    " != 3（slot0/1/取n）");
    }
    for (const codegen::LinkImageFixup& fixup : summary.const_fixups) {
        if (fixup.kind != 3) {
            return fail("r15_epk_class_vtable_const: const 槽 kind " +
                        std::to_string(fixup.kind) + " != 3");
        }
    }
    const codegen::LinkImageRecordInfo* const_record = nullptr;
    const codegen::LinkImageRecordInfo* code_record = nullptr;
    for (const codegen::LinkImageRecordInfo& record : summary.records) {
        if (record.name == "const") const_record = &record;
        if (record.name == "code") code_record = &record;
    }
    if (const_record == nullptr || const_record->table_count != 3) {
        return fail("r15_epk_class_vtable_const: const 记录表非 3 项");
    }
    if (code_record == nullptr) {
        return fail("r15_epk_class_vtable_const: 缺少 code 记录");
    }
    std::size_t code_kind1 = 0;
    for (const codegen::LinkImageFixup& fixup : summary.fixups) {
        if (fixup.kind == 1) ++code_kind1;
    }
    if (code_kind1 != 1) {
        return fail("r15_epk_class_vtable_const: code kind1 数 " +
                    std::to_string(code_kind1) + " != 1（对象头）");
    }
    if (!summary.unresolved_symbols.empty()) {
        return fail("r15_epk_class_vtable_const: 未解析符号 " +
                    summary.unresolved_symbols.front());
    }
    // 槽值：slot0/1 指向 wrapper/helper（ecode 内），slot2 = `取n` 的
    // 方法 code 偏移。
    const std::vector<std::uint8_t>& bytes = image.value().bytes;
    std::uint32_t base = 0xFFFFFFFFu;
    for (const codegen::LinkImageFixup& fixup : summary.const_fixups) {
        if (fixup.code_offset < base) base = fixup.code_offset;
    }
    const auto const_u32 = [&](std::uint32_t offset) {
        std::uint32_t value = 0;
        for (int i = 3; i >= 0; --i) {
            value = (value << 8) |
                    bytes[const_record->data_offset + offset +
                          static_cast<std::size_t>(i)];
        }
        return value;
    };
    const std::uint32_t slot0 = const_u32(base);
    const std::uint32_t slot1 = const_u32(base + 4);
    const std::uint32_t slot2 = const_u32(base + 8);
    const std::uint32_t code_size = code_record->data_size;
    if (slot0 == 0 || slot1 == 0 || slot0 >= code_size ||
        slot1 >= code_size) {
        return fail("r15_epk_class_vtable_const: slot0/1 越界或为 0");
    }
    if (bytes[code_record->data_offset + slot0] != 0x53) {
        return fail("r15_epk_class_vtable_const: slot0 不是 push ebx wrapper");
    }
    if (bytes[code_record->data_offset + slot1] != 0x56) {
        return fail("r15_epk_class_vtable_const: slot1 不是 push esi clone");
    }
    std::uint32_t getter_offset = 0xFFFFFFFFu;
    for (const codegen::ProgramMethodInfo& method : object.methods) {
        if (method.tag == kR15Get) getter_offset = method.offset;
    }
    if (getter_offset == 0xFFFFFFFFu) {
        return fail("r15_epk_class_vtable_const: `取n` 未发射");
    }
    if (slot2 != getter_offset) {
        return fail("r15_epk_class_vtable_const: slot2=" +
                    std::to_string(slot2) + " != 方法偏移 " +
                    std::to_string(getter_offset));
    }
    // LinkImage 方法自身已是 `ret 4`：槽值必须直接指向方法，不能是 thunk。
    if (!object.subptr_thunks.empty()) {
        return fail("r15_epk_class_vtable_const: LinkImage 不应生成 thunk");
    }
    return {};
}

// EPK const vtable 的 slot0（销毁 wrapper）实际执行：把 code 记录搬入可执行
// 内存，按 ECL 外部 ABI `push obj; call slot0` 调用；wrapper 内 call
// `_销毁`（ret 4）+ `add esp,4`（kLinkImage 清栈）应把对象 +4 写成 777。
Status test_r15_epk_slot0_runtime() {
    ast::Program program;
    auto generated = r15_generate_epk_class_object(program);
    if (!generated.ok()) {
        return fail("r15_epk_slot0_runtime: generate: " +
                    generated.status().message());
    }
    auto image = codegen::emit_link_image(program, generated.value());
    if (!image.ok()) {
        return fail("r15_epk_slot0_runtime: emit_link_image: " +
                    image.status().message());
    }
    const codegen::LinkImageSummary& summary = image.value().summary;
    const std::vector<std::uint8_t>& bytes = image.value().bytes;
    const codegen::LinkImageRecordInfo* const_record = nullptr;
    const codegen::LinkImageRecordInfo* code_record = nullptr;
    for (const codegen::LinkImageRecordInfo& record : summary.records) {
        if (record.name == "const") const_record = &record;
        if (record.name == "code") code_record = &record;
    }
    if (const_record == nullptr || code_record == nullptr ||
        summary.const_fixups.empty()) {
        return fail("r15_epk_slot0_runtime: 缺少 const/code 记录");
    }
    std::uint32_t base = 0xFFFFFFFFu;
    for (const codegen::LinkImageFixup& fixup : summary.const_fixups) {
        if (fixup.code_offset < base) base = fixup.code_offset;
    }
    const auto const_u32 = [&](std::uint32_t offset) {
        std::uint32_t value = 0;
        for (int i = 3; i >= 0; --i) {
            value = (value << 8) |
                    bytes[const_record->data_offset + offset +
                          static_cast<std::size_t>(i)];
        }
        return value;
    };
    const std::uint32_t slot0 = const_u32(base);
    if (slot0 == 0 || slot0 + 4 > code_record->data_size) {
        return fail("r15_epk_slot0_runtime: slot0 越界");
    }
    void* memory = VirtualAlloc(nullptr, code_record->data_size,
                               MEM_COMMIT | MEM_RESERVE,
                               PAGE_EXECUTE_READWRITE);
    if (memory == nullptr) {
        return fail("r15_epk_slot0_runtime: VirtualAlloc 失败");
    }
    std::memcpy(memory, bytes.data() + code_record->data_offset,
                code_record->data_size);
    auto* object = static_cast<std::uint32_t*>(std::malloc(8));
    if (object == nullptr) {
        VirtualFree(memory, 0, MEM_RELEASE);
        return fail("r15_epk_slot0_runtime: 对象分配失败");
    }
    object[0] = 0xDEADBEEFu;
    object[1] = 0;
    ecxx_jit_invoke1(static_cast<std::uint8_t*>(memory) + slot0,
                     static_cast<int>(reinterpret_cast<std::intptr_t>(object)));
    const bool hit = object[1] == 777u;
    std::free(object);
    VirtualFree(memory, 0, MEM_RELEASE);
    if (!hit) {
        return fail("r15_epk_slot0_runtime: slot0 未执行 _销毁（+4 未写 777）");
    }
    return {};
}

Status test_r15_link_image_vtable_unresolved_fails() {
    ast::Program program;
    auto generated = r15_generate_epk_class_object(program);
    if (!generated.ok()) {
        return fail("r15_vtable_unresolved: generate: " +
                    generated.status().message());
    }
    codegen::ProgramObject object = std::move(generated.value());
    // 去掉 `__ecxx_vt_*` 常量登记：对象头/身份比较无法解析为 kind1。
    std::erase_if(object.constants, [](const codegen::ProgramConstantEntry&
                                            entry) {
        return entry.symbol.rfind("__ecxx_vt_", 0) == 0;
    });
    auto image = codegen::emit_link_image(program, object);
    if (image.ok()) {
        return fail("r15_vtable_unresolved: 未解析 __ecxx_vt_* 仍成功");
    }
    if (image.status().message().find("__ecxx_vt_") == std::string::npos) {
        return fail("r15_vtable_unresolved: 错误信息未指出 vtable 符号: " +
                    image.status().message());
    }
    return {};
}

// ---------- C24-7：EPK 类方法裁剪后的 vtable 槽桩 ----------
//
// Module+prune 只保留可达类方法；被裁方法的 vtable 槽不能为 0（loader 会
// 当成未重定位值），必须指向共享 `xor eax,eax; xor edx,edx; ret N` 桩，
// N = 类方法 hidden self +4 + 形参槽（两个整数型 = 8）⇒ ret 0x0C。
namespace {
constexpr std::uint32_t kR24Unused = 0x04D50009u;
constexpr std::uint32_t kR24Param1 = 0x25D50011u;
constexpr std::uint32_t kR24Param2 = 0x25D50012u;
}  // namespace

namespace {
common::Result<codegen::ProgramObject> r24_generate_pruned_epk_object(
    ast::Program& program, codegen::LinkPlan& plan) {
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, kR15FieldN, kR13Int, "n"));
    ast::Assembly klass;
    klass.name = builder.intern("槽类");
    klass.tag = kR15Class;
    klass.members = ast::Range{0, 1};
    program.assemblies.push_back(klass);

    const std::uint32_t param_begin =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, kR24Param1, kR13Int, "p1"));
    program.vars.push_back(w17_var_decl(builder, kR24Param2, kR13Int, "p2"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, kR15Local, kR15Class, "c"));

    // 启动方法构造局部类对象并调用类方法 `取n`（使其可达并占 vtable 槽）。
    ast::Ref call_ref;
    call_ref.kind = ast::RefKind::Method;
    call_ref.tag = kR15Get;
    call_ref.name = builder.intern("取n");
    call_ref.bound = 1;
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.ref = builder.add_ref(call_ref);
    call.expr_a = w17_variable(builder, kR15Local);

    ast::Method startup;
    startup.name = builder.intern("_启动子程序");
    startup.tag = kR15Startup;
    startup.locals = ast::Range{local_index, 1};
    startup.body = w17_block(
        builder, {builder.add_stmt(call),
                  w17_return(builder, w17_int_literal(builder, 0))});
    program.methods.push_back(startup);

    ast::Method ctor;
    ctor.name = builder.intern("_初始化");
    ctor.tag = kR15Ctor;
    ctor.owner = kR15Class;
    ctor.body = w17_block(builder, {});
    program.methods.push_back(ctor);

    ast::Method dtor;
    dtor.name = builder.intern("_销毁");
    dtor.tag = kR15Dtor;
    dtor.owner = kR15Class;
    dtor.body = w17_block(
        builder, {w17_assign(builder, w17_variable(builder, kR15FieldN),
                             w17_int_literal(builder, 777))});
    program.methods.push_back(dtor);

    ast::Method getter;
    getter.name = builder.intern("取n");
    getter.tag = kR15Get;
    getter.owner = kR15Class;
    getter.ret_type = kR13Int;
    getter.body =
        w17_block(builder, {w17_return(builder, w17_int_literal(builder, 7))});
    program.methods.push_back(getter);

    // 类内未被任何可达代码调用的方法：Module 裁剪后应只剩槽桩。
    ast::Method unused;
    unused.name = builder.intern("未调用");
    unused.tag = kR24Unused;
    unused.owner = kR15Class;
    unused.params = ast::Range{param_begin, 2};
    unused.body =
        w17_block(builder, {w17_return(builder, w17_int_literal(builder, 9))});
    program.methods.push_back(unused);

    codegen::LinkPlanOptions plan_options;
    plan_options.mode = codegen::LinkPlanMode::Module;
    plan_options.prune_module_class_methods = true;
    auto planned = codegen::build_link_plan(program, plan_options);
    if (!planned.ok()) return planned.status();
    plan = planned.take();

    codegen::ProgramObjectOptions options;
    options.startup_tag = kR15Startup;
    // 模拟 EPK/易模块通路：kLinkImage ABI + LinkImage 视图导出。
    options.export_link_image_data = true;
    options.link_image_module = true;
    options.link_plan = &plan;
    options.prune_methods = true;
    return codegen::generate_program_object(program, options);
}
}  // namespace

Status test_r24_epk_prune_class_stub() {
    ast::Program program;
    codegen::LinkPlan plan;
    auto generated = r24_generate_pruned_epk_object(program, plan);
    if (!generated.ok()) {
        return fail("r24_epk_prune_class_stub: generate: " +
                    generated.status().message());
    }
    const codegen::ProgramObject& object = generated.value();
    // 被裁方法体不得发射。
    for (const codegen::ProgramMethodInfo& method : object.methods) {
        if (method.tag == kR24Unused) {
            return fail("r24_epk_prune_class_stub: 被裁方法体仍被发射");
        }
    }
    auto image = codegen::emit_link_image(program, object);
    if (!image.ok()) {
        return fail("r24_epk_prune_class_stub: emit_link_image: " +
                    image.status().message());
    }
    const codegen::LinkImageSummary& summary = image.value().summary;
    const std::vector<std::uint8_t>& bytes = image.value().bytes;
    const codegen::LinkImageRecordInfo* const_record = nullptr;
    const codegen::LinkImageRecordInfo* code_record = nullptr;
    for (const codegen::LinkImageRecordInfo& record : summary.records) {
        if (record.name == "const") const_record = &record;
        if (record.name == "code") code_record = &record;
    }
    if (const_record == nullptr || code_record == nullptr) {
        return fail("r24_epk_prune_class_stub: 缺少 const/code 记录");
    }
    // slot0 销毁 + slot1 克隆 + `取n` + `未调用`(桩) = 4 个非 0 槽。
    if (summary.const_fixups.size() != 4) {
        return fail("r24_epk_prune_class_stub: const 槽数 " +
                    std::to_string(summary.const_fixups.size()) + " != 4");
    }
    std::uint32_t base = 0xFFFFFFFFu;
    for (const codegen::LinkImageFixup& fixup : summary.const_fixups) {
        if (fixup.kind != 3) {
            return fail("r24_epk_prune_class_stub: const 槽 kind " +
                        std::to_string(fixup.kind) + " != 3");
        }
        if (fixup.code_offset < base) base = fixup.code_offset;
    }
    const auto const_u32 = [&](std::uint32_t offset) {
        std::uint32_t value = 0;
        for (int i = 3; i >= 0; --i) {
            value = (value << 8) |
                    bytes[const_record->data_offset + offset +
                          static_cast<std::size_t>(i)];
        }
        return value;
    };
    const std::uint32_t slot2 = const_u32(base + 8);
    const std::uint32_t slot3 = const_u32(base + 12);
    std::uint32_t getter_offset = 0xFFFFFFFFu;
    for (const codegen::ProgramMethodInfo& method : object.methods) {
        if (method.tag == kR15Get) getter_offset = method.offset;
    }
    if (getter_offset == 0xFFFFFFFFu) {
        return fail("r24_epk_prune_class_stub: `取n` 未发射");
    }
    if (slot2 != getter_offset) {
        return fail("r24_epk_prune_class_stub: 可达槽 slot2=" +
                    std::to_string(slot2) + " != 方法偏移 " +
                    std::to_string(getter_offset));
    }
    if (slot3 == 0) {
        return fail("r24_epk_prune_class_stub: 被裁槽为 0（loader 会崩溃）");
    }
    if (slot3 == getter_offset) {
        return fail("r24_epk_prune_class_stub: 被裁槽仍指向真实方法");
    }
    if (slot3 + 7 > code_record->data_size) {
        return fail("r24_epk_prune_class_stub: 桩偏移越界");
    }
    const std::uint8_t* stub =
        bytes.data() + code_record->data_offset + slot3;
    static constexpr std::uint8_t kStubPrefix[4] = {0x31, 0xC0, 0x31, 0xD2};
    for (std::size_t i = 0; i < 4; ++i) {
        if (stub[i] != kStubPrefix[i]) {
            return fail("r24_epk_prune_class_stub: 桩前缀不是 "
                        "xor eax,eax; xor edx,edx");
        }
    }
    // ret N：self 4B + 两个整数型形参 8B = 12 (0x0C)。
    if (stub[4] != 0xC2 || stub[5] != 0x0C || stub[6] != 0x00) {
        return fail("r24_epk_prune_class_stub: ret N 不是 0x0C（self+形参）");
    }
    // 运行期冒烟：把 code 记录搬入可执行内存，按 ECL 外部 ABI 压 12B 后
    // 调用槽桩；桩必须返回 0 且 `ret 12` 正确清栈（否则 callee-saved 弹出
    // 错位导致崩溃）。
    void* memory = VirtualAlloc(nullptr, code_record->data_size,
                                MEM_COMMIT | MEM_RESERVE,
                                PAGE_EXECUTE_READWRITE);
    if (memory == nullptr) {
        return fail("r24_epk_prune_class_stub: VirtualAlloc 失败");
    }
    std::memcpy(memory, bytes.data() + code_record->data_offset,
                code_record->data_size);
    const int stub_result = ecxx_jit_invoke3i(
        static_cast<std::uint8_t*>(memory) + slot3, 1, 2, 3);
    VirtualFree(memory, 0, MEM_RELEASE);
    if (stub_result != 0) {
        return fail("r24_epk_prune_class_stub: 槽桩未返回 0（" +
                    std::to_string(stub_result) + "）");
    }
    return {};
}

// ---------- R25-C2：slot0/slot1 诊断后移到 vtable 裁剪之后 ----------
//
// 类 `派生类` 的 vtable 符号由“返回基类形参”产生的运行期克隆分派
// （`emit_class_clone_to` 对派生类发射身份比较）引用，因此其 vtable 块
// 最终被保留；但 `派生类._销毁` 不在 LinkPlan keep 集合里、未发射，
// slot0 wrapper 生成失败，必须继续告警。
// 类 `未用类` 没有任何 vtable 引用，最终被 R18-R4 裁掉，其同样的 slot0
// 失败是假缺口，不得告警。
namespace {
constexpr std::uint32_t kC2Base = 0x49D50010u;
constexpr std::uint32_t kC2Derived = 0x49D50011u;
constexpr std::uint32_t kC2Unused = 0x49D50012u;
constexpr std::uint32_t kC2FieldB = 0x03D50010u;
constexpr std::uint32_t kC2FieldE = 0x03D50012u;
constexpr std::uint32_t kC2Param = 0x25D50010u;
constexpr std::uint32_t kC2Startup = 0x04D5C201u;
constexpr std::uint32_t kC2Get = 0x04D5C202u;
constexpr std::uint32_t kC2DerivedDtor = 0x04D5C203u;
constexpr std::uint32_t kC2UnusedDtor = 0x04D5C204u;
}  // namespace

namespace {
common::Result<codegen::ProgramObject> r25c2_generate(
    bool export_link_image) {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    // 成员：基类 n（派生类继承）、未用类 m。
    program.vars.push_back(w17_var_decl(builder, kC2FieldB, kR13Int, "n"));
    const std::uint32_t field_e_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, kC2FieldE, kR13Int, "m"));
    const std::uint32_t param_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, kC2Param, kC2Base, "p"));

    ast::Assembly base;
    base.name = builder.intern("基类");
    base.tag = kC2Base;
    base.members = ast::Range{0, 1};
    program.assemblies.push_back(base);

    ast::Assembly derived;
    derived.name = builder.intern("派生类");
    derived.tag = kC2Derived;
    derived.base = kC2Base;
    program.assemblies.push_back(derived);

    ast::Assembly unused;
    unused.name = builder.intern("未用类");
    unused.tag = kC2Unused;
    unused.members = ast::Range{field_e_index, 1};
    program.assemblies.push_back(unused);

    ast::Method startup;
    startup.name = builder.intern("_启动子程序");
    startup.tag = kC2Startup;
    startup.body = w17_block(
        builder, {w17_return(builder, w17_int_literal(builder, 0))});
    program.methods.push_back(startup);

    // 返回基类形参：克隆分派对派生类发射 vtable 身份比较（引用
    // `__ecxx_vt_<派生类>`），但不构造/析构派生类。
    ast::Method get;
    get.name = builder.intern("取对象");
    get.tag = kC2Get;
    get.params = ast::Range{param_index, 1};
    get.ret_type = kC2Base;
    get.body = w17_block(builder, {w17_return(builder, w17_variable(builder, kC2Param))});
    program.methods.push_back(get);

    ast::Method derived_dtor;
    derived_dtor.name = builder.intern("_销毁");
    derived_dtor.tag = kC2DerivedDtor;
    derived_dtor.owner = kC2Derived;
    derived_dtor.body = w17_block(builder, {});
    program.methods.push_back(derived_dtor);

    ast::Method unused_dtor;
    unused_dtor.name = builder.intern("_销毁");
    unused_dtor.tag = kC2UnusedDtor;
    unused_dtor.owner = kC2Unused;
    unused_dtor.body = w17_block(builder, {});
    program.methods.push_back(unused_dtor);

    // 手工 LinkPlan：只保留启动方法与 `取对象`，两个 `_销毁` 都不发射。
    codegen::LinkPlan plan;
    plan.method_keep.assign(program.methods.size(), 0);
    plan.method_keep[0] = 1;
    plan.method_keep[1] = 1;

    codegen::ProgramObjectOptions options;
    options.startup_tag = kC2Startup;
    options.link_plan = &plan;
    options.export_link_image_data = export_link_image;
    options.link_image_module = export_link_image;
    return codegen::generate_program_object(program, options);
}
}  // namespace

namespace {
bool r25c2_has_warning(const codegen::ProgramObject& object,
                       std::string_view needle) {
    for (const std::string& warning : object.warnings) {
        if (warning.find(needle) != std::string::npos) return true;
    }
    return false;
}
}  // namespace

namespace {
bool r25c2_has_const_symbol(const codegen::ProgramObject& object,
                            std::uint32_t type_code) {
    const std::string symbol = codegen::class_vtable_symbol(type_code);
    for (const codegen::ProgramConstantEntry& entry : object.constants) {
        if (entry.symbol == symbol) return true;
    }
    return false;
}
}  // namespace

// LinkImage/EPK：被裁掉的 `未用类` 不告警；保留的 `派生类` 仍告警。
Status test_r25c2_trimmed_silent_retained_warns() {
    auto generated = r25c2_generate(true);
    if (!generated.ok()) {
        return fail("r25c2_trimmed: generate: " +
                    generated.status().message());
    }
    const codegen::ProgramObject& object = generated.value();
    // 派生类 vtable 被克隆分派引用 → 保留；未用类无引用 → 裁掉。
    if (!r25c2_has_const_symbol(object, kC2Derived)) {
        return fail("r25c2_trimmed: 派生类 vtable 未被保留");
    }
    if (r25c2_has_const_symbol(object, kC2Unused)) {
        return fail("r25c2_trimmed: 未用类 vtable 未被裁剪");
    }
    if (r25c2_has_const_symbol(object, kC2Base)) {
        return fail("r25c2_trimmed: 基类 vtable 未被裁剪");
    }
    if (!r25c2_has_warning(object, "派生类\" 销毁 wrapper 生成失败")) {
        return fail("r25c2_trimmed: 保留块 slot0 失败未告警");
    }
    if (r25c2_has_warning(object, "未用类")) {
        return fail("r25c2_trimmed: 被裁掉的类仍产生 slot0 假告警");
    }
    if (!r25c2_has_warning(object, "保留 vtable 块 1 个")) {
        return fail("r25c2_trimmed: 汇总行未注明保留块数量");
    }
    return {};
}

// COFF/exe（export_link_image_data=false）：D2 后被引用的类 vtable 保留，
// 整类不可达的类（未用类）不发射 vtable，故其 slot0 失败不再告警；派生类
// 被克隆分派引用仍保留并告警。
Status test_r25c2_coff_keeps_full_warnings() {
    auto generated = r25c2_generate(false);
    if (!generated.ok()) {
        return fail("r25c2_coff: generate: " +
                    generated.status().message());
    }
    const codegen::ProgramObject& object = generated.value();
    if (!r25c2_has_warning(object, "派生类\" 销毁 wrapper 生成失败")) {
        return fail("r25c2_coff: 派生类 slot0 失败未告警");
    }
    if (r25c2_has_warning(object, "未用类\" 销毁 wrapper 生成失败")) {
        return fail(
            "r25c2_coff: 未用类 vtable 应被 D2 整类裁（不应有 slot0 假告警）");
    }
    if (r25c2_has_warning(object, "保留 vtable 块")) {
        return fail("r25c2_coff: COFF 路径不应带裁剪汇总后缀");
    }
    return {};
}


// ---------- D3-A：窗口工程共享全局结构初始化 helper ----------
//
// 窗口工程的非类生命周期方法序言原先逐方法内联一份全局/程序集结构/类
// 幂等初始化块（大样本 5,333×6.7KB）。D3-A 改为：方法序言只发 `call
// rel32`，全部构造由一份共享 helper 完成（program_object 在方法码之后
// 发射一次并回填）。

namespace {
constexpr std::uint32_t kD3AInt = 0x80000301u;
constexpr std::uint32_t kD3AClass = 0x49000E01u;
constexpr std::uint32_t kD3AField = 0x03000E01u;
constexpr std::uint32_t kD3AGlobal = 0x05000E02u;
constexpr std::uint32_t kD3ACtor = 0x04000E03u;

std::int32_t g_d3a_malloc_count = 0;

extern "C" void* d3a_jit_malloc(std::uint32_t size) {
    ++g_d3a_malloc_count;
    return ecxx_jit_malloc(size);
}

// 类 `类_D3A`（成员 v）＋全局类实例 g ＋ 两条普通方法。
void d3a_build_program(ast::Program& program) {
    ast::AstBuilder builder(program.arena);
    program.vars.push_back(w17_var_decl(builder, kD3AField, kD3AInt, "v"));
    program.vars.push_back(w17_var_decl(builder, kD3AGlobal, kD3AClass, "g"));
    program.globals = ast::Range{1, 1};

    ast::Assembly cls;
    cls.name = builder.intern("类_D3A");
    cls.tag = kD3AClass;
    cls.members = ast::Range{0, 1};
    cls.methods = ast::Range{0, 1};
    program.assemblies.push_back(cls);

    ast::Method ctor;
    ctor.name = builder.intern("_初始化");
    ctor.tag = kD3ACtor;
    ctor.owner = kD3AClass;
    ctor.body = w17_block(builder, {});
    program.methods.push_back(ctor);

    const char* labels[] = {"d3a_m1", "d3a_m2"};
    const std::uint32_t tags[] = {0x04000E04u, 0x04000E05u};
    for (int i = 0; i < 2; ++i) {
        ast::Method method;
        method.name = builder.intern(labels[i]);
        method.tag = tags[i];
        method.body = w17_block(builder, {});
        program.methods.push_back(method);
    }
}

bool d3a_has_fixup(const codegen::GeneratedMethod& code,
                   std::string_view symbol) {
    for (const codegen::GlobalFixup& fixup : code.fixups) {
        if (fixup.symbol == symbol) return true;
    }
    return false;
}

std::size_t d3a_count_fixup(const codegen::GeneratedMethod& code,
                            std::string_view symbol) {
    std::size_t count = 0;
    for (const codegen::GlobalFixup& fixup : code.fixups) {
        if (fixup.symbol == symbol) ++count;
    }
    return count;
}
}  // namespace

// 两条普通方法序言都只发一个 helper `call rel32`，内联构造消失；helper
// 自身只发一份，guard 覆盖整段构造（槽非 0 直接跳到尾声）。
Status test_d3a_shared_global_struct_init() {
    ast::Program program;
    d3a_build_program(program);
    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    const codegen::ProgramDataLayout& layout = built.value();
    const codegen::DataVariable* global = layout.find(kD3AGlobal);
    if (global == nullptr || !global->is_class) {
        return fail("d3a_shared: 全局类变量未进入数据布局");
    }
    codegen::UserMethodTable table = w50_user_table(program);
    std::vector<window::WindowVariableRef> refs(1);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    options.windows = &refs;
    options.global_struct_init_helper = true;

    for (std::size_t i = 1; i < 3; ++i) {
        auto generated = codegen::generate_method_ex(
            program, program.methods[i], layout, options);
        if (!generated.ok()) return generated.status();
        const codegen::GeneratedMethod& code = generated.value();
        if (code.global_struct_init_calls.size() != 1) {
            return fail("d3a_shared: 方法 " + std::to_string(i) +
                        " helper 调用点数 != 1");
        }
        const std::uint32_t call_at = code.global_struct_init_calls[0];
        if (static_cast<std::size_t>(call_at) + 5 > code.code.size() ||
            code.code[call_at] != 0xE8) {
            return fail("d3a_shared: 方法序言不是 call rel32");
        }
        if (c28_read_u32(code.code, call_at + 1) != 0) {
            return fail("d3a_shared: 方法序言 call 占位未清零");
        }
        // 内联版会引用 _krnl_MMalloc 与类 `_初始化`；helper 版两者都不应在
        // 方法体内出现。
        if (d3a_has_fixup(code, "_krnl_MMalloc") ||
            d3a_has_fixup(code, table.methods[0].symbol)) {
            return fail("d3a_shared: 序言仍内联全局构造");
        }
    }

    auto fragment = codegen::generate_global_struct_init_fragment(
        program, program.methods[1], layout, options);
    if (!fragment.ok()) return fragment.status();
    const codegen::GeneratedMethod& helper = fragment.value();
    const std::size_t size = helper.code.size();
    // 形如：push ebx/esi/edi … pop edi/esi/ebx; ret（callee-saved + 栈平衡）。
    if (size < 20 || helper.code[0] != 0x53 || helper.code[1] != 0x56 ||
        helper.code[2] != 0x57 || helper.code[size - 4] != 0x5F ||
        helper.code[size - 3] != 0x5E || helper.code[size - 2] != 0x5B ||
        helper.code[size - 1] != 0xC3) {
        return fail("d3a_shared: helper 序言/尾声不是 callee-saved + ret");
    }
    // 幂等 guard：`mov ecx,ds:[slot]; test ecx,ecx; jne 尾声`。
    std::size_t guard = std::string::npos;
    for (std::size_t i = 0; i + 14 <= size; ++i) {
        if (helper.code[i] == 0x8B && helper.code[i + 1] == 0x0D) {
            guard = i;
            break;
        }
    }
    if (guard == std::string::npos) {
        return fail("d3a_shared: helper 缺少 ds:[slot] guard");
    }
    if (helper.code[guard + 6] != 0x85 ||
        helper.code[guard + 7] != 0xC9 ||
        helper.code[guard + 8] != 0x0F ||
        helper.code[guard + 9] != 0x85) {
        return fail("d3a_shared: guard 不是 test/jne 序列");
    }
    const std::int32_t rel = static_cast<std::int32_t>(
        c28_read_u32(helper.code, guard + 10));
    const std::int64_t target =
        static_cast<std::int64_t>(guard) + 14 + rel;
    if (target != static_cast<std::int64_t>(size) - 4) {
        return fail("d3a_shared: guard 跳转未覆盖整段构造");
    }
    if (d3a_count_fixup(helper, "_krnl_MMalloc") != 1 ||
        d3a_count_fixup(helper, table.methods[0].symbol) != 1) {
        return fail("d3a_shared: helper 堆分配/`_初始化` 调用次数不是 1");
    }

    // 选项关闭时保持原内联行为（单方法入口/无关路径逐字节不变）。
    codegen::MethodCodegenOptions inline_options = options;
    inline_options.global_struct_init_helper = false;
    auto inlined = codegen::generate_method_ex(
        program, program.methods[1], layout, inline_options);
    if (!inlined.ok()) return inlined.status();
    if (!inlined.value().global_struct_init_calls.empty() ||
        !d3a_has_fixup(inlined.value(), "_krnl_MMalloc") ||
        !d3a_has_fixup(inlined.value(), table.methods[0].symbol)) {
        return fail("d3a_shared: 关闭 helper 后未恢复内联构造");
    }
    return {};
}

// 运行 helper 两次：首次分配并构造（块头写运行期类编号），第二次由
// guard 跳过，不重复 MMalloc/`_初始化`（构造一次）。
Status test_d3a_global_struct_init_idempotent() {
    if (sizeof(void*) != 4) {
        return fail("d3a_run: JIT 执行需要 32 位构建");
    }
    ast::Program program;
    d3a_build_program(program);
    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    const codegen::ProgramDataLayout& layout = built.value();
    const codegen::DataVariable* global = layout.find(kD3AGlobal);
    const codegen::ClassLayout* klass = layout.find_class(kD3AClass);
    if (global == nullptr || klass == nullptr) {
        return fail("d3a_run: 类/全局布局缺失");
    }
    codegen::UserMethodTable table = w50_user_table(program);
    std::vector<window::WindowVariableRef> refs(1);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    options.windows = &refs;
    options.global_struct_init_helper = true;

    auto ctor = codegen::generate_method_ex(program, program.methods[0],
                                            layout, options);
    auto fragment = codegen::generate_global_struct_init_fragment(
        program, program.methods[1], layout, options);
    if (!ctor.ok()) return ctor.status();
    if (!fragment.ok()) return fragment.status();
    if (!ctor.value().fixups.empty()) {
        return fail("d3a_run: 空构造器方法码不应含 fixup");
    }

    const std::size_t data_size = std::max<std::size_t>(layout.data.size(), 8);
    void* data = VirtualAlloc(nullptr, data_size,
                              MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (data == nullptr) return fail("d3a_run: VirtualAlloc(data) 失败");
    if (!layout.data.empty()) {
        std::memcpy(data, layout.data.data(), layout.data.size());
    }

    const std::size_t ctor_off = 0;
    const std::size_t helper_off = ctor.value().code.size();
    const std::size_t total = helper_off + fragment.value().code.size();
    auto* code = static_cast<std::uint8_t*>(
        VirtualAlloc(nullptr, total, MEM_COMMIT | MEM_RESERVE,
                     PAGE_EXECUTE_READWRITE));
    if (code == nullptr) {
        VirtualFree(data, 0, MEM_RELEASE);
        return fail("d3a_run: VirtualAlloc(code) 失败");
    }
    std::memcpy(code + ctor_off, ctor.value().code.data(),
                ctor.value().code.size());
    std::memcpy(code + helper_off, fragment.value().code.data(),
                fragment.value().code.size());

    const auto patch_rel32 = [&](std::uint32_t operand, const void* target) {
        const std::uintptr_t field =
            reinterpret_cast<std::uintptr_t>(code) + operand;
        const std::int32_t displacement = static_cast<std::int32_t>(
            reinterpret_cast<std::uintptr_t>(target) - (field + 4));
        std::memcpy(code + operand, &displacement, sizeof(displacement));
    };
    Status resolved;
    for (const codegen::GlobalFixup& fixup : fragment.value().fixups) {
        const std::uint32_t at =
            static_cast<std::uint32_t>(helper_off) + fixup.code_offset;
        if (fixup.type == 0x0014 && fixup.symbol == table.methods[0].symbol) {
            patch_rel32(at, code + ctor_off);
        } else if (fixup.type == 0x0014 &&
                   fixup.symbol == "_krnl_MMalloc") {
            patch_rel32(at, reinterpret_cast<const void*>(&d3a_jit_malloc));
        } else if (fixup.type == 0x0006) {
            const codegen::DataVariable* variable =
                w17_find_symbol(layout, fixup.symbol);
            if (variable == nullptr) {
                resolved = fail("d3a_run: 数据符号缺失 " +
                                std::string(fixup.symbol));
                break;
            }
            std::int32_t addend = 0;
            std::memcpy(&addend, code + at, sizeof(addend));
            const std::uint32_t address =
                static_cast<std::uint32_t>(
                    reinterpret_cast<std::uintptr_t>(data)) +
                variable->offset + static_cast<std::uint32_t>(addend);
            std::memcpy(code + at, &address, sizeof(address));
        } else {
            resolved = fail("d3a_run: 不支持的 fixup " +
                            std::string(fixup.symbol));
            break;
        }
    }
    if (!resolved.ok()) {
        VirtualFree(code, 0, MEM_RELEASE);
        VirtualFree(data, 0, MEM_RELEASE);
        return resolved;
    }
    FlushInstructionCache(GetCurrentProcess(), code, total);
    auto helper_fn = reinterpret_cast<int (*)()>(code + helper_off);

    g_d3a_malloc_count = 0;
    helper_fn();
    std::uint32_t slot_first = 0;
    std::memcpy(&slot_first,
                static_cast<std::uint8_t*>(data) + global->offset,
                sizeof(slot_first));
    const std::int32_t allocs_first = g_d3a_malloc_count;
    helper_fn();
    std::uint32_t slot_second = 0;
    std::memcpy(&slot_second,
                static_cast<std::uint8_t*>(data) + global->offset,
                sizeof(slot_second));
    const std::int32_t allocs_second = g_d3a_malloc_count;
    std::uint32_t header = 0;
    if (slot_first != 0) {
        std::memcpy(&header,
                    reinterpret_cast<const void*>(
                        static_cast<std::uintptr_t>(slot_first)),
                    sizeof(header));
    }
    VirtualFree(code, 0, MEM_RELEASE);
    VirtualFree(data, 0, MEM_RELEASE);

    if (slot_first == 0 || allocs_first != 1) {
        return fail("d3a_run: 首次调用未构造（slot=" +
                    std::to_string(slot_first) + " allocs=" +
                    std::to_string(allocs_first) + "）");
    }
    if (slot_second != slot_first || allocs_second != allocs_first) {
        return fail("d3a_run: 第二次调用重复构造（非幂等）");
    }
    if (header != klass->runtime_id) {
        return fail("d3a_run: 对象块头不是运行期类编号");
    }
    return {};
}

// C28-2：typeinfos 数据型条目/合并/门控（实现见文件末尾）。
Status test_c28_typeinfo_used_entries();
Status test_c28_typeinfo_merge_existing();
Status test_c28_typeinfo_gate_relocations();
// C34-1：数据型属性项 flags（实现见文件末尾）。
Status test_r34_typeinfo_property_flags();
Status test_r34_p2_typeinfos_extra_ecl();
// D3-A：窗口工程共享全局结构初始化 helper（多方法一份、幂等构造一次）。
Status test_d3a_shared_global_struct_init();
Status test_d3a_global_struct_init_idempotent();
// B104：类 vtable 用户槽按程序集方法表声明序（method_decl_tags），
// 不能按 Program.methods 的物理记录序（模块 .ec 会被 ECL 重排）。
Status test_b104_vtable_decl_order();

Status test_b104_vtable_decl_order() {
    constexpr std::uint32_t kClassTag = 0x49D40001u;
    constexpr std::uint32_t kTags[4] = {0x04D40001u, 0x04D40002u, 0x04D40003u,
                                        0x04D40004u};
    const char* const kPhysicalNames[4] = {"m1", "m2", "m3", "m4"};
    const char* const kDeclaredNames[4] = {"m4", "m2", "m1", "m3"};
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    for (int i = 0; i < 4; ++i) {
        ast::Method method;
        method.name = builder.intern(kPhysicalNames[i]);
        method.tag = kTags[i];
        method.owner = kClassTag;
        program.methods.push_back(method);
    }
    ast::Assembly klass;
    klass.name = builder.intern("OrderClass");
    klass.tag = kClassTag;
    klass.base = 0xFFFFFFFFu;
    klass.members = ast::Range{0, 0};
    klass.methods = ast::Range{0, 4};
    klass.method_decl_tags = {kTags[3], kTags[1], kTags[0], kTags[2]};
    program.assemblies.push_back(klass);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) {
        return fail("b104_vtable_decl_order: layout: " +
                    layout.status().message());
    }
    const codegen::ClassLayout* cls = layout.value().find_class(kClassTag);
    if (cls == nullptr) {
        return fail("b104_vtable_decl_order: 类布局缺失");
    }
    if (cls->vtable_methods.size() != 4) {
        return fail("b104_vtable_decl_order: 槽数 " +
                    std::to_string(cls->vtable_methods.size()));
    }
    for (std::size_t i = 0; i < 4; ++i) {
        const std::string actual =
            std::string(ast::string_at(program, cls->vtable_methods[i].name));
        if (actual != kDeclaredNames[i]) {
            return fail("b104_vtable_decl_order: slot" +
                        std::to_string(i + 2) + " 应为 " +
                        kDeclaredNames[i] + "，实际 " + actual);
        }
    }
    return {};
}

constexpr TestCase kW17Tests[] = {
    {"b104_vtable_decl_order", TestGroup::kCodegen,
     &test_b104_vtable_decl_order},
    {"r13_slot0_destroy_wrapper", TestGroup::kCodegen,
     &test_r13_slot0_destroy_wrapper},
    {"r13_slot0_bare_ret", TestGroup::kCodegen, &test_r13_slot0_bare_ret},
    {"r13_slot1_clone_helper", TestGroup::kCodegen,
     &test_r13_slot1_clone_helper},
    {"r14_slot_ext_destroy", TestGroup::kCodegen,
     &test_r14_slot_ext_destroy},
    {"r14_slot_ext_clone", TestGroup::kCodegen, &test_r14_slot_ext_clone},
    {"r14_slot_ext_bare_ret", TestGroup::kCodegen,
     &test_r14_slot_ext_bare_ret},
    // R15-4：LinkImage/EPK 类 vtable const kind3 / 对象头 kind1 / 硬错误。
    {"r15_epk_class_vtable_const", TestGroup::kCodegen,
     &test_r15_epk_class_vtable_const},
    {"r15_epk_slot0_runtime", TestGroup::kCodegen,
     &test_r15_epk_slot0_runtime},
    {"r15_link_image_vtable_unresolved", TestGroup::kCodegen,
     &test_r15_link_image_vtable_unresolved_fails},
    {"r24_epk_prune_class_stub", TestGroup::kCodegen,
     &test_r24_epk_prune_class_stub},
    // R25-C2：slot0/slot1 诊断后移到 vtable 裁剪之后。
    {"r25c2_trimmed_silent_retained_warns", TestGroup::kCodegen,
     &test_r25c2_trimmed_silent_retained_warns},
    {"r25c2_coff_keeps_full_warnings", TestGroup::kCodegen,
     &test_r25c2_coff_keeps_full_warnings},
    {"all_user_text_return", TestGroup::kCodegen,
     &test_c95_all_user_text_return},
    {"all_text_param_check", TestGroup::kCodegen,
     &test_c95_all_text_param_check},
    {"all_concat_check", TestGroup::kCodegen, &test_c95_all_concat_check},
    {"all_discard_release", TestGroup::kCodegen,
     &test_c95_all_discard_release},
    {"all_numeric_dispatch", TestGroup::kCodegen,
     &test_c95_all_numeric_dispatch},
    {"all_bin_assign_check", TestGroup::kCodegen,
     &test_c103_all_bin_assign_check},
    {"all_bin_concat_check", TestGroup::kCodegen,
     &test_c103_all_bin_concat_check},
    {"all_bin_param_check", TestGroup::kCodegen,
     &test_c103_all_bin_param_check},
    {"all_chain_bin_check", TestGroup::kCodegen,
     &test_c103_all_chain_bin_check},
    {"all_chain_numeric_check", TestGroup::kCodegen,
     &test_c103_all_chain_numeric_check},
    {"all_strict_return", TestGroup::kCodegen,
     &test_c103_strict_all_return},
    {"n51_select_mixed_text", TestGroup::kCodegen,
     &test_n51_select_mixed_text},
    {"n51_select_mixed_numeric", TestGroup::kCodegen,
     &test_n51_select_mixed_numeric},
    {"n51_select_all_all_dt", TestGroup::kCodegen,
     &test_n51_select_all_all_dt},
    {"n5b_clone_const_concrete_dt", TestGroup::kCodegen,
     &test_n5b_clone_const_concrete_dt},
    {"n5b_clone_const_all_passthrough", TestGroup::kCodegen,
     &test_n5b_clone_const_all_passthrough},
    {"n5b_clone_const_module_copy", TestGroup::kCodegen,
     &test_n5b_clone_const_module_copy},
    {"n5b_clone_const_discard_release", TestGroup::kCodegen,
     &test_n5b_clone_const_discard_release},
    {"c28_clone_const_class_statement_release", TestGroup::kCodegen,
     &test_c28_clone_const_class_statement_release},
    {"c28_clone_const_class_statement_borrow", TestGroup::kCodegen,
     &test_c28_clone_const_class_statement_borrow},
    {"n5b_clone_const_date_literal_dt", TestGroup::kCodegen,
     &test_n5b_clone_const_date_literal_dt},
    {"n5b_clone_const_date_const_dt", TestGroup::kCodegen,
     &test_n5b_clone_const_date_const_dt},
    {"n5b_clone_const_date_variable_dt", TestGroup::kCodegen,
     &test_n5b_clone_const_date_variable_dt},
    {"r27_clone_const_struct_transparent", TestGroup::kCodegen,
     &test_r27_clone_const_struct_transparent},
    {"r27_clone_const_class_transparent", TestGroup::kCodegen,
     &test_r27_clone_const_class_transparent},
    {"r27_clone_const_variant_object_transparent", TestGroup::kCodegen,
     &test_r27_clone_const_variant_object_transparent},
    {"r32_clone_const_module_struct", TestGroup::kCodegen,
     &test_r32_clone_const_module_struct},
    {"r32_clone_const_module_class_variant_object", TestGroup::kCodegen,
     &test_r32_clone_const_module_class_variant_object},
    {"r13_n5_select_inference", TestGroup::kCodegen,
     &test_r13_n5_select_inference},
    {"r13_n5_select_mixed_double_release", TestGroup::kCodegen,
     &test_r13_n5_select_mixed_double_release},
    {"r13_n5_select_pure_float_long", TestGroup::kCodegen,
     &test_r13_n5_select_pure_float_long},
    {"c23_select_mixed_float_long", TestGroup::kCodegen,
     &test_c23_select_mixed_float_long},
    {"r13_n5_array_all_dispatch", TestGroup::kCodegen,
     &test_r13_n5_array_all_dispatch},
    {"r13_n5_compat_double_keeps_edx", TestGroup::kCodegen,
     &test_r13_n5_compat_double_keeps_edx},
    {"r14_date_select_inference", TestGroup::kCodegen,
     &test_r14_date_select_inference},
    {"r14_date_select_emit", TestGroup::kCodegen,
     &test_r14_date_select_emit},
    {"r14_date_choose_emit", TestGroup::kCodegen,
     &test_r14_date_choose_emit},
    {"r14_date_runtime_type_dt", TestGroup::kCodegen,
     &test_r14_date_runtime_type_dt},
    {"r14_date2_mixed_10084", TestGroup::kCodegen,
     &test_r14_date2_mixed_10084},
    {"r14_date2_pure_dt", TestGroup::kCodegen, &test_r14_date2_pure_dt},
    {"r14_date2_pure_runtime_dt", TestGroup::kCodegen,
     &test_r14_date2_pure_runtime_dt},
    {"r26_date_literal_runtime_type_dt", TestGroup::kCodegen,
     &test_r26_date_literal_runtime_type_dt},
    {"r26_select_date_literal_dt", TestGroup::kCodegen,
     &test_r26_select_date_literal_dt},
    {"r14_narrow_expr_byte_short", TestGroup::kCodegen,
     &test_r14_narrow_expr_byte_short},
    {"r14_narrow_runtime_type_dt", TestGroup::kCodegen,
     &test_r14_narrow_runtime_type_dt},
    {"r14_narrow_var_truncate", TestGroup::kCodegen,
     &test_r14_narrow_var_truncate},
    {"r14_narrow_global_truncate", TestGroup::kCodegen,
     &test_r14_narrow_global_truncate},
    {"r14_narrow_user_param_return", TestGroup::kCodegen,
     &test_r14_narrow_user_param_return},
    {"r13_p2_dll_unknown_type_hex", TestGroup::kCodegen,
     &test_r13_p2_dll_unknown_type_hex},
    {"expr", TestGroup::kCodegen, &test_w17_constant_expression},
    {"locals", TestGroup::kCodegen, &test_w17_locals},
    {"params", TestGroup::kCodegen, &test_w17_params},
    {"double", TestGroup::kCodegen, &test_w17_double_mixed},
    {"operators", TestGroup::kCodegen, &test_w17_operators},
    {"globals", TestGroup::kCodegen, &test_w17_globals},
    {"bench", TestGroup::kCodegen, &test_w17_bench},
    {"w22_support_object_member_element", TestGroup::kCodegen,
     &test_w22_support_object_member_element},
    {"w22_support_object_member_component", TestGroup::kCodegen,
     &test_w22_support_object_member_component},
    {"w22_component_field_layout", TestGroup::kCodegen,
     &test_w22_component_field_layout},
    {"w22_component_field_layout_krnln", TestGroup::kCodegen,
     &test_w22_component_field_layout_krnln},
    {"w22_component_field_member_command", TestGroup::kCodegen,
     &test_w22_component_field_member_command},
    {"w22_component_arg_type_mismatch", TestGroup::kCodegen,
     &test_w22_component_arg_type_mismatch},
    {"w22_component_field_property", TestGroup::kCodegen,
     &test_w22_component_field_property},
    {"w22_component_array_layout", TestGroup::kCodegen,
     &test_w22_component_array_layout},
    {"w22_component_array_commands", TestGroup::kCodegen,
     &test_w22_component_array_commands},
    {"n1ub_append_owned_callee_saved", TestGroup::kCodegen,
     &test_n1ub_append_owned_callee_saved},
    {"array_1d_bounds_check_emit", TestGroup::kCodegen,
     &test_array_1d_bounds_check_emit},
    {"p0b_stale_member_unique_name", TestGroup::kCodegen,
     &test_p0b_stale_member_rebind_unique_name},
    {"p0b_stale_member_ambiguous_name", TestGroup::kCodegen,
     &test_p0b_stale_member_ambiguous_name},
    {"p0b_stale_member_no_symbol_name", TestGroup::kCodegen,
     &test_p0b_stale_member_no_symbol_name},
    {"r22r4_byteset_ref_argument", TestGroup::kCodegen,
     &test_r22r4_byteset_reference_argument},
    {"r22r4_undeclared_local_array", TestGroup::kCodegen,
     &test_r22r4_undeclared_local_array_diagnostic},
    {"c28_typeinfo_used_entries", TestGroup::kCodegen,
     &test_c28_typeinfo_used_entries},
    {"c28_typeinfo_merge_existing", TestGroup::kCodegen,
     &test_c28_typeinfo_merge_existing},
    {"c28_typeinfo_gate_relocations", TestGroup::kCodegen,
     &test_c28_typeinfo_gate_relocations},
    // C34-1：数据型属性项 `+0x0C = ud_type | state<<16`，p2 与 ECL 逐字节。
    {"r34_typeinfo_property_flags", TestGroup::kCodegen,
     &test_r34_typeinfo_property_flags},
    {"r34_p2_typeinfos_extra_ecl", TestGroup::kCodegen,
     &test_r34_p2_typeinfos_extra_ecl},
    // D3-A：窗口工程序言共享全局结构初始化 helper。
    {"d3a_shared_global_struct_init", TestGroup::kCodegen,
     &test_d3a_shared_global_struct_init},
    {"d3a_global_struct_init_idempotent", TestGroup::kCodegen,
     &test_d3a_global_struct_init_idempotent},
};

// ---------- C28-2：typeinfos 数据型库类型条目 ----------




namespace {
std::size_t c28_find_symbol(const ParsedCoff& parsed,
                            std::string_view name) {
    for (std::size_t i = 0; i < parsed.symbols.size(); ++i) {
        if (parsed.symbols[i].name == name) return i;
    }
    return static_cast<std::size_t>(-1);
}
}  // namespace


// 数据型条目：EOL 规则 = +0/+4 名字/egName、+0x14 state、+0x24 属性数；
// 无属性/无接口时 +0x28/+0x2c 为 0 且不发重定位；extra 按全局下标排序。
Status test_c28_typeinfo_used_entries() {
    std::size_t checks = 0;
    std::vector<codegen::StaticLibraryInfo> libraries;
    libraries.push_back(c28_krnln_with_types());
    const std::vector<std::uint32_t> used = {
        0x00010031u, 0x41016CAEu, 0x00010030u, 0x20000000u | 0x00010031u,
        0x80000001u};
    std::vector<codegen::TypeInfoRelocation> relocations;
    std::vector<std::string> warnings;
    auto built = codegen::build_used_type_table(
        libraries, used, {}, &relocations, &warnings);
    if (!built.ok()) return built.status();
    const auto& table = built.value();
    if (auto status = count_u64(checks, table.typeinfos.size(), 51u * 56u,
                                "c28 used typeinfos size");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, table.typeinfos_extra.size(), 30,
                                "c28 used extra size");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, relocations.size(), 2,
                                "c28 used relocation count");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, warnings.size(), 0,
                                "c28 used warning count");
        !status.ok()) {
        return status;
    }
    // 对象（全局下标 46）在前，变体型（47）在后。
    const std::size_t object_entry = 47u * 56u;
    const std::size_t variant_entry = 48u * 56u;
    if (auto status = count_u64(
            checks, c28_read_u32(table.typeinfos, object_entry + 0x00), 0,
            "c28 object name offset");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(
            checks, c28_read_u32(table.typeinfos, object_entry + 0x04), 5,
            "c28 object eg offset");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(
            checks, c28_read_u32(table.typeinfos, object_entry + 0x14),
            0x80000000u, "c28 object state");
        !status.ok()) {
        return status;
    }
    for (const std::uint32_t field : {0x24u, 0x28u, 0x2Cu}) {
        if (auto status = count_u64(
                checks, c28_read_u32(table.typeinfos, object_entry + field),
                0, "c28 object 0x28/0x2c zero");
            !status.ok()) {
            return status;
        }
    }
    if (auto status = count_u64(
            checks, c28_read_u32(table.typeinfos, variant_entry + 0x00), 15,
            "c28 variant name offset");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(
            checks, c28_read_u32(table.typeinfos, variant_entry + 0x04), 22,
            "c28 variant eg offset");
        !status.ok()) {
        return status;
    }
    const std::uint8_t expected_extra[] = {
        0xB6, 0xD4, 0xCF, 0xF3, 0x00, 'C',  'o',  'm',  'O',  'b',
        'j',  'e',  'c',  't',  0x00, 0xB1, 0xE4, 0xCC, 0xE5, 0xD0,
        0xCD, 0x00, 'V',  'a',  'r',  'i',  'a',  'n',  't',  0x00};
    if (auto status = count_bytes(checks, table.typeinfos_extra,
                                  expected_extra, "c28 used extra bytes");
        !status.ok()) {
        return status;
    }
    const codegen::TypeInfoRelocation& first = relocations[0];
    if (auto status = count_u64(checks, first.index, 47,
                                "c28 relocation 0 index");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(
            checks, first.relocate_property || first.relocate_interface, 0,
            "c28 relocation 0 no property/interface");
        !status.ok()) {
        return status;
    }
    return {};
}

// 窗口/控件条目已填时不得覆盖：只追加缺失的 Variant，extra 偏移接在原
// extra 之后。
Status test_c28_typeinfo_merge_existing() {
    std::size_t checks = 0;
    std::vector<codegen::StaticLibraryInfo> libraries;
    libraries.push_back(c28_krnln_with_types());
    codegen::TypeInfoTable table;
    table.typeinfos.assign(51u * 56u, 0);
    table.typeinfos_extra = {1, 2, 3, 4, 5, 6, 7, 8};
    // 模拟窗口后端已填的对象条目。
    for (std::size_t i = 0; i < 4; ++i) {
        table.typeinfos[47u * 56u + i * 4] = 0x11;
    }
    const std::vector<std::uint32_t> used = {0x00010030u, 0x00010031u};
    std::vector<codegen::TypeInfoRelocation> relocations;
    auto built = codegen::build_used_type_table(
        libraries, used, std::move(table), &relocations, nullptr);
    if (!built.ok()) return built.status();
    const auto& result = built.value();
    if (auto status = count_u64(
            checks, c28_read_u32(result.typeinfos, 47u * 56u + 0x00),
            0x11u, "c28 merge existing entry untouched");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(
            checks, c28_read_u32(result.typeinfos, 48u * 56u + 0x00), 8,
            "c28 merge appended name offset");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(
            checks, c28_read_u32(result.typeinfos, 48u * 56u + 0x04), 15,
            "c28 merge appended eg offset");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, result.typeinfos_extra.size(), 23,
                                "c28 merge extra size");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, relocations.size(), 1,
                                "c28 merge relocation count");
        !status.ok()) {
        return status;
    }
    return {};
}

// 门控/重定位位标：非窗口（window_typeinfo=false）不得给第 0 条发窗口
// 重定位；数据型条目无属性/无接口时 +0x28/+0x2c 不发重定位。
Status test_c28_typeinfo_gate_relocations() {
    std::size_t checks = 0;
    codegen::MinimalTemplateOptions options;
    options.typeinfos.assign(51u * 56u, 0);
    options.typeinfos_extra = {1, 2, 3, 4};
    options.window_typeinfo = false;
    auto generated = codegen::emit_minimal_object(std::move(options));
    if (!generated.ok()) return generated.status();
    auto parsed_result = parse_coff_object(generated.value().object);
    if (!parsed_result.ok()) return parsed_result.status();
    const ParsedCoff& parsed = parsed_result.value();
    const std::size_t typeinfos_symbol = c28_find_symbol(parsed, "typeinfos");
    const std::size_t extra_symbol =
        c28_find_symbol(parsed, "typeinfos_extra");
    if (typeinfos_symbol == static_cast<std::size_t>(-1) ||
        extra_symbol == static_cast<std::size_t>(-1)) {
        return fail("c28 gate: typeinfos symbol missing");
    }
    const std::size_t typeinfos_section = static_cast<std::size_t>(
        parsed.symbols[typeinfos_symbol].section_number - 1);
    std::size_t extra_relocations = 0;
    for (const ParsedCoffRelocation& relocation :
         parsed.sections[typeinfos_section].relocations) {
        if (relocation.symbol_index == extra_symbol) ++extra_relocations;
    }
    if (auto status = count_u64(checks, extra_relocations, 0,
                                "c28 non-window no window typeinfo relocs");
        !status.ok()) {
        return status;
    }

    // 数据型条目：+0/+4 恒发，+0x28/+0x2c 由位标控制。
    codegen::MinimalTemplateOptions data_options;
    data_options.typeinfos.assign(51u * 56u, 0);
    data_options.typeinfos_extra = {1, 2, 3, 4};
    data_options.window_typeinfo = false;
    codegen::MinimalTypeInfoEntry entry;
    entry.index = 48;
    entry.relocate_property = false;
    entry.relocate_interface = false;
    data_options.control_typeinfos.push_back(entry);
    auto data_object = codegen::emit_minimal_object(std::move(data_options));
    if (!data_object.ok()) return data_object.status();
    auto data_parsed_result = parse_coff_object(data_object.value().object);
    if (!data_parsed_result.ok()) return data_parsed_result.status();
    const ParsedCoff& data_parsed = data_parsed_result.value();
    const std::size_t data_symbol = c28_find_symbol(data_parsed, "typeinfos");
    const std::size_t data_extra = c28_find_symbol(data_parsed, "typeinfos_extra");
    if (data_symbol == static_cast<std::size_t>(-1) ||
        data_extra == static_cast<std::size_t>(-1)) {
        return fail("c28 data: typeinfos symbol missing");
    }
    const std::size_t data_section =
        static_cast<std::size_t>(data_parsed.symbols[data_symbol].section_number -
                                 1);
    bool has_28 = false;
    bool has_2c = false;
    std::size_t data_extra_relocs = 0;
    const std::uint32_t base = 48u * 56u;
    for (const ParsedCoffRelocation& relocation :
         data_parsed.sections[data_section].relocations) {
        if (relocation.offset == base + 0x28) has_28 = true;
        if (relocation.offset == base + 0x2C) has_2c = true;
        if (relocation.symbol_index == data_extra) ++data_extra_relocs;
    }
    if (auto status = count_u64(checks, has_28 || has_2c, 0,
                                "c28 data no property/interface reloc");
        !status.ok()) {
        return status;
    }
    if (auto status = count_u64(checks, data_extra_relocs, 2,
                                "c28 data name/eg relocs");
        !status.ok()) {
        return status;
    }
    return {};
}

// W16b：第三方/模块库「盒式对象」返回。元数据裸 ret_type 是类型表下标+1，
// 类型 state=0x80000000、element_count=0、非枚举/非组件（e2ee `存取列表`
// 等）。ECL LinkImage 调用只在 eax 取 4B 对象块指针，故按 Int 建模、dt
// 保留裸类型码（与 map_command_return 的 case 0x4 同型）。
Status test_w16b_boxed_object_return() {
    libmeta::LibraryInfo library;
    libmeta::DataTypeInfo enumerated;
    enumerated.index = 1;
    enumerated.state = 1u << 22;  // 枚举
    libmeta::DataTypeInfo component;
    component.index = 2;
    component.state = 0x40u;  // LDT_WIN_UNIT 组件
    libmeta::DataTypeInfo keyed;
    keyed.index = 3;
    keyed.state = 0x80000000u;
    libmeta::DataTypeInfo boxed;
    boxed.index = 4;
    boxed.state = 0x80000000u;
    libmeta::DataTypeInfo element;
    element.index = 5;
    element.state = 0x80000000u;
    element.element_count = 2;
    library.types = {enumerated, component, keyed, boxed, element};

    const auto unsupported = [](std::uint32_t dt) {
        codegen::detail::CommandReturn returns;
        returns.type = codegen::ValueType::Int;
        returns.has_value = true;
        returns.supported = false;
        returns.dt = dt;
        return returns;
    };

    {
        codegen::detail::CommandReturn returns = unsupported(4);
        codegen::detail::apply_boxed_object_return(returns, library, 2);
        if (!returns.supported || !returns.has_value ||
            returns.type != codegen::ValueType::Int || returns.dt != 4 ||
            returns.is_all || returns.returns_component) {
            return fail("boxed_object_return: 裸 ret_type=4 应放行为 Int/dt=4");
        }
    }
    {
        codegen::detail::CommandReturn returns = unsupported(3);
        codegen::detail::apply_boxed_object_return(returns, library, 2);
        if (!returns.supported || returns.type != codegen::ValueType::Int ||
            returns.dt != 3) {
            return fail("boxed_object_return: 裸 ret_type=3 应放行");
        }
    }
    const auto rejects = [&](std::uint32_t dt, std::uint32_t high,
                             const char* what) -> Status {
        codegen::detail::CommandReturn returns = unsupported(dt);
        codegen::detail::apply_boxed_object_return(returns, library, high);
        if (returns.supported) return fail(std::string(what) + " 不应放行");
        if (returns.type != codegen::ValueType::Int || returns.dt != dt) {
            return fail(std::string(what) + " 不应改动返回值");
        }
        return {};
    };
    if (auto status = rejects(1, 2, "枚举"); !status.ok()) return status;
    if (auto status = rejects(2, 2, "组件"); !status.ok()) return status;
    if (auto status = rejects(5, 2, "元素型"); !status.ok()) return status;
    if (auto status = rejects(6, 2, "越界类型码"); !status.ok()) return status;
    if (auto status = rejects(4, 1, "krnln(high=1)"); !status.ok()) {
        return status;
    }
    {
        codegen::detail::CommandReturn returns;
        returns.type = codegen::ValueType::Bool;
        returns.has_value = true;
        returns.supported = true;
        returns.dt = 4;
        codegen::detail::apply_boxed_object_return(returns, library, 2);
        if (returns.type != codegen::ValueType::Bool || returns.dt != 4) {
            return fail("boxed_object_return: 已支持返回不应被覆盖");
        }
    }
    return {};
}

// W16b：动态实参白名单。B26 日期时间型复用静态路径的 8B double 编组；
// 长整数型（0x80000401）实测 ECL 1.2.5.7 动态编译 rocket_support
// `火箭_原子计数.创建/加上并取/加长整数` 接受并按 8B Long 处理
// （2026-12-20：ECL 动态产物与 ecxx 输出均为 `真|10000000000`），已放行。
// 子程序指针等未验证编组仍必须拒绝。
Status test_w16b_dynamic_argument_types() {
    using codegen::detail::dynamic_argument_type_supported;
    if (!dynamic_argument_type_supported(codegen::detail::kDtDate)) {
        return fail("dynamic_argument_types: kDtDate 必须放行");
    }
    for (const std::uint32_t type :
         {codegen::detail::kDtInt, codegen::detail::kDtBool,
          codegen::detail::kDtDouble, codegen::detail::kDtFloat,
          codegen::detail::kDtText, codegen::detail::kDtBin,
          codegen::detail::kDtAll, codegen::detail::kDtStatement,
          codegen::detail::kDtInt64, 0u,
          1u /* 本库类型表 1 基下标（高 16 位为 0） */}) {
        if (!dynamic_argument_type_supported(type)) {
            return fail("dynamic_argument_types: 已支持类型被拒绝: 0x" +
                        std::to_string(type));
        }
    }
    for (const std::uint32_t type : {codegen::detail::kDtSubPtr}) {
        if (dynamic_argument_type_supported(type)) {
            return fail("dynamic_argument_types: 未验证类型被放行: 0x" +
                        std::to_string(type));
        }
    }
    return {};
}

constexpr TestCase kW16aTests[] = {
    {"coff_writer", TestGroup::kCodegen, &test_w16a_coff_writer},
    {"templates", TestGroup::kCodegen, &test_w16a_templates},
    {"ecl_compare", TestGroup::kCodegen, &test_w16a_ecl_compare, true},
    {"end_to_end", TestGroup::kCodegen, &test_w16a_end_to_end, true},
    {"nested_output", TestGroup::kCodegen, &test_w16a_nested_output, true},
    {"b74_dll_template", TestGroup::kCodegen, &test_b74_dll_template},
};
constexpr TestCase kW16bTests[] = {
    {"boxed_object_return", TestGroup::kCodegen,
     &test_w16b_boxed_object_return},
    {"dynamic_argument_types", TestGroup::kCodegen,
     &test_w16b_dynamic_argument_types},
};
void RegisterCodegenTests(TestRegistry& registry) {
    registry.add("W15", kW15Tests);
    registry.add("W16", kW16Tests);
    registry.add("W17", kW17Tests);
    registry.add("W16b", kW16bTests);
}
void RegisterCoffTests(TestRegistry& registry) {
    registry.add("W16a", kW16aTests);
}

}  // namespace detail
}  // namespace ecxx::cli
