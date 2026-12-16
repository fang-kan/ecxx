// ecxx — test_internal.h 批 51：test_codegen/test_e2e 拆分共享 helper
// 仅声明/定义两个测试 TU 拆分后跨文件共用的 helper；语义与拆分前一致。
#pragma once

#include "cli/tests/self_test_common.h"

#include "bind/module_import.h"
#include "codegen/elf_loader.h"
#include "codegen/epk_runtime.h"
#include "codegen/link_image.h"
#include "codegen/link_plan.h"
#include "codegen/method_codegen.h"
#include "codegen/method_codegen_internal.h"
#include "codegen/loader.h"
#include "codegen/static_libs.h"
#include "codegen/type_table.h"
#include "container/container.h"
#include "libmeta/reader.h"
#include "model/program_segment.h"
#include "text/project_meta.h"
#include "window/krnln/krnln_backend.h"
#include "writer/epk_decl.h"
#include "writer/program_writer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <utility>

namespace ecxx::cli {
namespace detail {

Status count_u64(std::size_t& count, std::uint64_t actual,
                 std::uint64_t expected, std::string_view what);

Status count_bytes(std::size_t& count, std::span<const std::uint8_t> actual,
                   std::span<const std::uint8_t> expected,
                   std::string_view what);

struct ParsedCoffSymbol {
    std::string name;
    std::uint32_t value = 0;
    std::int16_t section_number = 0;
    std::uint16_t type = 0;
    std::uint8_t storage_class = 0;
};

struct ParsedCoffRelocation {
    std::uint32_t offset = 0;
    std::uint32_t symbol_index = 0;
    std::uint16_t type = 0;
};

struct ParsedCoffSection {
    std::string name;
    std::uint32_t characteristics = 0;
    std::vector<std::uint8_t> data;
    std::vector<ParsedCoffRelocation> relocations;
};

struct ParsedCoff {
    std::uint16_t machine = 0;
    std::uint16_t section_count = 0;
    std::uint32_t timestamp = 0;
    std::uint32_t symbol_table_pointer = 0;
    std::uint32_t symbol_count = 0;
    std::uint16_t optional_header_size = 0;
    std::uint16_t characteristics = 0;
    std::uint32_t string_table_size = 0;
    std::vector<ParsedCoffSection> sections;
    std::vector<ParsedCoffSymbol> symbols;
};

bool read_u16_at(std::span<const std::uint8_t> bytes, std::size_t offset,
                 std::uint16_t& value);

bool read_u32_at(std::span<const std::uint8_t> bytes, std::size_t offset,
                 std::uint32_t& value);

common::Result<ParsedCoff> parse_coff_object(
    std::span<const std::uint8_t> bytes);

std::size_t coff_find_symbol(const ParsedCoff& coff, std::string_view name);

std::string relocation_target_name(const ParsedCoff& coff,
                                   const ParsedCoffRelocation& relocation);

extern W17Stats g_w17_stats;

std::uint64_t w17_double_bits(double value);

ast::ExprId w17_int_literal(ast::AstBuilder& builder, std::int64_t value);

ast::ExprId w17_double_literal(ast::AstBuilder& builder, double value);

ast::ExprId w17_variable(ast::AstBuilder& builder, std::uint32_t tag);

ast::ExprId w17_binary(ast::AstBuilder& builder, std::uint16_t op,
                       ast::ExprId left, ast::ExprId right);

ast::ExprId w17_core_call(ast::AstBuilder& builder, std::uint32_t op,
                          const std::vector<ast::ExprId>& args);

ast::StmtId w17_assign(ast::AstBuilder& builder, ast::ExprId lhs,
                       ast::ExprId rhs);

ast::StmtId w17_return(ast::AstBuilder& builder, ast::ExprId value);

ast::StmtId w17_block(ast::AstBuilder& builder,
                      const std::vector<ast::StmtId>& statements);

ast::VarDecl w17_var_decl(ast::AstBuilder& builder, std::uint32_t tag,
                          std::uint32_t type, std::string_view name);

struct W17JitMemory {
    void* code = nullptr;
    void* data = nullptr;
    // 方法级常量块（文本/数组字面量）的后备存储；fixup 指向这里的缓冲。
    std::vector<std::vector<std::uint8_t>> constants;

