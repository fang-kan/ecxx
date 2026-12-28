// ecxx — test_e2e_registry.cpp LINUX-MIN/W20c2/C10-4b-1/R22 + 注册表
// 批 51：自 src/cli/tests/test_e2e.cpp 纯移动拆分；测试名/注册顺序/full_only 不变。
#include "cli/tests/test_internal.h"

#include "codegen/linkimage_diag.h"

namespace ecxx::cli {
namespace detail {

// 批 51：注册表引用的用例定义分布在各拆分 TU，前置声明保持注册顺序。
Status test_r_backlog_swap_array_shape();
Status test_r_backlog_const_literal_array();
Status test_r_backlog_class_covariant();
Status test_r_backlog_member_array_zero();
Status test_ecl_10019_type_member_array_fatal();
Status test_r_backlog_array_count_scalar();
Status test_r_backlog_swap_error_code();
Status test_r_backlog_receive_var_scalar();
Status test_r_backlog_receive_var_component();
Status test_r_backlog_component_ref_param();
Status test_r_backlog_class_struct_dynamic_array();
Status test_r_barectrl_prebind();
Status test_r_barectrl_user_arg();
Status test_r_barectrl_library_dt();
Status test_r_barectrl_ambiguous();
Status test_r21_bare_menu_original_tag();
Status test_swap_self_scalar();
Status test_swap_self_array();
Status test_pe_timestamp_deterministic();
Status r20_pe_export_timestamp();
Status test_epk_module_window_reachable();
Status test_epk_module_window_unreachable();
Status test_epk_module_window_readonly();
Status test_epk_module_window_runtime();
Status test_c19_epk_module_startup_direct();
Status test_c19_epk_module_startup_inlined();
Status test_b90_module_init_e2e();
Status test_w10c_ast_emit();
Status test_w13c_exe_strict();
Status test_r12_imported_parse_gaps();
Status test_w13c_unreachable_report();
Status test_b101_text_code_legal_e();
Status test_b101_text_code_invalid_expr_e();
Status test_w6b_edge_args();
Status test_w18_console();
Status test_w18_text();
Status test_w18_arith();
Status test_w18_end_command();
Status test_w18_discard_double();
Status test_r26_copy_epk_const_date();
Status test_r32_clone_module_epk_runtime();
Status test_r32_epk_args_runtime();
Status test_w6b_fill_by_name();
Status test_b126_import_public_type_name_reuse();
Status test_b126_import_member_mapping_gated();
Status test_b126_reuse_class_member_no_duplicate();
Status test_module_fill_default_on();
Status test_module_fill_disabled();
Status test_w43_module_private_library_bind();
Status test_w43_module_private_library_runtime();
Status test_w6b_module_class();
Status test_w6b_module_class_e();
Status test_w6b_module_type_remap();
Status test_w6b_module_decl_import_flags();
Status test_w6b_module_window();
Status test_w6b_module_window_roundtrip();
Status test_w6b_module_window_event();
Status test_w6b_module_window_direct_e();
Status test_w6b_module_menu_event();
Status test_w6b_module_window_events_all();
Status test_w6b_test3_bitwise();
Status test_w6b_multi_module();
// B106：模块导入重复声明/方法体独立门禁（fixtures/b106-module-dup）。
Status test_b106_imported_dup_method_first();
Status test_b106_imported_dup_const_ok();
Status test_b106_imported_dup_global_type_scope();
Status test_b106_imported_dll_bad_return_10016();
Status test_b106_module_dup_dll_not_global_duplicate();
// B106：--independent 强制 eager 模块导入（fixtures/b106-prune-libs）。
Status test_b106_independent_eager_module_libs();
// W43/批 104：模块私有库只被库常量引用时，独立资产仍打包（const.fne）。
Status test_w43_module_private_constant_lib_asset();
Status test_r19_tag_collision_method();
Status test_r19_tag_collision_type();
Status test_r19_tag_collision_global();
Status test_r19_tag_collision_const();
Status test_r19_tag_collision_dll();
Status test_r20_check_module_decl_stub_reuse();
Status test_r20_check_consumer_duplicate_kept();
Status test_t2e_module_emit_gaps();
Status test_w37_release_debug_trim();
Status test_w37_debug_build_codegen();
Status test_w37_release_debug_trim_run();
Status test_w37_debug_output_run();
Status test_w37_debug_temp_version_run();
Status test_w37_debug_runtime_error_run();
Status test_w37_debug_unhandled_exception_run();
Status test_w37_debug_pause_assert_run();
Status test_t4b_link_image_debug_uef_run();
Status test_w11_return_type_dot_e();
Status test_w40_typecheck_reject();
Status test_w40_typecheck_accept_run();
Status test_w22a1_precompiled_stub();
Status test_w22_wke_static_command();
Status test_w22_static_deps_link();
Status test_w22_static_deps_missing();
Status test_static_lib_subdir_dependency();
Status test_t2e_optional_component_ref_omitted();
Status test_w22_dll_call_diag();
Status test_w22_dll_call_run();
Status test_linux_elf_min();
Status test_linkimage_diag_env();
Status test_linkimage_menu_component_field();
Status test_b104_component_all_arg_pair();
Status test_linux_elf_scope_reject();
Status test_linux_elf_mode_reject();
Status test_w35_link_image();
Status test_w35_call_abi();
Status test_w35_epk();
Status test_w35_epk_globals();
// B102：ec/epk 同名 `.ec` 覆盖硬保护。
Status test_b102_epk_overwrite_guard();
Status test_b102_ec_overwrite_guard();
Status test_b102_ec_dot_e_overwrite_guard();
// B104：ec 拒绝模块源码内重复 DLL/类型（10131/10129），合法模块照写。
Status test_b104_ec_refuses_dup_dll_type();
// T15：ec 拒绝模块源码内重复子程序/全局变量（10128/10134），合法模块照写。
Status test_b104_ec_refuses_dup_method_global();
// B101g：EPK 短名含 `.` 拒绝（rc=3，无产物）。
Status test_b101g_epk_dot_name();
Status test_n3_epk_class_rejected();
Status test_w51_epk_export_hash();
Status test_w52_epk_dispatch_key();
Status test_b99_epk_window_type0_signature();
Status test_w52_epk_dispatch_runtime();
Status test_w52_epk_dispatch_default_off();
Status test_w53_epk_mcalllib_import_split();
Status test_w53_epk_export_own_only();
Status test_w53_epk_declaration_libraries();
Status test_epk_decl_export_signature_types();
Status test_epk_dynamic_library_description();
Status test_epk_dynamic_library_no_static_lib();
Status test_w53_epk_krnln_table_object();
Status test_w53_epk_dispatch_krnln_runtime();
Status test_w54_epk_array_param_external_frame();
Status test_b132_epk_optional_array_flag();
Status test_w54_epk_reloc1_tables();
Status test_w54_epk_startup_class_object();
Status test_w54_epk_global_class_init_layout();
Status test_w54_epk_global_class_init_run();
Status test_w54_exe_global_class_init();
Status test_w55_epk_const_return_assignment();
Status test_w55_epk_const_return_discard();
Status test_w30_fix_text_compare();
Status test_text_null_as_empty_compare();
Status test_w30_fix_ref_typed_array();
Status test_w30_fix_array_struct();
Status test_w30_fix_array_ref_temp();
// B100-T9：bit16 接收变量位置的数值算术临时值。
Status test_t9_receive_temp_expr_abi();
Status test_t9_ubound_temp_expr();
Status test_t9_xchg_temp_expr();
Status test_t9_read_temp_expr_runtime();
Status test_b114_object_chain_element_runtime();
Status test_b114_object_scalar_assign_10044();
Status test_b115_library_scalar_assign_10044();
Status test_b115_library_return_10044();
Status test_b116_array_forms_10044_10051();
Status test_b118_statement_target_10024();
Status test_b119_bit_operator_call_operand_10044();
Status test_b119_bit_operator_class_operand_ok();
Status test_b120_operator_call_operands_10044();
Status test_b120_operator_call_accept_ok();
Status test_b116_subptr_return_10062();
Status test_b116b_statement_method_return();
Status test_b116b_subptr_class_return_10062();
Status test_b117_statement_source_10044();
Status test_t9_xchg_temp_expr_runtime();
Status test_t9_force_xchg_temp_expr_runtime();
Status test_t9_ref_temp_expr_codegen();
Status test_b100r8_force_xchg_cleanup_scope();
Status test_w34_loader();
Status test_w34_ret_type_deps();
Status test_w41_inline_pseudo_memo();
Status test_w41_select_property_write();
Status test_w42_choose_xchg_runtime();
Status test_w42_choose_const_oob();
Status test_w42_byteset_variadic();
Status test_w42_xchg_type_mismatch();
// B100 R3 Q4：选择/多项选择 静态推断（常量折叠/10085/10084/10044）。
Status test_b100q4_choose_const_fold();
Status test_b101_literal_array_compare_runtime();
Status test_b100q4_choose_const_oob();
Status test_b100q4_choose_var_mixed_10084();
Status test_b100q4_choose_const_selected_10044();
Status test_b100q4_choose_mixed_runtime();
Status test_b100q4_multi_const_idx2_10044();
Status test_w56_epk_text_param_external_frame();
Status test_w56_epk_generic_param_rejected();
Status test_b99_epk_private_all_release();
Status test_b99_epk_legacy_all_omitted();
Status test_b99_epk_legacy_all_omitted_array();
// 批 100：legacy ALL 显式空 `()` 与省略同形（16B 帧）。
Status test_b100_epk_legacy_all_empty();
Status test_w56_force_xchg_var();
Status test_w56_force_xchg_size_mismatch();
Status test_w56_force_xchg_hetero_scalar();
Status test_w56_force_xchg_long_double_bits();
Status test_b104_xchg_stmt_width_4b();
Status test_b104_xchg_stmt_width_8b();
Status test_b104_xchg_variant_numeric();
Status test_b104_xchg_variant_int_accept();
Status test_b104_var_assign_int_text();
// B107：变体型整体赋值与元素插入/加入的类型不匹配（通用型/对象/库类型）。
Status test_b107_variant_assign_lib_10044();
Status test_b107_variant_element_type_10044();
// B108：变体型连续赋值（AssignChain）的数组元素目标与双向 10044。
Status test_b108_variant_chain_index_target();
Status test_b108_variant_chain_type_10044();
Status test_b110_arrlit_var_elem_variant_10040();
// B111：`连续赋值` 的常量字面量数组源 → 变体型目标的 10044 提前到 check。
Status test_b111_chain_arrlit_variant_10044();
// B111b：`连续赋值` 非字面量源：标量→变体型 10044、自赋值 10092、通用型
// 目标 10051 提前到 check。
Status test_b111b_chain_scalar_and_self_codes();
// B112：`连续赋值` 成员/数组元素目标（成员自赋值不报 10092、元素目标全源类型）
// 与 `#常量` 元素数组的 10044 矩阵。
Status test_b112_chain_member_and_index_targets();
Status test_b112_chain_const_literal_array_10044();
// B113：带副作用调用源 + 多目标元素（源只求值一次）与结构源深拷贝链。
Status test_b113_chain_side_effect_once_index_targets();
Status test_b113_chain_struct_whole_deep_copy();
Status test_b104_force_xchg_array_values();
// B104-T12：标量组件槽 `强制交换变量`（窗口/编辑框/跨类型尺寸）。
Status test_b104_force_xchg_component_window();
Status test_b104_force_xchg_component_edit();
Status test_b104_xchg_component_int_width();
Status test_b104_xchg_component_long_width();
Status test_w56_swap_type_mismatch();
// B100-R8：强制交换变量非数值同宽异类型 + 字面量数组字节集拼接。
Status test_b100r8_force_xchg_text_bin_cleanup();
Status test_b100r8_force_xchg_date_width();
Status test_b100r8_force_xchg_class_int();
Status test_b101_force_xchg_struct_slot();
Status test_b101_force_xchg_elem_slot4();
Status test_b101_swap_elem_slot4();
Status test_b101_force_xchg_hetero_elem();
Status test_b101_force_xchg_class_elem();
Status test_b100r8_literal_array_add_byteset();
Status test_w57_epk_dispatch_e_0x0c();
Status test_w57_epk_dispatch_load_semantics();
Status test_b99_epk_stem_name_e2e();
Status test_w57_epk_dispatch_debug_error();
Status test_w58_epk_reloc1_table3();
Status test_w58_epk_reloc1_table3_run();
Status test_b59_omitted_ref_param();
Status test_b61_raw_ret_call_cleanup();
Status test_b66_byteset_param_writeback();
Status test_b68_all_param_abi();
Status test_b101_all_return_forward();
Status test_b101_all_param_layout();
Status test_b101_generic_literal_array_abi();
Status test_b101c_all_return_concrete();
Status test_b101c_byteset_literal_return();
Status test_c97_subptr_byteset_param();
Status test_b98_self_assign_mul_one();
Status test_b99_text_arithmetic_10044();
Status test_b100r3_q1_numeric_only_library();
Status test_b100r3_q1_reverse_enums();
Status test_b100r3_q2_add_library_state();
Status test_b100r3_q2_add_external_library();
Status test_b104_r2_library_assign_return_10044();
Status test_b104_r2_enum_and_compare_direction();
Status test_b100_subptr_reachability();
Status test_w58_epk_spec_cross_callback();
Status test_r18_epk_lazy_reuse();
Status test_r18_epk_debug_version_trim();
Status test_r19_debug_version_compound_trim();
Status test_t2e_module_records();
Status test_t2e_module_public_actions();
Status test_t2e_module_records_run();
Status test_t2e_free_sub_self_chain();
Status test_t4_member_call_chain();
Status test_t4_member_index_chain();
Status test_t4_member_indexexpr_chain();
Status test_t4_receiver_call_chain();
Status test_t2e_no_trailing_empty();
Status test_t2e_block_tail_condition_empty();
Status test_t4_official_latest_roundtrip();
Status test_t2e_member_call_chain();
Status test_r19_t2e_module_warning_suppressed();
Status test_r19_t2e_module_warning_negative();
Status test_r19_ec_names_module();
Status test_r19_ec_names_public_global();
Status test_w19_ctrl_a();
Status test_w19_ctrl_b();
Status test_w19_judge_loops();
Status test_w19_step_zero();
Status test_w19_step_zero_run();
Status test_w19_float_compare_eps();
Status test_w20a_arrtext_a();
Status test_w20a_arrtext_b();
Status test_w20a_synth();
Status test_w20a_multi_dim();
Status test_array_flat_multidim_run();
Status test_w20b1_redef_append();
Status test_w20b1_clear_empty();
Status test_w20b1_ubound_copy();
Status test_w20b1_append_realloc();
Status test_w20b1_array_element_owner();
Status test_w20b1_array_element_owner_member();
Status test_w20b1_member_clear_empty_block();
Status test_w20b1_fixed_text_array_release();
Status test_w20c1_struct_slots_layout();
Status test_w20c1_struct_slots_raw();
Status test_w20c1_top_struct_slot_layout();
Status test_w20c1_struct_array_layout();
Status test_w20c1_struct_array();
Status test_w20c1_float32_raw();
Status test_w20c1_float32_e2e();
Status test_w20c1_point();
Status test_w20c1_value_copy();
Status test_w20c1_nested();
Status test_w20c1_struct_return();
Status test_w20c1_struct_return_param();
Status test_w20c1_struct_ret_class();
Status test_w20c1_struct_param_class();
Status test_w20c1_struct_field_owner();
Status test_w20c1_data_address();
Status test_w20c1_nested_slot();
Status test_w20c1_top_struct_slot();
Status test_w20c1_nested_assign();
Status test_w20b2_layout();
Status test_w20b2_rejections();
Status test_w20b2_member_array_run();
Status test_w20b2_member_array_assign();
Status test_w20b2_member_array_destroy();
Status test_w20b2_narrow_array_run();
Status test_w20b2_narrow_array_members();
Status test_w20b2_member_array_dynamic();
Status test_w20b2_member_array_dynamic_self();
Status test_w39_binary_member_array();
Status test_w20d_add();
Status test_w20d_factorial();
Status test_w20d_chain_double();
Status test_w20d_empty_counter();
Status test_w20d_array_literal_arg();
Status test_codegen_array_element_type_compat();
Status test_w20d_subptr();
Status test_w39_insert_member_run();
Status test_w39_insert_member_bounds();
Status test_w39_insert_member_struct();
Status test_w39_insert_member_class();
Status test_w50j_append_text_array_literal();
Status test_w50j_remove_member_struct();
Status test_w50j_member_array_assign_sources();
Status test_w50j_array_variable_call_return();
Status test_r33_remove_member_pos_zero_10089();
Status test_r33_member_array_multi_remove();
Status test_r34_get_object_type_e2e();
Status test_w50j_find_file_runtime();
Status test_w50j_find_file_pattern_owner();
Status test_w39_insert_member_value();
Status test_w39_inline_machine_code();
Status test_w51_property_readonly();
Status test_w52_date_property_type();
// WINDOW-PROP-RUNTIME：UD 映射/日期身份/字节集字面量/整体字体读/10044。
Status test_wpr_property_ud_type_mapping();
Status test_wpr_date_property_static_identity();
Status test_wpr_byteset_literal_property_write();
Status test_wpr_font_property_read_whole();
Status test_wpr_property_conversion_10044();
Status test_w53_unit_result_expression();
Status test_w53b_unit_result_arg_push_order();
Status test_w53c_library_component_expr_arg();
Status test_w53d_unit_result_component_return();
Status test_w39_control_member_object_ref();
Status test_w39_control_member_compare_unit();
Status test_w39_component_choose_assign();
Status test_w39_component_assign_all_source_rejected();
Status test_w54_struct_choose_pod();
Status test_w54_struct_select_pod();
Status test_w54_struct_choose_deep_copy();
Status test_w54_class_choose_assign();
Status test_w54_struct_array_choose_assign();
Status test_w20c2a_counter();
Status test_w20c2a_params();
Status test_w20c2a_destroy_order();
Status test_w20c2_class_return();
Status test_w20c2_class_param();
Status test_w20c2_class_field_owner();
Status test_w20c2_class_field_ctor();
Status test_w24a2_global_class();
Status test_w20c2_class_array_members();
Status test_w20c2_class_array_struct_dynamic();
Status test_w20c2_class_array_prune();
Status test_w20c2_class_array_assign();
Status test_r13_class_assign_slot();
Status test_r13_class_assign_indirect();
Status test_r13_class_member_loop();
Status test_w20c2_self_ref_array();
Status test_w20c2_global_exit_dtor();
Status test_w20c2_dynamic_array_owner();
Status test_w20c2_dynamic_array_return_value();
Status test_w20c2b_override();
Status test_w20c2b_virtual_dispatch();
Status test_w20c2b_ctor_dtor();
Status test_w20c3a_static_local();
Status test_w20c3a_ref_swap();
Status test_w20c3a_ref_more();
Status test_w20c3_static_struct();
Status test_w20c3_static_struct_array_codegen();
Status test_w20c3_static_struct_array_text();
Status test_w20c3_static_struct_array_scalar();
Status test_w39_class_static_local();
Status test_w20c3b_array_readonly();
Status test_w20c3b_array_mutate();
Status test_w20c3b_global_arrays();
Status test_w20c3b_struct_array_param();
Status test_w20c3b_class_array_param();
Status w22c_component_field_e2e();
Status w22_component_field_layout_krnln_e2e();
Status test_w20c4_literal_length();
Status test_w20c4_to_text();
Status test_w20c4_to_text_encoding();
Status test_c23_select_mixed_float_long_values();
Status test_w20c4_copy_index();
Status test_w20c4_bin_owner_assign();
Status test_w20c4_bin_owner_alias();
Status test_w24a2_start_hard_error();
Status test_win_strict_event_hard_error();
Status test_w24a2_client_children();
Status test_r15_window_close_exit0();
Status test_r15_synthetic_startup_globals();
Status test_r15_window_close_exit0_independent();
Status test_r15_window_close_exit0_debug();
Status test_r15_window_globals_debug_close();
Status test_debug_window_console_e2e();
Status test_r15_message_box_close();
Status test_w24a2_client_chain();
Status test_w23_multi_window_single_load();
Status test_w23_multi_window_two_loads();
Status test_w24_menu_event();
Status test_w24_menu_tree();
Status test_w24_hotkey();
Status test_w24_control_events();
Status test_w24_control_props();
Status test_w24_member_commands();
Status test_w25_unit_local_assign();
Status test_w25_window_control_assign();
Status test_w25_event_unit_assign();
Status test_b130_flat_assembly_control_property();
Status test_w50_object_param_component_field();
Status test_w50_object_param_control_by_value();
Status test_w50_object_param_forward();
Status test_w50_receiver_optional_tail_args();
Status test_w50b_optional_object_flags();
Status test_w50b_byteset_context_values();
Status test_w50b_generic_array_param();
Status test_w50b_struct_return_element_assign();
Status test_w50c_member_receiver_call_expr();
Status test_w50c_chain_index_receiver();
Status test_w50c_member_array_argument();
Status test_w50c_struct_return_member();
Status test_r26_array_literal_temp_free();
Status test_r26_array_literal_arg_frame();
Status test_r27_coff_ref_temp_spill_frame();
Status test_r27_coff_struct_empty_temp_spill();
Status test_r27_linkimage_array_temp_extra();
Status test_r27_epk_array_temp_cleanup();
Status test_r32_epk_text_array_literal_arg();
Status test_r32_epk_owned_text_temp_cleanup();
Status test_r38_epk_text_lvalue_direct_slot();
Status test_r38_module_text_slot_private_method();
Status test_r38_external_slot_self_assign_guard();
Status test_r38_epk_text_rvalue_external_slot();
Status test_r39_text_arg_clone_const_variable();
Status test_r39_text_arg_clone_const_array_element();
Status test_r39_text_arg_clone_const_member();
Status test_r39_module_clone_const_assign_keeps_copy();
Status test_r39_coff_text_param_lvalue_slot();
Status test_r39_coff_text_param_temp_slot_free();
Status test_r39_coff_text_param_optional_omitted();
Status test_r39_dll_text_param_pointer_value();
Status test_b131_epk_method_ref_consumer_tag_guard();
Status test_ide_commented_block_no_code();
Status test_w35a_text_compare_owned_operand_only();
Status test_subptr_stdcall_thunk_text_slot_bridge();
Status test_vtable_stdcall_thunk_text_copy();
Status test_vtable_link_image_text_thunk();
// W9：复制 helper NULL 分支（`&方法`/vtable 两路径的栈配对 + 空文本语义）。
Status test_subptr_text_copy_null_branch();
// C98-1：vtable/COM 槽的字节集形参所有权（深拷贝 + 调用后释放副本）。
Status test_vtable_stdcall_thunk_binary_copy();
Status test_vtable_link_image_binary_thunk();
// B99：`参考`/`可空 字节集` vtable 槽按 ECL 调用方 4B 槽地址直通。
Status test_vtable_reference_binary_slot_passthrough();
// 批 98：LinkImage 头 +0x34 模块 ID 种子（0x0C fresh/stale 公式）。
Status test_linkimage_module_flags_formula();
// C96-1：`&方法`/vtable thunk 的每方法“上次返回”槽（文本/字节集）。
Status test_subptr_return_slot();
Status test_linkimage_subptr_return_slot();
// C96-1 缺口：COFF 静态退出清理 + LinkImage DLL detach 清理。
Status test_subptr_return_slot_exit_cleanup();
// B98-3：DLL 文本/字节集返回槽每导出独立（无单一全局）。
Status test_b98_dll_per_export_return_slots();
// C97-2：LinkImage/EPK 无桥接形参的裸 vtable 槽同样走返回槽序列。
Status test_vtable_bare_return_slot();
Status test_r39c_names_only_typeinfos();
Status test_r39c_names_only_keeps_filled_entries();
Status test_r39c_epk_command_table_wraps_get_object_type();
Status test_r39c_epk_load_hook_gate();
Status test_r27_linkimage_ref_temp_spill();
Status test_r27_linkimage_ref_text_temp_gate();
Status test_r27_epk_ref_temp_spill();
Status test_b104_epk_omitted_array_empty_block();
Status test_w50d_dll_int64_return();
Status test_w50d_dll_int64_argument();
Status test_w50d_to_long_expression();
Status test_w50d_variant_read_property();
Status test_object_local_lifecycle();
Status test_object_global_array_lifecycle();
Status test_variant_temp_transfer();
Status test_variant_global_cleanup();
Status test_variant_array_assign_owned_transfer();
Status test_variant_ref_all_owned_release();
Status test_w50e_dll_nested_struct_wire();
Status test_b98_dll_struct_array_element_arg();
// B144：DLL `对象`/类实参按 ECL 压 4B 块指针。
Status test_b144_dll_object_argument();
Status test_w50e_dll_reference_temporary();
Status test_w50e_struct_reference_argument();
Status test_w50e_optional_struct_empty();
Status test_w50e_dll_struct_array_flatten();
Status test_r13_dll_text_array();
Status test_r13_dll_binary_array();
Status test_r13_dll_array_element_mismatch();
Status test_r14_dll_struct_array_writeback();
Status test_r14_dll_class_array_writeback();
Status test_r14_dll_class_array_requires_vtable();
Status test_r15_dll_class_array_link_image_supported();
Status test_r14_dll_text_array_ownership();
Status test_r14_dll_struct_scalar_text_deep_copy();
Status test_r15_dll_struct_array_recursive();
Status test_r15_dll_class_array_narrow_wire();
Status test_r15_dll_nested_class_member();
Status test_r15_textarr_safe_free();
Status test_r15_textarr_member_safe_free();
Status test_r15_empty_text_array();
Status test_r21_dll_text_array_empty_nonnull();
Status test_r21_class_narrow_wire_layout();
Status test_r21_lazy_gates_baseline();
Status test_w50e_dll_dangling_struct_type();
Status test_w50e_select_double_stack_balance();
Status test_w50e_optional_struct_select_runtime();
Status test_w50f_all_text_library_argument();
Status test_w50f_all_text_parameter();
Status test_w50f_all_text_property();
Status test_w50f_customize_binary_property();
Status test_w50f_font_element_layout();
Status test_w50f_font_default_initialization();
Status test_w50f_nested_font_property();
Status test_w50f_nested_font_read();
Status test_w50f_font_whole_property();
Status test_w50f_music_binary_owned();
Status test_w50g_window_global_component_layout();
Status test_w50g_component_reference_equality();
Status test_w50g_variant_array_lifecycle();
Status test_w50g_variant_array_runtime();
Status test_w50g_rocket_element_lifecycle();
Status test_b135_support_element_link_image();
Status test_w50h_element_clone_lifecycle();
Status test_n7_support_element_dtor_owns_fields();
Status test_w50i_long_intdiv_runtime();
Status test_w50i_long_mul_rounding_runtime();
Status test_w50i_variant_temp_release_runtime();
Status test_w50i_empty_text_library_argument();
Status test_w50j_text_code_statement();
Status w31b_target_profile();
Status test_w24_property_write();
Status test_w24_object_address();
Status test_w25_properties();
Status test_w25_resources();
Status test_w25_version_resource();
Status test_w25_window_icon_runtime();
Status test_w25_lib_resources();
Status test_g2c_vc6_shim();
Status test_g2c_client_fill_link();
Status test_g2c_krnln_static_alias_direct();
Status test_w6b_fill_diagnostics();
Status test_w6b_module_ui_skip();
Status test_epk_static_10148();
Status test_epk_direct_stub_10148();
Status test_module_same_name_pairing();
Status test_module_same_name_equivalence_gate();
Status test_b100r8_duplicate_module_method();
Status test_module_library_scope();
Status test_c22_dll_reused_param_dangling_tag();
Status test_c22_library_guid_merge();
Status test_c22_library_guid_merge_reverse();
Status test_w39_epk_export_name_warning();
Status test_batch1_class_self();
Status test_batch1_class_self_non_class_error();
Status test_batch1_library_return_type_pack();
Status test_batch1_bare_control_receiver();
Status test_batchA_egrid_struct_return();
Status test_batchA_window_ref_generic_param();
Status test_batchA_menu_field_property();
Status test_batchA_dll_float();
Status test_batchA_call_expr_lvalue_10051();
Status test_batchB_imported_class_10051_unchecked();
Status test_batchB_imported_class_10051_referenced();
Status test_win_strict_stale_constant_degrades();
Status test_r23_link_image_stale_constant_degrades();
Status test_r24_module_unbound_stale_degrades();
Status test_creta_component_return_assign_jit();
Status test_kwinret_window_return_assign_jit();
Status test_kwinret_control_return_assign_jit();
Status test_kwinret_forward_return_jit();
Status test_creta_component_return_argument_jit();
Status test_creta_component_return_library_argument_jit();
Status test_creta_component_return_chain_receiver_error();
Status test_cretc_component_ref_param_call_jit();
Status test_cretc_component_ref_param_type_mismatch();
Status test_n6a_optional_component_ref_omitted_jit();
Status test_n6a_optional_component_ref_call_result_jit();
Status test_n6a_component_ref_omitted_too_few_arguments();
// 批 100：普通 ALL 省略/显式空实参按 ECL 16B 帧（JIT + 静态字节）。
Status test_b100_ordinary_all_omitted_16b_jit();
// 批 101：普通 ALL present 实参按实参类型压 4B/8B value（+4B flag）。
Status test_b101_all_present_value_jit();
// 批 101e：`参考 通用型 可空` 调用帧（4B 标志 + 4B 地址，省略不报
// 10042）与 `是否为空(通用型)` 的 ECL 10051。
Status test_b101e_ref_all_optional_jit();
Status test_b101e_isempty_all_10051();
Status test_cretc_component_array_element_call_jit();
Status test_cretc_component_array_element_type_mismatch();
Status test_cretc_library_component_return_jit();
Status test_cretc_chain_receiver_e_bind_diagnostic();
// 批 74：DLL 工程（程序类型 2）端到端（生成/导出/消费者/负例）。
Status test_b74_dll_project_e2e();
// 批 75：DLL 阶段 2 ABI（文本槽/文本返回所有权/小数/双精度/混合）。
Status test_b75_dll_abi_e2e();
// 批 78：DLL 导出集合/类型白名单/错误码口径。
Status test_b78_dll_export_types_e2e();
// 批 79：DLL 导出 thunk 文本形参复制/释放（ECL 语义）。
Status test_b79_dll_text_param_copy();
Status test_b80_dll_dynamic_e2e();
// 批 101d（B101d）：动态/独立 DLL 的 `结束()`（MExitProcess）退出路径：
// loader 的 `GetNewSock(1003)` 需要 EBX=状态块，否则退出链 AV。
Status test_b101d_dll_quit_e2e();
// 批 104：LoadLibrary → 调用导出 → 直接 return 0（不 FreeLibrary）的
// 进程退出路径（DllMain detach lpReserved!=0，默认动态 + 独立 DLL）。
Status test_b104_dll_process_exit_e2e();
Status test_b104c_dll_global_cleanup_e2e();
// 批 104（T4）：默认动态/独立 DLL 的 .rsrc 含 RT_VERSION id1/lang2052，
// 独立 DLL 的 RT_RCDATA 保留（full-only：编译后以资源模式解析 PE）。
Status test_b104b_dll_version_resource_e2e();
// 批 84（C84-1）：DLL 导出 `参考 通用型`（4B 指针 → 调用方 12B MDATA，
// 静态/动态 C 消费者；值参通用型/参考文本仍拒绝）。
Status test_b84_dll_ref_generic_e2e();
// 批 81：--independent exe 可观察语义（outlibdir/资产裁剪/TEMP 解包）。
Status test_b81_independent_e2e();
Status test_b81b_independent_window_e2e();
// 批 81（C81-2）：--independent DLL（loader DLL 内嵌资产/惰性解包）。
Status test_b82_independent_dll_e2e();
// 批 82（C82-1）：--independent EPK import 记录 / help+0x34 派发。
Status test_b82_epk_import_e2e();
// 批 82（C82-3）：显式启动 + 无 `载入` 按 ECL 不建窗（0 窗口、exit 0）。
Status test_b82_loadwin_e2e();
// 批 83（C83-1）：--independent exe 写入 ECL `-d` 对齐的图标/清单/版本
// 资源，同时保留 RT_RCDATA 库资产（full-only：链接并运行 loader exe）。
Status test_b83_independent_resources_e2e();
// 批 85（C85-1）：DLL 窗口工程（默认/--static/--independent、noload 裁剪、
// C 消费者建窗/关窗/卸载；full-only）。
Status test_b85_dll_window_e2e();
// 批 86（C86-0b）：LinkImage 调试模式（642 错误管理器/197 回调、非模态
// 退出 -1、发布版裁剪、--static 仍 COFF、默认 loader debug 失败路径）。
Status test_b86_linkimage_debug_e2e();
Status test_debug_build_console_e2e();
Status test_debug_trace_spec_e2e();
Status test_debug_unified_exe();
Status test_b99_dll_loader_debug_bytes();
Status test_b99_linkimage_debug_blob_fixups();
// 批 98（T18）：独立/动态调试 DLL 与独立编译边界（0x6C 校验/MAX_PATH）。
Status test_b98_debug_dll_e2e();
Status test_b98_independent_bounds_e2e();
Status test_b87_linkimage_subptr_e2e();
// 批 77：raw-ret 的 owned 临时清理与 DLL 导出 thunk。
Status test_b77_raw_ret_owned_temp();
Status test_b100_mixed_raw_ret_branch();
Status test_b77_dll_raw_ret_export();
Status test_cretb_component_return_epilogue_cleanup_jit();
Status test_cretb_long_return_epilogue_cleanup_jit();
Status test_cretb_const_block_dedup_same_tag();
Status test_cretb_const_block_dedup_distinct_tags();
Status test_cretb_resource_const_literal_byteset();
Status test_batch2_dll_struct_subptr_wire();
Status test_batch2_ud_pic_binary_property();
Status test_batch2_byteset_select_operand();
Status test_subptr_stdcall_thunk();
Status test_b3_element_8b_struct();
Status test_b3_bit4_receive_var();
Status test_b3_window_receiver_flat_call();
Status test_b98_module_receiver_dropped();
Status test_b4_element_array_slot_layout();
Status test_b4_module_rebind_prefers_implementation();
Status test_b4_module_rebind_chain_receiver();
Status test_r22_class_covariant();
Status test_r22_unit_result_component_return();
Status test_r22_owned_class_temp();
Status test_r22_owned_struct_temp();
Status test_r22_owned_class_assign();
Status test_r22_component_insert_delete();
Status test_r22_member_array_dynamic_matrix();
Status test_r22_local_cleanup_first_use();
Status test_r24_owned_struct_element_assign();
Status test_r24_unused_local_trim();
Status test_r25_static_local_trim();
Status test_r13_p2_isempty_optional_array();
Status test_c104b1_chain_receiver_e2e();

// ---------- LINUX-MIN：最小 Linux ELF32 ----------


namespace {
std::uint16_t linux_u16(std::span<const std::uint8_t> data,
                        std::size_t offset) {
    if (offset + 2 > data.size()) return 0xffff;
    return static_cast<std::uint16_t>(data[offset] |
                                      (data[offset + 1] << 8));
}
}  // namespace

namespace {
std::uint32_t linux_u32(std::span<const std::uint8_t> data,
                        std::size_t offset) {
    if (offset + 4 > data.size()) return 0xffffffffu;
    return static_cast<std::uint32_t>(data[offset]) |
           (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(data[offset + 3]) << 24);
}
}  // namespace

namespace {
std::string linux_fixture_dir(std::string_view name) {
    const std::string root = w16_repo_root();
    if (root.empty()) return {};
    return common::path_join(
        root, std::string("tests/fixtures/linux-min/") + std::string(name));
}
}  // namespace

// t2e 把 fixture 文本工程写成 `.e`；成功返回空 Status。
namespace {
Status linux_write_fixture_e(const std::string& fixture,
                             const std::string& output_e) {
    if (fixture.empty()) {
        return fail("linux: 找不到 tests/fixtures/linux-min 仓库根");
    }
    const CliResult result = run_cli({"t2e", fixture, output_e});
    if (result.code != 0) {
        return fail("linux: t2e code=" + std::to_string(result.code) +
                    " err=" + result.err);
    }
    return {};
}
}  // namespace


// LINUX-MIN：最小例子 → ELF32 容器结构、模板 sha、与 link-image 逐字节一致。
Status test_linux_elf_min() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("linux_elf_min: 临时目录失败");
    const std::string fixture = linux_fixture_dir("base");
    const std::string e_path = common::path_join(directory, "base.e");
    const std::string elf_path = common::path_join(directory, "base.elf");
    const std::string li_path = common::path_join(directory, "base.li");

    Status status;
    do {
        status = linux_write_fixture_e(fixture, e_path);
        if (!status.ok()) break;
        const CliResult built = run_cli({"linux", e_path, elf_path});
        if (built.code != 0) {
            status = fail("linux_elf_min: linux exit=" +
                          std::to_string(built.code) + " out=" + built.out +
                          " err=" + built.err);
            break;
        }
        if (built.out.find("linux:") == std::string::npos ||
            built.out.find("image_vaddr=0x804a078") == std::string::npos) {
            status = fail("linux_elf_min: 输出摘要缺少 file/image_vaddr");
            break;
        }
        auto read = common::read_all(elf_path);
        if (!read.ok()) {
            status = read.status();
            break;
        }
        const std::vector<std::uint8_t>& elf = read.value();
        const std::span<const std::uint8_t> data(elf);
        // ELF32 i386 ET_EXEC 头。
        if (elf.size() < codegen::kLinuxElfTemplateSize) {
            status = fail("linux_elf_min: 产物小于模板长度");
            break;
        }
        if (data[0] != 0x7f || data[1] != 'E' || data[2] != 'L' ||
            data[3] != 'F' || data[4] != 1 || data[5] != 1) {
            status = fail("linux_elf_min: e_ident 不是 ELF32 LSB");
            break;
        }
        if (linux_u16(data, 0x10) != 2 || linux_u16(data, 0x12) != 3) {
            status = fail("linux_elf_min: e_type/e_machine 不是 ET_EXEC/386");
            break;
        }
        if (linux_u32(data, 0x18) != 0x08048630u) {
            status = fail("linux_elf_min: e_entry 不是 0x08048630");
            break;
        }
        if (linux_u32(data, 0x1c) != 0x34u ||
            linux_u32(data, 0x20) != 0x0c90u) {
            status = fail("linux_elf_min: e_phoff/e_shoff 不符");
            break;
        }
        if (linux_u16(data, 0x2c) != 6 || linux_u16(data, 0x30) != 25 ||
            linux_u16(data, 0x32) != 24) {
            status = fail("linux_elf_min: phnum/shnum/shstrndx 不符");
            break;
        }
        const std::uint32_t image_size =
            static_cast<std::uint32_t>(elf.size()) -
            codegen::kLinuxElfImageOffset;
        if (linux_u32(data, codegen::kLinuxElfPh3FileszOffset) !=
                codegen::kLinuxElfPh3SizeBase + image_size ||
            linux_u32(data, codegen::kLinuxElfPh3MemszOffset) !=
                codegen::kLinuxElfPh3SizeBase + image_size ||
            linux_u32(data, codegen::kLinuxElfBssSizeOffset) !=
                codegen::kLinuxElfBssSizeBase + image_size) {
            status = fail("linux_elf_min: 3 个 patch 字段与 L 不符");
            break;
        }
        // 模板 = ECL golden；清空 3 个参数化字段后 sha256 必须等于文档值。
        std::vector<std::uint8_t> template_bytes(
            elf.begin(), elf.begin() + codegen::kLinuxElfTemplateSize);
        put_u32(template_bytes, codegen::kLinuxElfPh3FileszOffset, 0);
        put_u32(template_bytes, codegen::kLinuxElfPh3MemszOffset, 0);
        put_u32(template_bytes, codegen::kLinuxElfBssSizeOffset, 0);
        const std::string sha = common::sha256_upper_hex(
            std::span<const std::uint8_t>(template_bytes));
        if (sha !=
            "9893D8E70174DEDCA371CA69EF11461FD923AE89978ABF30BF21C54D10F762E0") {
            status = fail("linux_elf_min: 模板 sha256 与 ECL 不符: " + sha);
            break;
        }
        // loader 内 pEData 常量：`add eax,0x18af`（call/pop 基址 + 0x18af）。
        bool pEData_found = false;
        for (std::size_t i = 0;
             i + 5 <= codegen::kLinuxElfTemplateSize; ++i) {
            if (data[i] == 0x05 && data[i + 1] == 0xaf &&
                data[i + 2] == 0x18 && data[i + 3] == 0x00 &&
                data[i + 4] == 0x00) {
                pEData_found = true;
                break;
            }
        }
        if (!pEData_found || codegen::kLinuxElfImageVaddr != 0x0804a078u) {
            status = fail("linux_elf_min: pEData 立即数/映像地址不符");
            break;
        }
        // 追加映像 == `ecxx link-image` 同源输出。
        const CliResult li = run_cli({"link-image", e_path, li_path});
        if (li.code != 0) {
            status = fail("linux_elf_min: link-image exit=" +
                          std::to_string(li.code) + " err=" + li.err);
            break;
        }
        auto image = common::read_all(li_path);
        if (!image.ok()) {
            status = image.status();
            break;
        }
        if (image.value().size() != image_size) {
            status = fail("linux_elf_min: link-image 长度与内嵌映像不符");
            break;
        }
        if (!std::equal(image.value().begin(), image.value().end(),
                        elf.begin() + codegen::kLinuxElfImageOffset)) {
            status = fail("linux_elf_min: 内嵌映像与 link-image 不一致");
            break;
        }
        // LinkImage 头固定字段（krnln 单库 first_record=0x93）。
        const auto image_at = [&](std::size_t offset) {
            return linux_u32(data, codegen::kLinuxElfImageOffset + offset);
        };
        if (image_at(0x24) != 0x93u || image_at(0x28) != 1 ||
            image_at(0x2c) != 3 || image_at(0x30) != 0 ||
            image_at(0x54) != 0x93u) {
            status = fail("linux_elf_min: LinkImage 头固定字段不符");
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// 诊断开关 ECXX_DIAG_LINKIMAGE：默认关闭；开启只写 stderr，产物字节不变。
namespace {
int g_linkimage_diag_messages = 0;
void linkimage_diag_count_sink(const char*) {
    ++g_linkimage_diag_messages;
}
}  // namespace

Status test_linkimage_diag_env() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("linkimage_diag_env: 临时目录失败");
    const std::string fixture = linux_fixture_dir("base");
    const std::string e_path = common::path_join(directory, "base.e");
    const std::string plain_path =
        common::path_join(directory, "plain.li");
    const std::string diag_path = common::path_join(directory, "diag.li");
    Status status;
    do {
        status = linux_write_fixture_e(fixture, e_path);
        if (!status.ok()) break;
        _putenv("ECXX_DIAG_LINKIMAGE=");
        codegen::detail::linkimage_diag_reset_cache_for_test();
        const CliResult plain_run =
            run_cli({"link-image", e_path, plain_path});
        if (plain_run.code != 0) {
            status = fail("linkimage_diag_env: 关闭时 link-image exit=" +
                          std::to_string(plain_run.code) +
                          " err=" + plain_run.err);
            break;
        }
        _putenv("ECXX_DIAG_LINKIMAGE=1");
        codegen::detail::linkimage_diag_reset_cache_for_test();
        g_linkimage_diag_messages = 0;
        codegen::detail::linkimage_diag_set_sink_for_test(
            &linkimage_diag_count_sink);
        const CliResult diag_run =
            run_cli({"link-image", e_path, diag_path});
        codegen::detail::linkimage_diag_set_sink_for_test(nullptr);
        _putenv("ECXX_DIAG_LINKIMAGE=");
        codegen::detail::linkimage_diag_reset_cache_for_test();
        if (diag_run.code != 0) {
            status = fail("linkimage_diag_env: 开启时 link-image exit=" +
                          std::to_string(diag_run.code) +
                          " err=" + diag_run.err);
            break;
        }
        if (g_linkimage_diag_messages == 0) {
            status = fail("linkimage_diag_env: 开启后没有诊断输出");
            break;
        }
        auto plain_bytes = common::read_all(plain_path);
        auto diag_bytes = common::read_all(diag_path);
        if (!plain_bytes.ok()) {
            status = plain_bytes.status();
            break;
        }
        if (!diag_bytes.ok()) {
            status = diag_bytes.status();
            break;
        }
        if (plain_bytes.value() != diag_bytes.value()) {
            status = fail("linkimage_diag_env: 开关改变了产物字节");
        }
    } while (false);
    _putenv("ECXX_DIAG_LINKIMAGE=");
    codegen::detail::linkimage_diag_reset_cache_for_test();
    remove_directory_tree(directory);
    return status;
}

// krnln 菜单（0x00010003）是 8B {obj,unit} 组件对象：结构字段整体赋值
// 必须两半都拷贝。曾退化为 4B→8B 整数符号扩展（`mov ecx,eax; sar ecx,31`），
// unit 恒为 0，真实样本切页时 MWriteProperty(unit=0) 在 krnln 内 AV。
Status test_linkimage_menu_component_field() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("linkimage_menu_component_field: 临时目录失败");
    }
    Status status;
    do {
        if (auto s = w19_write_file(
                common::path_join(directory, "配置.config.json"),
                "{\n"
                "  \"程序类型\": 1,\n"
                "  \"名称\": \"menu_comp_repro\",\n"
                "  \"支持库\": [\"krnln\"],\n"
                "  \"模块\": []\n"
                "}\n");
            !s.ok()) {
            status = s;
            break;
        }
        if (auto s = w19_write_file(
                common::path_join(
                    common::path_join(directory, "代码"),
                    "自定义类型.e.txt"),
                ".版本 2\n\n"
                ".数据类型 数据类型_流转菜单\n"
                ".成员 菜单, 菜单\n"
                ".成员 显示区, 整数型\n");
            !s.ok()) {
            status = s;
            break;
        }
        if (auto s = w19_write_file(
                common::path_join(
                    common::path_join(directory, "代码"),
                    "main.static.e.txt"),
                ".版本 2\n"
                ".支持库 krnln\n"
                ".程序集 main\n\n"
                ".子程序 测试_菜单字段赋值, 整数型, 公开\n"
                ".参数 参_菜单, 菜单\n"
                ".局部变量 局, 数据类型_流转菜单\n"
                "    局.菜单 ＝ 参_菜单\n"
                "    局.显示区 ＝ 1\n"
                "    返回 (局.显示区)\n");
            !s.ok()) {
            status = s;
            break;
        }
        const std::string li_path =
            common::path_join(directory, "menu.li");
        const CliResult built = run_cli({"link-image", directory, li_path});
        if (built.code != 0) {
            status = fail(
                "linkimage_menu_component_field: link-image exit=" +
                std::to_string(built.code) + " err=" + built.err);
            break;
        }
        auto image = common::read_all(li_path);
        if (!image.ok()) {
            status = image.status();
            break;
        }
        const std::span<const std::uint8_t> data(image.value());
        const std::uint32_t first = linux_u32(data, 0x24);
        std::uint32_t offset = first;
        std::size_t code_offset = 0;
        std::size_t code_size = 0;
        std::size_t guard = 0;
        while (offset != 0xFFFFFFFFu && ++guard < 32) {
            if (static_cast<std::uint64_t>(offset) + 0x30 > data.size()) {
                offset = 0xFFFFFFFFu;
                break;
            }
            std::string name;
            for (std::uint32_t i = 0; i < 8; ++i) {
                const std::uint8_t byte = data[offset + 0x0C + i];
                if (byte == 0) break;
                name.push_back(static_cast<char>(byte));
            }
            if (name == "code") {
                code_offset = linux_u32(data, offset + 0x2C);
                code_size = linux_u32(data, offset + 0x24);
                break;
            }
            offset = linux_u32(data, offset + 4);
        }
        if (code_size == 0 || code_offset + code_size > data.size()) {
            status = fail(
                "linkimage_menu_component_field: 未找到 code 记录");
            break;
        }
        const std::span<const std::uint8_t> code(
            data.data() + code_offset, code_size);
        // 正确形态：从形参帧读 {obj@+0, unit@+4} 两半。
        const std::uint8_t correct[] = {0x8D, 0x45, 0x08, 0x8B, 0x08,
                                        0x51, 0x8B, 0x48, 0x04, 0x51};
        // 旧缺陷：4B 源符号扩展成 8B（mov ecx,eax; sar ecx,0x1f）。
        const std::uint8_t buggy[] = {0x8B, 0xC8, 0xC1, 0xF9, 0x1F};
        const bool has_correct =
            std::search(code.begin(), code.end(), std::begin(correct),
                        std::end(correct)) != code.end();
        const bool has_buggy =
            std::search(code.begin(), code.end(), std::begin(buggy),
                        std::end(buggy)) != code.end();
        if (!has_correct || has_buggy) {
            status = fail(
                "linkimage_menu_component_field: 菜单字段赋值未按 8B "
                "{obj,unit} 拷贝（correct=" +
                std::to_string(has_correct ? 1 : 0) + " buggy=" +
                std::to_string(has_buggy ? 1 : 0) + "）");
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// 组件值传入按值 `通用型` 形参：ECL 压 8B {lo=obj, hi=unit}（含带
// `置入代码` 的 legacy 目标，手写汇编读 [ebp+8]/[ebp+0xc]）。旧实现把
// 组件当标量只压 4B lo，hi 为栈残留（真实样本共享类 `转换_组件转地址`
// 因此把记录集 unit 写成运行期句柄，eDB 2007）。
Status test_b104_component_all_arg_pair() {
    if (auto loaded = libmeta::load_library("eDB"); !loaded.ok()) {
        return {};  // 本机缺少 eDB.fne：跳过
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b104_component_all_arg_pair: 临时目录失败");
    }
    Status status;
    do {
        if (auto s = w19_write_file(
                common::path_join(directory, "配置.config.json"),
                "{\n"
                "  \"程序类型\": 1,\n"
                "  \"名称\": \"component_all_arg\",\n"
                "  \"支持库\": [\"krnln\", \"eDB\"],\n"
                "  \"模块\": []\n"
                "}\n");
            !s.ok()) {
            status = s;
            break;
        }
        if (auto s = w19_write_file(
                common::path_join(common::path_join(directory, "代码"),
                                  "main.static.e.txt"),
                ".版本 2\n"
                ".支持库 krnln\n"
                ".支持库 eDB\n"
                ".程序集 main\n\n"
                ".子程序 转发组件, 整数型\n"
                ".参数 p, 通用型\n"
                "    置入代码 ({ 139, 69, 8 })\n"
                "    返回 (0)\n\n"
                ".子程序 直接组件, 整数型\n"
                ".参数 p, 通用型\n"
                "    返回 (0)\n\n"
                ".子程序 测试_组件转发, 整数型, 公开\n"
                ".参数 c, 记录集\n"
                "    返回 (转发组件 (c) ＋ 直接组件 (c))\n\n"
                ".子程序 _启动子程序, 整数型\n"
                ".局部变量 c, 记录集\n"
                "    测试_组件转发 (c)\n"
                "    返回 (0)\n");
            !s.ok()) {
            status = s;
            break;
        }
        const std::string li_path =
            common::path_join(directory, "component.li");
        const CliResult built = run_cli({"link-image", directory, li_path});
        if (built.code != 0) {
            status = fail("b104_component_all_arg_pair: link-image exit=" +
                          std::to_string(built.code) + " err=" + built.err);
            break;
        }
        auto image = common::read_all(li_path);
        if (!image.ok()) {
            status = image.status();
            break;
        }
        const std::span<const std::uint8_t> data(image.value());
        const std::uint32_t first = linux_u32(data, 0x24);
        std::uint32_t offset = first;
        std::size_t code_offset = 0;
        std::size_t code_size = 0;
        std::size_t guard = 0;
        while (offset != 0xFFFFFFFFu && ++guard < 32) {
            if (static_cast<std::uint64_t>(offset) + 0x30 > data.size()) {
                offset = 0xFFFFFFFFu;
                break;
            }
            std::string name;
            for (std::uint32_t i = 0; i < 8; ++i) {
                const std::uint8_t byte = data[offset + 0x0C + i];
                if (byte == 0) break;
                name.push_back(static_cast<char>(byte));
            }
            if (name == "code") {
                code_offset = linux_u32(data, offset + 0x2C);
                code_size = linux_u32(data, offset + 0x24);
                break;
            }
            offset = linux_u32(data, offset + 4);
        }
        if (code_size == 0 || code_offset + code_size > data.size()) {
            status = fail("b104_component_all_arg_pair: 未找到 code 记录");
            break;
        }
        const std::span<const std::uint8_t> code(
            data.data() + code_offset, code_size);
        // 正确形态：EAX=[ebp+d]（obj）、EDX=[ebp+d+4]（unit），
        // push edx; push eax。legacy/normal 两个目标各一次。
        std::size_t pair_pushes = 0;
        for (std::size_t i = 0; i + 7 < code.size(); ++i) {
            if (code[i] == 0x8B && code[i + 1] == 0x45 &&
                code[i + 3] == 0x8B && code[i + 4] == 0x55 &&
                code[i + 6] == 0x52 && code[i + 7] == 0x50) {
                ++pair_pushes;
            }
        }
        if (pair_pushes < 2) {
            status = fail(
                "b104_component_all_arg_pair: 组件→通用型实参未按 8B "
                "{obj,unit} 压栈（pair_pushes=" +
                std::to_string(pair_pushes) + "）");
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// LINUX-MIN：程序类型/窗口/额外库的明确拒绝，且不产生产物。
Status test_linux_elf_scope_reject() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("linux_elf_scope_reject: 临时目录失败");
    const std::string out_path = common::path_join(directory, "out.elf");
    Status status;

    const auto expect_reject = [&](std::string_view fixture_name,
                                   std::string_view expected,
                                   std::string_view label) -> Status {
        const std::string fixture = linux_fixture_dir(fixture_name);
        const std::string e_path = common::path_join(
            directory, std::string(label) + ".e");
        if (auto s = linux_write_fixture_e(fixture, e_path); !s.ok()) return s;
        (void)common::remove_file(out_path);
        const CliResult result = run_cli({"linux", e_path, out_path});
        if (result.code == 0) {
            return fail("linux_elf_scope_reject: " + std::string(label) +
                        " 未报错");
        }
        if (result.err.find(expected) == std::string::npos) {
            return fail("linux_elf_scope_reject: " + std::string(label) +
                        " 错误信息不符: " + result.err);
        }
        if (common::path_exists(out_path)) {
            return fail("linux_elf_scope_reject: " + std::string(label) +
                        " 仍产生产物");
        }
        return {};
    };

    do {
        status = expect_reject("window", "不支持窗口", "window");
        if (!status.ok()) break;
        status = expect_reject("extra-lib", "额外支持库", "extra");
        if (!status.ok()) break;

        // 非 10000：用 base 工程把 .e 程序类型字段（文件偏移 132）改为 1。
        const std::string base_fixture = linux_fixture_dir("base");
        const std::string base_e = common::path_join(directory, "type.e");
        status = linux_write_fixture_e(base_fixture, base_e);
        if (!status.ok()) break;
        auto bytes = common::read_all(base_e);
        if (!bytes.ok()) {
            status = bytes.status();
            break;
        }
        if (bytes.value().size() < 136) {
            status = fail("linux_elf_scope_reject: base.e 过短");
            break;
        }
        put_u32(bytes.value(), 132, 1);
        if (auto s = common::write_all(
                base_e, std::span<const std::uint8_t>(bytes.value()));
            !s.ok()) {
            status = s;
            break;
        }
        (void)common::remove_file(out_path);
        const CliResult result = run_cli({"linux", base_e, out_path});
        if (result.code == 0 ||
            result.err.find("程序类型 10000") == std::string::npos ||
            common::path_exists(out_path)) {
            status = fail("linux_elf_scope_reject: 非 10000 未明确拒绝: " +
                          result.err);
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// LINUX-MIN：Linux 只有普通编译；--static/--independent 明确报错。
Status test_linux_elf_mode_reject() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("linux_elf_mode_reject: 临时目录失败");
    const std::string e_path = common::path_join(directory, "base.e");
    const std::string out_path = common::path_join(directory, "out.elf");
    Status status = linux_write_fixture_e(linux_fixture_dir("base"), e_path);
    if (status.ok()) {
        for (const char* option : {"--static", "--independent"}) {
            (void)common::remove_file(out_path);
            const CliResult result =
                run_cli({"linux", option, e_path, out_path});
            if (result.code == 0 ||
                result.err.find("只支持普通编译") == std::string::npos ||
                common::path_exists(out_path)) {
                status = fail(
                    std::string("linux_elf_mode_reject: ") + option +
                    " 未明确拒绝: " + result.err);
                break;
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// R18-R4：EPK 惰性按名加载必须复用已存在的匿名映像（ECL 实测：同一文件
// 只跑一次启动桩；显式 A+B 不同名仍两份实例）。
Status test_r18_epk_lazy_reuse() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("r18_epk_lazy_reuse: 临时目录失败");
    const std::string module_dir = common::path_join(directory, "module");
    const std::string simple_dir = common::path_join(directory, "simple");
    const std::string combined_dir = common::path_join(directory, "combined");
    // EPK 文件名决定消费者 import 键的 EPK 名（mod.epk → `MOD.add@…`），
    // 惰性兜底按同名在 exe 目录查找，故三个目录都放一份 mod.epk。
    const std::string epk_path = common::path_join(directory, "mod.epk");
    const std::string declaration_path =
        common::path_join(directory, "mod.ec");
    const auto slash_path = [](std::string path) {
        for (char& ch : path) {
            if (ch == '\\') ch = '/';
        }
        return path;
    };
    const std::string epk_in_code = slash_path(epk_path);
    const std::string declaration_in_json = slash_path(declaration_path);
    const std::string module_config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"mod\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 add, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 (a ＋ b)\n"
        ".子程序 _启动子程序, 整数型\n"
        "    标准输出 (, “S”)\n"
        "    返回 (0)\n";
    const std::string consumer_config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"cons\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": [\"" + declaration_in_json + "\"]\n"
        "}\n";
    // 省略名字（匿名）载入，随后 add 派发触发惰性按名加载。
    const std::string simple_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 ok, 逻辑型\n"
        "    ok ＝ 载入易包文件 (“" + epk_in_code + "”, )\n"
        "    标准输出 (, “add=” ＋ 到文本 (add (2, 3)))\n"
        "    返回 (0)\n";
    // 匿名 + 显式 A + 显式 B：显式两份实例 + 匿名一份（惰性复用匿名），
    // 启动桩应恰好 3 次；若内容去重误放进 apply_image 会退化成 1 次。
    const std::string combined_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 ok, 逻辑型\n"
        "    ok ＝ 载入易包文件 (“" + epk_in_code + "”, )\n"
        "    ok ＝ 载入易包文件 (“" + epk_in_code + "”, “A”)\n"
        "    ok ＝ 载入易包文件 (“" + epk_in_code + "”, “B”)\n"
        "    标准输出 (, “add=” ＋ 到文本 (add (2, 3)))\n"
        "    返回 (0)\n";
    const auto copy_file = [](const std::string& from, const std::string& to) {
        auto data = common::read_all(from);
        if (!data.ok()) return data.status();
        return common::write_all(to, data.value());
    };
    Status status;
    do {
        if (auto written = w19_write_file(
                common::path_join(module_dir, "配置.config.json"),
                module_config);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(common::path_join(module_dir, "代码"),
                                  "程序集1.static.e.txt"),
                module_code);
            !written.ok()) {
            status = written;
            break;
        }
        const CliResult epk_build = run_cli({"epk", module_dir, epk_path});
        if (epk_build.code != 0 ||
            epk_build.out.find("declaration=") == std::string::npos) {
            status = fail("r18_epk_lazy_reuse: epk exit=" +
                          std::to_string(epk_build.code) + " err=" +
                          epk_build.err);
            break;
        }
        for (const std::string& dir : {simple_dir, combined_dir}) {
            // 先写 config 建立目录，再复制 mod.epk（write_all 不建目录）。
            if (auto written = w19_write_file(
                    common::path_join(dir, "配置.config.json"),
                    consumer_config);
                !written.ok()) {
                status = written;
                break;
            }
            if (auto copied = copy_file(
                    epk_path, common::path_join(dir, "mod.epk"));
                !copied.ok()) {
                status = copied;
                break;
            }
        }
        if (!status.ok()) break;
        if (auto written = w19_write_file(
                common::path_join(common::path_join(simple_dir, "代码"),
                                  "程序集1.static.e.txt"),
                simple_code);
            !written.ok()) {
            status = written;
            break;
        }
        const std::string simple_exe =
            common::path_join(simple_dir, "simple.exe");
        const CliResult simple_build = run_cli({"exe", simple_dir, simple_exe});
        if (simple_build.code != 0 ||
            simple_build.out.find("epk-dispatch=on targets=") ==
                std::string::npos) {
            status = fail("r18_epk_lazy_reuse: simple exe exit=" +
                          std::to_string(simple_build.code) + " out=" +
                          simple_build.out + " err=" + simple_build.err);
            break;
        }
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(simple_exe, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        // 批 86（C86-1）：LinkImage 默认路径由 krnln 原生派发；匿名载入
        // 后首次 add 派发会按名再加载一份 EPK（启动桩再跑一次，SS）。
        // ecxx COFF 桩的“匿名惰性复用”trace 不再存在。
        if (exit_code != 0 || output != "SSadd=5") {
            status = fail("r18_epk_lazy_reuse: simple run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(common::path_join(combined_dir, "代码"),
                                  "程序集1.static.e.txt"),
                combined_code);
            !written.ok()) {
            status = written;
            break;
        }
        const std::string combined_exe =
            common::path_join(combined_dir, "combined.exe");
        const CliResult combined_build =
            run_cli({"exe", combined_dir, combined_exe});
        if (combined_build.code != 0 ||
            combined_build.out.find("epk-dispatch=on targets=") ==
                std::string::npos) {
            status = fail("r18_epk_lazy_reuse: combined exe exit=" +
                          std::to_string(combined_build.code) + " out=" +
                          combined_build.out + " err=" +
                          combined_build.err);
            break;
        }
        if (auto run = run_executable_capture(
                combined_exe, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        // 匿名 + 显式 A + 显式 B 各一次启动，add 原生按名派发再加载一次。
        // ecxx COFF 桩的“惰性复用匿名”trace 不再存在。
        if (exit_code != 0 || output != "SSSSadd=5") {
            status = fail("r18_epk_lazy_reuse: combined run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// R18-R4：`是否为调试版` 常量折叠的死分支不参与 EPK 可达性。直接条件
// 只遍历活跃分支：发布版 else、调试版 then；无条件调用仍启用派发。
Status test_r18_epk_debug_version_trim() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r18_epk_debug_version_trim: 临时目录失败");
    }
    const std::string module_dir = common::path_join(directory, "module");
    const std::string dead_dir = common::path_join(directory, "dead");
    const std::string uncond_dir = common::path_join(directory, "uncond");
    const std::string epk_path = common::path_join(directory, "mod.epk");
    const std::string declaration_path =
        common::path_join(directory, "mod.ec");
    const auto slash_path = [](std::string path) {
        for (char& ch : path) {
            if (ch == '\\') ch = '/';
        }
        return path;
    };
    const std::string declaration_in_json = slash_path(declaration_path);
    const std::string module_config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"mod\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 add, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 (a ＋ b)\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n";
    const std::string consumer_config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"trimcons\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": [\"" + declaration_in_json + "\"]\n"
        "}\n";
    const std::string dead_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    .如果真 (是否为调试版 ())\n"
        "        add (2, 3)\n"
        "    .如果真结束\n"
        "    返回 (0)\n";
    const std::string uncond_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    add (2, 3)\n"
        "    返回 (0)\n";
    Status status;
    do {
        if (auto written = w19_write_file(
                common::path_join(module_dir, "配置.config.json"),
                module_config);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(common::path_join(module_dir, "代码"),
                                  "程序集1.static.e.txt"),
                module_code);
            !written.ok()) {
            status = written;
            break;
        }
        const CliResult epk_build = run_cli({"epk", module_dir, epk_path});
        if (epk_build.code != 0) {
            status = fail("r18_epk_debug_version_trim: epk exit=" +
                          std::to_string(epk_build.code) + " err=" +
                          epk_build.err);
            break;
        }
        for (const std::string& dir : {dead_dir, uncond_dir}) {
            if (auto written = w19_write_file(
                    common::path_join(dir, "配置.config.json"),
                    consumer_config);
                !written.ok()) {
                status = written;
                break;
            }
        }
        if (!status.ok()) break;
        if (auto written = w19_write_file(
                common::path_join(common::path_join(dead_dir, "代码"),
                                  "程序集1.static.e.txt"),
                dead_code);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(common::path_join(uncond_dir, "代码"),
                                  "程序集1.static.e.txt"),
                uncond_code);
            !written.ok()) {
            status = written;
            break;
        }
        const std::string dead_exe = common::path_join(dead_dir, "dead.exe");
        const CliResult dead_build = run_cli({"exe", dead_dir, dead_exe});
        if (dead_build.code != 0 ||
            dead_build.out.find("epk-dispatch=off (no reachable targets)") ==
                std::string::npos) {
            status = fail(
                "r18_epk_debug_version_trim: release dead exit=" +
                std::to_string(dead_build.code) + " out=" + dead_build.out +
                " err=" + dead_build.err);
            break;
        }
        auto dead_bytes = common::read_all(dead_exe);
        if (!dead_bytes.ok()) {
            status = dead_bytes.status();
            break;
        }
        const std::string import_key = "add@";
        const auto& bytes = dead_bytes.value();
        if (std::search(bytes.begin(), bytes.end(), import_key.begin(),
                        import_key.end()) != bytes.end()) {
            status = fail(
                "r18_epk_debug_version_trim: 发布死分支产物仍含 add@");
            break;
        }
        const std::string dead_debug_exe =
            common::path_join(dead_dir, "dead_dbg.exe");
        const CliResult dead_debug =
            run_cli({"exe", "--debug-build", dead_dir, dead_debug_exe});
        if (dead_debug.code != 0 ||
            dead_debug.out.find("epk-dispatch=on targets=") ==
                std::string::npos) {
            status = fail(
                "r18_epk_debug_version_trim: debug dead exit=" +
                std::to_string(dead_debug.code) + " out=" +
                dead_debug.out + " err=" + dead_debug.err);
            break;
        }
        const std::string uncond_exe =
            common::path_join(uncond_dir, "uncond.exe");
        const CliResult uncond_build =
            run_cli({"exe", uncond_dir, uncond_exe});
        if (uncond_build.code != 0 ||
            uncond_build.out.find("epk-dispatch=on targets=") ==
                std::string::npos) {
            status = fail(
                "r18_epk_debug_version_trim: unconditional exit=" +
                std::to_string(uncond_build.code) + " out=" +
                uncond_build.out + " err=" + uncond_build.err);
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// C19-6：复合 `是否为调试版` 常量条件（且/或/取反/选择）与直接条件同口径
// 裁剪死分支；无条件调用仍启用 EPK 派发。ECL 静态编译实测
// `且 假`/`且 真`/`选择(是否为调试版(), 假, 假)` 均折叠（b19 §2.2）。
Status test_r19_debug_version_compound_trim() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r19_debug_version_compound_trim: 临时目录失败");
    }
    const std::string module_dir = common::path_join(directory, "module");
    const std::string epk_path = common::path_join(directory, "mod.epk");
    const std::string declaration_path =
        common::path_join(directory, "mod.ec");
    const auto slash_path = [](std::string path) {
        for (char& ch : path) {
            if (ch == '\\') ch = '/';
        }
        return path;
    };
    const std::string declaration_in_json = slash_path(declaration_path);
    const std::string module_config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"mod\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 add, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 (a ＋ b)\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n";
    const std::string consumer_config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"trimcons\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": [\"" + declaration_in_json + "\"]\n"
        "}\n";
    const auto consumer_code = [](const std::string& condition) {
        const std::string head =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 程序集1\n"
            ".子程序 _启动子程序, 整数型\n";
        if (condition.empty()) {
            return head + "    add (2, 3)\n    返回 (0)\n";
        }
        return head + "    .如果真 (" + condition + ")\n" +
               "        add (2, 3)\n"
               "    .如果真结束\n"
               "    返回 (0)\n";
    };
    Status status;
    do {
        if (auto written = w19_write_file(
                common::path_join(module_dir, "配置.config.json"),
                module_config);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(common::path_join(module_dir, "代码"),
                                  "程序集1.static.e.txt"),
                module_code);
            !written.ok()) {
            status = written;
            break;
        }
        const CliResult epk_build = run_cli({"epk", module_dir, epk_path});
        if (epk_build.code != 0) {
            status = fail("r19_debug_version_compound_trim: epk exit=" +
                          std::to_string(epk_build.code) + " err=" +
                          epk_build.err);
            break;
        }
        struct Case {
            const char* name;
            const char* condition;
            bool release_on;
            bool debug_on;
        };
        const Case cases[] = {
            {"and_false", "是否为调试版 () 且 假", false, false},
            {"and_true", "是否为调试版 () 且 真", false, true},
            {"select_false", "选择 (是否为调试版 (), 假, 假)", false, false},
            {"not_debug", "取反 (是否为调试版 ())", true, false},
            {"unconditional", "", true, true},
        };
        if (!status.ok()) break;
        for (const Case& item : cases) {
            const std::string dir = common::path_join(directory, item.name);
            if (auto written = w19_write_file(
                    common::path_join(dir, "配置.config.json"),
                    consumer_config);
                !written.ok()) {
                status = written;
                break;
            }
            if (auto written = w19_write_file(
                    common::path_join(common::path_join(dir, "代码"),
                                      "程序集1.static.e.txt"),
                    consumer_code(item.condition));
                !written.ok()) {
                status = written;
                break;
            }
            const auto verify = [&](bool debug_build, bool expect_on) {
                const std::string exe = common::path_join(
                    dir, std::string(item.name) +
                             (debug_build ? "_dbg.exe" : ".exe"));
                std::vector<std::string> args = {"exe"};
                if (debug_build) args.emplace_back("--debug-build");
                args.emplace_back(dir);
                args.push_back(exe);
                const CliResult built = run_cli(args);
                const std::string label =
                    std::string(item.name) + (debug_build ? " dbg" : " rel");
                if (built.code != 0) {
                    return fail("r19_debug_version_compound_trim: " + label +
                                " exit=" + std::to_string(built.code) +
                                " err=" + built.err);
                }
                const bool dispatch_on =
                    built.out.find("epk-dispatch=on targets=") !=
                    std::string::npos;
                const bool dispatch_off =
                    built.out.find("epk-dispatch=off (no reachable targets)") !=
                    std::string::npos;
                if (expect_on ? !dispatch_on : !dispatch_off) {
                    return fail(
                        "r19_debug_version_compound_trim: " + label +
                        " 派发口径不符 out=" + built.out);
                }
                auto bytes = common::read_all(exe);
                if (!bytes.ok()) return bytes.status();
                const std::string key = "add@";
                const bool contains =
                    std::search(bytes.value().begin(), bytes.value().end(),
                                key.begin(), key.end()) !=
                    bytes.value().end();
                if (contains != expect_on) {
                    return fail("r19_debug_version_compound_trim: " + label +
                                " 产物 add@ " +
                                (contains ? "仍存在" : "缺失"));
                }
                return Status{};
            };
            status = verify(false, item.release_on);
            if (!status.ok()) break;
            status = verify(true, item.debug_on);
            if (!status.ok()) break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// B26：复制易包常量(662) 日期字面量。ECL 1.2.5.7 静态编译实测 stdout
// 逐字节 `-2147483645\r\n2020\r\n3\r\n`（dt/年份/小时；见
// docs/reference/b26-copy-epk-const.md §3.2）。fixture 全 ASCII，避开
// 日期文本的 GBK 输出差异。
Status test_r26_copy_epk_const_date() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机缺少 krnln.fne：跳过。
    }
    const std::string root = w16_repo_root();
    if (root.empty()) return {};
    const std::string fixture = common::path_join(
        root, common::path_join(
                  "tests", common::path_join("fixtures",
                                             "b26-copy-epk-const")));
    if (!common::path_exists(fixture)) {
        return fail(
            "r26_copy_epk_const_date: 缺少 fixture "
            "tests/fixtures/b26-copy-epk-const");
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r26_copy_epk_const_date: cannot create temp directory");
    }
    const std::string exe_path = common::path_join(directory, "date662.exe");
    auto build = run_cli(
        {"exe", w13b_absolute(fixture), w13b_absolute(exe_path)});
    if (build.code != 0 ||
        !exe_build_ok(build.out)) {
        remove_directory_tree(directory);
        return fail("r26_copy_epk_const_date: exe code=" +
                    std::to_string(build.code) + " out=" + build.out +
                    " err=" + build.err);
    }
    int exit_code = -1;
    std::string output;
    const Status run =
        run_executable_capture(exe_path, exit_code, output);
    remove_directory_tree(directory);
    if (!run.ok()) return run;
    if (exit_code != 0) {
        return fail("r26_copy_epk_const_date: exit=" +
                    std::to_string(exit_code) + " stdout=" +
                    w18_escape(output));
    }
    const std::string expected = "-2147483645\r\n2020\r\n3\r\n";
    if (output != expected) {
        return fail("r26_copy_epk_const_date: stdout=" +
                    w18_escape(output) + "（期望 " + w18_escape(expected) +
                    "）");
    }
    return {};
}

// R32-1：模块/EPK 模式 662 聚合透明 + Object LinkImage 生命周期。
// fixture：tests/fixtures/r32-clone-module/{p2..p6,p13,p14,p18} 文本工程与
// golden/*.run.out（ECL 1.2.5.7 `-p` 产物 + el.exe 实测 stdout，CRLF 原样）。
// 断言：ecxx epk / link-image --module rc=0 且 imports=0；ecxx EPK 经 el.exe
// 运行的 stdout 与 ECL 黄金逐字节一致；p18/p14 不再 139。
// T5 回归：p3/p4 的模块映像内以字面量调用类方法 `置文本(文本型)`（
// `c.置文本("hi")`）。external 文本临时槽必须计入接收者暂存偏移；否则
// self 错位到文本槽，被调方把文本指针当对象写回，破坏后续文本常量
// （golden 的 `...|hi|...` 会变成乱码）。exe 路径 external=0，不受影响。
Status test_r32_clone_module_epk_runtime() {
    const std::string el_path = "D:\\e\\el.exe";
    if (!common::path_exists(el_path)) return {};  // 无 el.exe：跳过
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机缺少 krnln.fne：跳过
    }
    const std::string root = w16_repo_root();
    if (root.empty()) return {};
    const std::string fixture = common::path_join(
        root, common::path_join(
                  "tests", common::path_join("fixtures",
                                             "r32-clone-module")));
    if (!common::path_exists(fixture)) {
        return fail(
            "r32_clone_module_epk: 缺少 fixture "
            "tests/fixtures/r32-clone-module");
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r32_clone_module_epk: cannot create temp directory");
    }
    Status status;
    const char* const names[] = {"p2", "p3", "p4", "p5",
                                 "p6", "p13", "p14", "p18"};
    for (const char* name : names) {
        const std::string project = common::path_join(fixture, name);
        const std::string golden = common::path_join(
            fixture, common::path_join("golden", std::string(name) +
                                                     ".run.out"));
        if (!common::path_exists(project) || !common::path_exists(golden)) {
            status = fail(std::string("r32_clone_module_epk: 缺少 fixture ") +
                          name);
            break;
        }
        const std::string epk_path =
            common::path_join(directory, std::string(name) + ".epk");
        const CliResult epk = run_cli({"epk", project, epk_path});
        if (epk.code != 0 ||
            epk.out.find("imports=0") == std::string::npos) {
            status = fail(std::string("r32_clone_module_epk[") + name +
                          "]: epk exit=" + std::to_string(epk.code) +
                          " out=" + epk.out + " err=" + epk.err);
            break;
        }
        const std::string li_path =
            common::path_join(directory, std::string(name) + ".bin");
        const CliResult li =
            run_cli({"link-image", "--module", project, li_path});
        if (li.code != 0 || li.out.find("imports=0") == std::string::npos) {
            status = fail(std::string("r32_clone_module_epk[") + name +
                          "]: link-image exit=" + std::to_string(li.code) +
                          " out=" + li.out + " err=" + li.err);
            break;
        }
        int exit_code = -1;
        std::string output;
        status = run_process_capture(el_path, {epk_path}, exit_code, output);
        if (!status.ok()) break;
        if (exit_code != 0) {
            status = fail(std::string("r32_clone_module_epk[") + name +
                          "]: el.exe exit=" + std::to_string(exit_code) +
                          " stdout=" + w18_escape(output));
            break;
        }
        auto golden_bytes = common::read_all(golden);
        if (!golden_bytes.ok()) {
            status = golden_bytes.status();
            break;
        }
        const std::string expected(golden_bytes.value().begin(),
                                   golden_bytes.value().end());
        if (output != expected) {
            status = fail(std::string("r32_clone_module_epk[") + name +
                          "]: stdout=" + w18_escape(output) + "（期望 " +
                          w18_escape(expected) + "）");
            break;
        }
    }
    remove_directory_tree(directory);
    return status;
}

// R32-C2：EPK 文本数组字面量实参 + owned 文本临时实参调用后释放。
// fixture：tests/fixtures/r32-clone-module/epk-args（文本工程 + ECL -p 的
// epk_args.{epk,ec} + el.exe 实测 stdout）。消费者由 ecxx
// `exe --epk-dispatch` 编译，加载 **ECL 产物** EPK 运行。
// 断言：
//   text-array  stdout == `TA|205`（数组字面量 → inline 指针块）；
//   mixed       stdout == `MIX|23000`（字面量 + 后续 3000 字长文本不挤偏）；
//   loop        stdout == `LOOP|500000`（80×500KB owned 临时实参不崩、不误放）；
//   writeback   stdout == `WB|8`（被调方写回 EPK const 不误放）；
//   byteset     rc!=0 且 10040/10044（ECL 同样拒绝字节集数组字面量）。
Status test_r32_epk_args_runtime() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机缺少 krnln.fne：跳过
    }
    const std::string root = w16_repo_root();
    if (root.empty()) return {};
    const std::string fixture = common::path_join(
        root, common::path_join(
                  "tests", common::path_join(
                               "fixtures", common::path_join(
                                               "r32-clone-module",
                                               "epk-args"))));
    const std::string golden = common::path_join(fixture, "golden");
    if (!common::path_exists(common::path_join(golden, "epk_args.epk")) ||
        !common::path_exists(common::path_join(golden, "epk_args.ec"))) {
        return fail("r32_epk_args: 缺少 fixture epk-args/golden");
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r32_epk_args: cannot create temp directory");
    }
    Status status;
    auto epk_bytes = common::read_all(common::path_join(golden, "epk_args.epk"));
    if (!epk_bytes.ok()) {
        remove_directory_tree(directory);
        return epk_bytes.status();
    }
    if (auto written = common::write_all(
            common::path_join(directory, "epk_args.epk"),
            epk_bytes.value());
        !written.ok()) {
        remove_directory_tree(directory);
        return written;
    }
    const char* const names[] = {"text-array", "mixed", "loop", "writeback"};
    for (const char* name : names) {
        const std::string project = common::path_join(fixture, name);
        const std::string expected_path =
            common::path_join(golden, std::string(name) + ".run.out");
        if (!common::path_exists(project) ||
            !common::path_exists(expected_path)) {
            status = fail(std::string("r32_epk_args: 缺少 fixture ") + name);
            break;
        }
        const std::string exe_path =
            common::path_join(directory, std::string(name) + ".exe");
        const CliResult built = run_cli(
            {"exe", "--epk-dispatch", "--module-dir", golden, project,
             exe_path});
        if (built.code != 0 ||
            built.out.find("epk-dispatch=on targets=") == std::string::npos) {
            status = fail(std::string("r32_epk_args[") + name +
                          "]: exe exit=" + std::to_string(built.code) +
                          " out=" + built.out + " err=" + built.err);
            break;
        }
        // 消费者按当前目录读取 `载入易包文件(“epk_args.epk”, …)`。
        wchar_t previous[32768] = {};
        const DWORD previous_length = GetCurrentDirectoryW(32768, previous);
        auto wide_dir = common::utf8_to_wide(directory);
        if (!wide_dir.ok()) {
            status = wide_dir.status();
            break;
        }
        if (SetCurrentDirectoryW(wide_dir.value().c_str()) == 0) {
            status = fail("r32_epk_args: SetCurrentDirectoryW failed");
            break;
        }
        int exit_code = -1;
        std::string output;
        status = run_executable_capture(exe_path, exit_code, output);
        if (previous_length != 0) {
            (void)SetCurrentDirectoryW(previous);
        }
        if (!status.ok()) break;
        if (exit_code != 0) {
            status = fail(std::string("r32_epk_args[") + name +
                          "]: run exit=" + std::to_string(exit_code) +
                          " stdout=" + w18_escape(output));
            break;
        }
        auto golden_bytes = common::read_all(expected_path);
        if (!golden_bytes.ok()) {
            status = golden_bytes.status();
            break;
        }
        const std::string expected(golden_bytes.value().begin(),
                                   golden_bytes.value().end());
        if (output != expected) {
            status = fail(std::string("r32_epk_args[") + name +
                          "]: stdout=" + w18_escape(output) + "（期望 " +
                          w18_escape(expected) + "）");
            break;
        }
    }
    if (status.ok()) {
        // 字节集数组字面量：ECL 源码拒绝（10040/10044），ecxx 必须同样拒绝。
        const CliResult byteset = run_cli(
            {"exe", "--epk-dispatch", "--module-dir", golden,
             common::path_join(fixture, "byteset"),
             common::path_join(directory, "byteset.exe")});
        if (byteset.code == 0) {
            status = fail("r32_epk_args[byteset]: 字节集数组字面量未被拒绝");
        } else if (byteset.err.find("ECL_10040") == std::string::npos &&
                   byteset.err.find("ECL_10044") == std::string::npos) {
            status = fail("r32_epk_args[byteset]: 拒绝诊断不是 10040/10044: " +
                          byteset.err);
        }
    }
    remove_directory_tree(directory);
    return status;
}

constexpr TestCase kRBacklogTests[] = {
    {"r1_swap_array_shape", TestGroup::kCodegen,
     &test_r_backlog_swap_array_shape},
    {"r2_const_literal_array", TestGroup::kCodegen,
     &test_r_backlog_const_literal_array},
    {"r3_class_covariant", TestGroup::kCodegen,
     &test_r_backlog_class_covariant},
    {"r4_member_array_zero", TestGroup::kCodegen,
     &test_r_backlog_member_array_zero},
    {"ecl_10019_type_member_array_fatal", TestGroup::kCodegen,
     &test_ecl_10019_type_member_array_fatal},
    {"r5_array_count_scalar", TestGroup::kCodegen,
     &test_r_backlog_array_count_scalar},
    {"r6_swap_error_code", TestGroup::kCodegen,
     &test_r_backlog_swap_error_code},
    {"r7_receive_var_scalar", TestGroup::kCodegen,
     &test_r_backlog_receive_var_scalar},
    {"r8_receive_var_component", TestGroup::kCodegen,
     &test_r_backlog_receive_var_component},
    {"r9_component_ref_param", TestGroup::kCodegen,
     &test_r_backlog_component_ref_param},
    {"r10_class_struct_dynamic_array", TestGroup::kCodegen,
     &test_r_backlog_class_struct_dynamic_array},
    // backlog-ecl-repro4 §4：裸控件值预绑定 / 用户方法 8B / 库实参 dt / 歧义。
    {"r11_barectrl_prebind", TestGroup::kEmit, &test_r_barectrl_prebind},
    {"r12_barectrl_user_arg", TestGroup::kCodegen, &test_r_barectrl_user_arg},
    {"r13_barectrl_library_dt", TestGroup::kCodegen,
     &test_r_barectrl_library_dt},
    {"r14_barectrl_ambiguous", TestGroup::kEmit, &test_r_barectrl_ambiguous},
    // C21-2b：裸菜单实参沿用 form.json 原始 TAG（严格回环）。
    {"r21_bare_menu_original_tag", TestGroup::kEmit,
     &test_r21_bare_menu_original_tag},
    {"w57_swap_self_scalar", TestGroup::kCodegen, &test_swap_self_scalar},
    {"w57_swap_self_array", TestGroup::kCodegen, &test_swap_self_array},
    {"w57_pe_timestamp_deterministic", TestGroup::kCodegen,
     &test_pe_timestamp_deterministic},
    {"r20_pe_export_timestamp", TestGroup::kCodegen,
     &r20_pe_export_timestamp},
    {"epk_module_window_reachable", TestGroup::kCodegen,
     &test_epk_module_window_reachable},
    {"epk_module_window_unreachable", TestGroup::kCodegen,
     &test_epk_module_window_unreachable},
    {"epk_module_window_readonly", TestGroup::kCodegen,
     &test_epk_module_window_readonly},
    {"epk_module_window_runtime", TestGroup::kCodegen,
     &test_epk_module_window_runtime, true},
    // C19-3：EPK/LinkImage 启动桩调用直接引入模块的 `_启动子程序`。
    // full_only：需要跑 el.exe（缺失时仍断言启动桩 E8 序列）。
    {"c19_epk_module_startup_direct", TestGroup::kCodegen,
     &test_c19_epk_module_startup_direct, true},
    {"c19_epk_module_startup_inlined", TestGroup::kCodegen,
     &test_c19_epk_module_startup_inlined, true},
    // C90-2：EPK 模块启动 0x0C 逆序 + 全局清理回调（MOtherHelp(3)）。
    // full_only：运行 el.exe 断言 I/B/A/C5/X。
    {"b90_module_init_e2e", TestGroup::kCodegen,
     &test_b90_module_init_e2e, true},
};

constexpr TestCase kW18Tests[] = {
    {"w10c_ast_emit", TestGroup::kEmit, &test_w10c_ast_emit},
    // W13c：.e 直接 exe 严格诊断（伪装代码/非法块/缺循环尾/自赋值 10092）。
    {"w13c_exe_strict", TestGroup::kCodegen, &test_w13c_exe_strict},
    // R12-10b：导入模块方法体的 TextCode/RawStmt 不作为消费者错误。
    {"r12_imported_parse_gaps", TestGroup::kCodegen,
     &test_r12_imported_parse_gaps},
    {"w13c_unreachable_report", TestGroup::kCodegen,
     &test_w13c_unreachable_report, true},
    // B101：`.e` 无 TAG 文本行按 ECL 语义展开（合法源码编译执行；14/37）。
    {"b101_text_code_legal_e", TestGroup::kCodegen,
     &test_b101_text_code_legal_e},
    {"b101_text_code_invalid_expr_e", TestGroup::kCodegen,
     &test_b101_text_code_invalid_expr_e},
    // W6b：真实工程链式接收者调用归一化（edge.e --static）。
    {"w6b_edge_args", TestGroup::kCodegen, &test_w6b_edge_args},
    {"console", TestGroup::kCodegen, &test_w18_console, true},
    {"text", TestGroup::kCodegen, &test_w18_text, true},
    {"arith", TestGroup::kCodegen, &test_w18_arith, true},
    {"w18_end_command", TestGroup::kCodegen, &test_w18_end_command, true},
    {"w18_discard_double", TestGroup::kCodegen, &test_w18_discard_double,
     true},
    // B26：662 日期字面量 dt/年份/小时（全 ASCII stdout，full-only）。
    {"r26_copy_epk_const_date", TestGroup::kCodegen,
     &test_r26_copy_epk_const_date, true},
    // R32-1：模块/EPK 662 聚合透明 + Object LinkImage（full-only，跑 el.exe）。
    {"r32_clone_module_epk", TestGroup::kCodegen,
     &test_r32_clone_module_epk_runtime, true},
    // R32-C2：EPK 文本数组字面量 + owned 文本临时释放（full-only，链接运行）。
    {"r32_epk_args", TestGroup::kCodegen, &test_r32_epk_args_runtime, true},
    {"w6b_fill_by_name", TestGroup::kCodegen, &test_w6b_fill_by_name},
    // B126：模块导入 A/B/G 误报回归（默认组）。
    {"b126_import_public_type_name_reuse", TestGroup::kCodegen,
     &test_b126_import_public_type_name_reuse},
    {"b126_import_member_mapping_gated", TestGroup::kCodegen,
     &test_b126_import_member_mapping_gated},
    {"b126_reuse_class_member_no_duplicate", TestGroup::kCodegen,
     &test_b126_reuse_class_member_no_duplicate},
    // 默认按名填充（0x0C 记录区间）正例与 ECXX_MODULE_FILL=0 关闭回归。
    // 两者都要链接/运行，仅在 --full 执行。
    {"module_fill_default_on", TestGroup::kCodegen,
     &test_module_fill_default_on, true},
    {"module_fill_disabled", TestGroup::kCodegen, &test_module_fill_disabled,
     true},
    // W43：模块私有库（消费者 .e 未声明）登记到内部模块库表，命令可解析；
    // runtime 用例同时覆盖默认/--static 链接与运行。
    {"w43_module_private_library_bind", TestGroup::kCodegen,
     &test_w43_module_private_library_bind},
    {"w43_module_private_library_runtime", TestGroup::kCodegen,
     &test_w43_module_private_library_runtime, true},
    {"w6b_module_class", TestGroup::kCodegen, &test_w6b_module_class, true},
    {"w6b_module_class_e", TestGroup::kCodegen, &test_w6b_module_class_e, true},
    {"w6b_module_type_remap", TestGroup::kCodegen,
     &test_w6b_module_type_remap, true},
    // 模块导入声明标记：t2e 消费者产物中模块类型 flag&0x2、全局
    // flags&0x200，工程自身声明不被误标。
    {"w6b_module_decl_import_flags", TestGroup::kCodegen,
     &test_w6b_module_decl_import_flags},
    {"w6b_module_window", TestGroup::kCodegen, &test_w6b_module_window, true},
    {"w6b_module_window_roundtrip", TestGroup::kCodegen,
     &test_w6b_module_window_roundtrip, true},
    {"w6b_module_window_event", TestGroup::kCodegen,
     &test_w6b_module_window_event, true},
    {"w6b_module_window_direct_e", TestGroup::kCodegen,
     &test_w6b_module_window_direct_e, true},
    {"w6b_module_menu_event", TestGroup::kCodegen,
     &test_w6b_module_menu_event, true},
    {"w6b_module_window_events_all", TestGroup::kCodegen,
     &test_w6b_module_window_events_all, true},
    {"w6b_test3_bitwise", TestGroup::kCodegen, &test_w6b_test3_bitwise, true},
    {"w6b_multi_module", TestGroup::kCodegen, &test_w6b_multi_module, true},
    // B106：模块内重复方法导入取第一个（含模块体内部引用）；重复常量
    // ECL 接受；重复全局/类型经默认 t2e 声明表 10134/10129、裸记录接受；
    // 导入模块非法 DLL 返回类型 10016 不再跳过。
    {"b106_imported_dup_method_first", TestGroup::kCodegen,
     &test_b106_imported_dup_method_first, true},
    {"b106_imported_dup_const_ok", TestGroup::kEmit,
     &test_b106_imported_dup_const_ok},
    {"b106_imported_dup_global_type_scope", TestGroup::kEmit,
     &test_b106_imported_dup_global_type_scope},
    {"b106_imported_dll_bad_return_10016", TestGroup::kEmit,
     &test_b106_imported_dll_bad_return_10016},
    // 用户决策（2026-12-03）：模块导出 DLL 不参与消费者全局判重，
    // 模块内重复公开 `.DLL命令` 在消费者 check/exe 均接受。
    {"b106_module_dup_dll_not_global_duplicate", TestGroup::kEmit,
     &test_b106_module_dup_dll_not_global_duplicate},
    // B106：`--independent` ⇒ eager 模块导入，死方法引用库仍进 RT_RCDATA
    // 资产（对照模块不含）；锁住 lazy_modules_allowed=false 约束。
    {"b106_independent_eager_module_libs", TestGroup::kCodegen,
     &test_b106_independent_eager_module_libs, true},
    // W43/批 104：模块私有库仅被库常量引用（const 无命令/类型）时，
    // 独立编译仍须把它作为 RT_RCDATA 资产打包。
    {"w43_module_private_constant_lib_asset", TestGroup::kCodegen,
     &test_w43_module_private_constant_lib_asset},
    // R19：非 IDE 消费者/模块符号 TAG 数值碰撞不得静默错绑定。
    {"r19_tag_collision_method", TestGroup::kCodegen,
     &test_r19_tag_collision_method, true},
    {"r19_tag_collision_type", TestGroup::kCodegen,
     &test_r19_tag_collision_type, true},
    {"r19_tag_collision_global", TestGroup::kCodegen,
     &test_r19_tag_collision_global, true},
    {"r19_tag_collision_const", TestGroup::kCodegen,
     &test_r19_tag_collision_const, true},
    {"r19_tag_collision_dll", TestGroup::kCodegen,
     &test_r19_tag_collision_dll, true},
    // R20/A5：`check` 导入期复用 t2e 声明桩；消费者自身同名声明仍严格报错。
    {"r20_check_module_decl_stub_reuse", TestGroup::kCodegen,
     &test_r20_check_module_decl_stub_reuse},
    {"r20_check_consumer_duplicate_kept", TestGroup::kCodegen,
     &test_r20_check_consumer_duplicate_kept},
    // t2e 模块发射缺口：隐式 self 空链基 + 声明字节集默认值。
    {"t2e_module_emit_gaps", TestGroup::kCodegen,
     &test_t2e_module_emit_gaps},
    {"w37_release_debug_trim", TestGroup::kCodegen,
     &test_w37_release_debug_trim},
    {"w37_debug_build_codegen", TestGroup::kCodegen,
     &test_w37_debug_build_codegen},
    {"w37_release_debug_trim_run", TestGroup::kCodegen,
     &test_w37_release_debug_trim_run, true},
    // W37-P1/P2：调试运行期桩（默认自测覆盖链接 + 运行）。
    {"w37_debug_output_run", TestGroup::kCodegen,
     &test_w37_debug_output_run},
    {"w37_debug_temp_version_run", TestGroup::kCodegen,
     &test_w37_debug_temp_version_run},
    {"w37_debug_runtime_error_run", TestGroup::kCodegen,
     &test_w37_debug_runtime_error_run},
    {"w37_debug_unhandled_exception_run", TestGroup::kCodegen,
     &test_w37_debug_unhandled_exception_run},
    {"w37_debug_pause_assert_run", TestGroup::kCodegen,
     &test_w37_debug_pause_assert_run},
    // T4b：LinkImage `--debug-build`（默认/独立 exe）UEF 非模态，仅 --full。
    {"t4b_link_image_debug_uef_run", TestGroup::kCodegen,
     &test_t4b_link_image_debug_uef_run, true},
    // W11：.e 直接 exe 通路的返回值检查（快速：在链接前失败）。
    {"w11_return_type_dot_e", TestGroup::kCodegen,
     &test_w11_return_type_dot_e},
    // W40：类型检查缺口修复（P0 .e exe 接 CallChecker / P2 多维数组 /
    // P3 字节集数组元素）。拒绝用例在链接前失败，默认自测快速跑；
    // 成功运行对拍用例需要链接，仅 --full。
    {"w40_typecheck_reject", TestGroup::kCodegen,
     &test_w40_typecheck_reject},
    {"w40_typecheck_accept_run", TestGroup::kCodegen,
     &test_w40_typecheck_accept_run, true},
    // W22a1：预编译运行期桩（无外部 gcc 的默认/--independent/--static）。
    {"w22a1_precompiled_stub", TestGroup::kCodegen,
     &test_w22a1_precompiled_stub, true},
    // W22b：第三方静态库命令经 notify 14 名称解析（wke 样本）。
    {"w22_wke_static_command", TestGroup::kCodegen,
     &test_w22_wke_static_command, true},
    // W22c：notify 16 依赖加入链接；前缀规则；notify 15 覆盖符号。
    {"w22_static_deps_link", TestGroup::kCodegen,
     &test_w22_static_deps_link, true},
    // W22c：缺 notify 16 依赖时必须明确报错（不回退动态）。
    {"w22_static_deps_missing", TestGroup::kCodegen,
     &test_w22_static_deps_missing},
    // C18-2：notify 16 子目录依赖按 static_lib_dirs 拼接。
    {"static_lib_subdir_dependency", TestGroup::kCodegen,
     &test_static_lib_subdir_dependency},
    // C18-2：t2e `参考 可空` 省略实参不报“参数太少”。
    {"t2e_optional_component_ref_omitted", TestGroup::kCodegen,
     &test_t2e_optional_component_ref_omitted},
    // W22：工程 DLL 命令调用（诊断快速；运行级仅 --full）。
    {"w22_dll_call_diag", TestGroup::kCodegen, &test_w22_dll_call_diag},
    {"w22_dll_call_run", TestGroup::kCodegen, &test_w22_dll_call_run, true},
    // LINUX-MIN：最小 Linux ELF32（模板 sha/容器结构/与 link-image 一致）。
    {"linux_elf_min", TestGroup::kCodegen, &test_linux_elf_min},
    // 诊断开关 ECXX_DIAG_LINKIMAGE：默认关闭；开启只写 stderr，产物字节不变。
    {"linkimage_diag_env", TestGroup::kCodegen,
     &test_linkimage_diag_env},
    // krnln 菜单（0x00010003）结构字段整体赋值必须 8B {obj,unit} 拷贝，
    // 不能退化成 4B→8B 整数符号扩展（否则 unit=0 → 属性写 NULL 描述符）。
    {"linkimage_menu_component_field", TestGroup::kCodegen,
     &test_linkimage_menu_component_field},
    // 组件值→按值 `通用型` 形参：必须压 8B {obj,unit}（含 legacy 目标）。
    {"b104_component_all_arg_pair", TestGroup::kCodegen,
     &test_b104_component_all_arg_pair},
    // LINUX-MIN：程序类型/窗口/额外库明确拒绝；--static/--independent 拒绝。
    {"linux_elf_scope_reject", TestGroup::kCodegen,
     &test_linux_elf_scope_reject},
    {"linux_elf_mode_reject", TestGroup::kCodegen,
     &test_linux_elf_mode_reject},
    // W35：LinkImage 裸映像结构自测。
    {"w35_link_image", TestGroup::kCodegen, &test_w35_link_image},
    // W35：LinkImage 调用 ABI（ebx/help thunk、fixup kind0、@reloc1 表 2）。
    {"w35_call_abi", TestGroup::kCodegen, &test_w35_call_abi},
    // W35：EPK 裸 LinkImage + 声明 .ec（公开方法可见、私有不可见）。
    {"w35_epk", TestGroup::kCodegen, &test_w35_epk},
    // B101g：EPK 短名含 `.` 拒绝（rc=3，无产物）；正常名 rc=0。
    {"b101g_epk_dot_name", TestGroup::kCodegen,
     &test_b101g_epk_dot_name},
    // W35：EPK 不导出全局（公开全局不是根，var 段 0B）。
    {"w35_epk_globals", TestGroup::kCodegen, &test_w35_epk_globals},
    // B102：epk 拒绝声明桩覆盖带实现模块；声明桩幂等；--force 覆盖。
    {"b102_epk_overwrite_guard", TestGroup::kCodegen,
     &test_b102_epk_overwrite_guard},
    // B102：ec 拒绝覆盖声明桩/未知目标；旧实现放行；--force 覆盖。
    {"b102_ec_overwrite_guard", TestGroup::kCodegen,
     &test_b102_ec_overwrite_guard},
    // B102：ec 的 `.e` 直读通路同样拒绝覆盖声明桩；--force 放行。
    {"b102_ec_dot_e_overwrite_guard", TestGroup::kCodegen,
     &test_b102_ec_dot_e_overwrite_guard},
    // B104：ec 目录输入/`.e` 输入对重复 DLL/类型 rc=3 不写产物；合法照写。
    {"b104_ec_refuses_dup_dll_type", TestGroup::kCodegen,
     &test_b104_ec_refuses_dup_dll_type},
    // T15：ec 目录输入/`.e` 输入对重复子程序/全局变量 rc=3 不写产物；合法照写。
    {"b104_ec_refuses_dup_method_global", TestGroup::kCodegen,
     &test_b104_ec_refuses_dup_method_global},
    // N3-REVERT：公开类签名按 ECL 10150 拒绝且无产物；结构返回仍成功。
    {"n3_epk_class_rejected", TestGroup::kCodegen,
     &test_n3_epk_class_rejected},
    // W51/G1：EPK export 哈希/排序、启动桩 fixup 3、callee-clean ret N。
    {"w51_epk_export_hash", TestGroup::kCodegen,
     &test_w51_epk_export_hash},
    // W52/G2：EPK 签名键 helper、--epk-dispatch 端到端、默认关闭不派发。
    {"w52_epk_dispatch_key", TestGroup::kCodegen,
     &test_w52_epk_dispatch_key},
    // B99：公开窗口事件方法的空 this 类型 0 → 整数型（签名 GUID/声明形参）。
    {"b99_epk_window_type0_signature", TestGroup::kCodegen,
     &test_b99_epk_window_type0_signature},
    {"w52_epk_dispatch_runtime", TestGroup::kCodegen,
     &test_w52_epk_dispatch_runtime},
    {"w52_epk_dispatch_default_off", TestGroup::kCodegen,
     &test_w52_epk_dispatch_default_off},
    // W53/G3：MCallLibCmd + 导入表两张数组；模块导出/声明范围；声明库表。
    {"w53_epk_mcalllib_import_split", TestGroup::kCodegen,
     &test_w53_epk_mcalllib_import_split},
    {"w53_epk_export_own_only", TestGroup::kCodegen,
     &test_w53_epk_export_own_only},
    {"w53_epk_declaration_libraries", TestGroup::kCodegen,
     &test_w53_epk_declaration_libraries},
    // EPK 声明 `.ec` 导出方法签名引用的自定义类型（含成员闭包，flag=0x1）
    // 与成员引用的支持库；公开类不进入声明。
    {"epk_decl_export_signature_types", TestGroup::kCodegen,
     &test_epk_decl_export_signature_types},
    // EPK 库描述表包含动态库（仅 .fne）且 MCallLibCmd 下标一致。
    {"epk_dynamic_library_description", TestGroup::kCodegen,
     &test_epk_dynamic_library_description},
    {"epk_dynamic_library_no_static_lib", TestGroup::kCodegen,
     &test_epk_dynamic_library_no_static_lib},
    // W53/G3-B：krnln 运行期命令表 OBJ + help+0x0c 派发端到端。
    {"w53_epk_krnln_table_object", TestGroup::kCodegen,
     &test_w53_epk_krnln_table_object},
    {"w53_epk_dispatch_krnln_runtime", TestGroup::kCodegen,
     &test_w53_epk_dispatch_krnln_runtime},
    // W54/G3-C：导出数组 4B 外部帧；@reloc1 两表；启动顺序/类对象。
    {"w54_epk_array_param_external_frame", TestGroup::kCodegen,
     &test_w54_epk_array_param_external_frame},
    // B132：EPK 可空数组形参 4B 存在标志（caller 压槽前压标志，callee ret
    // 同口径），present/省略两路径运行对拍。
    {"b132_epk_optional_array_flag", TestGroup::kCodegen,
     &test_b132_epk_optional_array_flag},
    {"w54_epk_reloc1_tables", TestGroup::kCodegen,
     &test_w54_epk_reloc1_tables},
    {"w54_epk_startup_class_object", TestGroup::kCodegen,
     &test_w54_epk_startup_class_object},
    // 方案 A：EPK 全局类 init 片段布局/启动桩字节 + 运行期派发。
    {"w54_epk_global_class_init_layout", TestGroup::kCodegen,
     &test_w54_epk_global_class_init_layout},
    {"w54_epk_global_class_init_run", TestGroup::kCodegen,
     &test_w54_epk_global_class_init_run},
    // 回归：exe/COFF 路径仍把全局类构造注入启动方法序言。
    {"w54_exe_global_class_init", TestGroup::kCodegen,
     &test_w54_exe_global_class_init},
    // W55/G3-D：EPK 返回 const 文本/字节集指针的所有权（赋值/丢弃循环）。
    {"w55_epk_const_return_assignment", TestGroup::kCodegen,
     &test_w55_epk_const_return_assignment},
    {"w55_epk_const_return_discard", TestGroup::kCodegen,
     &test_w55_epk_const_return_discard},
    // W30：difftest 已知不一致修复（文本比较/参考右值/数组整体赋值/结构数组）。
    {"w30_fix_text_cmp", TestGroup::kCodegen, &test_w30_fix_text_compare,
     true},
    // 2026-12-02：NULL 文本按空串参与 =/≠/</>/≤/≥/≈ 比较。
    {"text_null_as_empty_compare", TestGroup::kCodegen,
     &test_text_null_as_empty_compare, true},
    {"w30_fix_ref_typed_array", TestGroup::kCodegen,
     &test_w30_fix_ref_typed_array, true},
    {"w30_fix_array_struct", TestGroup::kCodegen, &test_w30_fix_array_struct,
     true},
    // W30：数组参考参数传数组字面量（临时数组块）。
    {"w30_fix_array_ref_temp", TestGroup::kCodegen,
     &test_w30_fix_array_ref_temp, true},
    // W34：LinkImage → 最小 PE32 loader，实际运行 console 工程。
    {"w34_loader", TestGroup::kCodegen, &test_w34_loader, true},
    // W34：可达方法的返回/参数类型参与类结构生命周期依赖收集（默认 prune）。
    {"w34_ret_type_deps", TestGroup::kCodegen, &test_w34_ret_type_deps, true},
    // W41：内联伪命令表达式类型 memo（选择/取程序名称）+ 数组字面量常量。
    // 默认自测运行（各约 0.2s 链接；回归价值高于耗时）。
    {"w41_inline_pseudo_memo", TestGroup::kCodegen,
     &test_w41_inline_pseudo_memo},
    {"w41_select_property_write", TestGroup::kCodegen,
     &test_w41_select_property_write},
    // B114：对象源（方法返回）+ 对象数组元素目标的连续赋值运行回归。
    {"b114_object_chain_elem", TestGroup::kCodegen,
     &test_b114_object_chain_element_runtime},
    // B114：内建对象 ↔ 内置标量赋值的 ECL 10044 bind 口径。
    {"b114_object_scalar_10044", TestGroup::kCodegen,
     &test_b114_object_scalar_assign_10044},
    // B115：字体/数据源等非枚举库类型 ↔ 内置标量赋值/组件成员元素目标。
    {"b115_library_scalar_10044", TestGroup::kCodegen,
     &test_b115_library_scalar_assign_10044},
    // B115：子程序返回方向的库类型 ↔ 标量 10044。
    {"b115_library_return_10044", TestGroup::kCodegen,
     &test_b115_library_return_10044},
    // B116：库类型数组/组件数组/通用型数组目标的赋值矩阵（10044/10051）。
    {"b116_array_forms_10044_10051", TestGroup::kCodegen,
     &test_b116_array_forms_10044_10051},
    // B118：语句型标量目标只接受系统基本类型标量（10024）。
    {"b118_statement_target_10024", TestGroup::kCodegen,
     &test_b118_statement_target_10024},
    // B119：核心位运算符调用形态操作数检查（10044，类实例放行）。
    {"b119_bit_operator_call_operand_10044", TestGroup::kCodegen,
     &test_b119_bit_operator_call_operand_10044},
    {"b119_bit_operator_class_operand_ok", TestGroup::kCodegen,
     &test_b119_bit_operator_class_operand_ok},
    // B120：算术/比较/逻辑运算符调用形态操作数检查。
    {"b120_operator_call_operands_10044", TestGroup::kCodegen,
     &test_b120_operator_call_operands_10044},
    {"b120_operator_call_accept_ok", TestGroup::kCodegen,
     &test_b120_operator_call_accept_ok},
    // B116：`&方法` 目标返回非基本数据类型 10062。
    {"b116_subptr_return_10062", TestGroup::kCodegen,
     &test_b116_subptr_return_10062},
    // B116b：语句型方法返回数据（10024/10044/10066 矩阵）。
    {"b116b_statement_method_return", TestGroup::kCodegen,
     &test_b116b_statement_method_return},
    // B116b：类工程 `&方法` 返回类实例 → 10062。
    {"b116b_subptr_class_return_10062", TestGroup::kCodegen,
     &test_b116b_subptr_class_return_10062},
    // B117：语句型作为源（赋值/返回/实参）→ 非通用目标 10044；正例不误报。
    {"b117_statement_source_10044", TestGroup::kCodegen,
     &test_b117_statement_source_10044},
    // W42：多项选择/交换变量/到字节表达式 + 字节集 n 元 `＋` 提升。
    {"w42_choose_xchg_runtime", TestGroup::kCodegen,
     &test_w42_choose_xchg_runtime},
    {"w42_choose_const_oob", TestGroup::kCodegen,
     &test_w42_choose_const_oob},
    {"w42_byteset_variadic", TestGroup::kCodegen,
     &test_w42_byteset_variadic},
    {"w42_xchg_type_mismatch", TestGroup::kCodegen,
     &test_w42_xchg_type_mismatch},
    // EPK ABI 对齐：文本形参槽地址、通用型拒绝；强制交换变量（670）。
    {"w56_epk_text_param_external_frame", TestGroup::kCodegen,
     &test_w56_epk_text_param_external_frame},
    {"w56_epk_generic_param_rejected", TestGroup::kCodegen,
     &test_w56_epk_generic_param_rejected},
    {"w56_force_xchg_var", TestGroup::kCodegen,
     &test_w56_force_xchg_var},
    {"w56_force_xchg_size_mismatch", TestGroup::kCodegen,
     &test_w56_force_xchg_size_mismatch},
    {"w56_force_xchg_hetero_scalar", TestGroup::kCodegen,
     &test_w56_force_xchg_hetero_scalar},
    {"w56_force_xchg_long_double_bits", TestGroup::kCodegen,
     &test_w56_force_xchg_long_double_bits},
    // B104-T8：语句型 8B 存储槽（4B/8B 两侧）与 670 整数组按值交换。
    {"b104_xchg_stmt_width_4b", TestGroup::kCodegen,
     &test_b104_xchg_stmt_width_4b},
    {"b104_xchg_stmt_width_8b", TestGroup::kCodegen,
     &test_b104_xchg_stmt_width_8b},
    {"b104_xchg_variant_numeric", TestGroup::kCodegen,
     &test_b104_xchg_variant_numeric},
    {"b104_xchg_variant_int_accept", TestGroup::kCodegen,
     &test_b104_xchg_variant_int_accept},
    {"b104_var_assign_int_text", TestGroup::kCodegen,
     &test_b104_var_assign_int_text},
    // B107：变体型 ←/→ 通用型/对象/库类型，以及变体型元素插入/加入类型。
    {"b107_variant_assign_lib_10044", TestGroup::kCodegen,
     &test_b107_variant_assign_lib_10044},
    {"b107_variant_element_type_10044", TestGroup::kCodegen,
     &test_b107_variant_element_type_10044},
    // B108：变体型连续赋值（AssignChain）的数组元素目标与双向 10044。
    {"b108_variant_chain_index_target", TestGroup::kCodegen,
     &test_b108_variant_chain_index_target},
    {"b108_variant_chain_type_10044", TestGroup::kCodegen,
     &test_b108_variant_chain_type_10044},
    // B110：字面量数组元素为变量 → ECL 10040（优先于变体型目标 10044）。
    {"b110_arrlit_var_elem_variant_10040", TestGroup::kCodegen,
     &test_b110_arrlit_var_elem_variant_10040},
    // B111：`连续赋值` 常量字面量数组源 → 变体型目标（check 提前 10044）。
    {"b111_chain_arrlit_variant_10044", TestGroup::kCodegen,
     &test_b111_chain_arrlit_variant_10044},
    // B111b：`连续赋值` 非字面量源（标量/自赋值/通用型目标）check 提前。
    {"b111b_chain_scalar_and_self_codes", TestGroup::kCodegen,
     &test_b111b_chain_scalar_and_self_codes},
    // B112：成员/数组元素目标 + `#常量` 元素数组矩阵。
    {"b112_chain_member_and_index_targets", TestGroup::kCodegen,
     &test_b112_chain_member_and_index_targets},
    {"b112_chain_const_literal_array_10044", TestGroup::kCodegen,
     &test_b112_chain_const_literal_array_10044},
    // B113：`连续赋值` 带副作用调用源 + 多目标元素、结构源整结构深拷贝。
    {"b113_chain_side_effect_once_index_targets", TestGroup::kCodegen,
     &test_b113_chain_side_effect_once_index_targets},
    {"b113_chain_struct_whole_deep_copy", TestGroup::kCodegen,
     &test_b113_chain_struct_whole_deep_copy},
    {"b104_force_xchg_array_values", TestGroup::kCodegen,
     &test_b104_force_xchg_array_values},
    // B104-T12：组件型标量局部 `强制交换变量` 8B {obj,unit} 原样互换。
    {"b104_force_xchg_component_window", TestGroup::kCodegen,
     &test_b104_force_xchg_component_window},
    {"b104_force_xchg_component_edit", TestGroup::kCodegen,
     &test_b104_force_xchg_component_edit},
    {"b104_xchg_component_int_width", TestGroup::kCodegen,
     &test_b104_xchg_component_int_width},
    {"b104_xchg_component_long_width", TestGroup::kCodegen,
     &test_b104_xchg_component_long_width},
    {"w56_swap_type_mismatch", TestGroup::kCodegen,
     &test_w56_swap_type_mismatch},
    // B100-R8 Q1/项2：强制交换变量（文本/字节集/日期/类）与 `{1}＋{2}`
    // 字节集拼接（end-to-end 三条 full-only：链接并运行）。
    {"b100r8_force_xchg_text_bin_cleanup", TestGroup::kCodegen,
     &test_b100r8_force_xchg_text_bin_cleanup, true},
    {"b100r8_force_xchg_date_width", TestGroup::kCodegen,
     &test_b100r8_force_xchg_date_width, true},
    {"b100r8_force_xchg_class_int", TestGroup::kCodegen,
     &test_b100r8_force_xchg_class_int, true},
    // B101：结构 4B 指针槽 / 元素 4B 槽宽 / `交换变量` 元素 / 异型元素 /
    // 类元素无堆损坏（链接并运行）。
    {"b101_force_xchg_struct_slot", TestGroup::kCodegen,
     &test_b101_force_xchg_struct_slot},
    {"b101_force_xchg_elem_slot4", TestGroup::kCodegen,
     &test_b101_force_xchg_elem_slot4},
    {"b101_swap_elem_slot4", TestGroup::kCodegen,
     &test_b101_swap_elem_slot4},
    {"b101_force_xchg_hetero_elem", TestGroup::kCodegen,
     &test_b101_force_xchg_hetero_elem},
    {"b101_force_xchg_class_elem", TestGroup::kCodegen,
     &test_b101_force_xchg_class_elem},
    {"b100r8_literal_array_add_byteset", TestGroup::kCodegen,
     &test_b100r8_literal_array_add_byteset, true},
    // W57：--epk-dispatch 行为对齐 ECL（`.e`+0x0C、658/659 语义、debug 错配）。
    {"w57_epk_dispatch_e_0x0c", TestGroup::kCodegen,
     &test_w57_epk_dispatch_e_0x0c},
    {"w57_epk_dispatch_load_semantics", TestGroup::kCodegen,
     &test_w57_epk_dispatch_load_semantics},
    // B99：静态桩 658 文件名词干（只认反斜杠）/659 空名假/661 桩注册表。
    {"b99_epk_stem_name_e2e", TestGroup::kCodegen,
     &test_b99_epk_stem_name_e2e},
    // B99：ALL 形参拒绝只命中真实导出方法；私有 ALL+置入代码 放行。
    {"b99_epk_private_all_release", TestGroup::kCodegen,
     &test_b99_epk_private_all_release},
    // B99b：legacy ALL 省略实参按 ECL 16B 帧（push 0 + 3 个调用方帧 dword）。
    {"b99_epk_legacy_all_omitted", TestGroup::kCodegen,
     &test_b99_epk_legacy_all_omitted},
    // B99b 回归：legacy ALL 的 `通用型 数组 可空` 省略实参走数组 ABI，
    // 不得套用标量 16B 帧（预扫描/发射期 `!param_arrays[i]` 判定等价）。
    {"b99_epk_legacy_all_omitted_array", TestGroup::kCodegen,
     &test_b99_epk_legacy_all_omitted_array},
    // B100：legacy ALL 显式空 `()` 与省略同形（16B 帧，JIT 无关）。
    {"b100_epk_legacy_all_empty", TestGroup::kCodegen,
     &test_b100_epk_legacy_all_empty},
    {"w57_epk_dispatch_debug_error", TestGroup::kCodegen,
     &test_w57_epk_dispatch_debug_error},
    // W58：@reloc1 第 3 表（MCallLibCmd 库下标）+ 跨 EPK spec 回调。
    {"w58_epk_reloc1_table3", TestGroup::kCodegen,
     &test_w58_epk_reloc1_table3},
    {"w58_epk_reloc1_table3_run", TestGroup::kCodegen,
     &test_w58_epk_reloc1_table3_run},
    {"w58_epk_spec_cross_callback", TestGroup::kCodegen,
     &test_w58_epk_spec_cross_callback},
    // 批 59：省略可空 `参考` 形参压清零临时槽地址（ECL ABI），不得传
    // NULL；整数 4B + 双精度/长整数 8B 槽。
    {"b59_omitted_ref_param", TestGroup::kCodegen,
     &test_b59_omitted_ref_param, true},
    // 批 61：raw-ret 方法（末尾 `置入代码` 自带 `ret N`）连续调用时，
    // COFF 调用方不得再 `add esp,N`；本地 + 模块导入各覆盖。
    {"b61_raw_ret_call_cleanup", TestGroup::kCodegen,
     &test_b61_raw_ret_call_cleanup, true},
    // 批 66：非参考 `字节集` 形参 4B 槽地址 ABI + 写回（长度/内容对拍）。
    {"b66_byteset_param_writeback", TestGroup::kCodegen,
     &test_b66_byteset_param_writeback, true},
    // 批 68：普通 `通用型` 形参 12B MDATA ABI（具体实参装箱 / ALL 透传 /
    // 多 ALL 独立槽 / 借用 ALL 文本返回深拷贝）。
    {"b68_all_param_abi", TestGroup::kCodegen,
     &test_b68_all_param_abi, true},
    // 批 101b：`返回(通用型形参)` 的不可信 hi/dt 归一（ECL 空串语义）；
    // 默认与 --static 都不得 0xC0000005，完整 12B 实参仍保留真实 dt。
    {"b101_all_return_forward", TestGroup::kCodegen,
     &test_b101_all_return_forward},
    // 批 101 项 5：数值字面量数组进入通用型实参 = dt 0x80000005 + 自然宽度
    // 元素块（取运行时数据类型 / 到字节集 / 到文本，三模式一致）。
    {"b101_generic_literal_array_abi", TestGroup::kCodegen,
     &test_b101_generic_literal_array_abi},
    // 批 101-B1：被调方普通 ALL 形参栈占位按 ECL 0B/4B（读取仍 12B）。
    // 门禁 ECL 实测 `5|1|120`，覆盖 txt 直编/`.e` × 默认/--static 四入口。
    {"b101_all_param_layout", TestGroup::kCodegen,
     &test_b101_all_param_layout},
    // 批 101c：通用型方法返回具体类型默认复刻 ECL（不写 ECX(dt)）；
    // --strict-all-return 恢复正确 ABI。
    {"b101c_all_return_concrete", TestGroup::kCodegen,
     &test_b101c_all_return_concrete},
    {"b101c_byteset_literal_return", TestGroup::kCodegen,
     &test_b101c_byteset_literal_return},
    // R18-R4：EPK 惰性加载复用匿名映像 / 是否为调试版死分支裁剪。
    {"r18_epk_lazy_reuse", TestGroup::kCodegen,
     &test_r18_epk_lazy_reuse},
    {"r18_epk_debug_version_trim", TestGroup::kCodegen,
     &test_r18_epk_debug_version_trim},
    // C19-6：复合 `是否为调试版` 常量条件（且/或/取反/选择）死分支裁剪。
    {"r19_debug_version_compound_trim", TestGroup::kCodegen,
     &test_r19_debug_version_compound_trim},
    // t2e 0x0C/0x0F 模块记录：默认只查段结构与字段；运行对拍仅 --full。
    {"t2e_module_records", TestGroup::kEmit, &test_t2e_module_records},
    {"t2e_module_public_actions", TestGroup::kEmit,
     &test_t2e_module_public_actions},
    {"t2e_module_records_run", TestGroup::kCodegen,
     &test_t2e_module_records_run, true},
    // 自由子程序返回值作接收者：隐式 self 链 `38 FE FF 00 05 3A 21 … 37`
    // 与官方 1.e `测链` seg5 去掉 TAG 后结构一致。
    {"t2e_free_sub_self_chain", TestGroup::kEmit,
     &test_t2e_free_sub_self_chain},
    // 子程序调用结果直接取数据成员（`f().字段`）：值上下文隐式链
    // `1D 38 FE FF 00 05 3A 21 … 39 … 37`，与官方 1.e `测试` seg5 去 TAG
    // 后结构一致（修复前 ECL 报 10040）。
    {"t2e_member_call_chain", TestGroup::kEmit,
     &test_t2e_member_call_chain},
    // T4：带显式接收者的成员调用作成员基（`a.b.方法().字段`）三种接收者
    // 形态（标量成员 / 常量下标 / 任意表达式下标）与官方 seg5 同构。
    {"t4_member_call_chain", TestGroup::kEmit, &test_t4_member_call_chain},
    {"t4_member_index_chain", TestGroup::kEmit, &test_t4_member_index_chain},
    {"t4_member_indexexpr_chain", TestGroup::kEmit,
     &test_t4_member_indexexpr_chain},
    // T4 追加：带显式接收者的调用再作接收者（`a.b().m()`），占位链基裸 38。
    {"t4_receiver_call_chain", TestGroup::kEmit,
     &test_t4_receiver_call_chain},
    // 删除“块体以嵌套块结尾补空语句”：循环块后不得出现 19B 空语句。
    {"t2e_no_trailing_empty", TestGroup::kEmit,
     &test_t2e_no_trailing_empty},
    // B104：条件块结尾补 19B 空语句（IDE 流程线锚点）；循环不补；FromE 保真。
    {"t2e_block_tail_condition_empty", TestGroup::kEmit,
     &test_t2e_block_tail_condition_empty},
    // 官方最新 1.e：emit-e 逐字节回环 + e2t→t2e 的 `测试` seg5 同构。
    {"t4_official_latest_roundtrip", TestGroup::kEmit,
     &test_t4_official_latest_roundtrip},
    // C19-1：bind 后回收 parse 期模块类名字/类型告警；无模块负例保留。
    {"r19_t2e_module_warning_suppressed", TestGroup::kEmit,
     &test_r19_t2e_module_warning_suppressed},
    {"r19_t2e_module_warning_negative", TestGroup::kEmit,
     &test_r19_t2e_module_warning_negative},
    // C19-4：`.ec` 私有/公开作用域名称与备注清空规则。
    {"r19_ec_names_module", TestGroup::kEmit, &test_r19_ec_names_module},
    {"r19_ec_names_public_global", TestGroup::kEmit,
     &test_r19_ec_names_public_global},
    // 批 74：DLL 工程（程序类型 2）端到端：PE DLL/导出/GBK 名/C 消费者/
    // 初始化副作用 + 10109/缺启动方法负例（full-only，链接并运行）。
    {"b74_dll_project_e2e", TestGroup::kCodegen,
     &test_b74_dll_project_e2e, true},
    // 批 75：DLL 阶段 2 ABI（文本/小数/双精度/混合参数 + 文本返回所有权，
    // full-only：链接并运行 C 消费者）。
    {"b75_dll_abi_e2e", TestGroup::kCodegen,
     &test_b75_dll_abi_e2e, true},
    // 批 77：raw-ret 方法调用后的 owned 临时清理（文本语句/表达式/循环）
    // 与 DLL 导出 thunk 不双清栈（full-only：链接并运行/解析产物）。
    {"b77_raw_ret_owned_temp", TestGroup::kCodegen,
     &test_b77_raw_ret_owned_temp, true},
    {"b77_dll_raw_ret_export", TestGroup::kCodegen,
     &test_b77_dll_raw_ret_export, true},
    // 批 100：分支/循环内 raw `ret N`（混合出口）→ 方法整体 callee-clean，
    // 调用点不 `add esp,N`（full-only：链接并运行，1000 次交替出口）。
    {"b100_mixed_raw_ret_branch", TestGroup::kCodegen,
     &test_b100_mixed_raw_ret_branch, true},
    // 批 78：DLL 导出类型白名单/错误码/日期与字节集返回 ABI/`_临时子程序`
    // 不导出（full-only：链接并运行 C 消费者、逐项断言 ECL 诊断）。
    {"b78_dll_export_types_e2e", TestGroup::kCodegen,
     &test_b78_dll_export_types_e2e, true},
    // 批 79：DLL 导出 thunk 文本形参复制/释放（full-only：链接并运行
    // C 消费者，循环暴露双释放/UAF）。
    {"b79_dll_text_param_copy", TestGroup::kCodegen,
     &test_b79_dll_text_param_copy, true},
    // 批 80：动态 DLL（LinkImage + loader DLL）：惰性初始化、krnln
    // 加载/卸载、GBK 导出、文本/浮点/日期 ABI（full-only：C 消费者）。
    {"b80_dll_dynamic_e2e", TestGroup::kCodegen,
     &test_b80_dll_dynamic_e2e, true},
    // 批 101d：动态/独立 DLL 的 `结束()` 退出路径（loader EBX=状态块）；
    // full-only：链接并运行 C 消费者，断言 quit() 后进程 rc=0 且不返回。
    {"b101d_dll_quit_e2e", TestGroup::kCodegen,
     &test_b101d_dll_quit_e2e, true},
    // 批 104：LoadLibrary → 调用导出 → 直接 return 0（不 FreeLibrary）：
    // 进程退出时 DllMain detach（lpReserved != 0）不得 AV；默认动态 +
    // 独立两种产物（full-only：编译并运行 C 消费者，8s 进程守卫）。
    {"b104_dll_process_exit_e2e", TestGroup::kCodegen,
     &test_b104_dll_process_exit_e2e, true},
    // 批 104（T5）：动态/独立 DLL 全局生命周期：首次导出调用不内联析构，
    // FreeLibrary detach（或进程退出 krnln 回调）执行 cleanup 片段恰好
    // 一次；默认动态 + --independent（干净 TEMP）两种产物（full-only）。
    {"b104c_dll_global_cleanup_e2e", TestGroup::kCodegen,
     &test_b104c_dll_global_cleanup_e2e, true},
    // 批 104（T4）：默认动态/独立 DLL 的 RT_VERSION id1/lang2052（ECL
    // 默认 DLL 有 RT_VERSION + RT_STRING；RT_STRING 缺黄金暂不写），
    // 独立 DLL 第二次 BeginUpdateResourceW 不清 RT_RCDATA（full-only）。
    {"b104b_dll_version_resource_e2e", TestGroup::kCodegen,
     &test_b104b_dll_version_resource_e2e, true},
    // 批 84（C84-1）：DLL 导出 `参考 通用型`：ECL 边界是 4B 指针 →
    // 调用方 12B MDATA，thunk 零改动；`置入代码` 12B 写回由静态/动态
    // C 消费者验证，值参通用型/参考文本仍拒绝（full-only：链接并运行）。
    {"b84_dll_ref_generic_e2e", TestGroup::kCodegen,
     &test_b84_dll_ref_generic_e2e, true},
    // 批 81：--independent exe：--outlibdir 校验、引用裁剪资产集合、
    // %TEMP% 解包 SHA、篡改恢复、非模态失败、并发冷启动（full-only）。
    {"b81_independent_e2e", TestGroup::kCodegen,
     &test_b81_independent_e2e, true},
    // 批 81（C81-1b）：--independent 窗口工程（LinkImage + loader exe）：
    // test5/test1 GUI 子系统、窗口存活、WM_CLOSE 后 exit 0（full-only）。
    {"b81b_independent_window_e2e", TestGroup::kCodegen,
     &test_b81b_independent_window_e2e, true},
    // 批 81（C81-2）：--independent DLL：惰性解包/加载 krnln、两次
    // Load/Call/Free、文本/浮点/日期 ABI、篡改恢复、debug 失败路径
    // （full-only：C 消费者）。
    {"b82_independent_dll_e2e", TestGroup::kCodegen,
     &test_b82_independent_dll_e2e, true},
    // 批 82（C82-1）：--independent EPK：fixture 消费者 真|5 + TEMP 只解包
    // krnln、类型矩阵（8B/4B 槽）、同键多调用点 index 去重（full-only：
    // 运行 loader exe）。
    {"b82_epk_import_e2e", TestGroup::kCodegen,
     &test_b82_epk_import_e2e, true},
    // 批 82（C82-3）：显式 `_启动子程序` 无 `载入` 时按 ECL 不建窗
    // （默认/独立均 0 窗口、快速 exit 0）；test5/合成启动窗口回归
    // （full-only：运行 loader exe）。
    {"b82_loadwin_e2e", TestGroup::kCodegen, &test_b82_loadwin_e2e, true},
    // 批 83（C83-1）：--independent console exe：RT_ICON/RT_GROUP_ICON/
    // RT_MANIFEST/RT_VERSION 可枚举、`-ver 2.3.4.5` 生效、RT_RCDATA 保留、
    // 运行 rc=0/stdout 不变（full-only：运行 loader exe）。
    {"b83_independent_resources_e2e", TestGroup::kCodegen,
     &test_b83_independent_resources_e2e, true},
    // 批 85（C85-1）：DLL 窗口工程：默认/--static/--independent 编译、
    // LinkImage form 记录（有界面 >4B；noload/unreach 4B）、C 消费者
    // LoadLibrary 不建窗/非模态载入建窗/WM_CLOSE 关闭/FreeLibrary，
    // 无窗口 DLL 基线 sha 不变（full-only：链接并运行 C 消费者）。
    {"b85_dll_window_e2e", TestGroup::kCodegen, &test_b85_dll_window_e2e,
     true},
    // 批 86（C86-0b）：--independent --debug-build 的 LinkImage 调试模式
    // （642 安装、197 回调、非模态 -1、发布版裁剪、--static COFF 回归、
    // 默认 loader debug 失败路径静态验证；full-only：运行 console 样本）。
    {"b86_linkimage_debug_e2e", TestGroup::kCodegen,
     &test_b86_linkimage_debug_e2e, true},
    // 2026-12-02：控制台默认 --debug-build：PE subsystem=3、DBWIN 转发使
    // `输出调试文本` 可见；发布版无 DBWIN 桩且仅业务输出
    // （full-only：链接并运行 debug/release）。
    {"debug_build_console_e2e", TestGroup::kCodegen,
     &test_debug_build_console_e2e, true},
    // 2026-12-04：默认 LinkImage debug 的 spec `调试输出`（GetNewInf 初始化
    // g_GlobalDatas + 原生格式）；`--static --debug-build` rc=2；发布版无输出
    // （full-only：链接并运行 debug/release）。
    {"debug_trace_spec_e2e", TestGroup::kCodegen,
     &test_debug_trace_spec_e2e, true},
    // 2026-12-05：debug 统一生成 exe：类型 1000/2、ec/epk 输出扩展名替换；
    // 非 debug 仍保留 EXE_MODULE_PROJECT/DLL/`.ec` 行为。
    {"debug_unified_exe", TestGroup::kCodegen, &test_debug_unified_exe},
    // 批 99-B：DLL loader 失败路径字节断言：默认动态与独立 DLL 的
    // --debug-build 均无 MessageBoxA IAT 调用、有 GetStdHandle/WriteFile；
    // 发布版保持 MessageBoxA/C 桩路径（fast：只生成 PE）。
    {"b99_dll_loader_debug_bytes", TestGroup::kCodegen,
     &test_b99_dll_loader_debug_bytes},
    // 批 99：LinkImage 调试回调 blob 的 MDATA/无重叠 fixup 静态回归
    // （fast：只生成独立 debug exe，不运行）。
    {"b99_linkimage_debug_blob_fixups", TestGroup::kCodegen,
     &test_b99_linkimage_debug_blob_fixups},
    // 批 98（T18-A）：--debug-build 独立/动态 DLL 走 krnln 197 + 642
    // （无 `_ecxx_debug_*`/warning，发布版裁剪，C 消费者 LoadLibrary/调用/
    // FreeLibrary；full-only）。
    {"b98_debug_dll_e2e", TestGroup::kCodegen,
     &test_b98_debug_dll_e2e, true},
    // 批 98（T18-B）：`.e` 0x6C 首段校验（异常 rc=3）与 `\\?\` 长路径
    // 解包（250 字符中文 outlibdir 运行；full-only）。
    {"b98_independent_bounds_e2e", TestGroup::kCodegen,
     &test_b98_independent_bounds_e2e, true},
    // 批 87（C87-0）：LinkImage `&方法`（SubPtr）ECL 适配 thunk
    // （默认/--independent 编译 + 单次运行，--static 回归；full-only）。
    {"b87_linkimage_subptr_e2e", TestGroup::kCodegen,
     &test_b87_linkimage_subptr_e2e, true},
    // C97-1：`&方法` 目标字节集形参 → ECL 10063；文本/整数与类 vtable 不受影响。
    {"c97_subptr_byteset_param", TestGroup::kCodegen,
     &test_c97_subptr_byteset_param},
    // B98：`v ＝ v × 1` 的 ECL 10092（×1/÷1/1×v/折叠常量报，×2/+0/-0/
    // 成员/数组/不可达方法不报；`&方法` 目标算编译根）。
    {"b98_self_assign_mul_one", TestGroup::kCodegen,
     &test_b98_self_assign_mul_one},
    // B99 Q2/Q2b：`×/÷/＼/％/－` 非数值操作数 → ECL 10044（check rc=3）；
    // `＋` 操作数矩阵（文本/逻辑/日期/字节集/结构/类 → 10044/10072）；
    // 文本纯自赋值仍 10092、数值自赋值矩阵不回归。
    {"b99_text_arithmetic_10044", TestGroup::kCodegen,
     &test_b99_text_arithmetic_10044},
    // B100 R3 Q1/Q2：`－ × ÷ ＼ ％` 非数值库类型 10044（libmeta 原名）；
    // `＋` 判据改为 state & 0x00400000 排除枚举（含非 krnln 库）。
    {"b100r3_q1_numeric_only_library", TestGroup::kCodegen,
     &test_b100r3_q1_numeric_only_library},
    {"b100r3_q1_reverse_enums", TestGroup::kCodegen,
     &test_b100r3_q1_reverse_enums},
    {"b100r3_q2_add_library_state", TestGroup::kCodegen,
     &test_b100r3_q2_add_library_state},
    {"b100r3_q2_add_external_library", TestGroup::kCodegen,
     &test_b100r3_q2_add_external_library},
    // B104-R2：库类型（字体/对象/数据源）↔ 文本型赋值/返回 10044；
    // 枚举库类型按整数型规约 + 比较诊断的字面量归一化方向。
    {"b104_r2_library_assign_return_10044", TestGroup::kCodegen,
     &test_b104_r2_library_assign_return_10044},
    {"b104_r2_enum_and_compare_direction", TestGroup::kCodegen,
     &test_b104_r2_enum_and_compare_direction},
    // B100 Q3：`&方法` 目标并入共享可达集合（返回/实参 10044 以 & 根为准；
    // 未取址的不可达方法仍不检查）。
    {"b100_subptr_reachability", TestGroup::kCodegen,
     &test_b100_subptr_reachability},
};

constexpr TestCase kW19Tests[] = {
    {"ctrl_a", TestGroup::kCodegen, &test_w19_ctrl_a, true},
    {"ctrl_b", TestGroup::kCodegen, &test_w19_ctrl_b, true},
    {"judge_loops", TestGroup::kCodegen, &test_w19_judge_loops, true},
    {"step_zero", TestGroup::kCodegen, &test_w19_step_zero, true},
    // 步长 0 运行期（txt + .e 两通路输出 6）：默认自测。
    {"step_zero_run", TestGroup::kCodegen, &test_w19_step_zero_run},
    {"w19_float_compare_eps", TestGroup::kCodegen,
     &test_w19_float_compare_eps, true},
};

constexpr TestCase kW20ATests[] = {
    {"arrtext_a", TestGroup::kCodegen, &test_w20a_arrtext_a, true},
    {"arrtext_b", TestGroup::kCodegen, &test_w20a_arrtext_b, true},
    {"synth", TestGroup::kCodegen, &test_w20a_synth, true},
    {"w20a_multi_dim", TestGroup::kCodegen, &test_w20a_multi_dim, true},
    // 2026-12-05：多维平坦下标按总元素数（b[12] 合法、b[13] 越界），
    // 一维 a[9] 仍越界；debug 编译运行，错误非模态。
    {"array_flat_multidim_run", TestGroup::kCodegen,
     &test_array_flat_multidim_run},
};

constexpr TestCase kW20B1Tests[] = {
    {"redef_append", TestGroup::kCodegen, &test_w20b1_redef_append, true},
    {"clear_empty", TestGroup::kCodegen, &test_w20b1_clear_empty, true},
    {"ubound_copy", TestGroup::kCodegen, &test_w20b1_ubound_copy, true},
    {"w20b1_append_realloc", TestGroup::kCodegen,
     &test_w20b1_append_realloc, true},
    {"w20b1_array_element_owner", TestGroup::kCodegen,
     &test_w20b1_array_element_owner, true},
    {"w20b1_array_element_owner_member", TestGroup::kCodegen,
     &test_w20b1_array_element_owner_member, true},
    // B104：成员数组 清除数组 → 有效空块（复制到结构元素后仍可访问）。
    {"w20b1_member_clear_empty_block", TestGroup::kCodegen,
     &test_w20b1_member_clear_empty_block, true},
    // B2：定长文本数组清除/重定义/尾声逐元素释放（ECL 对拍 + 2000 次循环）。
    {"w20b1_fixed_text_array_release", TestGroup::kCodegen,
     &test_w20b1_fixed_text_array_release, true},
};

// W20c1 槽位审计：实现在 test_codegen.cpp（复用其 JIT 执行器）。
Status test_w20c1_struct_slots_layout();
Status test_w20c1_struct_slots_raw();
// 阶段 2（D25）：结构元素成员数组布局（test_codegen.cpp）。
Status test_w20c1_struct_array_layout();
// W20c1 阶段 3：顶层结构变量 4B 指针槽布局（test_codegen.cpp）。
Status test_w20c1_top_struct_slot_layout();
// W20c1 小数型原始字节审计（JIT 执行后检查 .data 字节）。
Status test_w20c1_float32_raw();
// W24：成员命令（销毁/调用反馈事件）接收者 MDATA 编组（test_codegen.cpp）。
Status test_w24_member_commands();
// W25 批次 B：窗口单元 8B 槽 / 单元命令 / 窗口.控件对象赋值（test_codegen.cpp）。
Status test_w25_unit_local_assign();
Status test_w25_window_control_assign();
Status test_w25_event_unit_assign();
// W51：只读属性 10090 / 日期属性 10044 / 取标记组件表达式（test_codegen.cpp）。
Status test_w51_property_readonly();
Status test_w52_date_property_type();
// WINDOW-PROP-RUNTIME：UD 映射/日期身份/字节集字面量/整体字体读/10044。
Status test_wpr_property_ud_type_mapping();
Status test_wpr_date_property_static_identity();
Status test_wpr_byteset_literal_property_write();
Status test_wpr_font_property_read_whole();
Status test_wpr_property_conversion_10044();
Status test_w53_unit_result_expression();
// §5.2/§5.3：组件实参压栈顺序与组件表达式作库命令实参（test_codegen.cpp）。
Status test_w53b_unit_result_arg_push_order();
Status test_w53c_library_component_expr_arg();
Status test_w53d_unit_result_component_return();
// P2/P2b/P2c/P3：窗口.控件对象引用与组件多项选择赋值（test_codegen.cpp）。
Status test_w39_control_member_object_ref();
Status test_w39_control_member_compare_unit();
Status test_w39_component_choose_assign();
Status test_w39_component_assign_all_source_rejected();
// W54：结构/类 `多项选择` 整体赋值（POD/深拷贝/类对象/结构数组元素）。
Status test_w54_struct_choose_pod();
Status test_w54_struct_select_pod();
Status test_w54_struct_choose_deep_copy();
Status test_w54_class_choose_assign();
Status test_w54_struct_array_choose_assign();
// 批 3a：用户方法对象参数（组件成员/控件按值/形参转发）与可空尾部接收者。
Status test_w50_object_param_component_field();
Status test_w50_object_param_control_by_value();
Status test_w50_object_param_forward();
Status test_w50_receiver_optional_tail_args();
// 批 3b：可空对象 ABI / 字节集上下文 / 通用型数组 / 结构返回元素赋值。
Status test_w50b_optional_object_flags();
Status test_w50b_byteset_context_values();
Status test_w50b_generic_array_param();
Status test_w50b_struct_return_element_assign();
// 批 3c：链式成员命令接收者 / 成员数组实参 / 结构返回值成员。
Status test_w50c_member_receiver_call_expr();
Status test_w50c_chain_index_receiver();
Status test_w50c_member_array_argument();
Status test_w50c_struct_return_member();
// B133：链式下标（占位基址）包装的结构返回值取成员。
Status test_b133_chain_index_struct_member();
// R26-C5：数组字面量实参临时槽（形参帧之上 + 调用后门控释放）。
Status test_r26_array_literal_arg_frame();
Status test_r26_array_literal_temp_free();
// R27-C4：COFF temp spill 区（参考/组件/窗口/属性/空槽临时值）。
Status test_r27_coff_ref_temp_spill_frame();
Status test_r27_coff_struct_empty_temp_spill();
// R27-C3：LinkImage/EPK 数组临时槽放置 + 调用后清理。
Status test_r27_linkimage_array_temp_extra();
Status test_r27_epk_array_temp_cleanup();
// R32-C2：EPK 文本数组字面量 inline 块 + owned 文本临时实参调用后释放。
Status test_r32_epk_text_array_literal_arg();
Status test_r32_epk_owned_text_temp_cleanup();
Status test_r38_epk_text_lvalue_direct_slot();
Status test_r38_module_text_slot_private_method();
Status test_r38_external_slot_self_assign_guard();
Status test_r38_epk_text_rvalue_external_slot();
Status test_r39_text_arg_clone_const_variable();
Status test_r39_text_arg_clone_const_array_element();
Status test_r39_text_arg_clone_const_member();
Status test_r39_module_clone_const_assign_keeps_copy();
Status test_r39_coff_text_param_lvalue_slot();
Status test_r39_coff_text_param_temp_slot_free();
Status test_r39_coff_text_param_optional_omitted();
Status test_r39_dll_text_param_pointer_value();
Status test_b131_epk_method_ref_consumer_tag_guard();
Status test_ide_commented_block_no_code();
Status test_w35a_text_compare_owned_operand_only();
Status test_subptr_stdcall_thunk_text_slot_bridge();
Status test_vtable_stdcall_thunk_text_copy();
Status test_vtable_link_image_text_thunk();
// W9：复制 helper NULL 分支（`&方法`/vtable 两路径的栈配对 + 空文本语义）。
Status test_subptr_text_copy_null_branch();
// C98-1：vtable/COM 槽的字节集形参所有权（深拷贝 + 调用后释放副本）。
Status test_vtable_stdcall_thunk_binary_copy();
Status test_vtable_link_image_binary_thunk();
// B99：`参考`/`可空 字节集` vtable 槽按 ECL 调用方 4B 槽地址直通。
Status test_vtable_reference_binary_slot_passthrough();
// 批 98：LinkImage 头 +0x34 模块 ID 种子（0x0C fresh/stale 公式）。
Status test_linkimage_module_flags_formula();
// C96-1：`&方法`/vtable thunk 的每方法“上次返回”槽（文本/字节集）。
Status test_subptr_return_slot();
Status test_linkimage_subptr_return_slot();
// C96-1 缺口：COFF 静态退出清理 + LinkImage DLL detach 清理。
Status test_subptr_return_slot_exit_cleanup();
// B98-3：DLL 文本/字节集返回槽每导出独立（无单一全局）。
Status test_b98_dll_per_export_return_slots();
// C97-2：LinkImage/EPK 无桥接形参的裸 vtable 槽同样走返回槽序列。
Status test_vtable_bare_return_slot();
Status test_r39c_names_only_typeinfos();
Status test_r39c_names_only_keeps_filled_entries();
Status test_r39c_epk_command_table_wraps_get_object_type();
Status test_r39c_epk_load_hook_gate();
// R27-C5：LinkImage/EPK temp spill 区（参考/文本门控/EPK 外部派发）。
Status test_r27_linkimage_ref_temp_spill();
Status test_r27_linkimage_ref_text_temp_gate();
Status test_r27_epk_ref_temp_spill();
// 批 3d：DLL/库命令的 8B 长整数与 16B Variant 值模型。
Status test_w50d_dll_int64_return();
Status test_w50d_dll_int64_argument();
Status test_w50d_to_long_expression();
Status test_w50d_variant_read_property();
// backlog-ecl-repro3 §1：`对象` 局部 4B 槽→8B 块与 Variant 所有权。
Status test_object_local_lifecycle();
Status test_object_global_array_lifecycle();
Status test_variant_temp_transfer();
Status test_variant_global_cleanup();
Status test_variant_array_assign_owned_transfer();
Status test_variant_ref_all_owned_release();
Status test_w50e_dll_nested_struct_wire();
Status test_b98_dll_struct_array_element_arg();
// B144：DLL `对象`/类实参按 ECL 压 4B 块指针。
Status test_b144_dll_object_argument();
Status test_w50e_dll_reference_temporary();
Status test_w50e_struct_reference_argument();
Status test_w50e_optional_struct_empty();
Status test_w50e_dll_struct_array_flatten();
// R13-2c：DLL 文本/字节集元素数组与元素类型不匹配诊断。
Status test_r13_dll_text_array();
Status test_r13_dll_binary_array();
Status test_r13_dll_array_element_mismatch();
// R14-3：DLL 结构/类元素数组写回、类数组 vtable 门槛、文本数组所有权、
// 标量结构文本深拷贝。
Status test_r14_dll_struct_array_writeback();
Status test_r14_dll_class_array_writeback();
Status test_r14_dll_class_array_requires_vtable();
Status test_r15_dll_class_array_link_image_supported();
Status test_r14_dll_text_array_ownership();
Status test_r14_dll_struct_scalar_text_deep_copy();
// R15-1：结构/类元素递归展平与写回、文本数组安全释放、空动态文本数组。
Status test_r15_dll_struct_array_recursive();
Status test_r15_dll_class_array_narrow_wire();
Status test_r15_dll_nested_class_member();
// R21-C1：R21-R4 已取证但未固化的关键点 + A6 惰性开关门禁。
Status test_r21_dll_text_array_empty_nonnull();
Status test_r21_class_narrow_wire_layout();
Status test_r21_lazy_gates_baseline();
Status test_r15_textarr_safe_free();
Status test_r15_textarr_member_safe_free();
Status test_r15_empty_text_array();
Status test_w50e_dll_dangling_struct_type();
Status test_w50e_select_double_stack_balance();
Status test_w50e_optional_struct_select_runtime();
// 批 3f：通用型文本消费点、UD_CUSTOMIZE(1024)、krnln 字体元素布局。
Status test_w50f_all_text_library_argument();
Status test_w50f_all_text_parameter();
Status test_w50f_all_text_property();
Status test_w50f_customize_binary_property();
Status test_w50f_font_element_layout();
Status test_w50f_font_default_initialization();
Status test_w50f_nested_font_property();
Status test_w50f_nested_font_read();
Status test_w50f_font_whole_property();
Status test_w50f_music_binary_owned();
// 批 3g：窗口全局 8B 组件槽、组件引用 8B 相等、Variant 数组生命周期、
// 元素型对象（rocket_support）构造/析构与模块库 dt 映射。
Status test_w50g_window_global_component_layout();
Status test_w50g_component_reference_equality();
Status test_w50g_variant_array_lifecycle();
Status test_w50g_variant_array_runtime();
Status test_w50g_rocket_element_lifecycle();
// B135：LinkImage 下元素型对象的构造/析构/复制走 MCallLibCmd。
Status test_b135_support_element_link_image();
// B134：本库类型下标形参（rocket_support `取属性` 子对象=1）的
// AS_RECEIVE_VAR 运行期 dt 与类型不符拒绝。
Status test_b134_dynamic_own_library_receive_arg();
// B141：0x500 符号名占位变量作为库成员命令接收者（零初始化编组）。
Status test_b141_symbol_named_zero_receiver();
// B142：本库类型下标形参的实参是窗口组件引用（裸 0x16 TAG）时按控件
// 类型码判同库同下标放行；整数实参仍拒绝。
Status test_b142_control_ref_own_library_arg();
// B143：0x500 符号名变量接收者的模块方法调用表达式按占位值发射；
// 无 0x500 符号名的真实未知接收者仍硬错误（负例）。
Status test_b143_symbol_placeholder_module_call();
// 批 9（C9-4）：结构克隆的元素型生命周期对象走库 bit7 复制命令。
Status test_w50h_element_clone_lifecycle();
Status test_n7_support_element_dtor_owns_fields();
// 批 3i：长整数运算符（IDiv/乘法 double 舍入）、Variant 临时值释放、
// 空文本库实参（econst 非 NULL）。
Status test_w50i_long_intdiv_runtime();
Status test_w50i_long_mul_rounding_runtime();
Status test_w50i_variant_temp_release_runtime();
Status test_w50i_empty_text_library_argument();
// 批 3j：TextCode（文本代码行）零发射。
Status test_w50j_text_code_statement();
// 批 1（普通编译剩余降级）：krnln 类自身 #673、库返回类型打包、裸控件
// 接收者类型回退。
Status test_batch1_class_self();
Status test_batch1_class_self_non_class_error();
Status test_batch1_library_return_type_pack();
Status test_batch1_bare_control_receiver();
// 批 A：库元素型返回（eGrid）、窗口对象作通用型参考实参、菜单字段属性、
// DLL 小数型、CallExpr 左值 ECL 10051。
Status test_batchA_egrid_struct_return();
Status test_batchA_window_ref_generic_param();
Status test_ref_window_param_abi();
Status test_select_window_object();
Status test_batchA_menu_field_property();
Status test_batchA_dll_float();
Status test_batchA_call_expr_lvalue_10051();
// 方案 B（reachability-parity-plan.md §3）：不可达 0x0C 导入类方法的
// ECL 10051 不计降级；可达引用/--no-prune/严格模式仍告警或报错。
Status test_batchB_imported_class_10051_unchecked();
Status test_batchB_imported_class_10051_referenced();
// WIN-STRICT：外部数据陈旧不阻断编译（warning + 空实现）。
Status test_win_strict_stale_constant_degrades();
// R23-R1：同一降级扩展到 LinkImage/EPK（无窗口启动包装）。
Status test_r23_link_image_stale_constant_degrades();
Status test_r24_module_unbound_stale_degrades();
// 组件型支持库对象返回值 ABI（EDX:EAX = {obj,unit}）：赋值/实参/库命令
// MDATA/链式接收者明确诊断。
Status test_creta_component_return_assign_jit();
// krnln high=1（窗口/控件）返回值：EDX:EAX = {obj,unit}，与 high>=2 同协议。
Status test_kwinret_window_return_assign_jit();
Status test_kwinret_control_return_assign_jit();
Status test_kwinret_forward_return_jit();
Status test_creta_component_return_argument_jit();
Status test_creta_component_return_library_argument_jit();
Status test_creta_component_return_chain_receiver_error();
// C9-2：组件返回剩余路径（R9-1 ECL OBJ 定标）：参考形参接收调用结果、
// arr[i]=f()、库命令返回组件、`.e` 链式接收者专用诊断。
Status test_cretc_component_ref_param_call_jit();
Status test_cretc_component_ref_param_type_mismatch();
// N6-A：`可空` 组件 `参考` 形参的省略实参 / 调用结果（ECL OBJ 定标）。
Status test_n6a_optional_component_ref_omitted_jit();
Status test_n6a_optional_component_ref_call_result_jit();
Status test_n6a_component_ref_omitted_too_few_arguments();
// 批 100：普通 ALL 省略/显式空实参按 ECL 16B 帧（JIT + 静态字节）。
Status test_b100_ordinary_all_omitted_16b_jit();
// 批 101：普通 ALL present 实参按实参类型压 4B/8B value（+4B flag）。
Status test_b101_all_present_value_jit();
// 批 101e：`参考 通用型 可空` 调用帧（4B 标志 + 4B 地址，省略不报
// 10042）与 `是否为空(通用型)` 的 ECL 10051。
Status test_b101e_ref_all_optional_jit();
Status test_b101e_isempty_all_10051();
Status test_cretc_component_array_element_call_jit();
Status test_cretc_component_array_element_type_mismatch();
Status test_cretc_library_component_return_jit();
Status test_cretc_chain_receiver_e_bind_diagnostic();
// 尾声清理必须整对保存/恢复 EDX:EAX（组件/Long 返回 + 类/结构局部）。
Status test_cretb_component_return_epilogue_cleanup_jit();
Status test_cretb_long_return_epilogue_cleanup_jit();
// 变长内联 `＋` 链含长整数型操作数（ECL x87 double 语义）。
Status test_codegen_long_inline_add();
// B-array-from-struct-member：标量声明成员按运行期数组块赋值/读取。
Status test_b_array_from_struct_member_jit();
// 常量静态块按 TAG 去重；不同 TAG 即使值相同也不合并。
Status test_cretb_const_block_dedup_same_tag();
Status test_cretb_const_block_dedup_distinct_tags();
// txt 资源常量（LitKind::Const + bytes）按字节集发射静态块指针。
Status test_cretb_resource_const_literal_byteset();
// 批 2（普通编译剩余降级 I/M/B2）：DLL 结构子程序指针 4B 展平、
// UD_PIC/UD_ICON 字节集属性、字节集上下文里的 `选择` 操作数。
Status test_batch2_dll_struct_subptr_wire();
Status test_batch2_ud_pic_binary_property();
Status test_batch2_byteset_select_operand();
// `&方法` 必须物化为 ECL stdcall 适配 thunk（`ret N`）；数组/通用型形参
// 帧不同构时保留裸地址 + warning。证据：edge-callback-crash.md §6.1。
Status test_subptr_stdcall_thunk();
// 批 3（普通编译剩余降级 E/R/G）：8B 元素块、库命令 receive-var bit4、
// 非类方法 + 0x19 窗口限定接收者的平坦调用。
Status test_b3_element_8b_struct();
Status test_b3_bit4_receive_var();
Status test_b3_window_receiver_flat_call();
// 批 4（普通编译剩余降级 E 续/D2/P2 调查）：元素块数组元素 4B 槽、
// Module 回绑排除 19B 桩、链式接收者不计入实参数。
Status test_b4_element_array_slot_layout();
Status test_b4_module_rebind_prefers_implementation();
Status test_b4_module_rebind_chain_receiver();

constexpr TestCase kW20C1Tests[] = {
    {"w20c1_struct_slots_layout", TestGroup::kCodegen,
     &test_w20c1_struct_slots_layout},
    {"w20c1_struct_slots_raw", TestGroup::kCodegen,
     &test_w20c1_struct_slots_raw},
    {"w20c1_top_struct_slot_layout", TestGroup::kCodegen,
     &test_w20c1_top_struct_slot_layout},
    {"w20c1_struct_array_layout", TestGroup::kCodegen,
     &test_w20c1_struct_array_layout},
    {"w20c1_struct_array", TestGroup::kCodegen,
     &test_w20c1_struct_array, true},
    {"w20c1_float32_raw", TestGroup::kCodegen,
     &test_w20c1_float32_raw},
    {"w20c1_float32_e2e", TestGroup::kCodegen,
     &test_w20c1_float32_e2e, true},
    {"point", TestGroup::kCodegen, &test_w20c1_point, true},
    {"value_copy", TestGroup::kCodegen, &test_w20c1_value_copy, true},
    {"nested", TestGroup::kCodegen, &test_w20c1_nested, true},
    {"w20c1_struct_return", TestGroup::kCodegen,
     &test_w20c1_struct_return, true},
    {"w20c1_struct_return_param", TestGroup::kCodegen,
     &test_w20c1_struct_return_param, true},
    {"w20c1_struct_ret_class", TestGroup::kCodegen,
     &test_w20c1_struct_ret_class, true},
    {"w20c1_struct_param_class", TestGroup::kCodegen,
     &test_w20c1_struct_param_class, true},
    {"w20c1_struct_field_owner", TestGroup::kCodegen,
     &test_w20c1_struct_field_owner, true},
    {"w20c1_data_address", TestGroup::kCodegen,
     &test_w20c1_data_address, true},
    {"w20c1_nested_slot", TestGroup::kCodegen, &test_w20c1_nested_slot,
     true},
    {"w20c1_top_struct_slot", TestGroup::kCodegen,
     &test_w20c1_top_struct_slot, true},
    {"w20c1_nested_assign", TestGroup::kCodegen, &test_w20c1_nested_assign,
     true},
    {"w20b2_member_array_layout", TestGroup::kCodegen,
     &test_w20b2_layout},
    {"w20b2_member_array_rejections", TestGroup::kCodegen,
     &test_w20b2_rejections},
    {"w20b2_member_array_run", TestGroup::kCodegen,
     &test_w20b2_member_array_run, true},
    {"w20b2_member_array_assign", TestGroup::kCodegen,
     &test_w20b2_member_array_assign, true},
    {"w20b2_member_array_destroy", TestGroup::kCodegen,
     &test_w20b2_member_array_destroy, true},
    {"w20b2_narrow_array_run", TestGroup::kCodegen,
     &test_w20b2_narrow_array_run, true},
    {"w20b2_narrow_array_members", TestGroup::kCodegen,
     &test_w20b2_narrow_array_members, true},
    {"w20b2_member_array_dynamic", TestGroup::kCodegen,
     &test_w20b2_member_array_dynamic, true},
    {"w20b2_member_array_dynamic_self", TestGroup::kCodegen,
     &test_w20b2_member_array_dynamic_self, true},
    {"w39_binary_member_array", TestGroup::kCodegen,
     &test_w39_binary_member_array, true},
};

// ---------- W20c2：类型定义递归、窗口退出析构、动态数组所有权 ----------

// 自引用类元素数组：ECL 1.2.5.7 实测在编译期报
//   自定义类“自环”的私有成员形成数据类型定义递归嵌套。错误(10113)
// 旧 ecxx 会在构造/析构静态展开时无限递归导致编译器崩溃（exit 127）。
Status test_w20c2_self_ref_array() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w20c2_self_ref_array: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "selfref");
    Status status = w20c2a_build_project(
        project, "W20c2 自引用类元素数组", "自环.class.e.txt",
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 自环\n"
        ".程序集变量 子, 自环, , “1”\n"
        ".程序集变量 标记, 整数型\n",
        "    .局部变量 a, 自环\n");
    if (status.ok()) {
        const std::string exe_path =
            common::path_join(directory, "selfref.exe");
        const CliResult result = run_cli({"exe", project, exe_path});
        const std::string all = result.out + result.err;
        if (result.code == 0) {
            status = fail("w20c2_self_ref_array: 应编译失败但 exit=0");
        } else if (all.find("递归嵌套") == std::string::npos ||
                   all.find("10113") == std::string::npos) {
            status = fail(
                "w20c2_self_ref_array: 诊断缺少 10113/递归嵌套: " + all);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 启动窗口进程并把 stdout 重定向到文件。
bool w20c2_start_capture(const std::string& exe_path,
                         const std::string& out_path,
                         PROCESS_INFORMATION& process) {
    auto wide = common::utf8_to_wide(exe_path);
    auto wide_out = common::utf8_to_wide(out_path);
    if (!wide.ok() || !wide_out.ok()) return false;
    SECURITY_ATTRIBUTES attributes{};
    attributes.nLength = sizeof(attributes);
    attributes.bInheritHandle = TRUE;
    HANDLE out_file = CreateFileW(wide_out.value().c_str(), GENERIC_WRITE,
                                  FILE_SHARE_READ, &attributes, CREATE_ALWAYS,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out_file == INVALID_HANDLE_VALUE) return false;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = out_file;
    startup.hStdError = out_file;
    std::wstring command = L"\"";
    command += wide.value();
    command.push_back(L'"');
    process = PROCESS_INFORMATION{};
    const BOOL created =
        CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, 0,
                       nullptr, nullptr, &startup, &process);
    CloseHandle(out_file);
    return created != 0;
}

// W20c2：窗口工程正常退出时析构全局类/类元素数组。ECL 实测 marker 顺序
// 为 构造(数组元素×2 + 全局类)=CCC → 载入窗口返回后的 A → 析构=DDD。
// 旧实现把所有窗口工程的全局析构都跳过，输出只有 CCCA（泄漏且行为不符）。
Status test_w20c2_global_exit_dtor() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w20c2_global_exit_dtor: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "windtor");
    const std::string config =
        "{\n"
        "    \"程序类型\": 0,\n"
        "    \"名称\": \"w20c2_win\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"global exit dtor\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string form =
        "{\n"
        "    \"备注\": \"\",\n"
        "    \"鼠标指针\": \"00000000\",\n"
        "    \"组件类型\": \"窗口\",\n"
        "    \"禁止\": false,\n"
        "    \"属性\": {},\n"
        "    \"高度\": 200,\n"
        "    \"宽度\": 300,\n"
        "    \"左边\": 50,\n"
        "    \"顶边\": 50,\n"
        "    \"名称\": \"窗口1\",\n"
        "    \"标记\": \"\",\n"
        "    \"可视\": true,\n"
        "    \"可获焦点\": false,\n"
        "    \"类名\": \"窗口程序集_窗口1\",\n"
        "    \"菜单\": [],\n"
        "    \"子控件\": []\n"
        "}";
    Status status = w19_write_file(common::path_join(project,
                                                     "配置.config.json"),
                                   config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(project, common::path_join("窗口",
                                                         "窗口1.form.json")),
            form);
    }
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(project,
                              common::path_join("代码", "窗口程序集_窗口1"
                                                        ".form.e.txt")),
            ".版本 2\n.支持库 krnln\n.程序集 窗口程序集_窗口1\n");
    }
    const auto write_class = [&](const char* file, const char* name,
                                 const char* ctor, const char* dtor) {
        return w19_write_file(
            common::path_join(project, common::path_join("代码", file)),
            std::string(".版本 2\n.支持库 krnln\n.程序集 ") + name +
                "\n.程序集变量 n, 整数型\n"
                ".子程序 _初始化, , , 构造\n"
                "    标准输出 (, “" + ctor + "”)\n"
                ".子程序 _销毁, , , 析构\n"
                "    标准输出 (, “" + dtor + "”)\n"
                ".子程序 取_n, 整数型, 公开\n"
                "    返回 (n)\n"
                ".子程序 置_n, , 公开\n"
                ".参数 v, 整数型\n"
                "    n ＝ v\n");
    };
    if (status.ok()) {
        status = write_class("甲.class.e.txt", "甲", "a", "da");
    }
    if (status.ok()) {
        status = write_class("乙.class.e.txt", "乙", "b", "db");
    }
    if (status.ok()) {
        status = write_class("丙.class.e.txt", "丙", "c", "dc");
    }
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(project,
                              common::path_join("代码", "自定义类型.e.txt")),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".数据类型 包\n"
            ".成员 元素, 乙\n"
            ".成员 名, 文本型\n");
    }
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(project,
                              common::path_join("代码", "全局变量.e.txt")),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".全局变量 gt, 包\n"
            ".全局变量 g, 丙\n"
            ".全局变量 arr, 甲, , “2”\n");
    }
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(project,
                              common::path_join("代码",
                                                "程序集1.static.e.txt")),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 程序集1\n"
            ".子程序 _启动子程序, 整数型\n"
            "\n"
            "    gt.元素.置_n (1)\n"
            "    gt.名 ＝ “x”\n"
            "    g.置_n (2)\n"
            "    arr [1].置_n (3)\n"
            "    载入 (窗口1, , 真)\n"
            "    标准输出 (, “A”)\n"
            "    返回 (0)\n");
    }
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const std::string e_path = common::path_join(directory, "windtor.e");
    const std::string exe_path = common::path_join(directory, "windtor.exe");
    const std::string out_path = common::path_join(directory, "stdout.txt");
    // 窗口对象引用需先经 t2e 写入资源段；直接对文本目录跑 exe 不会绑定
    // 窗口对象（BIND_NOT_FOUND），与真实 .e 编译路径不一致。
    const CliResult t2e = run_cli({"t2e", project, e_path});
    if (t2e.code != 0) {
        remove_directory_tree(directory);
        return fail("w20c2_global_exit_dtor: t2e code=" +
                    std::to_string(t2e.code) + " err=" + t2e.err);
    }
    const CliResult build = run_cli({"exe", e_path, exe_path});
    if (build.code != 0 ||
        !exe_build_ok(build.out)) {
        remove_directory_tree(directory);
        return fail("w20c2_global_exit_dtor: exe code=" +
                    std::to_string(build.code) + " out=" + build.out +
                    " err=" + build.err);
    }
    W24ProcessGuard guard;
    if (!w20c2_start_capture(exe_path, out_path, guard.process)) {
        remove_directory_tree(directory);
        return fail("w20c2_global_exit_dtor: CreateProcess failed");
    }
    HWND main = w24_find_main_window(guard.process.dwProcessId, 150, 100);
    if (main == nullptr) {
        remove_directory_tree(directory);
        return fail("w20c2_global_exit_dtor: 未出现可见 WTWindow");
    }
    guard.hwnd = main;
    PostMessageA(main, WM_CLOSE, 0, 0);
    DWORD exit_code = static_cast<DWORD>(-1);
    if (WaitForSingleObject(guard.process.hProcess, 20000) !=
        WAIT_OBJECT_0) {
        remove_directory_tree(directory);
        return fail("w20c2_global_exit_dtor: WM_CLOSE 后未退出");
    }
    GetExitCodeProcess(guard.process.hProcess, &exit_code);
    auto bytes = common::read_all(out_path);
    remove_directory_tree(directory);
    if (!bytes.ok()) return bytes.status();
    const std::string stdout_text(bytes.value().begin(), bytes.value().end());
    if (exit_code != 0) {
        return fail("w20c2_global_exit_dtor: exit=" +
                    std::to_string(exit_code) + " stdout=" + stdout_text);
    }
    // ECL 1.2.5.7 实测（全局 结构/类/类元素数组 混合）：构造 b c a a，
    // 载入窗口返回后 A，退出按声明顺序析构 db dc da da。
    if (stdout_text != "bcaaAdbdcdada") {
        return fail("w20c2_global_exit_dtor: stdout=" + stdout_text +
                    " != bcaaAdbdcdada（构造/退出析构顺序不符 ECL）");
    }
    return {};
}

// W20c2：动态支持库 AS_RECEIVE_VAR_ARRAY。库经 notify 2024 分配新块，
// 旧块不会由库释放（实测 notify 2025 次数为 0）；ecxx 在调用后释放旧块
// 并接管新块。1 万次循环后进程工作集应保持常数（旧实现每次泄漏
// 1 个数组块 + 6 个元素串，2 万次约 +27MB）。
Status test_w20c2_dynamic_array_owner() {
    if (!common::path_exists("D:\\e\\lib\\rocket_support.fne")) return {};
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w20c2_dynamic_array_owner: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "dynarr");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"dynarr\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"dynamic array owner\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\", \"rocket_support\"],\n"
        "    \"模块\": []\n"
        "}";
    Status status = w19_write_file(
        common::path_join(project, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(project,
                              common::path_join("代码",
                                                "main.static.e.txt")),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".支持库 rocket_support\n"
            "\n"
            ".程序集 main, , W20c2 动态数组所有权\n"
            "\n"
            ".子程序 _启动子程序, 整数型, , 本程序在启动后最先执行\n"
            "    .局部变量 arr, 文本型, , “0”\n"
            "    .局部变量 fix, 文本型, , “6”\n"
            "    .局部变量 i, 整数型\n"
            "    .局部变量 n, 整数型\n"
            "    .计次循环首 (10000, i)\n"
            "        火箭_文本_逐字分割 (“abcdef”, arr)\n"
            "    .计次循环尾 ()\n"
            "    n ＝ 取数组成员数 (arr)\n"
            "    标准输出 (, 到文本 (n) ＋ 字符 (10))\n"
            "    清除数组 (arr)\n"
            "    火箭_文本_逐字分割 (“abcdef”, fix)\n"
            "    标准输出 (, 到文本 (取数组成员数 (fix)) ＋ 字符 (10))\n"
            "    返回 (0)\n");
    }
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const std::string exe_path = common::path_join(directory, "dynarr.exe");
    const CliResult build = run_cli({"exe", project, exe_path});
    if (build.code != 0 ||
        !exe_build_ok(build.out)) {
        remove_directory_tree(directory);
        return fail("w20c2_dynamic_array_owner: exe code=" +
                    std::to_string(build.code) + " out=" + build.out +
                    " err=" + build.err);
    }
    int exit_code = -1;
    std::string stdout_text;
    const Status run_status =
        run_executable_capture(exe_path, exit_code, stdout_text);
    remove_directory_tree(directory);
    if (!run_status.ok()) return run_status;
    if (exit_code != 0) {
        return fail("w20c2_dynamic_array_owner: exit=" +
                    std::to_string(exit_code));
    }
    if (stdout_text != "6\r\n6\r\n") {
        return fail("w20c2_dynamic_array_owner: stdout=" +
                    w18_escape(stdout_text) + " != 6\\r\\n6\\r\\n");
    }
    return {};
}

// W20c2 返回值回归：动态库命令同时有返回值（EAX）与 AS_RECEIVE_VAR_ARRAY
// 出参（旧数组块压栈）时，调用后必须先恢复返回值再丢弃旧块指针。
// 复现用户样本：`count ＝ json.取所有属性名 (, names)` 的 count 必须是
// 属性个数（22），而非 names 旧块指针；同时 names 长度正确。
Status test_w20c2_dynamic_array_return_value() {
    if (!common::path_exists("D:\\e\\lib\\rocket_support.fne")) return {};
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w20c2_dynamic_array_return_value: cannot create temp directory");
    }
    const std::string project =
        common::path_join(directory, "dynret");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"dynret\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"dynamic array return value\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\", \"rocket_support\"],\n"
        "    \"模块\": []\n"
        "}";
    Status status = w19_write_file(
        common::path_join(project, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(project,
                              common::path_join("代码",
                                                "main.static.e.txt")),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".支持库 rocket_support\n"
            "\n"
            ".程序集 main, , W20c2 动态数组返回值\n"
            "\n"
            ".子程序 _启动子程序, 整数型, , 本程序在启动后最先执行\n"
            "    .局部变量 json, 火箭_JSON_对象\n"
            "    .局部变量 names, 文本型, , “0”\n"
            "    .局部变量 count, 整数型\n"
            "    .局部变量 i, 整数型\n"
            "    json.创建 ()\n"
            "    .计次循环首 (22, i)\n"
            "        json.置整数 (“k” ＋ 到文本 (i), i)\n"
            "    .计次循环尾 ()\n"
            "    count ＝ json.取所有属性名 (, names)\n"
            "    标准输出 (, 到文本 (count) ＋ 字符 (10))\n"
            "    标准输出 (, 到文本 (取数组成员数 (names)) ＋ 字符 (10))\n"
            "    返回 (0)\n");
    }
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const std::string exe_path = common::path_join(directory, "dynret.exe");
    const CliResult build = run_cli({"exe", project, exe_path});
    if (build.code != 0 || !exe_build_ok(build.out)) {
        remove_directory_tree(directory);
        return fail("w20c2_dynamic_array_return_value: exe code=" +
                    std::to_string(build.code) + " out=" + build.out +
                    " err=" + build.err);
    }
    int exit_code = -1;
    std::string stdout_text;
    const Status run_status =
        run_executable_capture(exe_path, exit_code, stdout_text);
    remove_directory_tree(directory);
    if (!run_status.ok()) return run_status;
    if (exit_code != 0) {
        return fail("w20c2_dynamic_array_return_value: exit=" +
                    std::to_string(exit_code));
    }
    if (stdout_text != "22\r\n22\r\n") {
        return fail("w20c2_dynamic_array_return_value: stdout=" +
                    w18_escape(stdout_text) + " != 22\\r\\n22\\r\\n");
    }
    return {};
}

// W20d+SubPtr：`.e` 段 5 `1E <方法TAG>` / 文本 `&方法`
//   - 运行期值必须是可调用的方法代码地址（ECL 实测：CreateThread 的
//     lpStartAddress 直接收到方法地址，线程体按声明参数执行）；
//   - COFF：program_object 回填 `call $+5; pop eax; mov ecx,delta;
//     add eax,ecx` 的 imm32；LinkImage：DIR32 → @code fixup kind3。
Status test_w20d_subptr() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w20d_subptr: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "subptr");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w20d_subptr\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"SubPtr 方法地址\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string dll =
        ".版本 2\n"
        "\n"
        ".DLL命令 CreateThread_, 整数型, \"kernel32\", \"CreateThread\"\n"
        ".参数 lpThreadAttributes, 整数型\n"
        ".参数 dwStackSize, 整数型\n"
        ".参数 lpStartAddress, 子程序指针\n"
        ".参数 lpParameter, 整数型\n"
        ".参数 dwCreationFlags, 整数型\n"
        ".参数 lpThreadId, 整数型, 参考\n"
        "\n"
        ".DLL命令 WaitForSingleObject_, 整数型, \"kernel32\", "
        "\"WaitForSingleObject\"\n"
        ".参数 hHandle, 整数型\n"
        ".参数 dwMilliseconds, 整数型\n";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main, , SubPtr 探针\n"
        "\n"
        ".子程序 线程体, 整数型\n"
        ".参数 参数, 整数型\n"
        "    标准输出 (, \"THREAD,\" ＋ 到文本 (参数) ＋ 字符 (10))\n"
        "    返回 (0)\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        "    .局部变量 h, 整数型\n"
        "    .局部变量 tid, 整数型\n"
        "    h ＝ CreateThread_ (0, 0, &线程体, 7, 0, tid)\n"
        "    WaitForSingleObject_ (h, 2000)\n"
        "    标准输出 (, \"MAIN\" ＋ 字符 (10))\n"
        "    返回 (0)\n";
    Status status =
        w19_write_file(common::path_join(project, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(common::path_join(project, "DLL.e.txt"), dll);
    }
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(project, "代码"),
                              "main.static.e.txt"),
            code);
    }
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const std::string exe_path =
        common::path_join(directory, "w20d_subptr.exe");
    const CliResult build = run_cli({"exe", project, exe_path});
    if (build.code != 0 ||
        !exe_build_ok(build.out)) {
        remove_directory_tree(directory);
        return fail("w20d_subptr: exe code=" + std::to_string(build.code) +
                    " out=" + build.out + " err=" + build.err);
    }
    // 控制台工程不得出现 SubPtr 降级（事件兜底只在窗口工程）。
    if (build.err.find("literal SubPtr") != std::string::npos) {
        remove_directory_tree(directory);
        return fail("w20d_subptr: codegen 仍拒绝 SubPtr: " + build.err);
    }
    // LinkImage：SubPtr 必须是 @code kind3 fixup（code 基址修正）。
    // 同形无 SubPtr 工程基线为 kind3=1（模板启动桩）；本工程应多 1 条。
    const std::string image_path =
        common::path_join(directory, "w20d_subptr.img");
    const CliResult image =
        run_cli({"link-image", "--dump", project, image_path});
    const std::size_t kind3_pos = image.out.find("kind3=");
    int kind3 = 0;
    if (kind3_pos != std::string::npos) {
        for (std::size_t i = kind3_pos + 6;
             i < image.out.size() && image.out[i] >= '0' &&
             image.out[i] <= '9';
             ++i) {
            kind3 = kind3 * 10 + (image.out[i] - '0');
        }
    }
    if (image.code != 0 || kind3 < 2) {
        remove_directory_tree(directory);
        return fail("w20d_subptr: LinkImage SubPtr fixup kind3=" +
                    std::to_string(kind3) + "（应 >=2：基线 1 + SubPtr 1）"
                    " out=" + image.out + " err=" + image.err);
    }
    int exit_code = -1;
    std::string stdout_bytes;
    status = run_executable_capture(exe_path, exit_code, stdout_bytes);
    remove_directory_tree(directory);
    if (!status.ok()) return status;
    if (exit_code != 0) {
        return fail("w20d_subptr: exe exit code " +
                    std::to_string(exit_code));
    }
    const std::string expected = "THREAD,7\r\nMAIN\r\n";
    if (stdout_bytes != expected) {
        return fail("w20d_subptr: stdout " + w18_escape(stdout_bytes) +
                    " != " + w18_escape(expected));
    }
    ++g_w20d_stats.outputs;
    return {};
}

// C33-1：多维 `删除成员`（ECL 唯一参照）。fixture：
// tests/fixtures/r33-member-arrays/{mdel2,extra,loop,bounds} 文本工程 +
// golden/*.run.out（ECL 1.2.5.7 产物实测 stdout，CRLF 原样）：
//   mdel2  2D/3D/成员结构数组、截断、运行期位置 0、省略个数；
//   extra  小数（8B）、文本所有权、结构/类元素 4B 指针浅转移；
//   loop   200 次 2×3→删除→加入成员/重定义→释放（整数/文本/字节集/结构/类）；
//   bounds 位置/个数越界返回 0 且不改数组、1 元素数组。
Status test_r33_member_array_multi_remove() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机缺少 krnln.fne：跳过
    }
    const std::string root = w16_repo_root();
    if (root.empty()) return {};
    const std::string fixture = common::path_join(
        root, common::path_join("tests", common::path_join(
                  "fixtures", "r33-member-arrays")));
    if (!common::path_exists(fixture)) {
        return fail(
            "r33_member_array_multi_remove: 缺少 fixture "
            "tests/fixtures/r33-member-arrays");
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail(
            "r33_member_array_multi_remove: cannot create temp directory");
    }
    Status status;
    const char* const names[] = {"mdel2", "extra", "loop", "bounds"};
    for (const char* name : names) {
        const std::string project = common::path_join(fixture, name);
        const std::string golden = common::path_join(
            common::path_join(fixture, "golden"),
            std::string(name) + ".run.out");
        if (!common::path_exists(project) ||
            !common::path_exists(golden)) {
            status = fail(std::string("r33_member_array_multi_remove: 缺少 "
                                      "fixture ") + name);
            break;
        }
        const std::string exe_path =
            common::path_join(directory, std::string(name) + ".exe");
        const CliResult built = run_cli({"exe", project, exe_path});
        if (built.code != 0 ||
            !exe_build_ok(built.out)) {
            status = fail(std::string("r33_member_array_multi_remove[") +
                          name + "]: exe exit=" +
                          std::to_string(built.code) + " out=" + built.out +
                          " err=" + built.err);
            break;
        }
        int exit_code = -1;
        std::string output;
        status = run_executable_capture(exe_path, exit_code, output);
        if (!status.ok()) break;
        if (exit_code != 0) {
            status = fail(std::string("r33_member_array_multi_remove[") +
                          name + "]: run exit=" +
                          std::to_string(exit_code) + " stdout=" +
                          w18_escape(output));
            break;
        }
        auto golden_bytes = common::read_all(golden);
        if (!golden_bytes.ok()) {
            status = golden_bytes.status();
            break;
        }
        const std::string expected(golden_bytes.value().begin(),
                                   golden_bytes.value().end());
        if (output != expected) {
            status = fail(std::string("r33_member_array_multi_remove[") +
                          name + "]: stdout=" + w18_escape(output) +
                          "（期望 " + w18_escape(expected) + "）");
            break;
        }
    }
    remove_directory_tree(directory);
    return status;
}

// C33-1 负例：常量位置 0 → ECL 10089（编译期拒绝，codegen-only）。
Status test_r33_remove_member_pos_zero_10089() {
    const std::string root = w16_repo_root();
    if (root.empty()) return {};
    const std::string project = common::path_join(
        root, common::path_join(
                  "tests", common::path_join(
                               "fixtures", common::path_join(
                                               "r33-member-arrays",
                                               "mdelpos0"))));
    if (!common::path_exists(project)) {
        return fail(
            "r33_remove_member_pos_zero_10089: 缺少 fixture mdelpos0");
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r33_remove_member_pos_zero_10089: cannot create temp "
                    "directory");
    }
    const std::string exe_path = common::path_join(directory, "pos0.exe");
    const CliResult built = run_cli({"exe", project, exe_path});
    remove_directory_tree(directory);
    if (built.code == 0) {
        return fail("r33_remove_member_pos_zero_10089: 常量位置 0 未被拒绝");
    }
    if (built.out.find("10089") == std::string::npos &&
        built.err.find("10089") == std::string::npos) {
        return fail("r33_remove_member_pos_zero_10089: 诊断不是 10089: " +
                    built.out + built.err);
    }
    return {};
}

// C34-1：`取对象类型` 数据型属性项 flags + 模块私有 0x05 全局。
// fixture：tests/fixtures/r34-get-object-type（文本源 + ECL .e/OBJ 黄金）。
//   p1-normal  变体型/对象（无属性类型回归）
//   p2-props   eDB 数据库连接/记录集（属性项 flags 进入 typeinfos_extra）
//   consd      直接模块导入 + 私有 `变体型 gv`，静态编译运行输出 `变体型`×2
// ECL 运行 stdout 存于 golden/*.run.out（CRLF 原样）。
Status test_r34_get_object_type_e2e() {
    if (!libmeta::load_library("krnln").ok()) return {};  // 本机缺 krnln：跳过
    const std::string root = w16_repo_root();
    if (root.empty()) return {};
    const std::string fixture = common::path_join(
        root, common::path_join(
                  "tests", common::path_join(
                               "fixtures", "r34-get-object-type")));
    if (!common::path_exists(fixture)) {
        return fail("r34_get_object_type: 缺少 fixture r34-get-object-type");
    }
    const std::string golden = common::path_join(fixture, "golden");
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r34_get_object_type: cannot create temp directory");
    }
    Status status;
    const auto run_case = [&](const std::string& name,
                              bool static_mode) -> Status {
        const std::string e_path = common::path_join(fixture, name + ".e");
        const std::string exe_path =
            common::path_join(directory, name + ".exe");
        const std::string golden_path =
            common::path_join(golden, name + ".run.out");
        if (!common::path_exists(e_path) ||
            !common::path_exists(golden_path)) {
            return fail("r34_get_object_type: 缺少 fixture " + name);
        }
        std::vector<std::string> args = {"exe"};
        if (static_mode) args.push_back("--static");
        args.push_back(e_path);
        args.push_back(exe_path);
        const CliResult built = run_cli(args);
        if (built.code != 0 ||
            !exe_build_ok(built.out)) {
            return fail("r34_get_object_type[" + name + "]: exe exit=" +
                        std::to_string(built.code) + " out=" + built.out +
                        " err=" + built.err);
        }
        if (name == "consd" && built.out.find("globals=1/1") ==
                                    std::string::npos) {
            return fail("r34_get_object_type[consd]: 模块私有全局未保留: " +
                        built.out);
        }
        int exit_code = -1;
        std::string output;
        Status run = run_executable_capture(exe_path, exit_code, output);
        if (!run.ok()) return run;
        if (exit_code != 0) {
            return fail("r34_get_object_type[" + name + "]: run exit=" +
                        std::to_string(exit_code) + " stdout=" +
                        w18_escape(output));
        }
        auto expected_bytes = common::read_all(golden_path);
        if (!expected_bytes.ok()) return expected_bytes.status();
        const std::string expected(expected_bytes.value().begin(),
                                   expected_bytes.value().end());
        if (output != expected) {
            return fail("r34_get_object_type[" + name +
                        "]: stdout=" + w18_escape(output) + "（期望 " +
                        w18_escape(expected) + "）");
        }
        return {};
    };
    // p1：普通编译，无属性类型回归。
    status = run_case("p1-normal", false);
    // p2：eDB 类型；有静态库时按 ECL 静态口径，否则默认动态。
    if (status.ok() && libmeta::load_library("eDB").ok()) {
        const bool p2_static =
            common::path_exists("D:\\e\\static_lib\\eDB_static.lib");
        status = run_case("p2-props", p2_static);
    }
    // consd：直接模块导入 + 私有变体型全局，--static。
    if (status.ok()) status = run_case("consd", true);
    remove_directory_tree(directory);
    return status;
}

constexpr TestCase kW20DTests[] = {
    {"add", TestGroup::kCodegen, &test_w20d_add, true},
    {"factorial", TestGroup::kCodegen, &test_w20d_factorial, true},
    {"chain_double", TestGroup::kCodegen, &test_w20d_chain_double, true},
    {"w20d_empty_counter", TestGroup::kCodegen, &test_w20d_empty_counter,
     true},
    {"w20d_array_literal_arg", TestGroup::kCodegen,
     &test_w20d_array_literal_arg, true},
    // 数组字面量 `#常量` 元素按常量声明类型参与检查；数值/日期可转换，
    // 文本/逻辑与数值互不转换（ECL 10044）。
    {"array_element_type_compat", TestGroup::kCodegen,
     &test_codegen_array_element_type_compat},
    {"w20d_subptr", TestGroup::kCodegen, &test_w20d_subptr, true},
    {"w39_insert_member", TestGroup::kCodegen,
     &test_w39_insert_member_run, true},
    {"w39_insert_member_bounds", TestGroup::kCodegen,
     &test_w39_insert_member_bounds, true},
    {"w39_insert_member_struct", TestGroup::kCodegen,
     &test_w39_insert_member_struct, true},
    {"w39_insert_member_class", TestGroup::kCodegen,
     &test_w39_insert_member_class},
    {"w50j_append_text_array_literal", TestGroup::kCodegen,
     &test_w50j_append_text_array_literal},
    {"w50j_remove_member_struct", TestGroup::kCodegen,
     &test_w50j_remove_member_struct},
    {"w50j_member_array_assign_sources", TestGroup::kCodegen,
     &test_w50j_member_array_assign_sources},
    {"w50j_array_variable_call_return", TestGroup::kCodegen,
     &test_w50j_array_variable_call_return},
    // C33-1：多维 `删除成员` ECL 对拍（fixtures/r33-member-arrays）。
    {"r33_remove_member_pos_zero_10089", TestGroup::kCodegen,
     &test_r33_remove_member_pos_zero_10089},
    {"r33_member_array_multi_remove", TestGroup::kCodegen,
     &test_r33_member_array_multi_remove, true},
    // C34-1：`取对象类型` 属性项 flags + 模块私有 0x05 全局（链接/运行）。
    {"r34_get_object_type_e2e", TestGroup::kCodegen,
     &test_r34_get_object_type_e2e, true},
    {"w50j_find_file_runtime", TestGroup::kCodegen,
     &test_w50j_find_file_runtime},
    {"w50j_find_file_pattern_owner", TestGroup::kCodegen,
     &test_w50j_find_file_pattern_owner},
    {"w39_insert_member_value", TestGroup::kCodegen,
     &test_w39_insert_member_value},
    {"w39_inline_machine_code", TestGroup::kCodegen,
     &test_w39_inline_machine_code, true},
    // W51：窗口/控件属性诊断与组件返回值表达式。
    {"w51_property_readonly", TestGroup::kCodegen,
     &test_w51_property_readonly},
    {"w52_date_property_type", TestGroup::kCodegen,
     &test_w52_date_property_type},
    // WINDOW-PROP-RUNTIME：UD→类型映射、日期静态身份、字节集字面量属性写、
    // 整体读字体、10044 文案（控件单元接收者，无数据槽基址）。
    {"wpr_property_ud_type_mapping", TestGroup::kCodegen,
     &test_wpr_property_ud_type_mapping},
    {"wpr_date_property_static_identity", TestGroup::kCodegen,
     &test_wpr_date_property_static_identity},
    {"wpr_byteset_literal_property_write", TestGroup::kCodegen,
     &test_wpr_byteset_literal_property_write},
    {"wpr_font_property_read_whole", TestGroup::kCodegen,
     &test_wpr_font_property_read_whole},
    {"wpr_property_conversion_10044", TestGroup::kCodegen,
     &test_wpr_property_conversion_10044},
    {"w53_unit_result_expression", TestGroup::kCodegen,
     &test_w53_unit_result_expression},
    {"w53b_unit_result_arg_push_order", TestGroup::kCodegen,
     &test_w53b_unit_result_arg_push_order},
    {"w53c_library_component_expr_arg", TestGroup::kCodegen,
     &test_w53c_library_component_expr_arg},
    // C22-4：组件型方法返回窗口单元命令（COFF/LinkImage 双通道 + 负例）。
    {"w53d_unit_result_component_return", TestGroup::kCodegen,
     &test_w53d_unit_result_component_return},
    {"w39_control_member_object_ref", TestGroup::kCodegen,
     &test_w39_control_member_object_ref},
    {"w39_control_member_compare_unit", TestGroup::kCodegen,
     &test_w39_control_member_compare_unit},
    {"w39_component_choose_assign", TestGroup::kCodegen,
     &test_w39_component_choose_assign},
    {"w39_component_assign_all_source_rejected", TestGroup::kCodegen,
     &test_w39_component_assign_all_source_rejected},
    // W54：结构/类 `多项选择` 整体赋值（JIT 运行）。
    {"w54_struct_choose_pod", TestGroup::kCodegen,
     &test_w54_struct_choose_pod},
    {"w54_struct_select_pod", TestGroup::kCodegen,
     &test_w54_struct_select_pod},
    {"w54_struct_choose_deep_copy", TestGroup::kCodegen,
     &test_w54_struct_choose_deep_copy},
    {"w54_class_choose_assign", TestGroup::kCodegen,
     &test_w54_class_choose_assign},
    {"w54_struct_array_choose_assign", TestGroup::kCodegen,
     &test_w54_struct_array_choose_assign},
};

constexpr TestCase kW20C2ATests[] = {
    {"counter", TestGroup::kCodegen, &test_w20c2a_counter, true},
    {"params", TestGroup::kCodegen, &test_w20c2a_params, true},
    {"destroy_order", TestGroup::kCodegen, &test_w20c2a_destroy_order, true},
    {"w20c2_class_return", TestGroup::kCodegen,
     &test_w20c2_class_return, true},
    {"w20c2_class_param", TestGroup::kCodegen,
     &test_w20c2_class_param, true},
    {"w20c2_class_field_owner", TestGroup::kCodegen,
     &test_w20c2_class_field_owner, true},
    {"w20c2_class_field_ctor", TestGroup::kCodegen,
     &test_w20c2_class_field_ctor, true},
    {"w24a2_global_class", TestGroup::kCodegen,
     &test_w24a2_global_class, true},
    {"w20c2_class_array_members", TestGroup::kCodegen,
     &test_w20c2_class_array_members, true},
    {"w20c2_class_array_struct_dynamic", TestGroup::kCodegen,
     &test_w20c2_class_array_struct_dynamic, true},
    {"w20c2_class_array_prune", TestGroup::kCodegen,
     &test_w20c2_class_array_prune, true},
    {"w20c2_class_array_assign", TestGroup::kCodegen,
     &test_w20c2_class_array_assign, true},
    {"r13_class_assign_slot", TestGroup::kCodegen,
     &test_r13_class_assign_slot, true},
    {"r13_class_assign_indirect", TestGroup::kCodegen,
     &test_r13_class_assign_indirect, true},
    {"r13_class_member_loop", TestGroup::kCodegen,
     &test_r13_class_member_loop, true},
    {"w20c2_self_ref_array", TestGroup::kCodegen,
     &test_w20c2_self_ref_array, true},
    {"w20c2_global_exit_dtor", TestGroup::kCodegen,
     &test_w20c2_global_exit_dtor, true},
    {"w20c2_dynamic_array_owner", TestGroup::kCodegen,
     &test_w20c2_dynamic_array_owner, true},
    {"w20c2_dynamic_array_return_value", TestGroup::kCodegen,
     &test_w20c2_dynamic_array_return_value, true},
};

constexpr TestCase kW20C2BTests[] = {
    {"override", TestGroup::kCodegen, &test_w20c2b_override, true},
    {"virtual", TestGroup::kCodegen, &test_w20c2b_virtual_dispatch, true},
    {"ctor_dtor", TestGroup::kCodegen, &test_w20c2b_ctor_dtor, true},
};

constexpr TestCase kW20C3ATests[] = {
    {"static_local", TestGroup::kCodegen, &test_w20c3a_static_local, true},
    {"ref_swap", TestGroup::kCodegen, &test_w20c3a_ref_swap, true},
    {"ref_more", TestGroup::kCodegen, &test_w20c3a_ref_more, true},
    {"w20c3_static_struct", TestGroup::kCodegen,
     &test_w20c3_static_struct, true},
    // 2026-12-19：静态定长结构数组（D25）默认 codegen + full-only runtime。
    {"static_struct_array_codegen", TestGroup::kCodegen,
     &test_w20c3_static_struct_array_codegen},
    {"static_struct_array_text", TestGroup::kCodegen,
     &test_w20c3_static_struct_array_text, true},
    {"w20c3_static_struct_array_scalar", TestGroup::kCodegen,
     &test_w20c3_static_struct_array_scalar, true},
    {"w39_class_static_local", TestGroup::kCodegen,
     &test_w39_class_static_local, true},
};

constexpr TestCase kW20C3BTests[] = {
    {"array_readonly", TestGroup::kCodegen, &test_w20c3b_array_readonly, true},
    {"array_mutate", TestGroup::kCodegen, &test_w20c3b_array_mutate, true},
    {"global_arrays", TestGroup::kCodegen, &test_w20c3b_global_arrays, true},
    {"w20c3b_struct_array_param", TestGroup::kCodegen,
     &test_w20c3b_struct_array_param, true},
    {"w20c3b_class_array_param", TestGroup::kCodegen,
     &test_w20c3b_class_array_param, true},
};

// G2c：旧 VC6 静态库（client 的 14 个扩展库）在 VC2010 link.exe 上
// 首次链接会因缺 VC6 CRT 符号失败。ecxx 必须在同一 VC2010 链接器上用
// VC6 CRT 库重试成功，不得回退到 VC6linker\Bin\link.exe。
Status test_g2c_vc6_shim() {
    const std::string desktop = w9_desktop_root();
    if (desktop.empty()) return {};
    const std::string sample = common::path_join(
        common::path_join(desktop, "test3"),
        "客户端自用版本 - 关检融合版_.e");
    if (!common::path_exists(sample)) return {};
    // 前置条件：旧库与 VC6 CRT 库目录都在本机。
    if (!common::path_exists("D:\\e\\static_lib\\const_static.lib") ||
        !common::path_exists("D:\\e\\static_lib\\eAPI_static.lib") ||
        !common::path_exists("D:\\e\\linker\\VC6linker\\Lib\\libcpmt.lib")) {
        return {};
    }

    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("g2c_vc6_shim: 无法创建临时目录");
    const std::string exe_path = common::path_join(directory, "client.exe");
    const CliResult result = run_cli({"exe", sample, exe_path});
    const bool exists = common::path_exists(exe_path);
    remove_directory_tree(directory);

    if (result.code != 0 || !exists) {
        return fail("g2c_vc6_shim: exe 失败 code=" +
                    std::to_string(result.code) + " out=" + result.out +
                    " err=" + result.err);
    }
    if (!exe_build_ok(result.out)) {
        return fail("g2c_vc6_shim: 链接未成功: " + result.out);
    }
    // 兼容重试本身会带 -LIBPATH:...\VC6linker\Lib，只禁止 VC6 链接器本体。
    if (result.out.find("linker=vc6") != std::string::npos ||
        result.out.find("VC6linker\\Bin\\link.exe") != std::string::npos) {
        return fail("g2c_vc6_shim: 仍回退 VC6 链接器");
    }
    if (result.out.find("VC2010linker") == std::string::npos) {
        return fail("g2c_vc6_shim: 未使用 VC2010 链接器: " + result.out);
    }
    if (result.out.find("-NODEFAULTLIB:libc.lib") == std::string::npos) {
        return fail("g2c_vc6_shim: 未走 VC6 CRT 兼容重试: " + result.out);
    }
    return {};
}

// G2c：client 按名填充模块声明桩（2338 个；另有 11 个私有类方法走桩 TAG
// 别名）后，旧 VC6 静态库的 C++ CRT 与历史改名命令符号必须由通用链接逻辑
// 补齐：
//   - VC6 CRT 兼容重试显式追加 libcpmt.lib（std::_Xran/_Addstd/ios Init）；
//   - G3-D 起 GetHexText/GetOctText/TimeChg/ReleaseFounddHandle 等历史改名
//     由 `static_symbol_for` 直接映射到静态库真实符号
//     （_krnln_fnHex/_krnln_fnOct/_krnln_fnTimeAdd/_krnln_fnReleaseFoundHandle），
//     首次链接即可解析，**不再**触发 notify 14 的 jmp thunk 兜底。
// 本用例验证 link_exit=0 / unresolved=0，且不再回退到别名 thunk，并确认
// 产物可启动且关闭后退出码为 0。真正 12 子窗口的启动链仍受 codegen 缺口
// 影响（见 docs/backlog），这里不做强制断言，避免把已知 codegen 缺口算成
// 链接失败。
Status test_g2c_client_fill_link() {
    const std::string sample =
        test3_client_sample_path();
    if (!common::path_exists(sample)) return {};  // 本机无外部样本：跳过
    if (!common::path_exists("D:\\e\\static_lib\\e2ee_static.lib") ||
        !common::path_exists("D:\\e\\linker\\VC6linker\\Lib\\libcpmt.lib")) {
        return {};
    }
    struct ScopedEnv {
        const char* name;
        std::string saved;
        ScopedEnv(const char* key, const char* value) : name(key) {
            const char* old = std::getenv(key);
            if (old != nullptr) saved = old;
            _putenv((std::string(key) + "=" + value).c_str());
        }
        ~ScopedEnv() {
            _putenv((std::string(name) + "=" + saved).c_str());
        }
    };
    ScopedEnv fill("ECXX_MODULE_FILL", "1");
    ScopedEnv fill_foreign("ECXX_MODULE_FILL_FOREIGN", "1");
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("g2c_client_fill_link: 无法创建临时目录");
    }
    const std::string exe_path =
        common::path_join(directory, "g2c_client_fill_link.exe");
    const CliResult build = run_cli({"exe", sample, exe_path});
    Status status;
    if (build.code != 0 ||
        !exe_build_ok(build.out)) {
        status = fail("g2c_client_fill_link: exe 失败 code=" +
                      std::to_string(build.code) + " out=" + build.out +
                      " err=" + build.err);
    } else if (build.out.find("static_alias=1") != std::string::npos ||
               build.out.find("static_aliases=") != std::string::npos) {
        // G3-D：这些历史改名命令已直接映射到静态库真实符号，首次链接
        // 就应解析成功；再次出现 thunk 说明映射退化或新增了需要别名的
        // 命令，需要人工确认。
        status = fail("g2c_client_fill_link: 仍回退到静态命令别名 thunk: " +
                      build.out);
    } else if (build.err.find("填充了 2338 个") == std::string::npos) {
        // 批 3h 方法级 TAG 别名（方案 C）：11 个被消费者声明桩使用的私有
        // 类方法改为“克隆实现 + 桩 TAG 别名”，实现由私有类克隆 TAG 承载，
        // 不再计入“按名填充”（2349 → 2338）。`ECXX_MODULE_METHOD_ALIAS=0`
        // 回到旧就地填充时仍为 2349。别名不是删掉实现：下方同时断言
        // methods=4719 且 alias_failed=0（克隆失败会回退填充并计数）。
        status = fail("g2c_client_fill_link: 填充数量不是 2338: " +
                      build.err);
    } else if (build.err.find("0 个克隆失败已回退填充") ==
               std::string::npos) {
        status = fail("g2c_client_fill_link: 私有类方法别名存在克隆失败回退: " +
                      build.err);
    } else if (build.out.find("methods=4719/") == std::string::npos) {
        status = fail("g2c_client_fill_link: 别名方法未进入产物 methods=4719: " +
                      build.out);
    } else if (!common::path_exists(exe_path)) {
        status = fail("g2c_client_fill_link: 产物不存在");
    }
    if (status.ok()) {
        // 产物可启动：要么出现 WTWindow（初始化窗口），要么配置对话框被
        // 自动关闭后进程以 0 退出。两者都证明静态链接后的映像可运行。
        W24ProcessGuard guard;
        if (!w24_start_process(exe_path, guard.process)) {
            status = fail("g2c_client_fill_link: CreateProcess failed");
        } else {
            const DWORD pid = guard.process.dwProcessId;
            HWND first_window = nullptr;
            bool exited = false;
            DWORD exit_code = static_cast<DWORD>(-1);
            for (int attempt = 0; attempt < 100 && !exited; ++attempt) {
                W24a2DialogSearch dialogs;
                dialogs.pid = pid;
                EnumWindows(&w24a2_enum_dialog_proc,
                            reinterpret_cast<LPARAM>(&dialogs));
                W24a2WindowList list;
                list.pid = pid;
                EnumWindows(&w24a2_enum_windows_proc,
                            reinterpret_cast<LPARAM>(&list));
                if (first_window == nullptr && !list.windows.empty()) {
                    first_window = list.windows.front();
                }
                if (WaitForSingleObject(guard.process.hProcess, 100) ==
                    WAIT_OBJECT_0) {
                    exited = true;
                    GetExitCodeProcess(guard.process.hProcess, &exit_code);
                    break;
                }
                if (first_window != nullptr) break;
            }
            guard.hwnd = first_window;
            if (!exited && first_window != nullptr) {
                PostMessageA(first_window, WM_CLOSE, 0, 0);
                if (WaitForSingleObject(guard.process.hProcess, 5000) ==
                    WAIT_OBJECT_0) {
                    exited = true;
                    GetExitCodeProcess(guard.process.hProcess, &exit_code);
                }
            }
            if (!exited) {
                status = fail("g2c_client_fill_link: 产物未退出");
            } else if (exit_code != 0) {
                status = fail("g2c_client_fill_link: exit=" +
                              std::to_string(exit_code));
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// G3-D：krnln 历史改名命令直接映射到静态库真实符号（默认 COFF 路径），
// 不再依赖“首次链接失败 → notify 14 别名 jmp thunk”的兜底：
//   取十六进制文本(GetHexText) → _krnln_fnHex
//   取八进制文本(GetOctText)   → _krnln_fnOct
//   增减时间(TimeChg)          → _krnln_fnTimeAdd
// 静态库中不存在 _krnln_fnGetHexText/_krnln_fnTimeChg：若映射退化，首次
// 链接必然失败并打印 `static_aliases=_krnln_fnGetHexText`。运行结果与 ECL
// 黄金样本对拍为 `FF|10|5`（255→FF、8→10、03:04:05+2h→小时 5）。
Status test_g2c_krnln_static_alias_direct() {
    auto info = libmeta::load_library("krnln");
    if (!info.ok()) {
        return fail("g2c_krnln_static_alias_direct: 读取 krnln 元数据失败: " +
                    info.status().to_string());
    }
    struct Case {
        std::uint32_t index;
        const char* symbol;
    };
    const Case cases[] = {
        {117, "_krnln_fnHex"},
        {118, "_krnln_fnOct"},
        {119, "_krnln_fnTimeAdd"},
    };
    for (const Case& entry : cases) {
        const auto symbol =
            codegen::krnln_static_command_symbol(*info.value(), entry.index);
        if (!symbol.ok() || symbol.value() != entry.symbol) {
            return fail(
                "g2c_krnln_static_alias_direct: 命令 " +
                std::to_string(entry.index) + " 未直接映射到 " +
                entry.symbol +
                (symbol.ok() ? "（实际 " + symbol.value() + "）"
                             : "（" + symbol.status().to_string() + "）"));
        }
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("g2c_krnln_static_alias_direct: 无法创建临时目录");
    }
    const std::string project = common::path_join(directory, "aliasprobe");
    const std::string config =
        "{\n"
        "    \"程序类型\": 0,\n"
        "    \"名称\": \"aliasprobe\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    const std::string source =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    标准输出 (1, 取十六进制文本 (255) ＋ “|” ＋ 取八进制文本 (8) "
        "＋ “|” ＋ 到文本 (取时间部分 (增减时间 (到时间 (“2026-01-02 "
        "03:04:05”), 6, 2), 6)))\n"
        "    返回 (0)\n";
    const std::string exe_path = common::path_join(directory, "aliasprobe.exe");
    Status status;
    do {
        if (auto written = w19_write_file(
                common::path_join(project, "配置.config.json"), config);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(common::path_join(project, "代码"),
                                  "程序集1.static.e.txt"),
                source);
            !written.ok()) {
            status = written;
            break;
        }
        const CliResult build = run_cli({"exe", project, exe_path});
        if (build.code != 0 ||
            !exe_build_ok(build.out)) {
            status = fail(
                "g2c_krnln_static_alias_direct: exe 失败 code=" +
                std::to_string(build.code) + " out=" + build.out +
                " err=" + build.err);
            break;
        }
        if (build.out.find("static_alias=1") != std::string::npos ||
            build.out.find("_krnln_fnGetHexText") != std::string::npos ||
            build.out.find("_krnln_fnTimeChg") != std::string::npos) {
            status = fail(
                "g2c_krnln_static_alias_direct: 仍回退到旧符号/别名 thunk: " +
                build.out);
            break;
        }
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        if (exit_code != 0 || output != "FF|10|5") {
            status = fail(
                "g2c_krnln_static_alias_direct: run exit=" +
                std::to_string(exit_code) + " out=" + w18_escape(output));
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// W6b 批次 1：client 按名填充后的 codegen 诊断回归。
//   - 模块类私有成员在 clone_arena 前重映射：不得再有 0x15 空间
//     unknown variable tag（复用消费者类 + 模块平坦程序集成员）；
//   - 悬空 TAG 合并出的空实现 stub 参数全部可空：实参较少的调用点不得
//     再以 too few arguments 把整个调用方法降级；
//   - 剩余 unknown variable tag 诊断必须带具体 TAG（可定位）。
Status test_w6b_fill_diagnostics() {
    const std::string sample =
        test3_client_sample_path();
    if (!common::path_exists(sample)) return {};  // 本机无外部样本：跳过
    if (!common::path_exists("D:\\e\\static_lib\\e2ee_static.lib") ||
        !common::path_exists("D:\\e\\linker\\VC6linker\\Lib\\libcpmt.lib")) {
        return {};
    }
    struct ScopedEnv {
        const char* name;
        std::string saved;
        ScopedEnv(const char* key, const char* value) : name(key) {
            const char* old = std::getenv(key);
            if (old != nullptr) saved = old;
            _putenv((std::string(key) + "=" + value).c_str());
        }
        ~ScopedEnv() {
            _putenv((std::string(name) + "=" + saved).c_str());
        }
    };
    ScopedEnv fill("ECXX_MODULE_FILL", "1");
    ScopedEnv fill_foreign("ECXX_MODULE_FILL_FOREIGN", "1");
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w6b_fill_diagnostics: 无法创建临时目录");
    }
    const std::string exe_path =
        common::path_join(directory, "w6b_fill_diagnostics.exe");
    const CliResult build = run_cli({"exe", sample, exe_path});
    Status status;
    if (build.code != 0 ||
        !exe_build_ok(build.out)) {
        status = fail("w6b_fill_diagnostics: exe 失败 code=" +
                      std::to_string(build.code) + " out=" + build.out +
                      " err=" + build.err);
    } else if (build.err.find("填充了 2338 个") == std::string::npos) {
        // 批 3h 方法级 TAG 别名（方案 C）：11 个被消费者声明桩使用的私有
        // 类方法改为“克隆实现 + 桩 TAG 别名”，不计入“按名填充”
        // （2349 → 2338）；`ECXX_MODULE_METHOD_ALIAS=0` 时仍为 2349。
        status = fail("w6b_fill_diagnostics: 填充数量不是 2338: " + build.err);
    } else if (build.err.find("unknown variable tag 0x15") !=
               std::string::npos) {
        // 0x15 = 类/程序集成员 TAG：说明成员 old→new 映射仍缺失。
        status = fail(
            "w6b_fill_diagnostics: 仍存在未重映射的成员 TAG: " + build.err);
    } else if (build.err.find("too few arguments for method \"__ecmod") !=
               std::string::npos) {
        // 悬空 TAG 的合成 stub 参数必须可空，否则调用点被整方法降级。
        status = fail(
            "w6b_fill_diagnostics: 合成 stub 参数仍不可空: " + build.err);
    } else if (build.err.find("unknown variable tag") != std::string::npos &&
               build.err.find("unknown variable tag 0x") == std::string::npos) {
        status = fail("w6b_fill_diagnostics: 诊断缺少具体 TAG: " + build.err);
    } else if (!common::path_exists(exe_path)) {
        status = fail("w6b_fill_diagnostics: 产物不存在");
    }
    if (status.ok()) {
        W24ProcessGuard guard;
        if (!w24_start_process(exe_path, guard.process)) {
            status = fail("w6b_fill_diagnostics: CreateProcess failed");
        } else {
            const DWORD pid = guard.process.dwProcessId;
            HWND first_window = nullptr;
            bool exited = false;
            DWORD exit_code = static_cast<DWORD>(-1);
            for (int attempt = 0; attempt < 100 && !exited; ++attempt) {
                W24a2DialogSearch dialogs;
                dialogs.pid = pid;
                EnumWindows(&w24a2_enum_dialog_proc,
                            reinterpret_cast<LPARAM>(&dialogs));
                W24a2WindowList list;
                list.pid = pid;
                EnumWindows(&w24a2_enum_windows_proc,
                            reinterpret_cast<LPARAM>(&list));
                if (first_window == nullptr && !list.windows.empty()) {
                    first_window = list.windows.front();
                }
                if (WaitForSingleObject(guard.process.hProcess, 100) ==
                    WAIT_OBJECT_0) {
                    exited = true;
                    GetExitCodeProcess(guard.process.hProcess, &exit_code);
                    break;
                }
                if (first_window != nullptr) break;
            }
            guard.hwnd = first_window;
            if (!exited && first_window != nullptr) {
                PostMessageA(first_window, WM_CLOSE, 0, 0);
                if (WaitForSingleObject(guard.process.hProcess, 5000) ==
                    WAIT_OBJECT_0) {
                    exited = true;
                    GetExitCodeProcess(guard.process.hProcess, &exit_code);
                }
            }
            if (!exited) {
                status = fail("w6b_fill_diagnostics: 产物未退出");
            } else if (exit_code != 0) {
                status = fail("w6b_fill_diagnostics: exit=" +
                              std::to_string(exit_code));
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// W6b 批次 2：IDE 0x0C 消费者的模块 UI 方法不填充。
// ECL 消费者不内联模块窗口（窗口程序集方法、引用 0x52 窗口对象 TAG 的
// 方法都不属于消费者窗口表）。填充路径必须跳过这些模块 UI 方法，保留
// 消费者声明桩，并汇总单条“模块UI方法未内联”告警；不得再逐方法降级报
// unknown variable tag。
Status test_w6b_module_ui_skip() {
    const std::string sample =
        test3_client_sample_path();
    if (!common::path_exists(sample)) return {};  // 本机无外部样本：跳过
    if (!common::path_exists("D:\\e\\static_lib\\e2ee_static.lib") ||
        !common::path_exists("D:\\e\\linker\\VC6linker\\Lib\\libcpmt.lib")) {
        return {};
    }
    struct ScopedEnv {
        const char* name;
        std::string saved;
        ScopedEnv(const char* key, const char* value) : name(key) {
            const char* old = std::getenv(key);
            if (old != nullptr) saved = old;
            _putenv((std::string(key) + "=" + value).c_str());
        }
        ~ScopedEnv() {
            _putenv((std::string(name) + "=" + saved).c_str());
        }
    };
    ScopedEnv fill("ECXX_MODULE_FILL", "1");
    ScopedEnv fill_foreign("ECXX_MODULE_FILL_FOREIGN", "1");
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w6b_module_ui_skip: 无法创建临时目录");
    }
    const std::string exe_path =
        common::path_join(directory, "w6b_module_ui_skip.exe");
    const CliResult build = run_cli({"exe", sample, exe_path});
    Status status;
    if (build.code != 0 ||
        !exe_build_ok(build.out)) {
        status = fail("w6b_module_ui_skip: exe 失败 code=" +
                      std::to_string(build.code) + " out=" + build.out +
                      " err=" + build.err);
    } else if (build.err.find("unknown variable tag") != std::string::npos) {
        // 0x52 窗口对象 TAG 必须先按模块 UI 方法跳过，不能进入 codegen。
        status = fail("w6b_module_ui_skip: 仍有 unknown variable tag: " +
                      build.err);
    } else if (build.err.find("模块UI方法未内联：") == std::string::npos ||
               build.err.find("个方法（") == std::string::npos) {
        status = fail("w6b_module_ui_skip: 缺少模块 UI 汇总诊断: " +
                      build.err);
    } else if (build.err.find("填充了 2338 个") == std::string::npos) {
        // 批 3h 方法级 TAG 别名（方案 C）：11 个私有类方法改为“克隆实现 +
        // 桩 TAG 别名”，不计入“按名填充”（2349 → 2338）；
        // `ECXX_MODULE_METHOD_ALIAS=0` 时仍为 2349。
        status =
            fail("w6b_module_ui_skip: 填充数量不是 2338: " + build.err);
    } else if (!common::path_exists(exe_path)) {
        status = fail("w6b_module_ui_skip: 产物不存在");
    }
    remove_directory_tree(directory);
    return status;
}

// W39（§4）：`ecxx epk` 生成声明 .ec 时，公开导出名与工程支持库命令同名
// 必须告警（ECL 消费者裸调用优先解析为库命令：成员命令报 10029）。
Status test_w39_epk_export_name_warning() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("w39_export_name: 无法创建临时目录");
    const auto cleanup = [&]() { remove_directory_tree(directory); };
    const std::string config =
        "{\n"
        "  \"程序类型\": 1000,\n"
        "  \"名称\": \"w39epk\",\n"
        "  \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "  \"支持库\": [\"krnln\"],\n"
        "  \"模块\": []\n"
        "}\n";
    const std::string code_conflict =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 取窗口句柄, 整数型, 公开\n"
        "    返回 (12345)\n";
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", config},
        {"代码/程序集1.static.e.txt", code_conflict},
    };
    if (auto status = w13b_write_project(directory, files); !status.ok()) {
        cleanup();
        return status;
    }
    const std::string epk = common::path_join(directory, "conflict.epk");
    auto conflict = run_cli({"epk", directory, epk});
    if (conflict.code != 0 || !common::path_exists(epk)) {
        cleanup();
        return fail("w39_export_name: epk 打包失败 code=" +
                    std::to_string(conflict.code) + " err=" + conflict.err);
    }
    if (conflict.err.find("EPK 导出名“取窗口句柄”") == std::string::npos ||
        conflict.err.find("同名") == std::string::npos ||
        conflict.err.find("10029") == std::string::npos) {
        cleanup();
        return fail("w39_export_name: 缺少导出名冲突告警: " + conflict.err);
    }

    // 正例：改名后不产生该告警，且仍可打包。
    const std::string renamed_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 我的取句柄, 整数型, 公开\n"
        "    返回 (12345)\n";
    const std::vector<std::pair<std::string, std::string>> renamed_files = {
        {"配置.config.json", config},
        {"代码/程序集1.static.e.txt", renamed_code},
    };
    if (auto status = w13b_write_project(directory, renamed_files);
        !status.ok()) {
        cleanup();
        return status;
    }
    const std::string renamed_epk =
        common::path_join(directory, "renamed.epk");
    auto renamed = run_cli({"epk", directory, renamed_epk});
    if (renamed.code != 0 || !common::path_exists(renamed_epk)) {
        cleanup();
        return fail("w39_export_name: 正例打包失败 code=" +
                    std::to_string(renamed.code) + " err=" + renamed.err);
    }
    if (renamed.err.find("EPK 导出名") != std::string::npos) {
        cleanup();
        return fail("w39_export_name: 正例误报告警: " + renamed.err);
    }
    cleanup();
    return {};
}

// 前置声明：W31b 用例定义在注册段之前（沿用 W20C4 执行循环）。
Status w31b_target_profile();

constexpr TestCase kW20C4Tests[] = {
    {"w22c_component_field", TestGroup::kCodegen,
     &w22c_component_field_e2e, true},
    {"w22_component_field_layout_krnln", TestGroup::kCodegen,
     &w22_component_field_layout_krnln_e2e, true},
    {"literal_length", TestGroup::kCodegen, &test_w20c4_literal_length, true},
    {"to_text", TestGroup::kCodegen, &test_w20c4_to_text, true},
    // B1：`字节集到文本` 非 ASCII 按 ECL 681 UTF8→GBK 语义（默认快速自测）。
    {"to_text_encoding", TestGroup::kCodegen,
     &test_w20c4_to_text_encoding},
    // C23-5：混合 Float/Long `选择`/`多项选择` 静态 Double dt 与截断。
    {"c23_select_mixed_float_long_values", TestGroup::kCodegen,
     &test_c23_select_mixed_float_long_values},
    {"copy_index", TestGroup::kCodegen, &test_w20c4_copy_index, true},
    {"w20c4_bin_owner_assign", TestGroup::kCodegen,
     &test_w20c4_bin_owner_assign, true},
    {"w20c4_bin_owner_alias", TestGroup::kCodegen,
     &test_w20c4_bin_owner_alias, true},
    // WIN-STRICT：窗口启动方法/事件方法 codegen 缺口 → 硬错误、不出 exe
    // （旧实现降级为空桩并 exit 0）。
    {"w24a2_start_hard_error", TestGroup::kCodegen,
     &test_w24a2_start_hard_error, true},
    {"win_strict_event_hard_error", TestGroup::kCodegen,
     &test_win_strict_event_hard_error, true},
    // W24a2：client 启动方法真实执行（非启动窗口载入降级 + 主窗口运行）。
    {"w24a2_client_children", TestGroup::kCodegen,
     &test_w24a2_client_children, true},
    // R15-11：无显式 `_启动子程序` 的窗口工程关闭后必须 exit 0。
    {"r15_window_close_exit0", TestGroup::kCodegen,
     &test_r15_window_close_exit0, false},
    // R15-12：合成启动仍执行全局类/数组构造（窗口创建前）与析构（关闭后）。
    {"r15_synthetic_startup_globals", TestGroup::kCodegen,
     &test_r15_synthetic_startup_globals, false},
    // R17-5a：--independent / --debug-build 窗口工程同步 WM_CLOSE 后 exit 0。
    {"r15_window_close_exit0_independent", TestGroup::kCodegen,
     &test_r15_window_close_exit0_independent, false},
    {"r15_window_close_exit0_debug", TestGroup::kCodegen,
     &test_r15_window_close_exit0_debug, false},
    {"r15_window_globals_debug_close", TestGroup::kCodegen,
     &test_r15_window_globals_debug_close, false},
    // 2026-12-02：窗口工程 --debug-build 强制 console 子系统、窗口照常
    // 创建/关闭、`输出调试文本` 经 DBWIN 可见；发布版仍 subsystem=2 且无
    // DBWIN 桩（full-only：4 次链接/运行）。
    {"debug_window_console_e2e", TestGroup::kCodegen,
     &test_debug_window_console_e2e, true},
    // R17-5a：程序类型 0 无窗口工程 → PE Subsystem=2；信息框按钮关闭 exit 0。
    {"r15_message_box_close", TestGroup::kCodegen,
     &test_r15_message_box_close, false},
    // W24a2：0x0C 全模块导入 / 声明桩填充 / 启动链无 unknown variable tag。
    {"w24a2_client_chain", TestGroup::kCodegen, &test_w24a2_client_chain,
     true},
    // W23：多窗口 eform —— 载入目标全部嵌入，运行期逐窗口创建/关闭。
    {"w23_multi_window_single_load", TestGroup::kCodegen,
     &test_w23_multi_window_single_load, true},
    {"w23_multi_window_two_loads", TestGroup::kCodegen,
     &test_w23_multi_window_two_loads, true},
    // W24 P4/P5：菜单事件运行期派发；控件属性初值/typeinfos 对齐。
    {"w24_menu_event", TestGroup::kCodegen, &test_w24_menu_event, true},
    {"w24_menu_tree", TestGroup::kCodegen, &test_w24_menu_tree, true},
    // W24：菜单热键真实按键触发；编辑框/组合框通知事件派发（ECL 对照）。
    {"w24_hotkey", TestGroup::kCodegen, &test_w24_hotkey, true},
    {"w24_control_events", TestGroup::kCodegen, &test_w24_control_events,
     true},
    {"w24_control_props", TestGroup::kCodegen, &test_w24_control_props, true},
    // W24：成员命令（category=-1）接收者 MDATA 通用编组（快速，不运行）。
    {"w24_member_commands", TestGroup::kCodegen, &test_w24_member_commands},
    // W25 批次 B：窗口单元 8B 槽 / 单元命令返回值 / 窗口.控件对象赋值。
    {"w25_unit_local_assign", TestGroup::kCodegen,
     &test_w25_unit_local_assign},
    {"w25_window_control_assign", TestGroup::kCodegen,
     &test_w25_window_control_assign},
    {"w25_event_unit_assign", TestGroup::kCodegen,
     &test_w25_event_unit_assign},
    // B130：平铺程序集方法按控件 TAG 反查所属窗口（属性访问）。
    {"b130_flat_assembly_control_property", TestGroup::kCodegen,
     &test_b130_flat_assembly_control_property},
    // 批 3a：对象实参 8B 编组（类组件成员/控件按值/形参转发）与可空尾部
    // 接收者提升（默认快速自测，不运行外部进程）。
    {"w50_object_param_component_field", TestGroup::kCodegen,
     &test_w50_object_param_component_field},
    {"w50_object_param_control_by_value", TestGroup::kCodegen,
     &test_w50_object_param_control_by_value},
    {"w50_object_param_forward", TestGroup::kCodegen,
     &test_w50_object_param_forward},
    {"w50_receiver_optional_tail_args", TestGroup::kCodegen,
     &test_w50_receiver_optional_tail_args},
    // 批 3b：可空结构/窗口形参 ABI、字节集上下文（选择/数组字面量/DLL）、
    // 通用型元素数组参数、结构返回值的数组元素赋值（默认快速自测）。
    {"w50b_optional_object_flags", TestGroup::kCodegen,
     &test_w50b_optional_object_flags},
    {"w50b_byteset_context_values", TestGroup::kCodegen,
     &test_w50b_byteset_context_values},
    {"w50b_generic_array_param", TestGroup::kCodegen,
     &test_w50b_generic_array_param},
    {"w50b_struct_return_element_assign", TestGroup::kCodegen,
     &test_w50b_struct_return_element_assign},
    // 批 3c：成员命令接收者（链式调用/ChainIndex 包装）、成员数组作为
    // 数组实参、结构返回值直接取成员（默认快速自测，不运行外部进程）。
    {"w50c_member_receiver_call_expr", TestGroup::kCodegen,
     &test_w50c_member_receiver_call_expr},
    {"w50c_chain_index_receiver", TestGroup::kCodegen,
     &test_w50c_chain_index_receiver},
    {"w50c_member_array_argument", TestGroup::kCodegen,
     &test_w50c_member_array_argument},
    {"w50c_struct_return_member", TestGroup::kCodegen,
     &test_w50c_struct_return_member},
    {"b133_chain_index_struct_member", TestGroup::kCodegen,
     &test_b133_chain_index_struct_member},
    // R26-C5：数组字面量实参临时槽（标记级：默认快速自测）。
    {"r26_array_literal_temp_free", TestGroup::kCodegen,
     &test_r26_array_literal_temp_free},
    {"r26_array_literal_arg_frame", TestGroup::kCodegen,
     &test_r26_array_literal_arg_frame, true},
    // R27-C4：COFF temp spill 区（临时槽静态偏移 + 帧清理标记）。
    {"r27_coff_ref_temp_spill_frame", TestGroup::kCodegen,
     &test_r27_coff_ref_temp_spill_frame},
    {"r27_coff_struct_empty_temp_spill", TestGroup::kCodegen,
     &test_r27_coff_struct_empty_temp_spill},
    // R27-C3：LinkImage/EPK 数组临时槽静态放置 + 调用后清理。
    {"r27_linkimage_array_temp_extra", TestGroup::kCodegen,
     &test_r27_linkimage_array_temp_extra},
    {"r27_epk_array_temp_cleanup", TestGroup::kCodegen,
     &test_r27_epk_array_temp_cleanup},
    // R32-C2：EPK 文本数组字面量（external inline 块）与 owned 文本释放。
    {"r32_epk_text_array_literal_arg", TestGroup::kCodegen,
     &test_r32_epk_text_array_literal_arg},
    {"r32_epk_owned_text_temp_cleanup", TestGroup::kCodegen,
     &test_r32_epk_owned_text_temp_cleanup},
    // C38-1：EPK/模块文本形参左值直传槽 + 外部槽写旧值释放（4b/4c）。
    {"r38_epk_text_lvalue_direct_slot", TestGroup::kCodegen,
     &test_r38_epk_text_lvalue_direct_slot},
    {"r38_module_text_slot_private_method", TestGroup::kCodegen,
     &test_r38_module_text_slot_private_method},
    {"r38_external_slot_self_assign_guard", TestGroup::kCodegen,
     &test_r38_external_slot_self_assign_guard},
    {"r38_epk_text_rvalue_external_slot", TestGroup::kCodegen,
     &test_r38_epk_text_rvalue_external_slot},
    // C39-1：文本实参位置的 662 透明解包（模块赋值 662 仍深拷贝）。
    {"r39_text_arg_clone_const_variable", TestGroup::kCodegen,
     &test_r39_text_arg_clone_const_variable},
    {"r39_text_arg_clone_const_array_element", TestGroup::kCodegen,
     &test_r39_text_arg_clone_const_array_element},
    {"r39_text_arg_clone_const_member", TestGroup::kCodegen,
     &test_r39_text_arg_clone_const_member},
    {"r39_module_clone_const_assign_keeps_copy", TestGroup::kCodegen,
     &test_r39_module_clone_const_assign_keeps_copy},
    // C39-2：普通 COFF 文本形参槽 ABI + `&方法` thunk 文本桥接 + DLL 不变。
    {"r39_coff_text_param_lvalue_slot", TestGroup::kCodegen,
     &test_r39_coff_text_param_lvalue_slot},
    {"r39_coff_text_param_temp_slot_free", TestGroup::kCodegen,
     &test_r39_coff_text_param_temp_slot_free},
    {"r39_coff_text_param_optional_omitted", TestGroup::kCodegen,
     &test_r39_coff_text_param_optional_omitted},
    {"r39_dll_text_param_pointer_value", TestGroup::kCodegen,
     &test_r39_dll_text_param_pointer_value},
    // B131：Method 引用不得被同数值 module_tag 的 EPK 派发键劫持。
    {"b131_epk_method_ref_consumer_tag_guard", TestGroup::kCodegen,
     &test_b131_epk_method_ref_consumer_tag_guard},
    // IDE 注释块（0x200000）不生成代码：被注释的循环不能变成死循环。
    {"ide_commented_block_no_code", TestGroup::kCodegen,
     &test_ide_commented_block_no_code},
    // W35a：文本比较只释放 owned 临时串，借用/常量操作数绝不 MFree。
    {"w35a_text_compare_owned_operand_only", TestGroup::kCodegen,
     &test_w35a_text_compare_owned_operand_only},
    {"subptr_stdcall_thunk_text_slot_bridge", TestGroup::kCodegen,
     &test_subptr_stdcall_thunk_text_slot_bridge},
    // C92-0：vtable/COM stdcall thunk 的文本形参复制/槽释放（同 C91-1）。
    {"vtable_stdcall_thunk_text_copy", TestGroup::kCodegen,
     &test_vtable_stdcall_thunk_text_copy},
    // C93-1：LinkImage/EPK vtable 槽对文本形参改用适配 thunk。
    {"vtable_link_image_text_thunk", TestGroup::kCodegen,
     &test_vtable_link_image_text_thunk},
    // W9：复制 helper NULL 分支栈配对（外部 NULL 文本 → 空串；ESP 平衡）。
    {"subptr_text_copy_null_branch", TestGroup::kCodegen,
     &test_subptr_text_copy_null_branch},
    // C98-1：vtable/COM 槽的字节集形参深拷贝 + 调用后释放自有副本。
    {"vtable_stdcall_thunk_binary_copy", TestGroup::kCodegen,
     &test_vtable_stdcall_thunk_binary_copy},
    {"vtable_link_image_binary_thunk", TestGroup::kCodegen,
     &test_vtable_link_image_binary_thunk},
    // B99：`参考`/`可空 字节集` vtable 槽地址直通（ECL 黄金 ABI）。
    {"vtable_reference_binary_slot_passthrough", TestGroup::kCodegen,
     &test_vtable_reference_binary_slot_passthrough},
    // 批 98：+0x34 = head0 + 2*Σ(space.count+1)（全部 fresh）；陈旧不变。
    {"linkimage_module_flags_formula", TestGroup::kCodegen,
     &test_linkimage_module_flags_formula},
    // C96-1：每方法“上次返回”槽（文本/字节集）与 LinkImage var/清理。
    {"subptr_return_slot", TestGroup::kCodegen, &test_subptr_return_slot},
    {"linkimage_subptr_return_slot", TestGroup::kCodegen,
     &test_linkimage_subptr_return_slot},
    // C96-1 缺口：COFF 静态退出清理与 LinkImage DLL detach 清理。
    {"subptr_return_slot_exit_cleanup", TestGroup::kCodegen,
     &test_subptr_return_slot_exit_cleanup},
    // B98-3：DLL 文本/字节集返回槽每导出独立（thunk 槽地址互异）。
    {"b98_dll_per_export_return_slots", TestGroup::kCodegen,
     &test_b98_dll_per_export_return_slots},
    // C97-2：LinkImage/EPK 裸 vtable 槽的返回槽序列（文本释放旧值/字节集 +8）。
    {"vtable_bare_return_slot", TestGroup::kCodegen,
     &test_vtable_bare_return_slot},
    // C39-3：EPK 消费者跨包类型注册（仅名字 typeinfos + GetObjectType 包装）。
    {"r39c_names_only_typeinfos", TestGroup::kCodegen,
     &test_r39c_names_only_typeinfos},
    {"r39c_names_only_keeps_filled_entries", TestGroup::kCodegen,
     &test_r39c_names_only_keeps_filled_entries},
    {"r39c_epk_command_table_wraps_get_object_type", TestGroup::kCodegen,
     &test_r39c_epk_command_table_wraps_get_object_type},
    {"r39c_epk_load_hook_gate", TestGroup::kCodegen,
     &test_r39c_epk_load_hook_gate},
    // R27-C5：LinkImage/EPK temp spill 区（静态偏移 + 文本比较门控）。
    {"r27_linkimage_ref_temp_spill", TestGroup::kCodegen,
     &test_r27_linkimage_ref_temp_spill},
    {"r27_linkimage_ref_text_temp_gate", TestGroup::kCodegen,
     &test_r27_linkimage_ref_text_temp_gate},
    {"r27_epk_ref_temp_spill", TestGroup::kCodegen,
     &test_r27_epk_ref_temp_spill},
    // b104：省略/显式空值可空数组实参传 econst 空数组块（非 NULL）。
    {"b104_epk_omitted_array_empty_block", TestGroup::kCodegen,
     &test_b104_epk_omitted_array_empty_block},
    // 批 3d：DLL 长整数返回/参数、到长整数表达式、读属性(Variant) 链。
    {"w50d_dll_int64_return", TestGroup::kCodegen,
     &test_w50d_dll_int64_return},
    {"w50d_dll_int64_argument", TestGroup::kCodegen,
     &test_w50d_dll_int64_argument},
    {"w50d_to_long_expression", TestGroup::kCodegen,
     &test_w50d_to_long_expression},
    {"w50d_variant_read_property", TestGroup::kCodegen,
     &test_w50d_variant_read_property},
    // backlog-ecl-repro3 §1：对象局部/全局/数组 8B 块生命周期、
    // Variant 临时转移与全局/静态退出清理。
    {"object_local_lifecycle", TestGroup::kCodegen,
     &test_object_local_lifecycle},
    {"object_global_array_lifecycle", TestGroup::kCodegen,
     &test_object_global_array_lifecycle},
    {"variant_temp_transfer", TestGroup::kCodegen,
     &test_variant_temp_transfer},
    {"variant_global_cleanup", TestGroup::kCodegen,
     &test_variant_global_cleanup},
    {"variant_array_assign_owned_transfer", TestGroup::kCodegen,
     &test_variant_array_assign_owned_transfer},
    {"variant_ref_all_owned_release", TestGroup::kCodegen,
     &test_variant_ref_all_owned_release},
    // 批 3e：DLL 嵌套结构 wire、非左值参考临时槽、结构参考实参、
    // 可空结构空值、DLL 结构元素数组展平、悬空声明类型按实参布局。
    {"w50e_dll_nested_struct_wire", TestGroup::kCodegen,
     &test_w50e_dll_nested_struct_wire},
    // B98：DLL 结构体实参 `arr[i]`（元素块指针，ECL 对拍）。
    {"b98_dll_struct_array_element_arg", TestGroup::kCodegen,
     &test_b98_dll_struct_array_element_arg},
    // B144：DLL `对象`/类实参（4B 对象块指针，ECL 对拍）。
    {"b144_dll_object_argument", TestGroup::kCodegen,
     &test_b144_dll_object_argument},
    {"w50e_dll_reference_temporary", TestGroup::kCodegen,
     &test_w50e_dll_reference_temporary},
    {"w50e_struct_reference_argument", TestGroup::kCodegen,
     &test_w50e_struct_reference_argument},
    {"w50e_optional_struct_empty", TestGroup::kCodegen,
     &test_w50e_optional_struct_empty},
    {"w50e_dll_struct_array_flatten", TestGroup::kCodegen,
     &test_w50e_dll_struct_array_flatten},
    // R13-2c：文本数组零分配直传、字节集数组临时指针数组、元素不匹配。
    {"r13_dll_text_array", TestGroup::kCodegen,
     &test_r13_dll_text_array},
    {"r13_dll_binary_array", TestGroup::kCodegen,
     &test_r13_dll_binary_array},
    {"r13_dll_array_element_mismatch", TestGroup::kCodegen,
     &test_r13_dll_array_element_mismatch},
    // R14-3：结构/类元素数组调用后写回 + 文本数组所有权。
    {"r14_dll_struct_array_writeback", TestGroup::kCodegen,
     &test_r14_dll_struct_array_writeback},
    {"r14_dll_class_array_writeback", TestGroup::kCodegen,
     &test_r14_dll_class_array_writeback},
    {"r14_dll_class_array_requires_vtable", TestGroup::kCodegen,
     &test_r14_dll_class_array_requires_vtable},
    // B16-2：LinkImage/EPK 类元素数组传 DLL 已取证，与 COFF 共用写回路径。
    {"r15_dll_class_array_link_image", TestGroup::kCodegen,
     &test_r15_dll_class_array_link_image_supported},
    {"r14_dll_text_array_ownership", TestGroup::kCodegen,
     &test_r14_dll_text_array_ownership},
    {"r14_dll_struct_scalar_text_deep_copy", TestGroup::kCodegen,
     &test_r14_dll_struct_scalar_text_deep_copy},
    // R15-1：递归结构/类展平、文本数组 safe free、空动态文本数组。
    {"r15_dll_struct_array_recursive", TestGroup::kCodegen,
     &test_r15_dll_struct_array_recursive},
    {"r15_dll_class_array_narrow_wire", TestGroup::kCodegen,
     &test_r15_dll_class_array_narrow_wire},
    {"r15_dll_nested_class_member", TestGroup::kCodegen,
     &test_r15_dll_nested_class_member},
    {"r15_textarr_safe_free", TestGroup::kCodegen,
     &test_r15_textarr_safe_free},
    {"r15_textarr_member_safe_free", TestGroup::kCodegen,
     &test_r15_textarr_member_safe_free},
    {"r15_empty_text_array", TestGroup::kCodegen,
     &test_r15_empty_text_array},
    // R21-C1：R21-R4 取证固化（空文本数组 nonnull 线格式、类窄成员 15B）
    // 与 A6 惰性导入开关/closure-guard 门禁。
    {"r21_dll_text_array_empty_nonnull", TestGroup::kCodegen,
     &test_r21_dll_text_array_empty_nonnull},
    {"r21_class_narrow_wire_layout", TestGroup::kCodegen,
     &test_r21_class_narrow_wire_layout},
    {"r21_lazy_gates_baseline", TestGroup::kCodegen,
     &test_r21_lazy_gates_baseline},
    {"w50e_dll_dangling_struct_type", TestGroup::kCodegen,
     &test_w50e_dll_dangling_struct_type},
    // 批 3e 收尾：选择双精度分支 20B 栈帧（JIT 运行）+ 可空结构
    // 是否为空/选择运行期。
    {"w50e_select_double_stack_balance", TestGroup::kCodegen,
     &test_w50e_select_double_stack_balance},
    {"w50e_optional_struct_select_runtime", TestGroup::kCodegen,
     &test_w50e_optional_struct_select_runtime},
    // 批 3f：通用型 0x80000000 → 文本实参/文本属性/文本形参；
    // UD_CUSTOMIZE(1024) 字节集块；krnln 字体 7×4B 与嵌套属性读写。
    {"w50f_all_text_library_argument", TestGroup::kCodegen,
     &test_w50f_all_text_library_argument},
    {"w50f_all_text_parameter", TestGroup::kCodegen,
     &test_w50f_all_text_parameter},
    {"w50f_all_text_property", TestGroup::kCodegen,
     &test_w50f_all_text_property},
    {"w50f_customize_binary_property", TestGroup::kCodegen,
     &test_w50f_customize_binary_property},
    {"w50f_font_element_layout", TestGroup::kCodegen,
     &test_w50f_font_element_layout},
    {"w50f_font_default_initialization", TestGroup::kCodegen,
     &test_w50f_font_default_initialization},
    {"w50f_nested_font_property", TestGroup::kCodegen,
     &test_w50f_nested_font_property},
    {"w50f_nested_font_read", TestGroup::kCodegen,
     &test_w50f_nested_font_read},
    {"w50f_font_whole_property", TestGroup::kCodegen,
     &test_w50f_font_whole_property},
    {"w50f_music_binary_owned", TestGroup::kCodegen,
     &test_w50f_music_binary_owned},
    // 批 3g：窗口全局 8B、组件引用相等、Variant 数组生命周期、元素对象
    // 构造/析构与模块库 dt 映射。
    {"w50g_window_global_component_layout", TestGroup::kCodegen,
     &test_w50g_window_global_component_layout},
    {"w50g_component_reference_equality", TestGroup::kCodegen,
     &test_w50g_component_reference_equality},
    {"w50g_variant_array_lifecycle", TestGroup::kCodegen,
     &test_w50g_variant_array_lifecycle},
    {"w50g_variant_array_runtime", TestGroup::kCodegen,
     &test_w50g_variant_array_runtime},
    {"w50g_rocket_element_lifecycle", TestGroup::kCodegen,
     &test_w50g_rocket_element_lifecycle},
    // B135：独立/动态 exe 的元素对象 help 调用走 MCallLibCmd，不发
    // COFF _ecxx_dyn_call。
    {"b135_support_element_link_image", TestGroup::kCodegen,
     &test_b135_support_element_link_image},
    // B134：本库类型下标形参的 AS_RECEIVE_VAR 编组与类型检查。
    {"b134_dynamic_own_library_receive_arg", TestGroup::kCodegen,
     &test_b134_dynamic_own_library_receive_arg},
    // B141：0x500 符号名变量的库成员命令接收者按零初始化占位编组；
    // 无 0x500 名字的未知接收者仍硬错误（负例）。
    {"b141_symbol_named_zero_receiver", TestGroup::kCodegen,
     &test_b141_symbol_named_zero_receiver},
    // B142：组件引用实参按窗口控件类型码通过本库类型下标校验；
    // 可解析的整数实参仍按 10052 类型不匹配拒绝。
    {"b142_control_ref_own_library_arg", TestGroup::kCodegen,
     &test_b142_control_ref_own_library_arg},
    // B143：0x500 符号名变量接收者的模块方法调用表达式按占位值发射；
    // 无 0x500 符号名的真实未知接收者仍硬错误（负例）。
    {"b143_symbol_placeholder_module_call", TestGroup::kCodegen,
     &test_b143_symbol_placeholder_module_call},
    // 批 9（C9-4）：结构克隆的元素型生命周期对象走库 bit7 复制命令；
    // 缺 bit7 的生命周期类型明确拒绝克隆。
    {"w50h_element_clone_lifecycle", TestGroup::kCodegen,
     &test_w50h_element_clone_lifecycle},
    // N7：元素型支持库对象的字段由库 dtor 独占释放；Variant/对象元素
    // 字段触发方案 A 守卫。
    {"n7_support_element_dtor_owns_fields", TestGroup::kCodegen,
     &test_n7_support_element_dtor_owns_fields},
    // 批 3i：`＼` 走 krnln 命令 17、Long× 的 double 舍入、Variant 临时
    // 释放（Clear+Free 次数）、空文本库实参 econst。
    {"w50i_long_intdiv_runtime", TestGroup::kCodegen,
     &test_w50i_long_intdiv_runtime},
    {"w50i_long_mul_rounding_runtime", TestGroup::kCodegen,
     &test_w50i_long_mul_rounding_runtime},
    {"w50i_variant_temp_release_runtime", TestGroup::kCodegen,
     &test_w50i_variant_temp_release_runtime},
    {"w50i_empty_text_library_argument", TestGroup::kCodegen,
     &test_w50i_empty_text_library_argument},
    {"w50j_text_code_statement", TestGroup::kCodegen,
     &test_w50j_text_code_statement},
    // W31b：TargetProfile 通过 --target-profile <json> 生效（沿用本段
    // 的运行期链路；默认快速自测不执行）。
    {"w31b_target_profile", TestGroup::kCli, &w31b_target_profile, true},
    {"w24_property_write", TestGroup::kCodegen, &test_w24_property_write, true},
    // W24：窗口/控件对象实参 + 属性参考实参；对象取址明确报错。
    {"w24_object_address", TestGroup::kCodegen, &test_w24_object_address, true},
    // W25：控件属性完整集（t2e 属性解析 + 运行期读写，ECL 对照）与
    // 窗口 exe 图标/清单资源（ECL 对照）。
    {"w25_properties", TestGroup::kCodegen, &test_w25_properties, true},
    {"w25_resources", TestGroup::kCodegen, &test_w25_resources, true},
    // W25：RT_VERSION（test2.e 元数据为空 → 基准 576B/1.0.0.0/lang 2052；
    // 有工程名称/描述/作者时随元数据变化）与 RT_ICON id 3..N+2。
    {"w25_version_resource", TestGroup::kCodegen, &test_w25_version_resource,
     true},
    // W25/B104：三模式窗口运行期 WM_GETICON 非空（32/16）。LinkImage 必须
    // 写数字组 129，否则 krnln.fnr 找不到默认程序图标。
    {"w25_window_icon_runtime", TestGroup::kCodegen,
     &test_w25_window_icon_runtime, true},
    // W25 Phase 1：--static 附加 krnln_static.res（动态/独立不添加）。
    {"w25_lib_resources", TestGroup::kCodegen, &test_w25_lib_resources, true},
    // G2c：旧 VC6 静态库用 VC2010 链接器 + VC6 CRT 兼容重试。
    {"g2c_vc6_shim", TestGroup::kCodegen, &test_g2c_vc6_shim, true},
    // G2c：client 按名填充 2338 个声明桩（11 个私有类方法走克隆 + 桩 TAG
    // 别名，不计入按名填充）后的 C++ CRT + 静态符号别名链接。
    {"g2c_client_fill_link", TestGroup::kCodegen, &test_g2c_client_fill_link,
     true},
    // G3-D：krnln 历史改名命令直接解析到静态库真实符号（不再用 thunk）。
    {"g2c_krnln_static_alias_direct", TestGroup::kCodegen,
     &test_g2c_krnln_static_alias_direct, true},
    // W6b 批次 1：填充后成员 TAG 重映射 / 合成 stub 可空参数 / TAG 诊断。
    {"w6b_fill_diagnostics", TestGroup::kCodegen,
     &test_w6b_fill_diagnostics, true},
    // W6b 批次 2：IDE 0x0C 消费者不填充模块 UI 方法（0x52 窗口对象）。
    {"w6b_module_ui_skip", TestGroup::kCodegen,
     &test_w6b_module_ui_skip, true},
    // 静态编译 10148：0x0D 外部易包调用（可达才报；坏段显式失败）。
    {"epk_static_10148", TestGroup::kCodegen, &test_epk_static_10148, true},
    // 10148 直达边：消费者声明桩直接调用 0x0D 方法；多条可达只打印第一条。
    // 该用例在 10148 判定处即失败，不进入 codegen/link，默认集也执行。
    {"epk_direct_stub_10148", TestGroup::kCodegen,
     &test_epk_direct_stub_10148},
    // 模块同名多候选：N == M 按记录/声明顺序配对；N != M 保留歧义告警。
    {"module_same_name_pairing", TestGroup::kEmit,
     &test_module_same_name_pairing},
    {"module_same_name_equivalence_gate", TestGroup::kEmit,
     &test_module_same_name_equivalence_gate},
    // B100-R8 Q4：重复子程序 `.ec` 消费者在 txt/.e 通路都取第一个实现，
    // t2e 不得把同名调用降级为无 TAG 文本行。
    {"b100r8_duplicate_module_method", TestGroup::kEmit,
     &test_b100r8_duplicate_module_method, true},
    // 模块方法引用消费者已声明库（eGrid）时 FILL_FOREIGN=0 仍应填充。
    {"module_library_scope", TestGroup::kEmit, &test_module_library_scope},
    // C22-5：复用 DLL 的悬空 0x41 参数类型映射（含已解析类型不覆盖）。
    {"c22_dll_reused_param_dangling_tag", TestGroup::kEmit,
     &test_c22_dll_reused_param_dangling_tag},
    // C22-5：模块库表与消费者短名不同但 GUID 相同 → lib_map 按 GUID 归并。
    {"c22_library_guid_merge", TestGroup::kEmit,
     &test_c22_library_guid_merge},
    {"c22_library_guid_merge_reverse", TestGroup::kEmit,
     &test_c22_library_guid_merge_reverse},
    // W39：EPK 导出名与支持库命令同名告警（成员命令 10029）。
    {"w39_epk_export_name_warning", TestGroup::kEmit,
     &test_w39_epk_export_name_warning},
    // 批 1（普通编译剩余降级）：N 类自身 #673、P1 库返回类型打包、
    // F 裸控件接收者类型回退。
    {"batch1_class_self", TestGroup::kCodegen, &test_batch1_class_self},
    {"batch1_class_self_non_class_error", TestGroup::kCodegen,
     &test_batch1_class_self_non_class_error},
    {"batch1_library_return_type_pack", TestGroup::kCodegen,
     &test_batch1_library_return_type_pack},
    {"batch1_bare_control_receiver", TestGroup::kCodegen,
     &test_batch1_bare_control_receiver},
    // 批 A：元素型库返回块、窗口参考实参、菜单字段属性、DLL 小数、
    // CallExpr 左值 10051。
    {"batchA_egrid_struct_return", TestGroup::kCodegen,
     &test_batchA_egrid_struct_return},
    {"batchA_window_ref_generic_param", TestGroup::kCodegen,
     &test_batchA_window_ref_generic_param},
    {"ref_window_param_abi", TestGroup::kCodegen,
     &test_ref_window_param_abi},
    {"select_window_object", TestGroup::kCodegen,
     &test_select_window_object},
    {"batchA_menu_field_property", TestGroup::kCodegen,
     &test_batchA_menu_field_property},
    {"batchA_dll_float", TestGroup::kCodegen,
     &test_batchA_dll_float},
    {"batchA_call_expr_lvalue_10051", TestGroup::kCodegen,
     &test_batchA_call_expr_lvalue_10051},
    // 方案 B：不可达 0x0C 导入类方法的 ECL 10051 不计降级；可达引用/
    // --no-prune/严格模式仍保留告警或硬错误。
    {"batchB_imported_class_10051_unchecked", TestGroup::kCodegen,
     &test_batchB_imported_class_10051_unchecked},
    {"batchB_imported_class_10051_referenced", TestGroup::kCodegen,
     &test_batchB_imported_class_10051_referenced},
    // WIN-STRICT：外部数据陈旧不阻断编译（warning + 空实现），其余缺口
    // 默认硬错误；见 w24a2_start_hard_error / win_strict_event_hard_error。
    {"win_strict_stale_constant_degrades", TestGroup::kCodegen,
     &test_win_strict_stale_constant_degrades},
    {"r23_link_image_stale_constant_degrades", TestGroup::kCodegen,
     &test_r23_link_image_stale_constant_degrades},
    {"r24_module_unbound_stale_degrades", TestGroup::kCodegen,
     &test_r24_module_unbound_stale_degrades},
    // 组件型支持库对象返回值 ABI（ECL OBJ）：EDX:EAX = {obj,unit}，不 clone/
    // 不转移；赋值/对象实参/库命令 MDATA + 链式接收者明确诊断。
    {"creta_component_return_assign_jit", TestGroup::kCodegen,
     &test_creta_component_return_assign_jit},
    {"kwinret_window_return_assign_jit", TestGroup::kCodegen,
     &test_kwinret_window_return_assign_jit},
    {"kwinret_control_return_assign_jit", TestGroup::kCodegen,
     &test_kwinret_control_return_assign_jit},
    {"kwinret_forward_return_jit", TestGroup::kCodegen,
     &test_kwinret_forward_return_jit},
    {"creta_component_return_argument_jit", TestGroup::kCodegen,
     &test_creta_component_return_argument_jit},
    {"creta_component_return_library_argument_jit", TestGroup::kCodegen,
     &test_creta_component_return_library_argument_jit},
    {"creta_component_return_chain_receiver_error", TestGroup::kCodegen,
     &test_creta_component_return_chain_receiver_error},
    // C9-2：组件返回剩余路径（参考形参调用结果/数组元素/库返回/链式诊断）。
    {"cretc_component_ref_param_call_jit", TestGroup::kCodegen,
     &test_cretc_component_ref_param_call_jit},
    {"cretc_component_ref_param_type_mismatch", TestGroup::kCodegen,
     &test_cretc_component_ref_param_type_mismatch},
    // N6-A：可空组件参考的省略实参/调用结果（清零 8B 临时地址）。
    {"n6a_optional_component_ref_omitted_jit", TestGroup::kCodegen,
     &test_n6a_optional_component_ref_omitted_jit},
    // B100：普通 ALL 省略/显式空实参按 ECL 16B 帧（JIT + 静态字节）。
    {"b100_ordinary_all_omitted_16b_jit", TestGroup::kCodegen,
     &test_b100_ordinary_all_omitted_16b_jit},
    // B101：普通 ALL present 实参按实参类型压 4B/8B value（ECL 形态）。
    {"b101_all_present_value_jit", TestGroup::kCodegen,
     &test_b101_all_present_value_jit},
    // B101e：`参考 通用型 可空` 帧（ECL: 4B 标志 + 4B 地址）与
    // `是否为空(通用型)` 10051。
    {"b101e_ref_all_optional_jit", TestGroup::kCodegen,
     &test_b101e_ref_all_optional_jit},
    {"b101e_isempty_all_10051", TestGroup::kCodegen,
     &test_b101e_isempty_all_10051},
    {"n6a_optional_component_ref_call_result_jit", TestGroup::kCodegen,
     &test_n6a_optional_component_ref_call_result_jit},
    {"n6a_component_ref_omitted_too_few_arguments", TestGroup::kCodegen,
     &test_n6a_component_ref_omitted_too_few_arguments},
    {"cretc_component_array_element_call_jit", TestGroup::kCodegen,
     &test_cretc_component_array_element_call_jit},
    {"cretc_component_array_element_type_mismatch", TestGroup::kCodegen,
     &test_cretc_component_array_element_type_mismatch},
    {"cretc_library_component_return_jit", TestGroup::kCodegen,
     &test_cretc_library_component_return_jit},
    {"cretc_chain_receiver_e_bind_diagnostic", TestGroup::kCodegen,
     &test_cretc_chain_receiver_e_bind_diagnostic},
    // 尾声清理保存 EDX:EAX；常量静态块按 TAG 去重。
    {"cretb_component_return_epilogue_cleanup_jit", TestGroup::kCodegen,
     &test_cretb_component_return_epilogue_cleanup_jit},
    {"cretb_long_return_epilogue_cleanup_jit", TestGroup::kCodegen,
     &test_cretb_long_return_epilogue_cleanup_jit},
    // 变长内联 `＋` 链含长整数型 8B 操作数（ECL x87 double 语义）。
    {"long_inline_add", TestGroup::kCodegen,
     &test_codegen_long_inline_add},
    {"b_array_from_struct_member_jit", TestGroup::kCodegen,
     &test_b_array_from_struct_member_jit},
    {"cretb_const_block_dedup_same_tag", TestGroup::kCodegen,
     &test_cretb_const_block_dedup_same_tag},
    {"cretb_const_block_dedup_distinct_tags", TestGroup::kCodegen,
     &test_cretb_const_block_dedup_distinct_tags},
    {"cretb_resource_const_literal_byteset", TestGroup::kCodegen,
     &test_cretb_resource_const_literal_byteset},
    // 批 2：DLL 结构子程序指针展平 / UD_PIC 字节集属性 / 字节集选择。
    {"batch2_dll_struct_subptr_wire", TestGroup::kCodegen,
     &test_batch2_dll_struct_subptr_wire},
    {"batch2_ud_pic_binary_property", TestGroup::kCodegen,
     &test_batch2_ud_pic_binary_property},
    {"batch2_byteset_select_operand", TestGroup::kCodegen,
     &test_batch2_byteset_select_operand},
    // `&方法` = ECL stdcall 适配 thunk；不同构形参帧保留裸地址 + warning。
    {"subptr_stdcall_thunk", TestGroup::kCodegen,
     &test_subptr_stdcall_thunk},
    // 批 3：8B 元素布局/读写/默认值、bit4 标量/数组接收槽、窗口限定接收者。
    {"batch3_element_8b_struct", TestGroup::kCodegen,
     &test_b3_element_8b_struct},
    {"batch3_bit4_receive_var", TestGroup::kCodegen,
     &test_b3_bit4_receive_var},
    {"batch3_window_receiver_flat_call", TestGroup::kCodegen,
     &test_b3_window_receiver_flat_call},
    // B98：导入模块（__ecmod*）非类方法丢弃纯 receiver；实参数不吻合仍报错。
    {"b98_module_receiver_dropped", TestGroup::kCodegen,
     &test_b98_module_receiver_dropped},
    // 批 4：元素块数组元素 4B 指针槽（懒拒绝）、Module 回绑消歧、链式接收者。
    {"batch4_element_array_slot_layout", TestGroup::kCodegen,
     &test_b4_element_array_slot_layout},
    {"batch4_module_rebind_prefers_implementation", TestGroup::kCodegen,
     &test_b4_module_rebind_prefers_implementation},
    {"batch4_module_rebind_chain_receiver", TestGroup::kCodegen,
     &test_b4_module_rebind_chain_receiver},
};

// W10c：ast --emit=e|txt|obj —— 同一 AST 三种输出均可回读。
Status test_w10c_ast_emit() {
    const std::string root = w16_repo_root();
    if (root.empty()) return {};
    const std::string probe = common::path_join(
        root, common::path_join(
                  "tools", common::path_join(
                               "harvest",
                               common::path_join("probes", "03_text_a"))));
    if (!common::path_exists(probe)) return {};
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w10c: 无法创建临时目录");
    const std::string e_path = common::path_join(directory, "03_text_a.e");
    auto cleanup = [&]() { remove_directory_tree(directory); };
    auto t2e = run_cli({"t2e", probe, e_path});
    if (t2e.code != 0) {
        cleanup();
        return fail("w10c: 准备 .e 失败: " + t2e.err);
    }
    auto original = common::read_all(e_path);
    if (!original.ok()) {
        cleanup();
        return original.status();
    }

    // e：输出必须与输入逐字节一致。
    const std::string e_out = common::path_join(directory, "emit_e.e");
    auto emitted_e = run_cli(
        {"ast", e_path, "--emit=e", "--output", e_out});
    if (emitted_e.code != 0) {
        cleanup();
        return fail("w10c emit=e 失败: " + emitted_e.err);
    }
    auto e_bytes = common::read_all(e_out);
    if (!e_bytes.ok()) {
        cleanup();
        return e_bytes.status();
    }
    if (auto status = expect_bytes_equal(
            std::span<const std::uint8_t>(e_bytes.value()),
            std::span<const std::uint8_t>(original.value()), "w10c emit=e");
        !status.ok()) {
        cleanup();
        return status;
    }

    // txt：目录可被 t2e 回编。
    const std::string txt_dir = common::path_join(directory, "emit_txt");
    auto emitted_txt = run_cli(
        {"ast", e_path, "--emit=txt", "--output", txt_dir});
    if (emitted_txt.code != 0) {
        cleanup();
        return fail("w10c emit=txt 失败: " + emitted_txt.err);
    }
    const std::string main_txt = common::path_join(
        common::path_join(txt_dir, "代码"), "main.static.e.txt");
    if (!common::path_exists(main_txt)) {
        cleanup();
        return fail("w10c emit=txt: 缺少 代码/main.static.e.txt");
    }
    const std::string back_e = common::path_join(directory, "back.e");
    auto back = run_cli({"t2e", txt_dir, back_e});
    if (back.code != 0 || !common::path_exists(back_e)) {
        cleanup();
        return fail("w10c emit=txt 回编失败: " + back.err);
    }

    // obj：COFF32 头（machine=0x014C，节数>0）。
    const std::string obj_path = common::path_join(directory, "emit.obj");
    auto emitted_obj = run_cli(
        {"ast", e_path, "--emit=obj", "--output", obj_path});
    if (emitted_obj.code != 0) {
        cleanup();
        return fail("w10c emit=obj 失败: " + emitted_obj.err);
    }
    auto obj_bytes = common::read_all(obj_path);
    if (!obj_bytes.ok()) {
        cleanup();
        return obj_bytes.status();
    }
    const auto& object = obj_bytes.value();
    if (object.size() < 20) {
        cleanup();
        return fail("w10c emit=obj: 文件过短");
    }
    const std::uint16_t machine =
        static_cast<std::uint16_t>(object[0] | (object[1] << 8));
    const std::uint16_t sections =
        static_cast<std::uint16_t>(object[2] | (object[3] << 8));
    if (machine != 0x014C || sections == 0) {
        cleanup();
        return fail("w10c emit=obj: COFF 头无效 machine=" +
                    std::to_string(machine) + " sections=" +
                    std::to_string(sections));
    }

    // 非法 --emit 必须报错退出（诊断带选项名）。
    auto bad = run_cli({"ast", e_path, "--emit=bogus", "--output", e_out});
    if (bad.code != 2 || bad.err.find("--emit") == std::string::npos) {
        cleanup();
        return fail("w10c: 非法 --emit 未按预期报错");
    }

    cleanup();
    return {};
}

// W31b：TargetProfile 生效验证——把 krnln_static.lib 复制到临时目录，
// 用 `--target-profile <json>` 指向该目录编译 console.e；同时检查
// profile 解析出的字段与链接参数确实来自 JSON。
Status w31b_target_profile() {
    const std::string source = w16_console_path();
    if (source.empty() || !common::path_exists(source)) return {};

    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w31b_target_profile: 无法创建临时目录");
    }
    auto cleanup = [&]() { remove_directory_tree(directory); };

    const std::string lib_dir = common::path_join(directory, "copied_libs");
    auto lib_dir_wide = common::utf8_to_wide(lib_dir);
    if (!lib_dir_wide.ok()) {
        cleanup();
        return lib_dir_wide.status();
    }
    std::error_code error;
    std::filesystem::create_directories(
        std::filesystem::path(lib_dir_wide.value()), error);
    if (error) {
        cleanup();
        return fail("w31b_target_profile: create directory failed");
    }

    const link::TargetProfile& defaults = link::default_target_profile();
    if (defaults.static_lib_dirs.empty()) {
        cleanup();
        return fail("w31b_target_profile: 默认 profile 无 static_lib_dirs");
    }
    const std::string source_lib = common::path_join(
        defaults.static_lib_dirs.front(), defaults.krnln_static_name);
    if (!common::path_exists(source_lib)) {
        cleanup();
        return {};  // 本机无静态库：跳过。
    }
    // 批 86（C86-1）：`--static` 通路还要链接 console 样本引用的 spec。
    for (const char* name : {defaults.krnln_static_name.c_str(),
                             "spec_static.lib"}) {
        const std::string source_path =
            common::path_join(defaults.static_lib_dirs.front(), name);
        if (!common::path_exists(source_path)) continue;
        auto lib_bytes = common::read_all(source_path);
        if (!lib_bytes.ok()) {
            cleanup();
            return lib_bytes.status();
        }
        if (auto status = common::write_all(
                common::path_join(lib_dir, name), lib_bytes.value());
            !status.ok()) {
            cleanup();
            return status;
        }
    }

    common::json::Value profile = common::json::Value::object();
    profile.set("name", common::json::Value::string("w31b-copied-libs"));
    profile.set("arch", common::json::Value::string("x86"));
    common::json::Value static_dirs = common::json::Value::array();
    static_dirs.push(common::json::Value::string(lib_dir));
    profile.set("static_lib_dirs", std::move(static_dirs));
    const std::string profile_path =
        common::path_join(directory, "w31b.profile.json");
    if (auto status =
            w19_write_file(profile_path, common::json::serialize(profile, 2));
        !status.ok()) {
        cleanup();
        return status;
    }

    // 解析结果必须与 JSON 一致，其余字段取默认值。
    auto loaded = link::load_target_profile(profile_path);
    if (!loaded.ok()) {
        cleanup();
        return fail("w31b_target_profile: 解析 profile 失败: " +
                    loaded.status().to_string());
    }
    const link::TargetProfile& parsed = loaded.value();
    if (parsed.arch != link::TargetArch::kX86 ||
        parsed.static_lib_dirs.size() != 1 ||
        parsed.static_lib_dirs.front() != lib_dir) {
        cleanup();
        return fail("w31b_target_profile: static_lib_dirs/arch 未按 JSON 解析");
    }
    if (parsed.system_libs.size() != 14 ||
        parsed.linker_family != link::LinkerFamily::kVc6 ||
        parsed.dll_force_mfc_dllmain == false ||
        parsed.dll_use_def_file == false ||
        !parsed.runtime_stub.object_path.empty() ||
        parsed.runtime_stub.section != ".edesc") {
        cleanup();
        return fail("w31b_target_profile: 默认目标字段被破坏");
    }
    const link::LinkPaths paths = link::make_link_paths(parsed);
    if (paths.static_lib_dirs != parsed.static_lib_dirs ||
        paths.system_libraries.size() != parsed.system_libs.size() ||
        paths.machine != "I386" || paths.linker_family != link::LinkerFamily::kVc6 ||
        paths.default_arguments.size() != 1 ||
        paths.default_arguments.front() != "-LARGEADDRESSAWARE") {
        cleanup();
        return fail("w31b_target_profile: make_link_paths 未使用 profile");
    }

    // 批 86（C86-1）：默认/`--dynamic` 走 LinkImage，不再调用 link.exe；
    // “链接命令使用 profile 目录”只在 `--static`（COFF）下可观察。
    const std::string exe_path = common::path_join(directory, "w31b.exe");
    auto result = run_cli(
        {"exe", "--static", source, exe_path, "--target-profile",
         profile_path});
    if (result.code != 0 || !common::path_exists(exe_path) ||
        !exe_build_ok(result.out)) {
        cleanup();
        return fail("w31b_target_profile: 编译失败 code=" +
                    std::to_string(result.code) + " out=" + result.out +
                    " err=" + result.err);
    }
    // 链接命令必须真的使用 profile 里的目录。
    if (result.out.find(lib_dir) == std::string::npos) {
        cleanup();
        return fail("w31b_target_profile: 链接命令未使用 profile 目录");
    }

    cleanup();
    return {};
}

// ---------- C10-4b-1：成员命令结果作接收者 ----------
// ECL 1.2.5.7 实测（docs/reference/c104b1-chain-receiver.md）：
//   `b ＝ o.读属性 ("responseBody").取字节集 ()` 合法（static make exit=1，
//   OBJ: _krnln_fnObjGetProperty → _krnln_fnVariantGetBin）。
// t2e 写出的 `.e` 必须能被 ecxx 重新解析并绑定，而不是报 ECL_10029。
// 同时确认平铺写法 `取字节集 (o.读属性 (...))` 仍按 ECL 10029 拒绝。
Status test_c104b1_chain_receiver_e2e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("c104b1_chain_e2e: cannot create temp directory");
    }
    const auto write_project = [&](std::string_view name,
                                   std::string_view body) -> Status {
        const std::string project = common::path_join(directory,
                                                      std::string(name));
        const std::string config =
            "{\n"
            "    \"程序类型\": 0,\n"
            "    \"名称\": \"" + std::string(name) + "\",\n"
            "    \"作者\": \"\",\n"
            "    \"描述\": \"\",\n"
            "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
            "    \"支持库\": [\"krnln\"],\n"
            "    \"模块\": []\n"
            "}";
        Status status = w19_write_file(
            common::path_join(project, "配置.config.json"), config);
        if (!status.ok()) return status;
        return w19_write_file(
            common::path_join(common::path_join(project, "代码"),
                              "程序集1.static.e.txt"),
            body);
    };
    const std::string chain_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        "    .局部变量 o, 对象\n"
        "    .局部变量 b, 字节集\n"
        "    o.创建 (“MSXML2.XMLHTTP”, )\n"
        "    b ＝ o.读属性 (“responseBody”).取字节集 ()\n"
        "    返回 (0)\n";
    const std::string flat_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        "    .局部变量 o, 对象\n"
        "    .局部变量 b, 字节集\n"
        "    o.创建 (“MSXML2.XMLHTTP”, )\n"
        "    b ＝ 取字节集 (o.读属性 (“responseBody”))\n"
        "    返回 (0)\n";
    Status status = write_project("chain", chain_code);
    if (status.ok()) status = write_project("flat", flat_code);
    if (!status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    // 1) 链式：t2e → exe 必须成功。
    if (status.ok()) {
        const std::string e_path =
            common::path_join(directory, "chain.e");
        auto t2e = run_cli(
            {"t2e", common::path_join(directory, "chain"), e_path});
        if (t2e.code != 0) {
            status = fail("c104b1_chain_e2e: t2e code=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        } else {
            const std::string exe_path =
                common::path_join(directory, "chain.exe");
            auto exe = run_cli({"exe", e_path, exe_path});
            if (exe.code != 0 ||
                !exe_build_ok(exe.out)) {
                status = fail("c104b1_chain_e2e: exe code=" +
                              std::to_string(exe.code) + " out=" + exe.out +
                              " err=" + exe.err);
            }
        }
    }
    // 2) 平铺：仍是 ECL 10029（不能因为放宽接收者识别而接受）。
    if (status.ok()) {
        auto check = run_cli(
            {"check", common::path_join(directory, "flat")});
        const std::string text = check.out + check.err;
        if (check.code != 1 ||
            text.find("ECL_10029") == std::string::npos) {
            status = fail("c104b1_chain_e2e: 平铺形态应报 10029，code=" +
                          std::to_string(check.code) + " text=" + text);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// R13-6 P2：可空数组形参 `是否为空` ABI。ECL 1.2.5.7 实测：
//   非可空数组形参 `是否为空(a)` → 编译期 10074；
//   `数组 可空` 接受：省略实参=真，空动态数组/定长数组=假。
// 证据：docs/reference/r13-p2-isempty-array-abi.md。
Status test_r13_p2_isempty_optional_array() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r13_p2_isempty_array: cannot create temp directory");
    }
    Status status;
    // 1) `数组 可空`：0|0|1（ECL 同源）。
    {
        const std::string project = common::path_join(directory, "opt");
        status = w20d_build_project(
            project, "R13-6 可空数组 是否为空",
            ".子程序 空_可空数组, 逻辑型\n"
            ".参数 a, 整数型, 数组 可空\n"
            "    返回 (是否为空 (a))\n",
            "    .局部变量 a, 整数型, , \"0\"\n"
            "    .局部变量 b, 整数型, , \"3\"\n"
            "    b [1] ＝ 1\n"
            "    标准输出 (, 到文本 (选择 (空_可空数组 (a), 1, 0)) "
            "＋ “|” ＋ 到文本 (选择 (空_可空数组 (b), 1, 0)) "
            "＋ “|” ＋ 到文本 (选择 (空_可空数组 (), 1, 0)) "
            "＋ 字符 (10))\n");
        if (status.ok()) {
            std::string actual;
            status = w20d_compile_run("r13_p2_isempty_opt_array", project,
                                      "0|0|1\r\n", actual);
        }
    }
    // 2) 非可空数组形参仍报 10074（与 ECL 一致）。
    if (status.ok()) {
        const std::string project = common::path_join(directory, "plain");
        status = w20d_build_project(
            project, "R13-6 非可空数组 是否为空",
            ".子程序 空_数组, 逻辑型\n"
            ".参数 a, 整数型, 数组\n"
            "    返回 (是否为空 (a))\n",
            "    .局部变量 a, 整数型, , \"0\"\n"
            "    标准输出 (, 到文本 (选择 (空_数组 (a), 1, 0))"
            " ＋ 字符 (10))\n");
        if (status.ok()) {
            const std::string exe_path =
                common::path_join(directory, "plain.exe");
            const CliResult exe =
                run_cli({"exe", w13b_absolute(project),
                         w13b_absolute(exe_path)});
            if (exe.code != 3 ||
                (exe.err + exe.out).find("10074") == std::string::npos) {
                status = fail("r13_p2_isempty_array: 非可空数组未报 10074 code=" +
                              std::to_string(exe.code) + " err=" + exe.err);
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- R22：成员数组剩余子集（C22-3，依据 R22-R1 + ECL 1.2.5.7） ----------
//
// 期望 stdout 均为 ECL 同源静态编译/运行逐字节输出（tmp/r22-r1、
// tmp/r22-c3 证据）。doc: docs/reference/b22-member-arrays.md。
namespace {
constexpr const char* kR22CountClass =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 计数\n"
    ".程序集变量 n, 整数型\n"
    ".子程序 _初始化, , , 构造\n"
    "    标准输出 (, “[C]”)\n"
    ".子程序 _销毁, , , 析构\n"
    "    标准输出 (, “[D” ＋ 到文本 (n) ＋ “]”)\n"
    ".子程序 取_n, 整数型, 公开\n"
    "    返回 (n)\n"
    ".子程序 置_n, , 公开\n"
    ".参数 v, 整数型\n"
    "    n ＝ v\n";
}  // namespace

// A：类元素数组单元素赋值/插入成员允许派生类源（继承协变，derived_from）。
// 负例：无关类仍由 bind 报 ECL_10044。
Status test_r22_class_covariant() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("r22: cannot create temp directory");
    const std::string base =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 基\n"
        ".子程序 值, 整数型, 公开\n"
        "    返回 (1)\n"
        ".子程序 _销毁\n"
        "    标准输出 (, “B”)\n";
    const std::string derived =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 子\n"
        ".继承 基\n"
        ".程序集变量 d2, 整数型\n"
        ".子程序 _初始化, , , 构造\n"
        "    d2 ＝ 0\n"
        ".子程序 _销毁\n"
        "    标准输出 (, “D”)\n"
        ".子程序 置_d2, , 公开\n"
        ".参数 v, 整数型\n"
        "    d2 ＝ v\n";
    // 插入成员样本的 `子` 覆盖 `值` 返回 d2（ECL 输出 2:9DBDBB 的来源）。
    const std::string derived_value =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 子\n"
        ".继承 基\n"
        ".程序集变量 d2, 整数型\n"
        ".子程序 _初始化, , , 构造\n"
        "    d2 ＝ 0\n"
        ".子程序 值, 整数型, 公开\n"
        "    返回 (d2)\n"
        ".子程序 _销毁\n"
        "    标准输出 (, “D”)\n"
        ".子程序 置_d2, , 公开\n"
        ".参数 v, 整数型\n"
        "    d2 ＝ v\n";
    Status status;
    {
        const std::string project = common::path_join(directory, "assign");
        status = w20c1_class_struct_write_project(
            project, "R22 协变单元素赋值", ".版本 2\n",
            {{"基.class.e.txt", base}, {"子.class.e.txt", derived}},
            "\n"
            ".子程序 _启动子程序, 整数型, , 启动\n"
            ".局部变量 arr, 基, , \"2\"\n"
            ".局部变量 c, 子\n"
            "    c.置_d2 (9)\n"
            "    arr [1] ＝ c\n"
            "    标准输出 (, 到文本 (arr [1].值 ()))\n"
            "    返回 (0)\n");
        if (status.ok()) {
            status = w20c2c_compile_run("r22_covariant_assign", project,
                                        "B1DBDBB");
        }
    }
    if (status.ok()) {
        const std::string project = common::path_join(directory, "insert");
        status = w20c1_class_struct_write_project(
            project, "R22 协变插入成员", ".版本 2\n",
            {{"基.class.e.txt", base}, {"子.class.e.txt", derived_value}},
            "\n"
            ".子程序 _启动子程序, 整数型, , 启动\n"
            ".局部变量 arr, 基, , \"0\"\n"
            ".局部变量 c, 子\n"
            "    c.置_d2 (9)\n"
            "    重定义数组 (arr, 假, 1)\n"
            "    插入成员 (arr, 1, c)\n"
            "    标准输出 (, 到文本 (取数组成员数 (arr)) ＋ “:” ＋ "
            "到文本 (arr [1].值 ()))\n"
            "    返回 (0)\n");
        if (status.ok()) {
            status = w20c2c_compile_run("r22_covariant_insert", project,
                                        "2:9DBDBB");
        }
    }
    if (status.ok()) {
        // 负例：无关类写入 → bind 仍报 ECL_10044。
        const std::string project = common::path_join(directory, "bad");
        status = w20c1_class_struct_write_project(
            project, "R22 协变负例", ".版本 2\n",
            {{"基.class.e.txt", base},
             {"其它.class.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 其它\n"
              ".程序集变量 n, 整数型\n"}},
            "\n"
            ".子程序 _启动子程序, 整数型, , 启动\n"
            ".局部变量 arr, 基, , \"2\"\n"
            ".局部变量 c, 其它\n"
            "    arr [1] ＝ c\n"
            "    返回 (0)\n");
        if (status.ok()) {
            status = r_backlog_check_has("r22_covariant_bad", project,
                                         "ECL_10044");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// B：Owned 类临时值作 加入成员/插入成员 实参——克隆新元素后完整析构源块
//（ECL 多一次 [D41]）。
Status test_r22_owned_class_temp() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("r22: cannot create temp directory");
    const std::string make =
        "\n"
        ".子程序 造, 计数\n"
        ".局部变量 c, 计数\n"
        "    c.置_n (41)\n"
        "    返回 (c)\n";
    Status status;
    {
        const std::string project = common::path_join(directory, "append");
        status = w20c1_class_struct_write_project(
            project, "R22 Owned 类加入成员", ".版本 2\n",
            {{"计数.class.e.txt", kR22CountClass}},
            std::string(make) +
                ".子程序 _启动子程序, 整数型, , 启动\n"
                ".局部变量 arr, 计数, , \"0\"\n"
                "    加入成员 (arr, 造 ())\n"
                "    标准输出 (, “|” ＋ 到文本 (arr [1].取_n ()) ＋ “|”)\n"
                "    返回 (0)\n");
        if (status.ok()) {
            status = w20c2c_compile_run("r22_owned_class_append", project,
                                        "[C][D41][D41]|41|[D41]");
        }
    }
    if (status.ok()) {
        const std::string project = common::path_join(directory, "insert");
        status = w20c1_class_struct_write_project(
            project, "R22 Owned 类插入成员", ".版本 2\n",
            {{"计数.class.e.txt", kR22CountClass}},
            std::string(make) +
                ".子程序 _启动子程序, 整数型, , 启动\n"
                ".局部变量 arr, 计数, , \"0\"\n"
                "    重定义数组 (arr, 假, 1)\n"
                "    插入成员 (arr, 1, 造 ())\n"
                "    标准输出 (, “|” ＋ 到文本 (arr [1].取_n ()) ＋ “|”)\n"
                "    返回 (0)\n");
        if (status.ok()) {
            status = w20c2c_compile_run(
                "r22_owned_class_insert", project,
                "[C][C][D41][D41]|41|[D41][D0]");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// B：Owned 结构临时值作 加入成员/插入成员 实参——源结构的类字段也须析构。
Status test_r22_owned_struct_temp() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("r22: cannot create temp directory");
    const std::string types =
        ".版本 2\n"
        ".数据类型 包, 公开\n"
        ".成员 c, 计数\n"
        ".成员 t, 文本型\n";
    const std::string make =
        "\n"
        ".子程序 造包, 包\n"
        ".局部变量 p, 包\n"
        "    p.c.置_n (41)\n"
        "    p.t ＝ “T”\n"
        "    返回 (p)\n";
    Status status;
    {
        const std::string project = common::path_join(directory, "append");
        status = w20c1_class_struct_write_project(
            project, "R22 Owned 结构加入成员", types,
            {{"计数.class.e.txt", kR22CountClass}},
            std::string(make) +
                ".子程序 _启动子程序, 整数型, , 启动\n"
                ".局部变量 arr, 包, , \"0\"\n"
                "    加入成员 (arr, 造包 ())\n"
                "    标准输出 (, “|” ＋ 到文本 (arr [1].c.取_n ()) ＋ “,” ＋ "
                "arr [1].t ＋ “|”)\n"
                "    返回 (0)\n");
        if (status.ok()) {
            status = w20c2c_compile_run("r22_owned_struct_append", project,
                                        "[C][D41][D41]|41,T|[D41]");
        }
    }
    if (status.ok()) {
        const std::string project = common::path_join(directory, "insert");
        status = w20c1_class_struct_write_project(
            project, "R22 Owned 结构插入成员", types,
            {{"计数.class.e.txt", kR22CountClass}},
            std::string(make) +
                ".子程序 _启动子程序, 整数型, , 启动\n"
                ".局部变量 arr, 包, , \"0\"\n"
                "    重定义数组 (arr, 假, 1)\n"
                "    插入成员 (arr, 1, 造包 ())\n"
                "    标准输出 (, “|” ＋ 到文本 (arr [1].c.取_n ()) ＋ “,” ＋ "
                "arr [1].t ＋ “|”)\n"
                "    返回 (0)\n");
        if (status.ok()) {
            status = w20c2c_compile_run(
                "r22_owned_struct_insert", project,
                "[C][C][D41][D41]|41,T|[D41][D0]");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// C：Owned 类临时值作单元素赋值实参——所有权转移（不克隆、不泄漏）；
// 随后自赋值（非 Owned 克隆路径，旧块即源块）不崩溃。
Status test_r22_owned_class_assign() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("r22: cannot create temp directory");
    const std::string project = common::path_join(directory, "assign");
    Status status = w20c1_class_struct_write_project(
        project, "R22 Owned 类单元素赋值", ".版本 2\n",
        {{"计数.class.e.txt", kR22CountClass}},
        "\n"
        ".子程序 造, 计数\n"
        ".局部变量 c, 计数\n"
        "    c.置_n (41)\n"
        "    返回 (c)\n"
        ".子程序 _启动子程序, 整数型, , 启动\n"
        ".局部变量 arr, 计数, , \"1\"\n"
        "    arr [1] ＝ 造 ()\n"
        "    标准输出 (, “|” ＋ 到文本 (arr [1].取_n ()) ＋ “|”)\n"
        "    arr [1] ＝ arr [1]\n"
        "    标准输出 (, 到文本 (arr [1].取_n ()))\n"
        "    返回 (0)\n");
    if (status.ok()) {
        status = w20c2c_compile_run(
            "r22_owned_class_assign", project,
            "[C][C][D41][D0]|41|[D41]41[D41]");
    }
    remove_directory_tree(directory);
    return status;
}

// D：组件型元素数组（8B {obj,unit}）插入/删除只做 8B 槽搬移（ECL 3|8|2|8）。
Status test_r22_component_insert_delete() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("r22: cannot create temp directory");
    const std::string project = common::path_join(directory, "comp");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"r22_component\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"R22 组件元素数组插入删除\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\", \"spec\"],\n"
        "    \"模块\": []\n"
        "}";
    Status status = w20c2a_write_project_file(
        project, "配置.config.json", config);
    if (status.ok()) {
        status = w20c2a_write_project_file(
            project, common::path_join("代码", "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".支持库 spec\n"
            ".程序集 main, , R22 组件元素数组插入删除\n"
            "\n"
            ".子程序 _启动子程序, 整数型, , 启动\n"
            ".局部变量 arr, 组合框, , \"2\"\n"
            ".局部变量 cb, 组合框\n"
            "    插入成员 (arr, 2, cb)\n"
            "    标准输出 (, 到文本 (取数组成员数 (arr)) ＋ “|” ＋ "
            "到文本 (取变量数据地址 (arr [2]) － "
            "取变量数据地址 (arr [1])) ＋ “|”)\n"
            "    删除成员 (arr, 1, 1)\n"
            "    标准输出 (, 到文本 (取数组成员数 (arr)) ＋ “|” ＋ "
            "到文本 (取变量数据地址 (arr [2]) － "
            "取变量数据地址 (arr [1])))\n"
            "    返回 (0)\n");
    }
    if (status.ok()) {
        status = w20c2c_compile_run("r22_component_insert_delete", project,
                                    "3|8|2|8");
    }
    remove_directory_tree(directory);
    return status;
}

// E：动态成员数组矩阵回归（不新增代码）：结构体成员数组仍报 10019 由
// r4_member_array_zero 锁定；此处断言类程序集动态成员数组的
// 类/结构 加入成员+插入成员+删除成员矩阵（ECL 实测）。
Status test_r22_member_array_dynamic_matrix() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("r22: cannot create temp directory");
    const std::string project = common::path_join(directory, "dyn");
    const std::string container =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 容器\n"
        ".程序集变量 ac, 计数, , \"0\"\n"
        ".程序集变量 ast, 点, , \"0\"\n"
        ".子程序 加入_ac, , 公开\n"
        ".参数 v, 计数\n"
        "    加入成员 (ac, v)\n"
        ".子程序 插入_ac, , 公开\n"
        ".参数 i, 整数型\n"
        ".参数 v, 计数\n"
        "    插入成员 (ac, i, v)\n"
        ".子程序 取_ac_数, 整数型, 公开\n"
        "    返回 (取数组成员数 (ac))\n"
        ".子程序 取_ac_n, 整数型, 公开\n"
        ".参数 i, 整数型\n"
        "    返回 (ac [i].取_n ())\n"
        ".子程序 删除_ac, , 公开\n"
        ".参数 i, 整数型\n"
        ".参数 c, 整数型\n"
        "    删除成员 (ac, i, c)\n"
        ".子程序 加入_ast, , 公开\n"
        ".参数 v, 点\n"
        "    加入成员 (ast, v)\n"
        ".子程序 插入_ast, , 公开\n"
        ".参数 i, 整数型\n"
        ".参数 v, 点\n"
        "    插入成员 (ast, i, v)\n"
        ".子程序 取_ast_数, 整数型, 公开\n"
        "    返回 (取数组成员数 (ast))\n"
        ".子程序 取_ast_x, 整数型, 公开\n"
        ".参数 i, 整数型\n"
        "    返回 (ast [i].x)\n"
        ".子程序 删除_ast, , 公开\n"
        ".参数 i, 整数型\n"
        ".参数 c, 整数型\n"
        "    删除成员 (ast, i, c)\n";
    const std::string count =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 计数\n"
        ".程序集变量 n, 整数型\n"
        ".子程序 取_n, 整数型, 公开\n"
        "    返回 (n)\n"
        ".子程序 置_n, , 公开\n"
        ".参数 v, 整数型\n"
        "    n ＝ v\n";
    const std::string types =
        ".版本 2\n"
        ".数据类型 点, 公开\n"
        ".成员 x, 整数型\n";
    Status status = w20c1_class_struct_write_project(
        project, "R22 动态成员数组矩阵", types,
        {{"容器.class.e.txt", container}, {"计数.class.e.txt", count}},
        "\n"
        ".子程序 _启动子程序, 整数型, , 启动\n"
        ".局部变量 c, 容器\n"
        ".局部变量 v, 计数\n"
        ".局部变量 p, 点\n"
        "    v.置_n (5)\n"
        "    c.加入_ac (v)\n"
        "    c.插入_ac (1, v)\n"
        "    标准输出 (, 到文本 (c.取_ac_数 ()) ＋ “,” ＋ "
        "到文本 (c.取_ac_n (1)) ＋ “,” ＋ 到文本 (c.取_ac_n (2)))\n"
        "    p.x ＝ 9\n"
        "    c.加入_ast (p)\n"
        "    p.x ＝ 8\n"
        "    c.插入_ast (1, p)\n"
        "    标准输出 (, “|” ＋ 到文本 (c.取_ast_数 ()) ＋ “,” ＋ "
        "到文本 (c.取_ast_x (1)) ＋ “,” ＋ 到文本 (c.取_ast_x (2)))\n"
        "    c.删除_ac (1, 1)\n"
        "    c.删除_ast (1, 1)\n"
        "    标准输出 (, “|” ＋ 到文本 (c.取_ac_数 ()) ＋ “,” ＋ "
        "到文本 (c.取_ac_n (1)) ＋ “,” ＋ 到文本 (c.取_ast_数 ()) ＋ "
        "“,” ＋ 到文本 (c.取_ast_x (1)))\n"
        "    返回 (0)\n");
    if (status.ok()) {
        status = w20c2c_compile_run("r22_member_array_dynamic", project,
                                    "2,5,5|2,8,9|1,5,1,9");
    }
    remove_directory_tree(directory);
    return status;
}

// G（C22-3b）：局部类/结构/数组局部的尾声析构顺序 = 方法体首次引用序
//（ECL OBJ 取证：tmp/c22-3b/p_derived_single_simple.dis、
// p_derived_single_dfield.dis、p_insert_derived_field.dis、probeA.dis；
// 序言分配/构造序与尾声析构序逐条一致）。声明序只在两者一致时相同，旧
// 实现固定“类/结构一批 → 数组一批”会在 arr 先引用的样本上把类局部提前。
Status test_r22_local_cleanup_first_use() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("r22: cannot create temp directory");
    const std::string base =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 基\n"
        ".子程序 值, 整数型, 公开\n"
        "    返回 (1)\n"
        ".子程序 _销毁\n"
        "    标准输出 (, “B”)\n";
    const std::string derived =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 子\n"
        ".继承 基\n"
        ".子程序 值, 整数型, 公开\n"
        "    返回 (2)\n"
        ".子程序 _销毁\n"
        "    标准输出 (, “D”)\n";
    Status status;
    {
        // tmp/r22-r1/p_derived_single_simple：声明 arr → c，首次引用也是
        // arr（arr[1]=c）→ ECL 先析构数组元素再析构 c，输出 B2DBBDB；
        // 旧实现“类先于数组”得到 B2DBDBB。
        const std::string project = common::path_join(directory, "simple");
        status = w20c1_class_struct_write_project(
            project, "R22 局部析构首次引用序", ".版本 2\n",
            {{"基.class.e.txt", base}, {"子.class.e.txt", derived}},
            "\n"
            ".子程序 _启动子程序, 整数型, , 启动\n"
            ".局部变量 arr, 基, , \"2\"\n"
            ".局部变量 c, 子\n"
            "    arr [1] ＝ c\n"
            "    标准输出 (, 到文本 (arr [1].值 ()))\n"
            "    返回 (0)\n");
        if (status.ok()) {
            status = w20c2c_compile_run("r22_cleanup_simple", project,
                                        "B2DBBDB");
        }
    }
    if (status.ok()) {
        // tmp/r22-c3/p13：arr/ca/cb 均为 基（无 _初始化），首次引用
        // arr → ca → cb；ECL 输出 00|45345（旧实现 00|45453）。
        const std::string project = common::path_join(directory, "p13");
        status = w20c1_class_struct_write_project(
            project, "R22 局部析构引用序", ".版本 2\n",
            {{"基.class.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 基\n"
              ".程序集变量 n, 整数型\n"
              ".子程序 _销毁\n"
              "    标准输出 (, 到文本 (n))\n"
              ".子程序 取_n, 整数型, 公开\n"
              "    返回 (n)\n"
              ".子程序 置_n, , 公开\n"
              ".参数 v, 整数型\n"
              "    n ＝ v\n"}},
            "\n"
            ".子程序 _启动子程序, 整数型, , 启动\n"
            ".局部变量 arr, 基, , \"3\"\n"
            ".局部变量 ca, 基\n"
            ".局部变量 cb, 基\n"
            "    arr [3].置_n (3)\n"
            "    ca.置_n (4)\n"
            "    cb.置_n (5)\n"
            "    arr [1] ＝ ca\n"
            "    arr [2] ＝ cb\n"
            "    标准输出 (, “|”)\n"
            "    返回 (0)\n");
        if (status.ok()) {
            status = w20c2c_compile_run("r22_cleanup_order", project,
                                        "00|45345");
        }
    }
    if (status.ok()) {
        // tmp/c22-3b/ob/pN：声明 a(A类) → b(B类)，body 先引用 b。
        // ECL 序言构造序 == 尾声析构序 == 首次引用序：输出 BA|21ba；
        // C23-1 前按声明序构造得到 AB|21ba。
        const std::string project = common::path_join(directory, "pN");
        status = w20c1_class_struct_write_project(
            project, "C23 局部构造首次引用序", ".版本 2\n",
            {{"A类.class.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 A类\n"
              ".程序集变量 v, 整数型\n"
              ".子程序 _初始化, , , 构造\n"
              "    标准输出 (, “A”)\n"
              ".子程序 _销毁\n"
              "    标准输出 (, “a”)\n"
              ".子程序 取_v, 整数型, 公开\n"
              "    返回 (v)\n"
              ".子程序 置_v, , 公开\n"
              ".参数 x, 整数型\n"
              "    v ＝ x\n"},
             {"B类.class.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 B类\n"
              ".程序集变量 v, 整数型\n"
              ".子程序 _初始化, , , 构造\n"
              "    标准输出 (, “B”)\n"
              ".子程序 _销毁\n"
              "    标准输出 (, “b”)\n"
              ".子程序 取_v, 整数型, 公开\n"
              "    返回 (v)\n"
              ".子程序 置_v, , 公开\n"
              ".参数 x, 整数型\n"
              "    v ＝ x\n"}},
            "\n"
            ".子程序 _启动子程序, 整数型, , 启动\n"
            ".局部变量 a, A类\n"
            ".局部变量 b, B类\n"
            "    b.置_v (2)\n"
            "    a.置_v (1)\n"
            "    标准输出 (, “|” ＋ 到文本 (b.取_v ()) ＋ 到文本 (a.取_v ()))\n"
            "    返回 (0)\n");
        if (status.ok()) {
            status = w20c2c_compile_run("c23_local_construct_order", project,
                                        "BA|21ba");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// C24-3：Owned 结构临时值作数组单元素赋值 = 所有权转移（不克隆、不析构
// 源字段、不单独 MFree 源块；ECL OBJ 0x2C6–0x31D）。四个用例的 marker 均
// 取自 tmp/r24-r1/a3_*（ECL 1.2.5.7 静态编译实测，summary.txt）：
//   a3_struct_assign_owned        `[C0]pre[C0][D41][D7]|41,T,3|[D41]`
//   a3_struct_fields_order        `[C0][C0][C0]pre[C0][C0][C0]...|...`
//   a3_struct_assign_member       成员数组 o.arr[1] = 造包 ()
//   a3_struct_assign_bin          计数 + 字节集字段
// 转移后源块字段（类对象/文本/字节集/成员数组）由目标元素接管，退出时
// 只析构一次（末尾 `[D41]` / `[D41][D1][D2]`），无源字段的额外 `[D41]`。
namespace {
constexpr const char* kR24CountClass =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 计数\n"
    ".程序集变量 n, 整数型\n"
    ".子程序 _初始化, , , 构造\n"
    "    标准输出 (, “[C” ＋ 到文本 (n) ＋ “]”)\n"
    ".子程序 _销毁, , , 析构\n"
    "    标准输出 (, “[D” ＋ 到文本 (n) ＋ “]”)\n"
    ".子程序 取_n, 整数型, 公开\n"
    "    返回 (n)\n"
    ".子程序 置_n, , 公开\n"
    ".参数 v, 整数型\n"
    "    n ＝ v\n";
}  // namespace

Status test_r24_owned_struct_element_assign() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r24: cannot create temp directory");
    }
    const std::string count_file = "计数.class.e.txt";
    Status status;
    {
        // a3_struct_assign_owned：类/文本/字节集字段，旧目标元素先析构。
        const std::string project = common::path_join(directory, "owned");
        status = w20c1_class_struct_write_project(
            project, "R24 Owned 结构单元素赋值",
            ".版本 2\n"
            ".数据类型 包, 公开\n"
            ".成员 c, 计数\n"
            ".成员 t, 文本型\n"
            ".成员 b, 字节集\n",
            {{count_file, kR24CountClass}},
            "\n"
            ".子程序 造包, 包\n"
            ".局部变量 p, 包\n"
            "    p.c.置_n (41)\n"
            "    p.t ＝ “T”\n"
            "    p.b ＝ { 1, 2, 3 }\n"
            "    返回 (p)\n"
            ".子程序 _启动子程序, 整数型, , 启动\n"
            ".局部变量 arr, 包, , “1”\n"
            "    arr [1].c.置_n (7)\n"
            "    arr [1].t ＝ “old”\n"
            "    arr [1].b ＝ { 9, 9 }\n"
            "    标准输出 (, “pre”)\n"
            "    arr [1] ＝ 造包 ()\n"
            "    标准输出 (, “|” ＋ 到文本 (arr [1].c.取_n ()) ＋ “,” ＋ "
            "arr [1].t ＋ “,” ＋ 到文本 (取字节集长度 (arr [1].b)) ＋ "
            "“|”)\n"
            "    返回 (0)\n");
        if (status.ok()) {
            status = w20c2c_compile_run(
                "r24_owned_struct_element_assign", project,
                "[C0]pre[C0][D41][D7]|41,T,3|[D41]");
        }
    }
    if (status.ok()) {
        // a3_struct_fields_order：类字段 ca 先于成员数组元素 ar 析构，
        // 数组元素按 0..n-1（[D7][D11][D22]）。
        const std::string project = common::path_join(directory, "order");
        status = w20c1_class_struct_write_project(
            project, "R24 Owned 结构字段析构序",
            ".版本 2\n"
            ".数据类型 包, 公开\n"
            ".成员 ca, 计数\n"
            ".成员 t, 文本型\n"
            ".成员 b, 字节集\n"
            ".成员 ar, 计数, , “2”\n",
            {{count_file, kR24CountClass}},
            "\n"
            ".子程序 造包, 包\n"
            ".局部变量 p, 包\n"
            "    p.ca.置_n (41)\n"
            "    p.t ＝ “T”\n"
            "    p.b ＝ { 1, 2 }\n"
            "    p.ar [1].置_n (1)\n"
            "    p.ar [2].置_n (2)\n"
            "    返回 (p)\n"
            ".子程序 _启动子程序, 整数型, , 启动\n"
            ".局部变量 arr, 包, , “1”\n"
            "    arr [1].ca.置_n (7)\n"
            "    arr [1].t ＝ “old”\n"
            "    arr [1].b ＝ { 9, 9 }\n"
            "    arr [1].ar [1].置_n (11)\n"
            "    arr [1].ar [2].置_n (22)\n"
            "    标准输出 (, “pre”)\n"
            "    arr [1] ＝ 造包 ()\n"
            "    标准输出 (, “|” ＋ 到文本 (arr [1].ca.取_n ()) ＋ “,” ＋ "
            "arr [1].t ＋ “,” ＋ 到文本 (取字节集长度 (arr [1].b)) ＋ "
            "“,” ＋ 到文本 (arr [1].ar [1].取_n ()) ＋ “,” ＋ "
            "到文本 (arr [1].ar [2].取_n ()) ＋ “|”)\n"
            "    返回 (0)\n");
        if (status.ok()) {
            status = w20c2c_compile_run(
                "r24_owned_struct_fields_order", project,
                "[C0][C0][C0]pre[C0][C0][C0][D41][D1][D2]"
                "[D7][D11][D22]|41,T,2,1,2|[D41][D1][D2]");
        }
    }
    if (status.ok()) {
        // a3_struct_assign_member：成员数组 o.arr[1] = 造包 ()。
        const std::string project =
            common::path_join(directory, "member");
        status = w20c1_class_struct_write_project(
            project, "R24 Owned 成员数组单元素赋值",
            ".版本 2\n"
            ".数据类型 包, 公开\n"
            ".成员 c, 计数\n"
            ".成员 t, 文本型\n"
            ".数据类型 容器, 公开\n"
            ".成员 arr, 包, , “1”\n",
            {{count_file, kR24CountClass}},
            "\n"
            ".子程序 造包, 包\n"
            ".局部变量 p, 包\n"
            "    p.c.置_n (41)\n"
            "    p.t ＝ “T”\n"
            "    返回 (p)\n"
            ".子程序 _启动子程序, 整数型, , 启动\n"
            ".局部变量 o, 容器\n"
            "    o.arr [1].c.置_n (7)\n"
            "    o.arr [1].t ＝ “old”\n"
            "    标准输出 (, “pre”)\n"
            "    o.arr [1] ＝ 造包 ()\n"
            "    标准输出 (, “|” ＋ 到文本 (o.arr [1].c.取_n ()) ＋ “,” ＋ "
            "o.arr [1].t ＋ “|”)\n"
            "    返回 (0)\n");
        if (status.ok()) {
            status = w20c2c_compile_run(
                "r24_owned_struct_member", project,
                "[C0]pre[C0][D41][D7]|41,T|[D41]");
        }
    }
    if (status.ok()) {
        // a3_struct_assign_bin：计数 + 字节集字段。
        const std::string project = common::path_join(directory, "bin");
        status = w20c1_class_struct_write_project(
            project, "R24 Owned 结构字节集字段",
            ".版本 2\n"
            ".数据类型 包, 公开\n"
            ".成员 c, 计数\n"
            ".成员 b, 字节集\n",
            {{count_file, kR24CountClass}},
            "\n"
            ".子程序 造包, 包\n"
            ".局部变量 p, 包\n"
            "    p.c.置_n (41)\n"
            "    p.b ＝ { 1, 2, 3, 4 }\n"
            "    返回 (p)\n"
            ".子程序 _启动子程序, 整数型, , 启动\n"
            ".局部变量 arr, 包, , “1”\n"
            "    arr [1].c.置_n (7)\n"
            "    arr [1].b ＝ { 9, 9 }\n"
            "    标准输出 (, “pre”)\n"
            "    arr [1] ＝ 造包 ()\n"
            "    标准输出 (, “|” ＋ 到文本 (arr [1].c.取_n ()) ＋ “,” ＋ "
            "到文本 (取字节集长度 (arr [1].b)) ＋ “|”)\n"
            "    返回 (0)\n");
        if (status.ok()) {
            status = w20c2c_compile_run(
                "r24_owned_struct_bin", project,
                "[C0]pre[C0][D41][D7]|41,4|[D41]");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// F：组件型方法返回窗口单元命令（C22-4，R22-R2 §2.4）。
//
// ECL 1.2.5.7 静态编译同源工程（tmp/r22-r2/win-ret/）成功，运行
// m_ret.txt=GBK「按钮」、m_done.txt=ok、rc=0；被调方 `取按钮` 直接转发
// EDX:EAX={obj,unit}，类型检查 `cmp ecx,0x0001000B` / MReportError(5) 在
// 被调方内完成。ecxx 同一工程 COFF exe 与 link-image --module 都必须
// 生成该检查并通过运行对拍。
Status test_r22_unit_result_component_return() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r22_unit_ret: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "project");
    const std::string marker_ret =
        common::path_join(directory, "m_ret.txt");
    const std::string marker_done =
        common::path_join(directory, "m_done.txt");
    const std::string form =
        "{\n"
        "    \"备注\": \"\",\n"
        "    \"鼠标指针\": \"00000000\",\n"
        "    \"组件类型\": \"窗口\",\n"
        "    \"禁止\": false,\n"
        "    \"属性\": {},\n"
        "    \"高度\": 250,\n"
        "    \"宽度\": 380,\n"
        "    \"左边\": 50,\n"
        "    \"名称\": \"窗口1\",\n"
        "    \"标记\": \"\",\n"
        "    \"顶边\": 50,\n"
        "    \"可视\": true,\n"
        "    \"可获焦点\": false,\n"
        "    \"类名\": \"窗口程序集_窗口1\",\n"
        "    \"菜单\": [],\n"
        "    \"子控件\": [{\"备注\": \"\", \"鼠标指针\": \"00000000\", "
        "\"组件类型\": \"按钮\", \"禁止\": false, \"属性\": {}, "
        "\"高度\": 40, \"宽度\": 88, \"左边\": 216, \"名称\": \"按钮1\", "
        "\"标记\": \"1\", \"顶边\": 96, \"可视\": true, "
        "\"可获焦点\": true, \"子控件\": []}]\n"
        "}";
    const std::string window_code =
        ".子程序 _窗口1_创建完毕\n"
        ".局部变量 b, 按钮\n"
        "    b ＝ 取按钮 ()\n"
        "    写到文件 (\"" +
        marker_ret +
        "\", 到字节集 (b.标题))\n"
        "    写到文件 (\"" +
        marker_done +
        "\", 到字节集 (“ok”))\n"
        "    销毁 ()\n"
        ".子程序 取按钮, 按钮\n"
        "    返回 (取标记组件 (1))\n";
    Status status = w24_write_project(project, form, window_code,
                                      "    载入 (窗口1, , 真)\n");
    const std::string e_path =
        common::path_join(directory, "r22_unit_ret.e");
    const std::string exe_path =
        common::path_join(directory, "r22_unit_ret.exe");
    const std::string dump_prefix =
        common::path_join(directory, "r22_unit_ret");
    CliResult build;
    if (status.ok()) {
        status = w24_compile_window_project(project, e_path, exe_path,
                                            dump_prefix, build);
    }
    // COFF 通道：运行输出与 ECL 一致的 marker。
    if (status.ok()) {
        int exit_code = -1;
        std::string stdout_bytes;
        status = run_executable_capture(exe_path, exit_code, stdout_bytes);
        if (status.ok() && exit_code != 0) {
            status = fail("r22_unit_ret: exe exit code " +
                          std::to_string(exit_code));
        }
        if (status.ok() && !stdout_bytes.empty()) {
            status = fail("r22_unit_ret: 意外 stdout " +
                          w18_escape(stdout_bytes));
        }
    }
    if (status.ok()) {
        auto ret = common::read_all(marker_ret);
        auto gbk = common::utf8_to_gbk("按钮");
        if (!ret.ok()) {
            status = ret.status();
        } else if (!gbk.ok()) {
            status = gbk.status();
        } else if (std::string(ret.value().begin(), ret.value().end()) !=
                   gbk.value()) {
            status = fail("r22_unit_ret: m_ret.txt 不是 GBK「按钮」: " +
                          w18_escape(std::string(ret.value().begin(),
                                                  ret.value().end())));
        }
    }
    if (status.ok()) {
        auto done = common::read_all(marker_done);
        if (!done.ok()) {
            status = done.status();
        } else if (std::string(done.value().begin(), done.value().end()) !=
                   "ok") {
            status = fail("r22_unit_ret: m_done.txt != ok");
        }
    }
    // LinkImage 通道（--module）：生成成功，映像内包含
    // push obj / push unit / cmp ecx,0x0001000B 的检查序列。
    if (status.ok()) {
        const std::string bin_path =
            common::path_join(directory, "r22_unit_ret.bin");
        const CliResult image =
            run_cli({"link-image", "--module", "--dump", e_path, bin_path});
        if (image.code != 0) {
            status = fail("r22_unit_ret: link-image code=" +
                          std::to_string(image.code) + " err=" + image.err);
        } else if (image.out.find("library: krnln") == std::string::npos) {
            status = fail("r22_unit_ret: link-image 缺少 krnln 库表: " +
                          image.out);
        } else {
            auto bytes = common::read_all(bin_path);
            if (!bytes.ok()) {
                status = bytes.status();
            } else {
                const std::vector<std::uint8_t> needle = {
                    0x50, 0x52, 0x81, 0xF9, 0x0B, 0x00, 0x01, 0x00};
                if (std::search(bytes.value().begin(), bytes.value().end(),
                                needle.begin(), needle.end()) ==
                    bytes.value().end()) {
                    status = fail(
                        "r22_unit_ret: LinkImage 映像缺少组件类型检查序列");
                }
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// C24-6（R24-R1 A2）：发布期未引用局部完全不分配（无栈槽/零初始化/
// 构造/析构；ECL 1.2.5.7 静态编译 marker 见 tmp/r24-r1/summary.txt）。
// 一个工程覆盖：
//   未引用类局部        `[C0]|1[D1]`
//   未引用结构局部      `|3`（类字段不构造）
//   未引用数组局部      `|5`（元素不构造）
//   取变量地址          `[C0][C0]|1,A[D1][D0]`（地址算引用，保留）
//   发布版调试实参      `[C0]|1[D1]`（`调试输出` 实参不求值 → 裁掉 u）
//   未引用静态类局部    `[C0]|1[D1]`（无数据槽/启动构造/退出析构）
Status test_r24_unused_local_trim() {
    // `取变量地址` 来自 spec；元数据不可用时跳过（本机基线均安装）。
    auto spec = libmeta::load_library("spec");
    if (!spec.ok()) return {};
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r24 trim: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "trim");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"r24_unused_local_trim\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"R24 未引用局部裁剪\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\", \"spec\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string main_text =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".支持库 spec\n"
        ".程序集 main, , R24 未引用局部裁剪\n"
        ".数据类型 包, 公开\n"
        ".成员 c, 计数\n"
        ".成员 t, 文本型\n"
        "\n"
        ".子程序 用类, , , 未引用类局部\n"
        ".局部变量 a, 计数\n"
        ".局部变量 u, 计数\n"
        "    a.置_n (1)\n"
        "    标准输出 (, “|” ＋ 到文本 (a.取_n ()))\n"
        "\n"
        ".子程序 用结构, , , 未引用结构局部\n"
        ".局部变量 x, 整数型\n"
        ".局部变量 u, 包\n"
        "    x ＝ 3\n"
        "    标准输出 (, “|” ＋ 到文本 (x))\n"
        "\n"
        ".子程序 用数组, , , 未引用数组局部\n"
        ".局部变量 x, 整数型\n"
        ".局部变量 arr, 计数, , “2”\n"
        "    x ＝ 5\n"
        "    标准输出 (, “|” ＋ 到文本 (x))\n"
        "\n"
        ".子程序 取地址, , , 取变量地址算引用\n"
        ".局部变量 a, 计数\n"
        ".局部变量 u, 计数\n"
        ".局部变量 p, 整数型\n"
        "    a.置_n (1)\n"
        "    p ＝ 取变量地址 (u)\n"
        "    标准输出 (, “|” ＋ 到文本 (a.取_n ()) ＋ “,”)\n"
        "    .如果真 (p ≠ 0)\n"
        "        标准输出 (, “A”)\n"
        "    .如果真结束\n"
        "\n"
        ".子程序 调试引用, , , 发布版调试实参不算引用\n"
        ".局部变量 a, 计数\n"
        ".局部变量 u, 计数\n"
        "    a.置_n (1)\n"
        "    调试输出 (u.取_n ())\n"
        "    标准输出 (, “|” ＋ 到文本 (a.取_n ()))\n"
        "\n"
        ".子程序 静态未用, , , 未引用静态类局部\n"
        ".局部变量 a, 计数\n"
        ".局部变量 u, 计数, 静态\n"
        "    a.置_n (1)\n"
        "    标准输出 (, “|” ＋ 到文本 (a.取_n ()))\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , 启动\n"
        "    用类 ()\n"
        "    用结构 ()\n"
        "    用数组 ()\n"
        "    取地址 ()\n"
        "    调试引用 ()\n"
        "    静态未用 ()\n"
        "    返回 (0)\n";
    Status status = w13b_write_project(
        project,
        {{"配置.config.json", config},
         {"代码/main.static.e.txt", main_text},
         {"代码/计数.class.e.txt", kR24CountClass}});
    if (status.ok()) {
        status = w20c2c_compile_run(
            "r24_unused_local_trim", project,
            "[C0]|1[D1]|3|5[C0][C0]|1,A[D1][D0][C0]|1[D1][C0]|1[D1]");
    }
    remove_directory_tree(directory);
    return status;
}

// C25-1（R24-R1 A2-2 残余）：发布期裁剪感知的静态局部构造/析构。
// ECL 1.2.5.7 静态编译实测（tmp/r25-c1/c1_combined，rc=1 为成功）：
//   * 只被 `调试输出` 实参引用的静态类 → 不构造/不析构；
//   * 只在 `.如果真 (是否为调试版 ())` 死分支引用的静态类 → 不构造；
//   * 正常引用的静态类 → 启动构造、进程退出析构（`[D5]`）；
//   * `_临时子程序` 体内的静态类 → 发布版方法体不编译，不构造。
// 期望 `[C0][C0]A1[D1][C0]B1[D1][C0]C1,5[D1][D5]`：唯一的启动静态
// 构造是 `静态正常.u`；没有 TEMP、没有多余的 `[C0]/[D0]`。
Status test_r25_static_local_trim() {
    // `调试输出` 来自 spec；元数据不可用时跳过（本机基线均安装）。
    auto spec = libmeta::load_library("spec");
    if (!spec.ok()) return {};
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r25 static trim: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "statictrim");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"r25_static_local_trim\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"C25-1 静态局部发布期裁剪\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\", \"spec\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string main_text =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".支持库 spec\n"
        ".程序集 main, , C25 静态局部发布期裁剪\n"
        "\n"
        ".子程序 静态调试, , , 只在调试实参出现\n"
        ".局部变量 a, 计数\n"
        ".局部变量 u, 计数, 静态\n"
        "    a.置_n (1)\n"
        "    调试输出 (u.取_n ())\n"
        "    标准输出 (, “A” ＋ 到文本 (a.取_n ()))\n"
        "\n"
        ".子程序 静态死分支, , , 只在死分支出现\n"
        ".局部变量 a, 计数\n"
        ".局部变量 u, 计数, 静态\n"
        "    a.置_n (1)\n"
        "    .如果真 (是否为调试版 ())\n"
        "        u.置_n (9)\n"
        "    .如果真结束\n"
        "    标准输出 (, “B” ＋ 到文本 (a.取_n ()))\n"
        "\n"
        ".子程序 静态正常, , , 正常引用\n"
        ".局部变量 a, 计数\n"
        ".局部变量 u, 计数, 静态\n"
        "    a.置_n (1)\n"
        "    u.置_n (5)\n"
        "    标准输出 (, “C” ＋ 到文本 (a.取_n ()) ＋ “,” ＋ 到文本 (u.取_n ()))\n"
        "\n"
        ".子程序 _临时子程序, , , 临时\n"
        ".局部变量 u, 计数, 静态\n"
        "    u.置_n (7)\n"
        "    标准输出 (, “TEMP”)\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , 启动\n"
        "    静态调试 ()\n"
        "    静态死分支 ()\n"
        "    静态正常 ()\n"
        "    _临时子程序 ()\n"
        "    返回 (0)\n";
    Status status = w13b_write_project(
        project,
        {{"配置.config.json", config},
         {"代码/main.static.e.txt", main_text},
         {"代码/计数.class.e.txt", kR24CountClass}});
    if (status.ok()) {
        status = w20c2c_compile_run(
            "r25_static_local_trim", project,
            "[C0][C0]A1[D1][C0]B1[D1][C0]C1,5[D1][D5]");
    }
    remove_directory_tree(directory);
    return status;
}

constexpr TestCase kR22Tests[] = {
    {"r22_class_covariant", TestGroup::kCodegen,
     &test_r22_class_covariant},
    {"r22_unit_result_component_return", TestGroup::kCodegen,
     &test_r22_unit_result_component_return},
    {"r22_owned_class_temp", TestGroup::kCodegen,
     &test_r22_owned_class_temp},
    {"r22_owned_struct_temp", TestGroup::kCodegen,
     &test_r22_owned_struct_temp},
    {"r22_owned_class_assign", TestGroup::kCodegen,
     &test_r22_owned_class_assign},
    {"r22_component_insert_delete", TestGroup::kCodegen,
     &test_r22_component_insert_delete},
    {"r22_member_array_dynamic", TestGroup::kCodegen,
     &test_r22_member_array_dynamic_matrix},
    {"r22_local_cleanup_first_use", TestGroup::kCodegen,
     &test_r22_local_cleanup_first_use},
};

constexpr TestCase kR24Tests[] = {
    // C24-3：Owned 结构临时值作数组单元素赋值（所有权转移）。
    {"r24_owned_struct_element_assign", TestGroup::kCodegen,
     &test_r24_owned_struct_element_assign},
    // C24-6：未引用局部裁剪（A2）。
    {"r24_unused_local_trim", TestGroup::kCodegen,
     &test_r24_unused_local_trim},
};

constexpr TestCase kR25Tests[] = {
    // C25-1：静态局部发布期裁剪（调试实参/死分支/临时子程序）。
    {"r25_static_local_trim", TestGroup::kCodegen,
     &test_r25_static_local_trim},
};

constexpr TestCase kR13P2Tests[] = {
    {"isempty_optional_array", TestGroup::kCodegen,
     &test_r13_p2_isempty_optional_array, true},
};

constexpr TestCase kC10B1Tests[] = {
    // C10-4b-1：`o.读属性(...).取字节集()` t2e → .e → exe 成功；平铺 10029。
    {"chain_receiver", TestGroup::kCodegen, &test_c104b1_chain_receiver_e2e},
};

constexpr TestCase kB100Q4Tests[] = {
    // B100 R3 Q4（ECL 1.2.5.7 实测 docs/reference/b100r3-diag-probes.md §4）。
    {"b100q4_choose_const_fold", TestGroup::kCodegen,
     &test_b100q4_choose_const_fold},
    {"b100q4_choose_const_oob", TestGroup::kCodegen,
     &test_b100q4_choose_const_oob},
    {"b100q4_choose_var_mixed_10084", TestGroup::kCodegen,
     &test_b100q4_choose_var_mixed_10084},
    {"b100q4_choose_const_selected_10044", TestGroup::kCodegen,
     &test_b100q4_choose_const_selected_10044},
    {"b100q4_choose_mixed_runtime", TestGroup::kCodegen,
     &test_b100q4_choose_mixed_runtime},
    {"b100q4_multi_const_idx2_10044", TestGroup::kCodegen,
     &test_b100q4_multi_const_idx2_10044},
};

// B101：字面量数组 `＝/≠` 运行期按长度+逐元素数值比较（编译期折叠）。
constexpr TestCase kB101Tests[] = {
    {"b101_literal_array_compare_runtime", TestGroup::kCodegen,
     &test_b101_literal_array_compare_runtime},
};

// B100-T9：bit16 RECEIVE_VAR_OR_ARRAY 接受数值算术临时表达式（ECL 1.2.5.7
// 实测：8B Double 临时槽、槽地址作为接收变量、写回丢弃）。
constexpr TestCase kT9Tests[] = {
    {"t9_receive_temp_expr_abi", TestGroup::kCodegen,
     &test_t9_receive_temp_expr_abi},
    {"t9_ubound_temp_expr", TestGroup::kCodegen, &test_t9_ubound_temp_expr},
    {"t9_xchg_temp_expr", TestGroup::kCodegen, &test_t9_xchg_temp_expr},
    {"t9_read_temp_expr", TestGroup::kCodegen,
     &test_t9_read_temp_expr_runtime, true},
    {"t9_xchg_temp_expr_run", TestGroup::kCodegen,
     &test_t9_xchg_temp_expr_runtime, true},
    {"t9_force_xchg_temp_expr", TestGroup::kCodegen,
     &test_t9_force_xchg_temp_expr_runtime, true},
    {"t9_ref_temp_expr", TestGroup::kCodegen,
     &test_t9_ref_temp_expr_codegen, true},
    // B100-R8 Q1：只有含 `强制交换变量` 的方法才启用 HeapValidate 门控
    // 清理；普通方法保持 `_krnl_MFree` 原字节。
    {"b100r8_force_xchg_cleanup_scope", TestGroup::kCodegen,
     &test_b100r8_force_xchg_cleanup_scope},
};

void RegisterExecTests(TestRegistry& registry) {
    registry.add("W18", kW18Tests);
    registry.add("W19", kW19Tests);
    registry.add("W20A", kW20ATests);
    registry.add("W20B1", kW20B1Tests);
    registry.add("W20C1", kW20C1Tests);
    registry.add("W20D", kW20DTests);
    registry.add("W20C2A", kW20C2ATests);
    registry.add("W20C2B", kW20C2BTests);
    registry.add("W20C3A", kW20C3ATests);
    registry.add("W20C3B", kW20C3BTests);
    registry.add("W20C4", kW20C4Tests);
    registry.add("C10B1", kC10B1Tests);
    registry.add("B100Q4", kB100Q4Tests);
    registry.add("B101", kB101Tests);
    registry.add("R13P2", kR13P2Tests);
    registry.add("R22", kR22Tests);
    registry.add("R24", kR24Tests);
    registry.add("R25", kR25Tests);
    registry.add("RB", kRBacklogTests);
    registry.add("T9", kT9Tests);
}

}  // namespace detail
}  // namespace ecxx::cli