    ~W17JitMemory() {
        if (code != nullptr) VirtualFree(code, 0, MEM_RELEASE);
        if (data != nullptr) VirtualFree(data, 0, MEM_RELEASE);
    }
};

extern "C" int ecxx_jit_invoke0(void* fn);

extern "C" int ecxx_jit_invoke1(void* fn, int value);

extern "C" void* ecxx_jit_invoke_eax(void* fn, void* argument);

extern "C" std::int64_t ecxx_jit_invoke_i64(void* fn);

extern "C" double ecxx_jit_invoke_d(void* fn);

extern "C" int ecxx_jit_invoke_ptri(void* fn, const void* ptr, int value);

extern "C" int ecxx_jit_invoke_ll3(void* fn, long long a, long long b,
                                   long long c);

// 三个 long long 实参、返回 long long（EDX:EAX）的 JIT 调用器：验证
// 长整数表达式的完整 8B 结果/进位。
extern "C" std::int64_t ecxx_jit_invoke_i64_ll3(void* fn, long long a,
                                                 long long b, long long c);

extern "C" int ecxx_jit_invoke3i(void* fn, int a, int b, int c);

// B98 方案 B：以 EAX=env 直接调用语句型闭包，回收 EAX/EDX/ECX 三元组。
extern "C" void ecxx_jit_invoke_closure(void* fn, void* env,
                                        std::uint32_t out[3]);

const codegen::DataVariable* w17_find_symbol(
    const codegen::ProgramDataLayout& layout, std::string_view symbol);

extern std::int32_t g_w17_free_count;

extern void* g_w17_last_free_pointer;

// W9：JIT 的 `_krnl_MMalloc` 替身调用计数（NULL 文本复制分支不得分配）。
extern std::int32_t g_w17_malloc_count;

// W9：ECL econst 常量区（如复制 helper 返回的 `__ecxx_subptr_empty_text`）
// 不是堆块，krnln `_krnl_MFree` 会跳过；JIT 替身同样必须跳过（只计数），
// 否则会 std::free 掉 COFF 数据节指针。
void w17_jit_add_constant_zone(void* begin, std::size_t size);
void w17_jit_clear_constant_zones();
extern std::int32_t g_w17_constant_free_hits;

extern "C" void* ecxx_jit_malloc(std::uint32_t size);

extern "C" void ecxx_jit_free(void* pointer);

// C98-1：JIT 的 `_krnl_MFree` 替身对“外部块”的保护。登记后的指针（用例用
// HeapAlloc 分配，HeapValidate 才可验证）若被方法/thunk 释放，只记录到
// g_w17_freed_external_pointer 而不真正 free，避免 HeapAlloc 指针进入 CRT
// free 导致用例进程崩溃；用例据此断言“外部原始块绝不释放”。
void w17_jit_protect_external(void* pointer);
void w17_jit_clear_external();

extern void* g_w17_freed_external_pointer;

extern "C" std::uint32_t ecxx_jit_other_help(std::uint32_t, void*,
                                             std::uint32_t);

extern "C" void* ecxx_jit_realloc(void* old_block, std::uint32_t size);

struct EcxxJitMdata {
    std::uint32_t lo;
    std::uint32_t hi;
    std::uint32_t dt;
};

extern std::int32_t g_w17_fn_str_count;

extern "C" std::int32_t ecxx_jit_fn_str(void* ret, std::int32_t,
                                        void* /*args*/);

extern "C" std::int32_t ecxx_jit_variant_copy(void* ret, std::int32_t argc,
                                              void* args);

extern std::int32_t g_w17_variant_clear_count;

extern std::int32_t g_w17_get_property_count;

extern "C" std::int32_t ecxx_jit_variant_clear(void* ret, std::int32_t argc,
                                               void* args);

extern "C" std::int32_t ecxx_jit_idiv(void* ret, std::int32_t argc,
                                      void* args);

extern "C" std::int32_t ecxx_jit_mod(void* ret, std::int32_t argc,
                                     void* args);

extern "C" std::int32_t ecxx_jit_obj_get_property(void* ret,
                                                  std::int32_t argc,
                                                  void* args);

extern std::int32_t g_w22_array_error_code;

extern "C" void ecxx_jit_report_error(std::int32_t code, std::int32_t,
                                      std::int32_t);

extern "C" void ecxx_jit_exit_process(std::int32_t);

inline const void* g_r21_dll_arg = nullptr;

extern std::size_t g_r21_dll_calls;

extern std::int32_t g_r21_dll_result;

extern "C" std::int32_t __stdcall ecxx_jit_call_dll_cmd(const void* arg0);

struct B3ReceiveRecord {
    std::uint32_t lo = 0;
    std::uint32_t hi = 0;
    std::uint32_t dt = 0;
};

extern B3ReceiveRecord g_b3_receive[2];

extern std::int32_t g_b3_receive_count;

extern "C" std::int32_t ecxx_jit_b3_receive(void* ret, std::int32_t argc,
                                            void* args);

extern "C" std::int32_t ecxx_jit_b3_window_target();

inline constexpr std::uint32_t kJitComponentObj = 0x1111AAAAu;

inline constexpr std::uint32_t kJitComponentUnit = 0x2222BBBBu;

extern std::uint64_t (*g_ecxx_jit_component_target)();

extern "C" std::uint64_t ecxx_jit_component_return();

extern "C" std::uint64_t ecxx_jit_component_const();

extern std::uint32_t g_ecxx_jit_component_obj;

extern std::uint32_t g_ecxx_jit_component_unit;

extern std::int32_t g_ecxx_jit_component_args;

extern "C" std::int32_t ecxx_jit_component_record(std::uint32_t obj,
                                                  std::uint32_t unit);

extern std::uint32_t g_ecxx_jit_component_ref_addr;

extern std::uint32_t g_ecxx_jit_component_ref_lo;

extern std::uint32_t g_ecxx_jit_component_ref_hi;

extern "C" std::uint64_t ecxx_jit_component_ref_echo(std::uint32_t address);

// 批 101e：`参考 通用型 可空` 实参帧探针（cdecl: [esp+4]=4B 地址,
// [esp+8]=存在标志）。记录后返回 flag/present 位掩码。
extern std::int32_t g_ecxx_jit_b101e_flag;
extern std::uint32_t g_ecxx_jit_b101e_ptr;
extern std::int32_t g_ecxx_jit_b101e_lo;
extern "C" std::int32_t ecxx_jit_b101e_refall_opt_probe(void* p,
                                                       std::int32_t flag);

extern std::int32_t g_ecxx_jit_get_connection_argc;

extern "C" std::int32_t ecxx_jit_edb_get_connection(void* ret,
                                                    std::int32_t argc,
                                                    void* args);

extern EcxxJitMdata g_ecxx_jit_lib_mdata[2];

extern std::int32_t g_ecxx_jit_lib_argc;

extern "C" std::int32_t ecxx_jit_edb_set_connection(void* ret,
                                                    std::int32_t argc,
                                                    void* args);

extern std::int32_t g_edb_close_argc;

extern EcxxJitMdata g_edb_close_mdata[2];

extern "C" std::int32_t ecxx_jit_edb_close_rs(void* ret, std::int32_t argc,
                                              void* args);

extern std::int32_t g_w22_prop_read_obj;

extern std::int32_t g_w22_prop_read_unit;

extern std::int32_t g_w22_prop_read_index;

extern std::int32_t g_w22_prop_read_flag;

extern std::int32_t g_w22_prop_read_count;

extern std::int32_t g_w22_prop_write_obj;

extern std::int32_t g_w22_prop_write_unit;

extern std::int32_t g_w22_prop_write_index;

extern std::int32_t g_w22_prop_write_flag;

extern std::int32_t g_w22_prop_write_lo;

extern std::int32_t g_w22_prop_write_hi;

extern std::int32_t g_w22_prop_write_count;

extern "C" std::int32_t ecxx_jit_read_property(std::int32_t obj,
                                               std::int32_t unit,
                                               std::int32_t index,
                                               std::int32_t flag);

extern "C" void ecxx_jit_write_property(std::int32_t obj, std::int32_t unit,
                                        std::int32_t index,
                                        std::int32_t flag,
                                        std::int32_t lo,
                                        std::int32_t hi);

Status w17_prepare(codegen::GeneratedMethod& generated,
                   const codegen::ProgramDataLayout& layout,
                   W17JitMemory& memory);

Status w17_generate(ast::Program& program, codegen::GeneratedMethod& generated,
                    codegen::ProgramDataLayout& layout);

Status w17_run_int(ast::Program& program, int& result);

Status w17_run_int_arg(ast::Program& program, int argument, int& result);

Status w17_run_long(ast::Program& program, std::int64_t& result);

Status w22_run_int_with_globals(ast::Program& program, int& result);

ast::ExprId w22_member(ast::AstBuilder& builder, std::uint32_t base_tag,
                       std::uint32_t member_tag);

struct W20c1FieldSpec {
    std::uint32_t tag;
    std::uint32_t type;
    const char* name;
};

std::uint32_t w20c1_add_type(ast::Program& program,
                             ast::AstBuilder& builder,
                             std::uint32_t type_tag, std::string_view name,
                             const std::vector<W20c1FieldSpec>& fields);

ast::ExprId w20c1_member(ast::AstBuilder& builder, std::uint32_t base_tag,
                         std::uint32_t member_tag, std::string_view name);

ast::ExprId w22_member_of(ast::AstBuilder& builder, ast::ExprId base,
                          std::uint32_t member_tag);

ast::ExprId w22_index_const(ast::AstBuilder& builder, ast::ExprId base,
                            std::uint32_t index);

ast::ExprId w25_text_literal(ast::AstBuilder& builder,
                             std::string_view text);

ast::ExprId w25_member_expr(ast::AstBuilder& builder, ast::ExprId base,
                            std::uint32_t member_tag,
                            std::uint32_t receiver_type);

bool w25_has_u32(const codegen::GeneratedMethod& code, std::uint32_t value);

bool w25_has_fixup(const codegen::GeneratedMethod& code,
                   std::string_view symbol);

std::size_t w25_count_fixups(const codegen::GeneratedMethod& code,
                             std::string_view symbol);

std::size_t w25_count_u32(const codegen::GeneratedMethod& code,
                          std::uint32_t value);

struct W25WindowFixture {
    std::vector<window::WindowVariableRef> refs;
    ast::Window window;
};

W25WindowFixture w25_window_fixture(ast::AstBuilder& builder,
                                    std::uint32_t asm_tag);

ast::RefId w50_method_ref(ast::AstBuilder& builder, std::uint32_t method_tag);

ast::ExprId w50_user_call(ast::AstBuilder& builder, std::uint32_t method_tag,
                          ast::ExprId receiver,
                          const std::vector<ast::ExprId>& args);

ast::StmtId w50_user_call_stmt(ast::AstBuilder& builder,
                               std::uint32_t method_tag,
                               ast::ExprId receiver,
                               const std::vector<ast::ExprId>& args);

codegen::UserMethodTable w50_user_table(const ast::Program& program);

inline ast::VarDecl w50_param(ast::AstBuilder& builder, std::uint32_t tag,
                       std::uint32_t type, std::string_view name,
                       std::uint32_t flags = 0) {
    ast::VarDecl decl = w17_var_decl(builder, tag, type, name);
    decl.flags = flags;
    return decl;
}

ast::ExprId w50b_bool_literal(ast::AstBuilder& builder, bool value);

ast::ExprId w50b_array_literal(ast::AstBuilder& builder,
                               const std::vector<std::int64_t>& values);

ast::ExprId w50b_index(ast::AstBuilder& builder, ast::ExprId base,
                       ast::ExprId index);

ast::ExprId w50b_select(ast::AstBuilder& builder, ast::ExprId cond,
                        ast::ExprId true_value, ast::ExprId false_value);

ast::RefId w50d_core_ref(ast::AstBuilder& builder, std::uint32_t tag);

ast::ExprId w50d_core_call(ast::AstBuilder& builder, std::uint32_t tag,
                           ast::ExprId receiver,
                           const std::vector<ast::ExprId>& args);

codegen::StaticLibraryInfo c28_krnln_with_types();

std::uint32_t c28_read_u32(std::span<const std::uint8_t> data,
                           std::size_t offset);

ast::StmtId w50e_call_stmt(ast::AstBuilder& builder, ast::RefKind kind,
                           std::uint32_t tag,
                           const std::vector<ast::ExprId>& args);

ast::ExprId w50e_call_expr(ast::AstBuilder& builder, ast::RefKind kind,
                           std::uint32_t tag,
                           const std::vector<ast::ExprId>& args);

ast::ExprId w50f_byteset_literal(ast::AstBuilder& builder,
                                 const std::vector<int>& values);

inline constexpr std::uint32_t kCretConnType = 0x00020001u;  // eDB 数据库连接

inline constexpr std::uint32_t kCretInt = 0x80000301u;

bool cret_has_edb();

bool w53_has_bytes(const codegen::GeneratedMethod& code,
                    std::initializer_list<std::uint8_t> pattern);

ast::ExprId cretb_constant_ref(ast::AstBuilder& builder, std::uint32_t tag);

inline constexpr std::uint32_t kC95All = 0x80000000u;

inline constexpr std::uint32_t kC95Text = 0x80000004u;

inline constexpr std::uint32_t kC95Double = 0x80000601u;

inline constexpr std::uint32_t kC95Int = 0x80000301u;

inline constexpr std::uint32_t kC95Callee = 0x04C95001u;

inline constexpr std::uint32_t kC95Main = 0x04C95004u;

ast::Method c95_all_callee(ast::AstBuilder& builder, std::uint32_t tag,
                           ast::ExprId body_expr);

inline ast::Method c95_main(ast::AstBuilder& builder, std::vector<ast::StmtId> body,
                     ast::Range locals = ast::Range{0, 0}) {
    ast::Method main;
    main.name = builder.intern("_启动子程序");
    main.tag = kC95Main;
    main.ret_type = kC95Int;
    main.locals = locals;
    body.push_back(w17_return(builder, w17_int_literal(builder, 0)));
    main.body = w17_block(builder, body);
    return main;
}

common::Result<codegen::GeneratedMethod> c95_generate(
    ast::Program& program, std::uint32_t method_index,
    codegen::MethodCodegenOptions options);

bool n5b_has_reg_imm32(const codegen::GeneratedMethod& code,
                       std::uint8_t opcode, std::uint32_t value);

bool n5b_has_clone_symbol(const codegen::GeneratedMethod& code);

inline constexpr std::uint32_t kN5bDate = 0x80000003u;

ast::ExprId n5b_date_literal(ast::AstBuilder& builder, double value);

ast::ConstDecl n5b_date_const(ast::AstBuilder& builder, std::uint32_t tag,
                              std::string_view name, double value);

inline constexpr std::uint32_t kC28Class = 0x49C95021u;

inline constexpr std::uint32_t kC28Make = 0x04C95021u;

inline constexpr std::uint32_t kC28Dtor = 0x04C95022u;

common::Result<codegen::GeneratedMethod> n5b_generate_class_662(
    bool borrowed, int stmt_kind);

Status w19_write_file(const std::string& path, std::string_view content);

Status w20d_build_project(const std::string& project,
                          const std::string& title,
                          const std::string& methods,
                          const std::string& startup);

Status w20d_compile_run(std::string_view label, std::string_view input,
                        std::string_view expected, std::string& actual_out);

Status w20c2a_write_project_file(const std::string& project,
                                 const std::string& relative,
                                 std::string_view content);

extern W20DStats g_w20d_stats;

extern W20C2AStats g_w20c2a_stats;

Status w20c2a_build_project(const std::string& project,
                            const std::string& title,
                            const std::string& class_file,
                            const std::string& class_body,
                            const std::string& main_code);

Status w20c2a_compile_run(std::string_view label, std::string_view input,
                          std::string_view expected, std::string& actual_out);

Status w20c2c_compile_run(std::string_view label, std::string_view input,
                          std::string_view expected);

Status w20c1_class_struct_write_project(
    const std::string& project, const std::string& title,
    const std::string& types,
    const std::vector<std::pair<std::string, std::string>>& class_files,
    const std::string& main_code);

Status w24_write_project(const std::string& project,
                         const std::string& form_json,
                         const std::string& window_code,
                         const std::string& startup_code);

bool w24_wait_file(const std::string& path, int attempts, int interval_ms);

struct W24WindowSearch {
    DWORD pid = 0;
    HWND hwnd = nullptr;
};

BOOL CALLBACK w24_enum_window_proc(HWND hwnd, LPARAM param);

HWND w24_find_main_window(DWORD pid, int attempts, int interval_ms);

struct W24ChildSearch {
    std::vector<HWND> buttons;
};

BOOL CALLBACK w24_enum_child_proc(HWND hwnd, LPARAM param);

std::vector<HWND> w24_child_buttons(HWND parent);

bool w24_click_first_menu(HWND hwnd);

bool w24_start_process(const std::string& exe_path,
                       PROCESS_INFORMATION& process);

void w24_finish_process(PROCESS_INFORMATION& process, HWND hwnd);

struct W24ProcessGuard {
    PROCESS_INFORMATION process{};
    HWND hwnd = nullptr;
    ~W24ProcessGuard() { w24_finish_process(process, hwnd); }
};

struct W24a2DialogSearch {
    DWORD pid = 0;
    int dialogs = 0;
};

BOOL CALLBACK w24a2_enum_dialog_proc(HWND hwnd, LPARAM param);

struct W24a2WindowList {
    DWORD pid = 0;
    std::vector<HWND> windows;
};

BOOL CALLBACK w24a2_enum_windows_proc(HWND hwnd, LPARAM param);

std::string w23_form_json(const std::string& window_name,
                          const std::string& assembly_name);

Status w24_compile_window_project(const std::string& project,
                                  const std::string& e_path,
                                  const std::string& exe_path,
                                  const std::string& dump_prefix,
                                  CliResult& build);

inline constexpr const char* kW25PropertyForm = R"JSON({
    "备注": "",
    "鼠标指针": "00000000",
    "组件类型": "窗口",
    "禁止": false,
    "属性": {},
    "高度": 300,
    "宽度": 400,
    "左边": 100,
    "名称": "窗口1",
    "标记": "",
    "顶边": 100,
    "可视": true,
    "可获焦点": false,
    "类名": "窗口程序集_窗口1",
    "菜单": [],
    "子控件": [
        {"备注": "", "鼠标指针": "00000000", "组件类型": "按钮", "禁止": false, "属性": {}, "高度": 30, "宽度": 80, "左边": 20, "名称": "按钮1", "标记": "", "顶边": 20, "可视": true, "可获焦点": true, "子控件": []},
        {"备注": "", "鼠标指针": "00000000", "组件类型": "编辑框", "禁止": false, "属性": {}, "高度": 30, "宽度": 120, "左边": 20, "名称": "编辑框1", "标记": "", "顶边": 60, "可视": true, "可获焦点": true, "子控件": []},
        {"备注": "", "鼠标指针": "00000000", "组件类型": "标签", "禁止": false, "属性": {}, "高度": 30, "宽度": 80, "左边": 160, "名称": "标签1", "标记": "", "顶边": 20, "可视": true, "可获焦点": false, "子控件": []},
        {"备注": "", "鼠标指针": "00000000", "组件类型": "选择框", "禁止": false, "属性": {}, "高度": 30, "宽度": 100, "左边": 160, "名称": "复选框1", "标记": "", "顶边": 60, "可视": true, "可获焦点": true, "子控件": []}
    ]
})JSON";

std::string w25_forward_slashes(std::string text);

Status w6b_copy_ec(const std::string& from, const std::string& to);

Status w6b_write_text_project(const std::string& directory,
                              const std::string& name, int program_type,
                              const std::string& modules,
                              const std::string& code);

Status w54_write_source(const std::string& project,
                        const std::string& relative,
                        const std::string& text);

Status w54_build_module_epk(const std::string& directory,
                            const std::string& name,
                            const std::string& module_code,
                            const std::string& dll_text,
                            const std::string& class_text,
                            std::string* epk_path,
                            std::string* declaration_path);

Status w54_build_consumer(const std::string& directory,
                          const std::string& name,
                          const std::string& declaration_path,
                          const std::string& epk_path,
                          const std::string& consumer_code,
                          std::string* exe_path);

const codegen::LinkImageRecordInfo* w54_find_record(
    const codegen::LinkImageSummary& summary, std::string_view name);

std::uint32_t w54_u32(const std::vector<std::uint8_t>& bytes,
                      std::size_t offset);

const char* w57_c9fix_module_code();

Status r_backlog_check_has(std::string_view label, std::string_view input,
                           std::string_view needle);

}  // namespace detail
}  // namespace ecxx::cli
