// ecxx — test_codegen_abi.cpp 尾声/常量/批2/W51-W54/ALL/662
// 批 51：自 src/cli/tests/test_codegen.cpp 纯移动拆分；测试名/注册顺序/full_only 不变。
#include "cli/tests/test_internal.h"

#include <cstring>
#include <initializer_list>

namespace ecxx::cli {
namespace detail {

// ---------- 尾声清理保存 EDX:EAX（组件/Long 返回） ----------

// 组件返回 + 结构局部：尾声的结构析构/MFree 会覆盖 EDX。返回值必须在
// 清理前整对保存、清理后恢复，否则调用方读到的 unit 高半被冲掉。
Status test_cretb_component_return_epilogue_cleanup_jit() {
    if (sizeof(void*) != 4) return {};
    if (!cret_has_edb()) return {};
    constexpr std::uint32_t kSource = 0x15100021u;
    constexpr std::uint32_t kTarget = 0x15100022u;
    constexpr std::uint32_t kLocal = 0x15100023u;
    constexpr std::uint32_t kGetterTag = 0x04100031u;
    constexpr std::uint32_t kCallerTag = 0x04100032u;
    constexpr std::uint32_t kStructTag = 0x0A100011u;
    constexpr std::uint32_t kFieldTag = 0x0B100011u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("eDB"));
    w20c1_add_type(program, builder, kStructTag, "尾清结构",
                   {{kFieldTag, kCretInt, "x"}});
    const std::uint32_t global_begin =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, kSource, kCretConnType, "g_source"));
    program.vars.push_back(
        w17_var_decl(builder, kTarget, kCretConnType, "g_target"));
    program.globals = ast::Range{global_begin, 2};
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, kLocal, kStructTag, "s"));

    ast::Method getter;
    getter.name = builder.intern("取连接");
    getter.tag = kGetterTag;
    getter.ret_type = kCretConnType;
    getter.locals = ast::Range{local_index, 1};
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
    table.methods[0].symbol = "_ecxx_component_return";
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    auto getter_code = codegen::generate_method_ex(
        program, program.methods[0], layout, options);
    if (!getter_code.ok()) return getter_code.status();
    auto caller_code = codegen::generate_method_ex(
        program, program.methods[1], layout, options);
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
        return fail("cretb_component_cleanup: 全局组件槽布局缺失");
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
        return fail("cretb_component_cleanup: 调用返回 " +
                    std::to_string(result) + " expected 1");
    }
    const auto* target_slot = reinterpret_cast<const std::uint32_t*>(
        static_cast<const std::uint8_t*>(caller_mem.data) + target->offset);
    if (target_slot[0] != kJitComponentObj ||
        target_slot[1] != kJitComponentUnit) {
        return fail("cretb_component_cleanup: 目标槽 obj/unit 错误 0x" +
                    std::to_string(target_slot[0]) + "/0x" +
                    std::to_string(target_slot[1]));
    }
    return {};
}

// 长整数返回 + 结构局部：同一尾声清理路径不得丢 EDX 高半。
Status test_cretb_long_return_epilogue_cleanup_jit() {
    if (sizeof(void*) != 4) return {};
    constexpr std::uint32_t kLocal = 0x15100031u;
    constexpr std::uint32_t kStructTag = 0x0A100021u;
    constexpr std::uint32_t kFieldTag = 0x0B100021u;
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kLong = 0x80000401u;
    // 1e15 = 0x00038D7EA4C68000：高 dword 非零，能暴露 EDX 丢失。
    constexpr std::int64_t kExpected = 1000000000000000LL;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    w20c1_add_type(program, builder, kStructTag, "尾清结构",
                   {{kFieldTag, kInt, "x"}});
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, kLocal, kStructTag, "s"));

    ast::Method method;
    method.name = builder.intern("取长整数");
    method.tag = 0x01100041u;
    method.ret_type = kLong;
    method.locals = ast::Range{local_index, 1};
    method.body = w17_block(
        builder,
        {w17_return(builder, w17_double_literal(builder, 1.0e15))});
    program.methods.push_back(method);

    std::int64_t result = 0;
    if (auto status = w17_run_long(program, result); !status.ok()) {
        return status;
    }
    if (result != kExpected) {
        return fail("cretb_long_cleanup: 返回 " + std::to_string(result) +
                    " expected " + std::to_string(kExpected));
    }
    return {};
}

// 变长内联 `＋` 链含长整数型操作数（.ec 的 3+ 实参 CallExpr 形态）。
// ECL 证据：Long 操作数经 `fild QWORD` 拓宽为 double、链式 `fadd QWORD`
// 折叠、结果 `fistp QWORD`（向零截断）回收 EDX:EAX
// （docs/reference/long-inline-add-abi.md）。JIT 用低 dword 进位与 >2^32
// 的值验证完整 8B 结果；普通整数/双精度链回归。
Status test_codegen_long_inline_add() {
    if (sizeof(void*) != 4) return {};
    constexpr std::uint32_t kLong = 0x80000401u;
    constexpr std::uint32_t kDoubleType = 0x80000601u;
    constexpr std::uint16_t kOpAdd = 19;

    // ---- 3 个 Long 形参的 `＋` 链，返回 Long ----
    {
        constexpr std::uint32_t kA = 0x257A0001u;
        constexpr std::uint32_t kB = 0x257A0002u;
        constexpr std::uint32_t kC = 0x257A0003u;
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        program.libraries.push_back(builder.intern("krnln"));
        program.vars.push_back(w50_param(builder, kA, kLong, "a"));
        program.vars.push_back(w50_param(builder, kB, kLong, "b"));
        program.vars.push_back(w50_param(builder, kC, kLong, "c"));
        ast::Method method;
        method.name = builder.intern("长整数加法链");
        method.tag = 0x047A0001u;
        method.ret_type = kLong;
        method.params = ast::Range{0, 3};
        method.body = w17_block(
            builder,
            {w17_return(
                builder,
                w17_core_call(builder, kOpAdd,
                              {w17_variable(builder, kA),
                               w17_variable(builder, kB),
                               w17_variable(builder, kC)}))});
        program.methods.push_back(method);

        codegen::GeneratedMethod generated;
        codegen::ProgramDataLayout layout;
        if (auto status = w17_generate(program, generated, layout);
            !status.ok()) {
            return fail("codegen.long_inline_add: " + status.message());
        }
        const auto has_bytes = [&generated](
                                   std::initializer_list<std::uint8_t> seq) {
            return std::search(generated.code.begin(), generated.code.end(),
                               seq.begin(), seq.end()) != generated.code.end();
        };
        // fild QWORD PTR [esp]（Long→double）、fadd QWORD PTR [esp]
        // （链式折叠）、fistp QWORD PTR [esp+8]（double→Long 回收 8B）。
        if (!has_bytes({0xDF, 0x2C, 0x24})) {
            return fail(
                "codegen.long_inline_add: 缺少 fild QWORD（Long 操作数拓宽）");
        }
        if (!has_bytes({0xDC, 0x04, 0x24})) {
            return fail("codegen.long_inline_add: 缺少 fadd QWORD 链式折叠");
        }
        if (!has_bytes({0xDF, 0x7C, 0x24, 0x08})) {
            return fail(
                "codegen.long_inline_add: 缺少 fistp QWORD（EDX:EAX 回收）");
        }
        W17JitMemory memory;
        if (auto status = w17_prepare(generated, layout, memory);
            !status.ok()) {
            return status;
        }
        struct Case {
            long long a;
            long long b;
            long long c;
            long long expected;
        };
        // 低 dword 进位（0x7FFFFFFF+1+5）、>2^32、负数。
        const Case cases[] = {
            {1, 2, 3, 6},
            {2147483647LL, 1, 5, 2147483653LL},
            {1000000000000LL, 234567890123LL, 1LL, 1234567890124LL},
            {-5, -7, 3, -9},
        };
        for (const Case& item : cases) {
            const long long actual = ecxx_jit_invoke_i64_ll3(
                memory.code, item.a, item.b, item.c);
            if (actual != item.expected) {
                return fail("codegen.long_inline_add: " +
                            std::to_string(item.a) + "＋" +
                            std::to_string(item.b) + "＋" +
                            std::to_string(item.c) + " 得到 " +
                            std::to_string(actual) + " expected " +
                            std::to_string(item.expected));
            }
        }
    }

    // ---- Long ＋ 整数字面量 ＋ Long（混合提升）----
    {
        constexpr std::uint32_t kA = 0x257A0011u;
        constexpr std::uint32_t kC = 0x257A0012u;
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        program.libraries.push_back(builder.intern("krnln"));
        program.vars.push_back(w50_param(builder, kA, kLong, "a"));
        program.vars.push_back(w50_param(builder, kC, kLong, "c"));
        ast::Method method;
        method.name = builder.intern("混合整数加法链");
        method.tag = 0x047A0011u;
        method.ret_type = kLong;
        method.params = ast::Range{0, 2};
        method.body = w17_block(
            builder,
            {w17_return(builder,
                        w17_core_call(builder, kOpAdd,
                                      {w17_variable(builder, kA),
                                       w17_int_literal(builder, 7),
                                       w17_variable(builder, kC)}))});
        program.methods.push_back(method);

        codegen::GeneratedMethod generated;
        codegen::ProgramDataLayout layout;
        if (auto status = w17_generate(program, generated, layout);
            !status.ok()) {
            return fail("codegen.long_inline_add(mixed int): " +
                        status.message());
        }
        W17JitMemory memory;
        if (auto status = w17_prepare(generated, layout, memory);
            !status.ok()) {
            return status;
        }
        // 被调方两个 Long 形参占 [ebp+8]/[ebp+0x10]，第三个实参被忽略。
        const long long actual =
            ecxx_jit_invoke_i64_ll3(memory.code, 100LL, 200LL, 0LL);
        if (actual != 307) {
            return fail("codegen.long_inline_add(mixed int): 得到 " +
                        std::to_string(actual) + " expected 307");
        }
    }

    // ---- Long ＋ Double ＋ Long（提升为 double，向零截断回 Long）----
    {
        constexpr std::uint32_t kA = 0x257A0021u;
        constexpr std::uint32_t kD = 0x257A0022u;
        constexpr std::uint32_t kC = 0x257A0023u;
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        program.libraries.push_back(builder.intern("krnln"));
        program.vars.push_back(w50_param(builder, kA, kLong, "a"));
        program.vars.push_back(w50_param(builder, kD, kDoubleType, "d"));
        program.vars.push_back(w50_param(builder, kC, kLong, "c"));
        ast::Method method;
        method.name = builder.intern("混合双精度加法链");
        method.tag = 0x047A0021u;
        method.ret_type = kLong;
        method.params = ast::Range{0, 3};
        method.body = w17_block(
            builder,
            {w17_return(
                builder,
                w17_core_call(builder, kOpAdd,
                              {w17_variable(builder, kA),
                               w17_variable(builder, kD),
                               w17_variable(builder, kC)}))});
        program.methods.push_back(method);

        codegen::GeneratedMethod generated;
        codegen::ProgramDataLayout layout;
        if (auto status = w17_generate(program, generated, layout);
            !status.ok()) {
            return fail("codegen.long_inline_add(mixed double): " +
                        status.message());
        }
        W17JitMemory memory;
        if (auto status = w17_prepare(generated, layout, memory);
            !status.ok()) {
            return status;
        }
        std::uint64_t bits = 0;
        const double value = 2.5;
        std::memcpy(&bits, &value, sizeof(bits));
        long long actual = ecxx_jit_invoke_i64_ll3(
            memory.code, 1LL, static_cast<long long>(bits), 3LL);
        if (actual != 6) {  // 1＋2.5＋3 = 6.5 → 6（向零截断）
            return fail("codegen.long_inline_add(mixed double): 得到 " +
                        std::to_string(actual) + " expected 6");
        }
        const double neg = -2.5;
        std::memcpy(&bits, &neg, sizeof(bits));
        actual = ecxx_jit_invoke_i64_ll3(
            memory.code, -1LL, static_cast<long long>(bits), 0LL);
        if (actual != -3) {  // -1＋(-2.5)＋0 = -3.5 → -3（向零截断）
            return fail("codegen.long_inline_add(mixed double): 负值向零"
                        "截断错误，得到 " +
                        std::to_string(actual) + " expected -3");
        }
    }

    // ---- 回归：纯整数 `＋` 链 ----
    {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        program.libraries.push_back(builder.intern("krnln"));
        ast::Method method;
        method.name = builder.intern("整数加法链");
        method.tag = 0x047A0031u;
        method.ret_type = 0x80000301u;  // 整数型
        method.body = w17_block(
            builder,
            {w17_return(builder,
                        w17_core_call(builder, kOpAdd,
                                      {w17_int_literal(builder, 1),
                                       w17_int_literal(builder, 2),
                                       w17_int_literal(builder, 3)}))});
        program.methods.push_back(method);
        int result = 0;
        if (auto status = w17_run_int(program, result); !status.ok()) {
            return fail("codegen.long_inline_add(int): " + status.message());
        }
        if (result != 6) {
            return fail("codegen.long_inline_add(int): 得到 " +
                        std::to_string(result) + " expected 6");
        }
    }

    // ---- 回归：纯双精度 `＋` 链 ----
    {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        program.libraries.push_back(builder.intern("krnln"));
        ast::Method method;
        method.name = builder.intern("双精度加法链");
        method.tag = 0x047A0041u;
        method.ret_type = kDoubleType;
        method.body = w17_block(
            builder,
            {w17_return(builder,
                        w17_core_call(builder, kOpAdd,
                                      {w17_double_literal(builder, 1.5),
                                       w17_double_literal(builder, 2.5),
                                       w17_double_literal(builder, 3.5)}))});
        program.methods.push_back(method);
        codegen::GeneratedMethod generated;
        codegen::ProgramDataLayout layout;
        if (auto status = w17_generate(program, generated, layout);
            !status.ok()) {
            return fail("codegen.long_inline_add(double): " +
                        status.message());
        }
        W17JitMemory memory;
        if (auto status = w17_prepare(generated, layout, memory);
            !status.ok()) {
            return status;
        }
        if (ecxx_jit_invoke_d(memory.code) != 7.5) {
            return fail("codegen.long_inline_add(double): 双精度加法链错误");
        }
    }
    return {};
}

// ---------- 常量静态块去重 ----------


// `.e` 形态的常量字面量（Literal/Const + RefKind::Constant）。

namespace {
ast::ConstDecl cretb_byteset_const(ast::AstBuilder& builder,
                                   std::uint32_t tag, std::string_view name,
                                   std::span<const std::uint8_t> bytes) {
    ast::ConstDecl decl;
    decl.tag = tag;
    decl.kind = ast::LitKind::ByteSet;
    decl.name = builder.intern(name);
    decl.bytes = builder.add_blob(bytes);
    return decl;
}
}  // namespace


// 同一常量引用两次：方法内只发射一个静态块，两处重定位指向同一符号。
Status test_cretb_const_block_dedup_same_tag() {
    constexpr std::uint32_t kConstTag = 0x28100101u;
    constexpr std::uint32_t kBin = 0x80000005u;
    constexpr std::uint32_t kInt = 0x80000301u;
    const std::uint8_t data[] = {9, 8, 7, 6};

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.consts.push_back(
        cretb_byteset_const(builder, kConstTag, "资源", data));
    const std::uint32_t local_begin =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, 0x15100041u, kBin, "a"));
    program.vars.push_back(w17_var_decl(builder, 0x15100042u, kBin, "b"));

    ast::Method method;
    method.name = builder.intern("两次引用");
    method.tag = 0x01100051u;
    method.ret_type = kInt;
    method.locals = ast::Range{local_begin, 2};
    method.body = w17_block(
        builder,
        {w17_assign(builder, w17_variable(builder, 0x15100041u),
                    cretb_constant_ref(builder, kConstTag)),
         w17_assign(builder, w17_variable(builder, 0x15100042u),
                    cretb_constant_ref(builder, kConstTag)),
         w17_return(builder, w17_int_literal(builder, 0))});
    program.methods.push_back(method);
    // 第二个方法引用同一常量：符号必须与方法一相同（跨方法共享地址，
    // program_object 收集时按符号只保留首个定义）。
    ast::Method other;
    other.name = builder.intern("再次引用");
    other.tag = 0x01100053u;
    other.ret_type = kInt;
    other.locals = ast::Range{local_begin, 1};
    other.body = w17_block(
        builder,
        {w17_assign(builder, w17_variable(builder, 0x15100041u),
                    cretb_constant_ref(builder, kConstTag)),
         w17_return(builder, w17_int_literal(builder, 0))});
    program.methods.push_back(other);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], built.value());
    if (!generated.ok()) return generated.status();
    const codegen::GeneratedMethod& code = generated.value();
    if (code.static_blocks.size() != 1) {
        return fail("cretb_const_dedup: 同 TAG 两次引用生成了 " +
                    std::to_string(code.static_blocks.size()) +
                    " 个静态块，expected 1");
    }
    const std::string& symbol = code.static_blocks.front().symbol;
    std::size_t refs = 0;
    for (const codegen::GlobalFixup& fixup : code.fixups) {
        if (fixup.symbol == symbol) ++refs;
    }
    if (refs != 2) {
        return fail("cretb_const_dedup: 共享符号重定位数 " +
                    std::to_string(refs) + " expected 2");
    }
    auto other_generated = codegen::generate_method_ex(
        program, program.methods[1], built.value());
    if (!other_generated.ok()) return other_generated.status();
    if (other_generated.value().static_blocks.size() != 1 ||
        other_generated.value().static_blocks.front().symbol != symbol) {
        return fail("cretb_const_dedup: 跨方法引用未共享同一常量符号");
    }
    // 块内仍是 8B 头 + 原始 4 字节。
    if (code.static_blocks.front().bytes.size() != 8 + sizeof(data)) {
        return fail("cretb_const_dedup: 静态块长度错误");
    }
    return {};
}

// 不同 TAG、值完全相同 → 仍各自成块（不得跨 TAG 合并）。
Status test_cretb_const_block_dedup_distinct_tags() {
    constexpr std::uint32_t kTagA = 0x28100111u;
    constexpr std::uint32_t kTagB = 0x28100112u;
    constexpr std::uint32_t kBin = 0x80000005u;
    constexpr std::uint32_t kInt = 0x80000301u;
    const std::uint8_t data[] = {1, 2, 3, 4};

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.consts.push_back(cretb_byteset_const(builder, kTagA, "A", data));
    program.consts.push_back(cretb_byteset_const(builder, kTagB, "B", data));
    const std::uint32_t local_begin =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, 0x15100051u, kBin, "a"));
    program.vars.push_back(w17_var_decl(builder, 0x15100052u, kBin, "b"));

    ast::Method method;
    method.name = builder.intern("不同常量");
    method.tag = 0x01100052u;
    method.ret_type = kInt;
    method.locals = ast::Range{local_begin, 2};
    method.body = w17_block(
        builder,
        {w17_assign(builder, w17_variable(builder, 0x15100051u),
                    cretb_constant_ref(builder, kTagA)),
         w17_assign(builder, w17_variable(builder, 0x15100052u),
                    cretb_constant_ref(builder, kTagB)),
         w17_return(builder, w17_int_literal(builder, 0))});
    program.methods.push_back(method);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], built.value());
    if (!generated.ok()) return generated.status();
    if (generated.value().static_blocks.size() != 2) {
        return fail("cretb_const_distinct: 不同 TAG 生成了 " +
                    std::to_string(generated.value().static_blocks.size()) +
                    " 个静态块，expected 2");
    }
    if (generated.value().static_blocks[0].symbol ==
        generated.value().static_blocks[1].symbol) {
        return fail("cretb_const_distinct: 不同 TAG 误合并为同一符号");
    }
    return {};
}

// txt 工程的资源常量（`.常量 X, "<资源>"`）解析为 LitKind::Const、载荷在
// decl->bytes；与 `.e` 的 ByteSet 同为字节集。赋值与字节集实参都必须可编译，
// 并发射同一个静态块指针（edge.e 的 `dll加载 (#WebView2Loader)`）。
Status test_cretb_resource_const_literal_byteset() {
    constexpr std::uint32_t kConstTag = 0x28100201u;
    constexpr std::uint32_t kBin = 0x80000005u;
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kCalleeTag = 0x01100061u;
    constexpr std::uint32_t kCallerTag = 0x01100062u;
    constexpr std::uint32_t kParamTag = 0x25100061u;
    constexpr std::uint32_t kBinLocalTag = 0x15100061u;
    constexpr std::uint32_t kIntLocalTag = 0x15100062u;
    const std::uint8_t data[] = {'M', 'Z', 0x90, 0x00};

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    ast::ConstDecl decl;
    decl.tag = kConstTag;
    decl.kind = ast::LitKind::Const;  // txt 资源常量（非 .e 的 ByteSet）
    decl.name = builder.intern("WebView2Loader");
    decl.bytes = builder.add_blob(data);
    program.consts.push_back(decl);

    const std::uint32_t param_begin =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w50_param(builder, kParamTag, kBin, "data"));
    const std::uint32_t local_begin =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, kBinLocalTag, kBin, "d"));
    program.vars.push_back(w17_var_decl(builder, kIntLocalTag, kInt, "r"));

    ast::Method callee;
    callee.name = builder.intern("dll加载");
    callee.tag = kCalleeTag;
    callee.ret_type = kInt;
    callee.params = ast::Range{param_begin, 1};
    callee.body = w17_block(
        builder, {w17_return(builder, w17_int_literal(builder, 0))});
    program.methods.push_back(callee);

    ast::Method caller;
    caller.name = builder.intern("WebView2_get_func");
    caller.tag = kCallerTag;
    caller.ret_type = kInt;
    caller.locals = ast::Range{local_begin, 2};
    caller.body = w17_block(
        builder,
        {w17_assign(builder, w17_variable(builder, kBinLocalTag),
                    cretb_constant_ref(builder, kConstTag)),
         w17_assign(builder, w17_variable(builder, kIntLocalTag),
                    w50_user_call(builder, kCalleeTag, 0,
                                  {cretb_constant_ref(builder, kConstTag)})),
         w17_return(builder, w17_variable(builder, kIntLocalTag))});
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
    if (code.static_blocks.size() != 1) {
        return fail("cretb_resource_const: 资源常量生成了 " +
                    std::to_string(code.static_blocks.size()) +
                    " 个静态块，expected 1");
    }
    const codegen::StaticBlock& block = code.static_blocks.front();
    if (block.symbol != "__ecxx_binconst_0x28100201") {
        return fail("cretb_resource_const: 静态块符号错误 " + block.symbol);
    }
    if (block.bytes.size() != 8 + sizeof(data)) {
        return fail("cretb_resource_const: 静态块长度 " +
                    std::to_string(block.bytes.size()) + " expected " +
                    std::to_string(8 + sizeof(data)));
    }
    // 头：type=1、u32 长度；载荷为资源原文。
    if (block.bytes[0] != 1 ||
        block.bytes[4] != static_cast<std::uint8_t>(sizeof(data))) {
        return fail("cretb_resource_const: 静态块头错误");
    }
    for (std::size_t i = 0; i < sizeof(data); ++i) {
        if (block.bytes[8 + i] != data[i]) {
            return fail("cretb_resource_const: 资源载荷被改写");
        }
    }
    std::size_t refs = 0;
    for (const codegen::GlobalFixup& fixup : code.fixups) {
        if (fixup.symbol == block.symbol) ++refs;
    }
    if (refs != 2) {
        return fail("cretb_resource_const: 赋值/实参应共享同一块，重定位数 " +
                    std::to_string(refs) + " expected 2");
    }
    return {};
}

// ---------- 批 2：普通编译剩余降级（I/M/B2） ----------

// I：DLL 结构成员 `子程序指针`（0x80000006）按 4B 指针槽展平。
// 结构 = {子程序指针, 文本, 整数}，线格式偏移应为 0/4/8；旧实现对
// 0x80000006 落 default 报“未实现”。pack 代码里 [ebx+0/4/8] 复制的
// 目标偏移同时验证三个成员各占 4B。
Status test_batch2_dll_struct_subptr_wire() {
    constexpr std::uint32_t kSubPtr = 0x80000006u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kStructTag = 0x0AB40001u;
    constexpr std::uint32_t kLocal = 0x25B40001u;
    constexpr std::uint32_t kParam = 0x25B40002u;
    constexpr std::uint32_t kDllTag = 0x0AB40011u;
    constexpr std::uint32_t kMethodTag = 0x04B40001u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    w20c1_add_type(program, builder, kStructTag, "S",
                   {{0x0BB40001u, kSubPtr, "proc"},
                    {0x0BB40002u, kText, "label"},
                    {0x0BB40003u, kInt, "code"}});
    program.vars.push_back(
        w17_var_decl(builder, kLocal, kStructTag, "s"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size()) - 1;
    program.vars.push_back(
        w17_var_decl(builder, kParam, kStructTag, "p"));
    ast::DllDecl dll;
    dll.tag = kDllTag;
    dll.name = builder.intern("TakeStruct");
    dll.dll_name = builder.intern("probe.dll");
    dll.func_name = builder.intern("@take_struct");
    dll.params = ast::Range{
        static_cast<std::uint32_t>(program.vars.size()) - 1, 1};
    program.dlls.push_back(dll);
    ast::Method method;
    method.name = builder.intern("结构指针");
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
        return fail("batch2_dll_struct_subptr_wire: " +
                    generated.status().message());
    }
    const auto has_bytes = [&generated](std::initializer_list<int> bytes) {
        std::vector<std::uint8_t> needle;
        needle.reserve(bytes.size());
        for (const int value : bytes) {
            needle.push_back(static_cast<std::uint8_t>(value));
        }
        return std::search(generated.value().code.begin(),
                           generated.value().code.end(), needle.begin(),
                           needle.end()) != generated.value().code.end();
    };
    // 内部布局 pack(1)：偏移 0 子程序指针、4 文本、8 整数。R15-1 起
    // 递归 pack 以 edi 为线格式目标（`lea edi,[esp+temp]`），字段写
    // [edi+wire_offset]。
    if (!has_bytes({0x8B, 0x03}) || !has_bytes({0x89, 0x07})) {
        return fail("batch2_dll_struct_subptr_wire: 偏移 0 复制缺失");
    }
    if (!has_bytes({0x8B, 0x43, 0x04}) ||
        !has_bytes({0x89, 0x47, 0x04})) {
        return fail("batch2_dll_struct_subptr_wire: 文本成员未落在 4B 偏移");
    }
    if (!has_bytes({0x8B, 0x43, 0x08}) ||
        !has_bytes({0x89, 0x47, 0x08})) {
        return fail("batch2_dll_struct_subptr_wire: 第三成员未落在 8B 偏移"
                    "（子程序指针未按 4B 展平）");
    }
    return {};
}

// M：UD_PIC(1009) / UD_ICON(1010) 属性值是字节集块指针。
// `图片框.图片 = {1,2,3}` 写 + `图片框.图片 = {1,2,3}` 比较：旧实现把
// UD_PIC 当文本，写入报“文本属性拒绝非文本赋值”、比较报
// `byteset operator 38`。JIT marker 用属性读写计数 + 编译成功断言。
Status test_batch2_ud_pic_binary_property() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机缺少 krnln.fne：跳过。
    }
    constexpr std::uint32_t kBool = 0x80000002u;
    constexpr std::uint32_t kPicType = 0x00010006u;  // krnln 图片框
    constexpr std::uint32_t kPicTag = 0x25B50001u;
    constexpr std::uint32_t kPicProperty = 11u;  // 1 基属性 tag：图片（UD_PIC）
    constexpr std::uint32_t kMethodTag = 0x04B50001u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, kPicTag, kPicType, "pic"));
    const ast::ExprId image = w25_member_expr(
        builder, w17_variable(builder, kPicTag), kPicProperty, kPicType);
    const ast::ExprId bytes = w50f_byteset_literal(builder, {1, 2, 3});
    ast::Method method;
    method.name = builder.intern("_窗口1_创建完毕");
    method.tag = kMethodTag;
    method.owner = 0x19B50001u;
    method.ret_type = kBool;
    method.locals = ast::Range{0, 1};
    method.body = w17_block(
        builder,
        {w17_assign(builder, image, bytes),
         w17_return(builder, w17_binary(builder, 38, image, bytes))});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::MethodCodegenOptions options;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) {
        return fail("batch2_ud_pic_binary_property: " +
                    generated.status().message());
    }
    const codegen::GeneratedMethod& code = generated.value();
    if (code.property_writes != 1 || code.property_reads != 1) {
        return fail("batch2_ud_pic_binary_property: 属性读写点计数不符");
    }
    if (!w25_has_fixup(code, "_krnl_MWriteProperty") ||
        !w25_has_fixup(code, "_krnl_MReadProperty")) {
        return fail("batch2_ud_pic_binary_property: 缺少属性读写调用");
    }
    return {};
}

// B2：`取字节集(...) + 选择(cond, {..}, {..})`。右侧 `选择` 的静态推断
// 是 Int（两个数值数组分支），只有另一侧已是 Binary 时才按字节集上下
// 文发射。JIT 运行验证拼接结果 {1,2,3,4,5}。
Status test_batch2_byteset_select_operand() {
    constexpr std::uint32_t kBin = 0x80000005u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const ast::ExprId cond = w50b_bool_literal(builder, true);
    const ast::ExprId choose = w50b_select(
        builder, cond, w50b_array_literal(builder, {4, 5}),
        w50b_array_literal(builder, {}));
    const ast::ExprId sum = w17_binary(
        builder, 19, w50f_byteset_literal(builder, {1, 2, 3}), choose);
    ast::Method method;
    method.name = builder.intern("拼接");
    method.tag = 0x04B60001u;
    method.ret_type = kBin;
    method.body = w17_block(builder, {w17_return(builder, sum)});
    program.methods.push_back(method);

    codegen::GeneratedMethod generated;
    codegen::ProgramDataLayout layout;
    if (auto status = w17_generate(program, generated, layout); !status.ok()) {
        return fail("batch2_byteset_select_operand: " + status.message());
    }
    W17JitMemory memory;
    if (auto status = w17_prepare(generated, layout, memory); !status.ok()) {
        return status;
    }
    const int pointer = ecxx_jit_invoke0(memory.code);
    if (pointer == 0) {
        return fail("batch2_byteset_select_operand: 返回空字节集块");
    }
    const std::uint8_t* block =
        reinterpret_cast<const std::uint8_t*>(
            static_cast<std::uintptr_t>(pointer));
    std::uint32_t length = 0;
    std::memcpy(&length, block + 4, sizeof(length));
    if (length != 5 || block[8] != 1 || block[9] != 2 || block[10] != 3 ||
        block[11] != 4 || block[12] != 5) {
        return fail("batch2_byteset_select_operand: 拼接结果不是 "
                    "{1,2,3,4,5} (len=" +
                    std::to_string(length) + ")");
    }
    return {};
}

// ---------- W51：窗口/控件属性诊断与组件返回值表达式 ----------

// 5.1 只读属性写入（ECL 10090）：画板.画板宽度 / 文件框.被选择文件 /
// 打印机.当前页号 的 m_wState bit2 均为 1。错误码/文案必须与 ECL 一致。
Status test_w51_property_readonly() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机缺少 krnln.fne：跳过。
    }
    struct Case {
        std::uint32_t type_code;
        std::uint32_t property_tag;  // 1 基
        const char* type_name;
        const char* property_name;
    };
    const Case cases[] = {
        {0x00010008u, 24, "画板", "画板宽度"},
        {0x0001001Bu, 10, "文件框", "被选择文件"},
        {0x00010021u, 31, "打印机", "当前页号"},
    };
    for (const Case& item : cases) {
        constexpr std::uint32_t kLocalTag = 0x25510001u;
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        program.libraries.push_back(builder.intern("krnln"));
        program.vars.push_back(w17_var_decl(
            builder, kLocalTag, item.type_code, "b"));
        const ast::ExprId member = w25_member_expr(
            builder, w17_variable(builder, kLocalTag), item.property_tag,
            item.type_code);
        const ast::StmtId assign =
            w17_assign(builder, member, w17_int_literal(builder, 1));

        ast::Method method;
        method.name = builder.intern("_启动子程序");
        method.tag = 0x04510001u;
        method.ret_type = 0x80000301u;
        method.locals = ast::Range{0, 1};
        method.body = w17_block(builder, {assign});
        program.methods.push_back(method);

        auto layout = codegen::build_program_data_layout(program);
        if (!layout.ok()) return layout.status();
        codegen::MethodCodegenOptions options;
        auto generated = codegen::generate_method_ex(
            program, program.methods[0], layout.value(), options);
        if (generated.ok()) {
            return fail(std::string("w51_property_readonly: ") +
                        item.type_name + "." + item.property_name +
                        " 未拒绝只读属性写入");
        }
        const std::string message = generated.status().to_string();
        const std::string expected =
            "错误(10090): “" + std::string(item.type_name) + "”的“" +
            item.property_name + "”属性为只读属性，不能写入数据。";
        if (message.find(expected) == std::string::npos ||
            message.find("ECL_10090") == std::string::npos) {
            return fail(std::string("w51_property_readonly: ") +
                        item.type_name + " 文案不符: " + message);
        }
    }
    return {};
}

// 5.2 日期时间型属性类型检查（ECL 10044）：日期框.今天（UD_DATE_TIME）
// 与整数互转拒绝；日期↔日期成功。
Status test_w52_date_property_type() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};
    }
    constexpr std::uint32_t kDateBoxType = 0x00010017u;  // 日期框
    constexpr std::uint32_t kDateType = 0x80000003u;
    constexpr std::uint32_t kIntType = 0x80000301u;
    constexpr std::uint32_t kTodayTag = 11;  // 日期框.今天（0 基下标 10）
    constexpr std::uint32_t kLocalTag = 0x25520001u;
    constexpr std::uint32_t kDateLocalTag = 0x25520002u;

    const auto make_method = [&](ast::AstBuilder& builder,
                                 std::uint32_t var_count,
                                 const std::vector<ast::StmtId>& body) {
        ast::Method method;
        method.name = builder.intern("_启动子程序");
        method.tag = 0x04520001u;
        method.ret_type = 0;
        method.locals = ast::Range{0, var_count};
        method.body = w17_block(builder, body);
        return method;
    };
    const auto generate = [](ast::Program& program,
                             codegen::MethodCodegenOptions& options)
        -> common::Result<codegen::GeneratedMethod> {
        auto layout = codegen::build_program_data_layout(program);
        if (!layout.ok()) {
            return common::Status::failure(layout.status().to_string());
        }
        return codegen::generate_method_ex(program, program.methods[0],
                                           layout.value(), options);
    };

    // 1) t(整数) = d.今天 → 10044（日期时间型 → 整数型）。
    {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        program.libraries.push_back(builder.intern("krnln"));
        program.vars.push_back(w17_var_decl(
            builder, kLocalTag, kDateBoxType, "d"));
        program.vars.push_back(
            w17_var_decl(builder, kDateLocalTag, kIntType, "t"));
        const ast::ExprId today = w25_member_expr(
            builder, w17_variable(builder, kLocalTag), kTodayTag,
            kDateBoxType);
        const ast::StmtId assign = w17_assign(
            builder, w17_variable(builder, kDateLocalTag), today);
        program.methods.push_back(
            make_method(builder, 2, {assign}));
        codegen::MethodCodegenOptions options;
        auto generated = generate(program, options);
        if (generated.ok() ||
            generated.status().to_string().find(
                "不能将“日期时间型”数据转换到“整数型”数据。") ==
                std::string::npos) {
            return fail("w52_date_property_type: 读日期属性到整数未报 10044: " +
                        (generated.ok() ? std::string("accepted")
                                        : generated.status().to_string()));
        }
    }
    // 2) d.今天 = 1 → 10044（整数型 → 日期时间型）。
    {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        program.libraries.push_back(builder.intern("krnln"));
        program.vars.push_back(w17_var_decl(
            builder, kLocalTag, kDateBoxType, "d"));
        const ast::ExprId today = w25_member_expr(
            builder, w17_variable(builder, kLocalTag), kTodayTag,
            kDateBoxType);
        const ast::StmtId assign =
            w17_assign(builder, today, w17_int_literal(builder, 1));
        program.methods.push_back(make_method(builder, 1, {assign}));
        codegen::MethodCodegenOptions options;
        auto generated = generate(program, options);
        if (generated.ok() ||
            generated.status().to_string().find(
                "不能将“整数型”数据转换到“日期时间型”数据。") ==
                std::string::npos) {
            return fail("w52_date_property_type: 整数值写日期属性未报 10044: " +
                        (generated.ok() ? std::string("accepted")
                                        : generated.status().to_string()));
        }
    }
    // 3) d.今天 = 到时间(...) → 成功（日期↔日期）。
    {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        program.libraries.push_back(builder.intern("krnln"));
        program.vars.push_back(w17_var_decl(
            builder, kLocalTag, kDateBoxType, "d"));
        const ast::ExprId today = w25_member_expr(
            builder, w17_variable(builder, kLocalTag), kTodayTag,
            kDateBoxType);
        const ast::ExprId to_time = w17_core_call(
            builder, 88,  // 到时间（krnln 命令下标）
            {w25_text_literal(builder, "2020-01-01")});
        const ast::StmtId assign = w17_assign(builder, today, to_time);
        program.methods.push_back(make_method(builder, 1, {assign}));
        codegen::MethodCodegenOptions options;
        auto generated = generate(program, options);
        if (!generated.ok()) return generated.status();
        if (generated.value().property_writes != 1) {
            return fail("w52_date_property_type: 日期属性写点数不是 1");
        }
    }
    // 4) t(日期时间型) = d.今天 → 成功。
    {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        program.libraries.push_back(builder.intern("krnln"));
        program.vars.push_back(w17_var_decl(
            builder, kLocalTag, kDateBoxType, "d"));
        program.vars.push_back(
            w17_var_decl(builder, kDateLocalTag, kDateType, "t"));
        const ast::ExprId today = w25_member_expr(
            builder, w17_variable(builder, kLocalTag), kTodayTag,
            kDateBoxType);
        const ast::StmtId assign = w17_assign(
            builder, w17_variable(builder, kDateLocalTag), today);
        program.methods.push_back(make_method(builder, 2, {assign}));
        codegen::MethodCodegenOptions options;
        auto generated = generate(program, options);
        if (!generated.ok()) return generated.status();
        if (generated.value().property_reads != 1) {
            return fail("w52_date_property_type: 日期属性读点数不是 1");
        }
    }
    return {};
}

// ---------- WINDOW-PROP-RUNTIME（P1–P5） ----------
namespace {

const libmeta::DataTypeInfo* wpr_find_type(const libmeta::LibraryInfo& info,
                                           std::string_view name) {
    for (const libmeta::DataTypeInfo& type : info.types) {
        if (type.name == name) return &type;
    }
    return nullptr;
}

std::uint32_t wpr_type_code(const libmeta::LibraryInfo& info,
                            const libmeta::DataTypeInfo* type) {
    if (type == nullptr) return 0;
    const std::uint32_t index = static_cast<std::uint32_t>(
        type - info.types.data());
    return 0x00010000u | (index + 1u);
}

std::uint32_t wpr_property_tag(const libmeta::DataTypeInfo& type,
                               std::string_view name) {
    for (std::size_t i = 0; i < type.properties.size(); ++i) {
        if (type.properties[i].name == name) {
            return static_cast<std::uint32_t>(i + 1);
        }
    }
    return 0;
}

std::uint32_t wpr_command_tag(const libmeta::LibraryInfo& info,
                              std::string_view name) {
    for (const libmeta::CommandInfo& command : info.commands) {
        if (command.name == name) return command.index;
    }
    return 0;
}

// 裸控件单元（0x16 空间）属性 Member。基址没有数据槽，模拟真实窗口
// 事件方法里的 `控件.属性`。
ast::ExprId wpr_control_member(ast::AstBuilder& builder,
                               std::uint32_t unit_tag,
                               std::uint32_t type_code,
                               std::string_view control_name,
                               std::uint32_t property_tag) {
    ast::Ref base_ref;
    base_ref.kind = ast::RefKind::Variable;
    base_ref.tag = unit_tag;
    base_ref.name = builder.intern(control_name);
    base_ref.bound = 1;
    ast::Expr base;
    base.kind = ast::ExprKind::RefExpr;
    base.ref = builder.add_ref(base_ref);
    return w25_member_expr(builder, builder.add_expr(base), property_tag,
                           type_code);
}

void wpr_add_control_unit(std::vector<window::WindowVariableRef>& refs,
                          std::uint32_t unit_tag, std::uint32_t type_code,
                          std::string_view name) {
    window::WindowVariableRef ref;
    ref.tag = unit_tag;
    ref.object_tag = unit_tag;
    ref.owner_object_tag = 0x52000101u;
    ref.type_code = type_code;
    ref.name = std::string(name);
    refs.push_back(std::move(ref));
}

ast::ExprId wpr_plain_int_array(ast::AstBuilder& builder,
                                std::initializer_list<int> values) {
    std::vector<ast::ExprId> kids;
    kids.reserve(values.size());
    for (const int value : values) {
        kids.push_back(w17_int_literal(builder, value));
    }
    ast::Expr expr;
    expr.kind = ast::ExprKind::Array;
    expr.kids = builder.add_expr_children(kids);
    return builder.add_expr(expr);
}

}  // namespace

// P1：UD→语言类型单一映射（reader.h unit_property_kind）。
Status test_wpr_property_ud_type_mapping() {
    struct Case {
        std::uint32_t ud;
        codegen::ValueType value;
        std::uint32_t code;
    };
    const Case cases[] = {
        {1001, codegen::ValueType::Int, 0x80000301u},
        {1002, codegen::ValueType::Double, 0x80000601u},
        {1003, codegen::ValueType::Bool, 0x80000002u},
        {1004, codegen::ValueType::Double, 0x80000003u},
        {1005, codegen::ValueType::Text, 0x80000004u},
        {1009, codegen::ValueType::Binary, 0x80000005u},
        {1011, codegen::ValueType::Binary, 0x80000005u},
        {1012, codegen::ValueType::Binary, 0x80000005u},
        {1013, codegen::ValueType::Struct, libmeta::kFontElementTypeCode},
        {1018, codegen::ValueType::Text, 0x80000004u},
        {1019, codegen::ValueType::Text, 0x80000004u},
        {1020, codegen::ValueType::Text, 0x80000004u},
        {1021, codegen::ValueType::Text, 0x80000004u},
        {1022, codegen::ValueType::Text, 0x80000004u},
        {1023, codegen::ValueType::Binary, 0x80000005u},
        {1024, codegen::ValueType::Binary, 0x80000005u},
    };
    for (const Case& item : cases) {
        codegen::detail::ControlPropertyMeta property;
        property.ud_type = item.ud;
        auto value = codegen::detail::property_value_type(property);
        if (!value.ok() || value.value() != item.value) {
            return fail("wpr_property_ud_type_mapping: UD " +
                        std::to_string(item.ud) + " 值类型不符");
        }
        if (codegen::detail::property_data_type_code(property) !=
            item.code) {
            return fail("wpr_property_ud_type_mapping: UD " +
                        std::to_string(item.ud) + " 类型码不符");
        }
    }
    if (libmeta::unit_property_kind(1011) !=
            libmeta::UnitPropertyKind::Binary ||
        libmeta::unit_property_kind(1023) !=
            libmeta::UnitPropertyKind::Binary ||
        libmeta::unit_property_kind(1018) !=
            libmeta::UnitPropertyKind::Text ||
        libmeta::unit_property_kind(1004) !=
            libmeta::UnitPropertyKind::Date ||
        libmeta::unit_property_kind(1000) !=
            libmeta::UnitPropertyKind::Integer) {
        return fail("wpr_property_ud_type_mapping: unit_property_kind 不符");
    }
    if (libmeta::unit_property_value_type_code(1013) !=
            libmeta::kFontElementTypeCode ||
        libmeta::unit_property_value_type_code(1011) != 0) {
        return fail(
            "wpr_property_ud_type_mapping: unit_property_value_type_code "
            "不符");
    }
    return {};
}

// P2：控件单元属性（无数据槽基址）的日期静态类型身份 → 到文本 实参
// MDATA.dt = kDtDate。
Status test_wpr_date_property_static_identity() {
    auto loaded = libmeta::load_library("krnln");
    if (!loaded.ok()) return {};
    const libmeta::LibraryInfo& info = *loaded.value();
    const libmeta::DataTypeInfo* datebox = wpr_find_type(info, "日期框");
    if (datebox == nullptr) {
        return fail("wpr_date_property_static_identity: 缺少 日期框 类型");
    }
    const std::uint32_t type_code = wpr_type_code(info, datebox);
    const std::uint32_t property_tag = wpr_property_tag(*datebox, "今天");
    const std::uint32_t to_text = wpr_command_tag(info, "到文本");
    if (type_code == 0 || property_tag == 0 || to_text == 0) {
        return fail("wpr_date_property_static_identity: 元数据缺失");
    }
    constexpr std::uint32_t kUnitTag = 0x1601A001u;
    constexpr std::uint32_t kTextLocal = 0x255A0001u;
    constexpr std::uint32_t kTextType = 0x80000004u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, kTextLocal, kTextType, "t"));
    const ast::ExprId today = wpr_control_member(
        builder, kUnitTag, type_code, "日期框1", property_tag);
    const ast::ExprId text = w17_core_call(builder, to_text, {today});
    ast::Method method;
    method.name = builder.intern("_启动窗口_创建完毕");
    method.tag = 0x045A0001u;
    method.ret_type = 0;
    method.locals = ast::Range{0, 1};
    method.body = w17_block(
        builder,
        {w17_assign(builder, w17_variable(builder, kTextLocal), text),
         w17_return(builder, 0)});
    program.methods.push_back(method);

    std::vector<window::WindowVariableRef> windows;
    wpr_add_control_unit(windows, kUnitTag, type_code, "日期框1");
    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::MethodCodegenOptions options;
    options.windows = &windows;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) return generated.status();
    if (generated.value().property_reads != 1) {
        return fail("wpr_date_property_static_identity: 属性读点不是 1");
    }
    if (!w25_has_u32(generated.value(), 0x80000003u)) {
        return fail("wpr_date_property_static_identity: 到文本 实参 dt "
                    "不是日期时间型");
    }
    return {};
}

// P3：纯数值字面量数组直接写字节集属性（发射期方案 B）。
Status test_wpr_byteset_literal_property_write() {
    auto loaded = libmeta::load_library("krnln");
    if (!loaded.ok()) return {};
    const libmeta::LibraryInfo& info = *loaded.value();
    const libmeta::DataTypeInfo* picture = wpr_find_type(info, "图片框");
    if (picture == nullptr) {
        return fail("wpr_byteset_literal_property_write: 缺少 图片框 类型");
    }
    const std::uint32_t type_code = wpr_type_code(info, picture);
    const std::uint32_t property_tag = wpr_property_tag(*picture, "图片");
    if (type_code == 0 || property_tag == 0) {
        return fail("wpr_byteset_literal_property_write: 元数据缺失");
    }
    constexpr std::uint32_t kUnitTag = 0x1601B001u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const ast::ExprId image = wpr_control_member(
        builder, kUnitTag, type_code, "图片框1", property_tag);
    const ast::ExprId bytes = wpr_plain_int_array(builder, {1, 2, 3});
    ast::Method method;
    method.name = builder.intern("_启动窗口_创建完毕");
    method.tag = 0x045B0001u;
    method.ret_type = 0;
    method.body = w17_block(
        builder,
        {w17_assign(builder, image, bytes),
         w17_return(builder, 0)});
    program.methods.push_back(method);

    std::vector<window::WindowVariableRef> windows;
    wpr_add_control_unit(windows, kUnitTag, type_code, "图片框1");
    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::MethodCodegenOptions options;
    options.windows = &windows;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) return generated.status();
    if (generated.value().property_writes != 1) {
        return fail("wpr_byteset_literal_property_write: 属性写点不是 1");
    }
    // 字节集字面量块：[ref=1][size=3][1][2][3]。
    const std::uint8_t expected[] = {1, 0, 0, 0, 3, 0, 0, 0, 1, 2, 3};
    bool found = false;
    for (const codegen::StaticBlock& block :
         generated.value().static_blocks) {
        if (block.bytes.size() == std::size(expected) &&
            std::equal(std::begin(expected), std::end(expected),
                       block.bytes.begin())) {
            found = true;
            break;
        }
    }
    if (!found) {
        return fail("wpr_byteset_literal_property_write: 未生成字节集字面量"
                    "块（仍按普通数组发射）");
    }
    return {};
}

// P4：整体读控件字体属性到字体变量（`g = 编辑框.字体`）。
Status test_wpr_font_property_read_whole() {
    auto loaded = libmeta::load_library("krnln");
    if (!loaded.ok()) return {};
    const libmeta::LibraryInfo& info = *loaded.value();
    const libmeta::DataTypeInfo* edit = wpr_find_type(info, "编辑框");
    if (edit == nullptr) {
        return fail("wpr_font_property_read_whole: 缺少 编辑框 类型");
    }
    const std::uint32_t type_code = wpr_type_code(info, edit);
    const std::uint32_t property_tag = wpr_property_tag(*edit, "字体");
    if (type_code == 0 || property_tag == 0) {
        return fail("wpr_font_property_read_whole: 元数据缺失");
    }
    constexpr std::uint32_t kUnitTag = 0x1601C001u;
    constexpr std::uint32_t kFontLocal = 0x255C0001u;
    constexpr std::uint32_t kFontType = 0x00010004u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, kFontLocal, kFontType, "g"));
    const ast::ExprId font = wpr_control_member(
        builder, kUnitTag, type_code, "编辑框1", property_tag);
    ast::Method method;
    method.name = builder.intern("_启动窗口_创建完毕");
    method.tag = 0x045C0001u;
    method.ret_type = 0;
    method.locals = ast::Range{0, 1};
    method.body = w17_block(
        builder,
        {w17_assign(builder, w17_variable(builder, kFontLocal), font),
         w17_return(builder, 0)});
    program.methods.push_back(method);

    std::vector<window::WindowVariableRef> windows;
    wpr_add_control_unit(windows, kUnitTag, type_code, "编辑框1");
    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::MethodCodegenOptions options;
    options.windows = &windows;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) {
        return fail("wpr_font_property_read_whole: " +
                    generated.status().message());
    }
    if (generated.value().property_reads != 1) {
        return fail("wpr_font_property_read_whole: 属性读点不是 1");
    }
    return {};
}

// P5：非日期/只读的赋值类型不匹配统一 ECL 10044 文案。
Status test_wpr_property_conversion_10044() {
    auto loaded = libmeta::load_library("krnln");
    if (!loaded.ok()) return {};
    const libmeta::LibraryInfo& info = *loaded.value();
    const libmeta::DataTypeInfo* edit = wpr_find_type(info, "编辑框");
    const libmeta::DataTypeInfo* picture = wpr_find_type(info, "图片框");
    if (edit == nullptr || picture == nullptr) {
        return fail("wpr_property_conversion_10044: 缺少 krnln 类型");
    }
    const auto run = [&](const libmeta::DataTypeInfo* type,
                         std::string_view property_name,
                         auto&& make_value, std::string& message) -> Status {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        program.libraries.push_back(builder.intern("krnln"));
        const std::uint32_t type_code = wpr_type_code(info, type);
        const std::uint32_t property_tag =
            wpr_property_tag(*type, property_name);
        if (type_code == 0 || property_tag == 0) {
            return fail("wpr_property_conversion_10044: 元数据缺失");
        }
        constexpr std::uint32_t kUnitTag = 0x1601D001u;
        const ast::ExprId member = wpr_control_member(
            builder, kUnitTag, type_code, "控件1", property_tag);
        const ast::ExprId value = make_value(builder);
        ast::Method method;
        method.name = builder.intern("_启动窗口_创建完毕");
        method.tag = 0x045D0001u;
        method.ret_type = 0;
        method.body =
            w17_block(builder, {w17_assign(builder, member, value),
                                w17_return(builder, 0)});
        program.methods.push_back(method);
        std::vector<window::WindowVariableRef> windows;
        wpr_add_control_unit(windows, kUnitTag, type_code, "控件1");
        auto layout = codegen::build_program_data_layout(program);
        if (!layout.ok()) return layout.status();
        codegen::MethodCodegenOptions options;
        options.windows = &windows;
        auto generated = codegen::generate_method_ex(
            program, program.methods[0], layout.value(), options);
        if (generated.ok()) {
            return fail("wpr_property_conversion_10044: 类型不匹配未拒绝");
        }
        message = generated.status().to_string();
        return {};
    };

    // 编辑框.内容（文本）＝ 1 → 整数型 → 文本型。
    {
        std::string message;
        if (auto status = run(
                edit, "内容",
                [](ast::AstBuilder& builder) {
                    return w17_int_literal(builder, 1);
                },
                message);
            !status.ok()) {
            return status;
        }
        if (message.find("错误(10044)") == std::string::npos ||
            message.find("整数型") == std::string::npos ||
            message.find("文本型") == std::string::npos) {
            return fail("wpr_property_conversion_10044: 文本属性文案不符: " +
                        message);
        }
    }
    // 图片框.图片（字节集）＝ "x" → 文本型 → 字节集。
    {
        std::string message;
        if (auto status = run(
                picture, "图片",
                [](ast::AstBuilder& builder) {
                    return w25_text_literal(builder, "x");
                },
                message);
            !status.ok()) {
            return status;
        }
        if (message.find("错误(10044)") == std::string::npos ||
            message.find("文本型") == std::string::npos ||
            message.find("字节集") == std::string::npos) {
            return fail("wpr_property_conversion_10044: 字节集属性文案不符: " +
                        message);
        }
    }
    return {};
}

// 5.3 取标记组件/取事件组件/取所找到组件 作为任意表达式返回 8B 组件值；
// 对象实参位置压 obj/unit，窗口事件方法不再降级为空实现。
Status test_w53_unit_result_expression() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};
    }
    constexpr std::uint32_t kButtonType = 0x0001000Bu;  // 按钮
    constexpr std::uint32_t kParamTag = 0x25530001u;
    constexpr std::uint32_t kProbeTag = 0x04530001u;
    constexpr std::uint32_t kEventTag = 0x04530002u;
    constexpr std::uint32_t kTitleTag = 11;  // 按钮.标题（0 基下标 10）

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w50_param(builder, kParamTag, kButtonType, "b"));

    // 探针（接收组件）：b.标题 ＝ "X"
    ast::Method probe;
    probe.name = builder.intern("探针");
    probe.tag = kProbeTag;
    probe.params = ast::Range{0, 1};
    probe.ret_type = 0;
    const ast::ExprId title = w25_member_expr(
        builder, w17_variable(builder, kParamTag), kTitleTag, kButtonType);
    probe.body = w17_block(
        builder,
        {w17_assign(builder, title, w25_text_literal(builder, "X")),
         w17_return(builder, 0)});

    // _窗口1_创建完毕：探针 (取标记组件 (1))
    ast::Method event;
    event.name = builder.intern("_窗口1_创建完毕");
    event.tag = kEventTag;
    event.owner = 0x19530001u;
    event.ret_type = 0;
    const ast::ExprId marker = w17_core_call(
        builder, 428, {w17_int_literal(builder, 1)});
    event.body = w17_block(
        builder,
        {w50_user_call_stmt(builder, kProbeTag, 0, {marker}),
         w17_return(builder, 0)});
    program.methods.push_back(probe);
    program.methods.push_back(event);
    W25WindowFixture fixture = w25_window_fixture(builder, event.owner);
    program.windows.push_back(fixture.window);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    options.windows = &fixture.refs;

    auto probe_code = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!probe_code.ok()) return probe_code.status();
    if (probe_code.value().property_writes != 1 ||
        !w25_has_fixup(probe_code.value(), "_krnl_MWriteProperty")) {
        return fail("w53_unit_result_expression: 探针 未生成属性写");
    }

    auto event_code = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), options);
    if (!event_code.ok()) return event_code.status();
    if (!w25_has_fixup(event_code.value(), "_krnln_fnGetSpecTagUnit")) {
        return fail("w53_unit_result_expression: 事件未发射取标记组件");
    }
    if (!w25_has_fixup(event_code.value(), "w50_m0")) {
        return fail("w53_unit_result_expression: 事件未调用探针");
    }
    if (!w25_has_fixup(event_code.value(), "_krnl_MReportError")) {
        return fail("w53_unit_result_expression: 组件实参缺少类型检查");
    }
    return {};
}



namespace {
ast::StmtId w53_core_call_stmt(ast::AstBuilder& builder, std::uint32_t tag,
                               const std::vector<ast::ExprId>& args) {
    ast::Stmt stmt;
    stmt.kind = ast::StmtKind::CallStmt;
    stmt.ref = w50d_core_ref(builder, tag);
    stmt.kids = builder.add_expr_children(args);
    return builder.add_stmt(stmt);
}
}  // namespace


// §5.2：取标记组件/取事件组件/取所找到组件 作为用户方法实参时，ECL 先压
// hi(unit)、再压 lo(obj)（tmp/r-unblocked/comp_arg2/ecl.dis 0x216-0x21c），
// 被调方 [ebp+8]=obj。此前 ecxx 顺序相反并用 pop/push 空操作洗牌。
Status test_w53b_unit_result_arg_push_order() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};
    }
    constexpr std::uint32_t kButtonType = 0x0001000Bu;  // 按钮
    constexpr std::uint32_t kParamTag = 0x255B0001u;
    constexpr std::uint32_t kProbeTag = 0x045B0001u;
    constexpr std::uint32_t kEventTag = 0x045B0002u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w50_param(builder, kParamTag, kButtonType, "b"));

    ast::Method probe;
    probe.name = builder.intern("探针");
    probe.tag = kProbeTag;
    probe.params = ast::Range{0, 1};
    probe.ret_type = 0;
    probe.body = w17_block(builder, {w17_return(builder, 0)});

    ast::Method event;
    event.name = builder.intern("_窗口1_创建完毕");
    event.tag = kEventTag;
    event.owner = 0x195B0001u;
    event.ret_type = 0;
    const ast::ExprId marker = w17_core_call(
        builder, 428, {w17_int_literal(builder, 1)});
    event.body = w17_block(
        builder,
        {w50_user_call_stmt(builder, kProbeTag, 0, {marker}),
         w17_return(builder, 0)});
    program.methods.push_back(probe);
    program.methods.push_back(event);
    W25WindowFixture fixture = w25_window_fixture(builder, event.owner);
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
    // push edx(unit); push eax(obj); cmp ecx,0x0001000B
    if (!w53_has_bytes(code, {0x52, 0x50, 0x81, 0xF9, 0x0B, 0x00, 0x01,
                              0x00})) {
        return fail(
            "w53b: 组件实参未按 ECL 顺序（先 unit 后 obj）压栈");
    }
    // 旧的 pop edx/push edx/pop eax/push eax 空操作洗牌必须消失。
    if (w53_has_bytes(code, {0x5A, 0x52, 0x58, 0x50})) {
        return fail("w53b: 仍存在 pop/push 空操作洗牌");
    }
    return {};
}

// §5.3：组件表达式作库命令实参（`复制窗口组件 (取标记组件 (1), dst)`）。
// ECL 源 MDATA = {lo=obj, hi=unit, dt=实际组件码}
//（tmp/r-unblocked/asrv_component_expr/ecl.dis 0x88-0xd6），第二参目标仍
// 走 AS_RECEIVE_VAR 的 8B 槽地址。
Status test_w53c_library_component_expr_arg() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};
    }
    constexpr std::uint32_t kButtonType = 0x0001000Bu;
    constexpr std::uint32_t kDstTag = 0x255C0001u;
    constexpr std::uint32_t kEventTag = 0x045C0002u;
    constexpr std::uint32_t kCommandCopyWinUnit = 211;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, kDstTag, kButtonType, "dst"));

    ast::Method event;
    event.name = builder.intern("_窗口1_创建完毕");
    event.tag = kEventTag;
    event.owner = 0x195C0001u;
    event.ret_type = 0;
    event.locals = ast::Range{0, 1};
    const ast::ExprId marker = w17_core_call(
        builder, 428, {w17_int_literal(builder, 1)});
    event.body = w17_block(
        builder,
        {w53_core_call_stmt(
             builder, kCommandCopyWinUnit,
             {marker, w17_variable(builder, kDstTag)}),
         w17_return(builder, 0)});
    program.methods.push_back(event);
    W25WindowFixture fixture = w25_window_fixture(builder, event.owner);
    program.windows.push_back(fixture.window);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::MethodCodegenOptions options;
    options.windows = &fixture.refs;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) return generated.status();
    const codegen::GeneratedMethod& code = generated.value();
    if (!w25_has_fixup(code, "_krnln_fnGetSpecTagUnit")) {
        return fail("w53c: 未发射取标记组件");
    }
    if (!w25_has_fixup(code, "_krnln_fnCopyWinUnit")) {
        return fail("w53c: 未发射复制窗口组件");
    }
    // 源槽（arg0 slot 0）必须写 {eax=lo, edx=hi, ecx=dt}，不得退化为
    // 整数 dt：`mov [esp],eax; mov [esp+4],edx; mov [esp+8],ecx`。
    if (!w53_has_bytes(code, {0x89, 0x04, 0x24, 0x89, 0x54, 0x24, 0x04,
                              0x89, 0x4C, 0x24, 0x08})) {
        return fail("w53c: 源 MDATA 未写 {lo=obj, hi=unit, dt}");
    }
    return {};
}

// §2.4（C22-4）：组件型方法 `返回 (取标记组件 (1))`——ECL 1.2.5.7 在被调方
// 内按返回类型做运行期检查（`cmp ecx,<类型码>` / `MReportError(5)`）后
// 直接转发 EDX:EAX={obj,unit}，调用方无隐藏返回槽
//（tmp/r22-r2/win-ret_ecl.dis 0x19c-0x20b）。COFF 与 LinkImage 两条通道
// 都必须生成该检查；非单元命令的 kDtAll 源仍按原诊断拒绝，不能放宽为
// “所有 ALL 源都可返回组件”。
Status test_w53d_unit_result_component_return() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};
    }
    constexpr std::uint32_t kButtonType = 0x0001000Bu;  // 按钮
    constexpr std::uint32_t kAllType = 0x80000000u;     // 通用型
    constexpr std::uint32_t kGetterTag = 0x045D0001u;
    constexpr std::uint32_t kAllTag = 0x045D0002u;
    constexpr std::uint32_t kBadTag = 0x045D0003u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));

    ast::Method getter;
    getter.name = builder.intern("取按钮");
    getter.tag = kGetterTag;
    getter.owner = 0x195D0001u;  // 窗口程序集：成员命令隐式接收者
    getter.ret_type = kButtonType;
    const ast::ExprId marker =
        w17_core_call(builder, 428, {w17_int_literal(builder, 1)});
    getter.body = w17_block(builder, {w17_return(builder, marker)});

    // 负例：通用型（kDtAll）用户方法结果不是单元命令，仍按原诊断拒绝。
    ast::Method generic;
    generic.name = builder.intern("取通用");
    generic.tag = kAllTag;
    generic.ret_type = kAllType;
    generic.body = w17_block(builder, {});
    ast::Method bad;
    bad.name = builder.intern("错误返回");
    bad.tag = kBadTag;
    bad.ret_type = kButtonType;
    bad.body = w17_block(
        builder,
        {w17_return(builder, w50_user_call(builder, kAllTag, 0, {}))});

    program.methods.push_back(getter);
    program.methods.push_back(generic);
    program.methods.push_back(bad);
    W25WindowFixture fixture = w25_window_fixture(builder, getter.owner);
    program.windows.push_back(fixture.window);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);

    codegen::MethodCodegenOptions coff;
    coff.user_methods = &table;
    coff.windows = &fixture.refs;
    auto code = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), coff);
    if (!code.ok()) return code.status();
    if (!w25_has_fixup(code.value(), "_krnln_fnGetSpecTagUnit")) {
        return fail("w53d: COFF 未发射取标记组件");
    }
    if (!w25_has_fixup(code.value(), "_krnl_MReportError")) {
        return fail("w53d: COFF 缺少运行期类型检查");
    }
    // push eax(obj); push edx(unit); cmp ecx,0x0001000B
    if (!w53_has_bytes(code.value(), {0x50, 0x52, 0x81, 0xF9, 0x0B, 0x00,
                                      0x01, 0x00})) {
        return fail(
            "w53d: COFF 未在检查前保存 obj/unit，或比较类型码不是 "
            "0x0001000B");
    }
    // pop edx(unit); pop eax(obj)：检查后按反向恢复。
    if (!w53_has_bytes(code.value(), {0x5A, 0x58})) {
        return fail("w53d: COFF 类型检查后未按 unit/obj 弹回");
    }

    // LinkImage：MCallKrnlLibCmd 直接返回 eax/edx/ecx，检查/转发形态一致。
    codegen::MethodCodegenOptions link;
    link.user_methods = &table;
    link.windows = &fixture.refs;
    link.call_abi = codegen::CallAbi::kLinkImage;
    link.module_mode = true;
    auto link_code = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), link);
    if (!link_code.ok()) return link_code.status();
    if (!w25_has_fixup(link_code.value(), "__ecxx_help_0x0c")) {
        return fail("w53d: LinkImage 未走 MCallKrnlLibCmd help 槽");
    }
    if (!w25_has_fixup(link_code.value(), "__ecxx_help_0x00")) {
        return fail("w53d: LinkImage 缺少 MReportError 运行期检查");
    }
    if (!w53_has_bytes(link_code.value(), {0x50, 0x52, 0x81, 0xF9, 0x0B,
                                           0x00, 0x01, 0x00})) {
        return fail("w53d: LinkImage 检查前未保存 obj/unit");
    }
    if (!w53_has_bytes(link_code.value(), {0x5A, 0x58})) {
        return fail("w53d: LinkImage 类型检查后未按 unit/obj 弹回");
    }

    // 负例：通用型调用源仍是“组件型返回值类型不匹配”。
    auto bad_code = codegen::generate_method_ex(
        program, program.methods[2], layout.value(), coff);
    if (bad_code.ok()) {
        return fail("w53d: 非单元命令的 ALL 返回不应编译成功");
    }
    if (bad_code.status().message().find("组件型返回值类型不匹配") ==
        std::string::npos) {
        return fail("w53d: ALL 源负例缺少原诊断: " +
                    bad_code.status().message());
    }
    return {};
}

// ---------- backlog-ecl-repro4 §4：裸控件值 ABI ----------


namespace {
void r_barectrl_add_component(W25WindowFixture& fixture,
                              std::uint32_t tag,
                              std::uint32_t type_code,
                              std::string_view name) {
    window::WindowVariableRef ref;
    ref.tag = tag;
    ref.object_tag = tag;
    ref.type_code = type_code;
    ref.name = std::string(name);
    fixture.refs.push_back(std::move(ref));
}
}  // namespace


// 裸控件名作为用户方法实参：与被调方 ECL 约定一致压 8B
// {lo=窗口对象 TAG, hi=控件 TAG}（先压 hi、再压 lo）。
Status test_r_barectrl_user_arg() {
    constexpr std::uint32_t kButtonType = 0x0001000Bu;
    constexpr std::uint32_t kParamTag = 0x251B0001u;
    constexpr std::uint32_t kTargetTag = 0x041B0001u;
    constexpr std::uint32_t kCallerTag = 0x041B0002u;
    constexpr std::uint32_t kButtonTag = 0x16000001u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w50_param(builder, kParamTag, kButtonType, "c"));
    ast::Assembly assembly;
    assembly.name = builder.intern("窗口程序集_窗口1");
    assembly.tag = 0x19000001u;
    program.assemblies.push_back(assembly);

    ast::Method target;
    target.name = builder.intern("探针");
    target.tag = kTargetTag;
    target.owner = assembly.tag;
    target.params = ast::Range{0, 1};
    target.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用方");
    caller.tag = kCallerTag;
    caller.owner = assembly.tag;
    caller.body = w17_block(
        builder, {w50_user_call_stmt(builder, kTargetTag, 0,
                                     {w17_variable(builder, kButtonTag)})});
    program.methods.push_back(target);
    program.methods.push_back(caller);

    W25WindowFixture fixture = w25_window_fixture(builder, assembly.tag);
    r_barectrl_add_component(fixture, kButtonTag, kButtonType, "按钮1");
    program.windows.push_back(fixture.window);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::MethodCodegenOptions options;
    options.windows = &fixture.refs;
    options.user_methods = &table;
    auto generated = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), options);
    if (!generated.ok()) return generated.status();
    const codegen::GeneratedMethod& code = generated.value();
    // push hi(控件 TAG); push lo(窗口对象 TAG)（ECL 实参顺序）。
    if (!w53_has_bytes(code,
                       {0x68, 0x01, 0x00, 0x00, 0x16,
                        0x68, 0x01, 0x00, 0x00, 0x52})) {
        return fail(
            "r_barectrl_user_arg: 未按 {hi=控件 TAG, lo=窗口对象 TAG} 压栈");
    }
    return {};
}

// 裸控件名作为库实参：`复制窗口组件 (按钮1, dst)` 源 MDATA
// {lo=窗口对象 TAG, hi=控件 TAG, dt=控件类型码 0x0001000B}，
// dst 为 AS_RECEIVE_VAR 8B 槽地址 + dt=0x0001000B（ECL §4.2）。
Status test_r_barectrl_library_dt() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机缺 krnln.fne：跳过。
    }
    constexpr std::uint32_t kButtonType = 0x0001000Bu;
    constexpr std::uint32_t kDstTag = 0x251B0002u;
    constexpr std::uint32_t kEventTag = 0x041B0003u;
    constexpr std::uint32_t kButtonTag = 0x16000001u;
    constexpr std::uint32_t kCommandCopyWinUnit = 211;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, kDstTag, kButtonType, "dst"));

    ast::Method event;
    event.name = builder.intern("_窗口1_创建完毕");
    event.tag = kEventTag;
    event.owner = 0x191B0001u;
    event.ret_type = 0;
    event.locals = ast::Range{0, 1};
    event.body = w17_block(
        builder,
        {w53_core_call_stmt(builder, kCommandCopyWinUnit,
                            {w17_variable(builder, kButtonTag),
                             w17_variable(builder, kDstTag)}),
         w17_return(builder, 0)});
    program.methods.push_back(event);
    W25WindowFixture fixture = w25_window_fixture(builder, event.owner);
    r_barectrl_add_component(fixture, kButtonTag, kButtonType, "按钮1");
    program.windows.push_back(fixture.window);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::MethodCodegenOptions options;
    options.windows = &fixture.refs;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) return generated.status();
    const codegen::GeneratedMethod& code = generated.value();
    if (!w25_has_fixup(code, "_krnln_fnCopyWinUnit")) {
        return fail("r_barectrl_library_dt: 未发射复制窗口组件");
    }
    // 源 MDATA：mov [esp],0x52000001; mov [esp+4],0x16000001;
    // mov [esp+8],0x0001000B。
    if (!w53_has_bytes(code,
                       {0xC7, 0x04, 0x24, 0x01, 0x00, 0x00, 0x52,
                        0xC7, 0x44, 0x24, 0x04, 0x01, 0x00, 0x00, 0x16,
                        0xC7, 0x44, 0x24, 0x08, 0x0B, 0x00, 0x01, 0x00})) {
        return fail("r_barectrl_library_dt: 源 MDATA 不是 "
                    "{lo=窗口对象, hi=控件, dt=0x1000B}");
    }
    // 目标 dst：AS_RECEIVE_VAR 槽地址 + dt=0x0001000B。
    if (!w53_has_bytes(code,
                       {0x89, 0x44, 0x24, 0x0C,
                        0xC7, 0x44, 0x24, 0x10, 0x00, 0x00, 0x00, 0x00,
                        0xC7, 0x44, 0x24, 0x14, 0x0B, 0x00, 0x01, 0x00})) {
        return fail("r_barectrl_library_dt: dst 接收槽 dt 不是 0x1000B");
    }
    return {};
}

// ---------- 对象局部表示 / Variant 所有权（backlog-ecl-repro3 §1） ----------
//
// ECL OBJ 定标（tmp/r-unblocked/varrret/ecl.dis、tmp/objprobe/*/ecl.dis）：
//   - `对象` 局部是 4B 槽 → 独立 8B 块；入口 MMalloc(8)+清零，退出
//     ObjClear+MFree；空对象是清零块，不是 NULL。
//   - 库返回的临时 Variant 赋给 Variant 左值是**转移**块指针，不克隆。
//   - 全局/静态 Variant 在程序退出清理例程里 VariantClear+MFree。

namespace {
constexpr std::uint32_t kObjTestComObject = 0x00010030u;
constexpr std::uint32_t kObjTestVariant = 0x00010031u;
constexpr std::uint32_t kObjTestText = 0x80000004u;
constexpr std::uint32_t kObjTestInt = 0x80000301u;
}  // namespace

namespace {
ast::StmtId obj_test_core_stmt(ast::AstBuilder& builder, std::uint32_t tag,
                               ast::ExprId receiver,
                               const std::vector<ast::ExprId>& args) {
    ast::Stmt stmt;
    stmt.kind = ast::StmtKind::CallStmt;
    stmt.ref = w50d_core_ref(builder, tag);
    stmt.expr_a = receiver;
    stmt.kids = builder.add_expr_children(args);
    return builder.add_stmt(stmt);
}
}  // namespace


// 对象局部：入口 MMalloc(8)+清零写槽；接收者 lo=块指针、dt=0x10030；
// 退出 ObjClear + MFree。
Status test_object_local_lifecycle() {
    constexpr std::uint32_t kObjectTag = 0x255E0101u;
    constexpr std::uint32_t kMethodTag = 0x045E0101u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, kObjectTag, kObjTestComObject, "obj"));
    ast::Method method;
    method.name = builder.intern("对象局部");
    method.tag = kMethodTag;
    method.locals = ast::Range{0, 1};
    method.body = w17_block(
        builder,
        {obj_test_core_stmt(builder, 593,
                            w17_variable(builder, kObjectTag),
                            {w25_text_literal(builder, "X")}),
         w17_return(builder, w17_int_literal(builder, 0))});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), {});
    if (!generated.ok()) {
        return fail("object_local_lifecycle: " +
                    generated.status().message());
    }
    const codegen::GeneratedMethod& code = generated.value();
    if (!w25_has_fixup(code, "_krnl_MMalloc") ||
        !w25_has_fixup(code, "_krnln_fnObjGetProperty") ||
        !w25_has_fixup(code, "_krnln_fnObjClear") ||
        !w25_has_fixup(code, "_krnl_MFree")) {
        return fail("object_local_lifecycle: 缺少对象块分配/属性/清理序列");
    }
    // 接收者 MDATA dt=0x00010030 必须出现在立即数中。
    const std::uint8_t kDt[] = {0x30, 0x00, 0x01, 0x00};
    if (std::search(code.code.begin(), code.code.end(), kDt, kDt + 4) ==
        code.code.end()) {
        return fail("object_local_lifecycle: 缺少 dt=0x10030 立即数");
    }
    return {};
}

// 全局/静态 `对象` 与对象定长数组：启动序言分配 8B 块，退出 ObjClear+MFree。
Status test_object_global_array_lifecycle() {
    constexpr std::uint32_t kGlobalTag = 0x255E0201u;
    constexpr std::uint32_t kArrayTag = 0x255E0202u;
    constexpr std::uint32_t kMethodTag = 0x045E0201u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, kGlobalTag, kObjTestComObject, "gobj"));
    ast::VarDecl array =
        w17_var_decl(builder, kArrayTag, kObjTestComObject, "gobjs");
    const std::uint32_t dims[] = {2};
    array.dims = 1;
    array.dim_lens = builder.add_dim_lens(dims);
    program.vars.push_back(array);
    program.globals = ast::Range{0, 2};

    ast::Method method;
    method.name = builder.intern("启动");
    method.tag = kMethodTag;
    method.body =
        w17_block(builder, {w17_return(builder, w17_int_literal(builder, 0))});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::DataVariable* global = layout.value().find(kGlobalTag);
    const codegen::DataVariable* array_data = layout.value().find(kArrayTag);
    if (global == nullptr || global->type != codegen::ValueType::Object ||
        global->size != 4) {
        return fail("object_global_array_lifecycle: 全局对象槽不是 4B");
    }
    if (array_data == nullptr || !array_data->is_array ||
        array_data->element_type != codegen::ValueType::Object ||
        array_data->array_element_count != 2) {
        return fail("object_global_array_lifecycle: 对象数组布局错误");
    }

    codegen::MethodCodegenOptions options;
    options.init_global_arrays = true;
    options.global_cleanup = true;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) {
        return fail("object_global_array_lifecycle: " +
                    generated.status().message());
    }
    const codegen::GeneratedMethod& code = generated.value();
    if (!w25_has_fixup(code, "_krnl_MMalloc") ||
        !w25_has_fixup(code, "_krnln_fnObjClear") ||
        !w25_has_fixup(code, "_krnl_MFree")) {
        return fail("object_global_array_lifecycle: 缺少全局对象生命周期");
    }
    return {};
}

// 库返回的临时 Variant 赋给 Variant 左值 = 转移指针（不 VariantCopy）。
Status test_variant_temp_transfer() {
    constexpr std::uint32_t kObjectTag = 0x255E0301u;
    constexpr std::uint32_t kVariantTag = 0x255E0302u;
    constexpr std::uint32_t kMethodTag = 0x045E0301u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, kObjectTag, kObjTestComObject, "obj"));
    program.vars.push_back(
        w17_var_decl(builder, kVariantTag, kObjTestVariant, "v"));
    const ast::ExprId read = w50d_core_call(
        builder, 593, w17_variable(builder, kObjectTag),
        {w25_text_literal(builder, "X")});
    ast::Method method;
    method.name = builder.intern("临时转移");
    method.tag = kMethodTag;
    method.locals = ast::Range{0, 2};
    method.body = w17_block(
        builder,
        {w17_assign(builder, w17_variable(builder, kVariantTag), read),
         w17_return(builder, w17_int_literal(builder, 0))});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), {});
    if (!generated.ok()) {
        return fail("variant_temp_transfer: " +
                    generated.status().message());
    }
    const codegen::GeneratedMethod& code = generated.value();
    if (!w25_has_fixup(code, "_krnln_fnObjGetProperty") ||
        !w25_has_fixup(code, "_krnln_fnVariantClear")) {
        return fail("variant_temp_transfer: 缺少读属性/VariantClear");
    }
    if (w25_has_fixup(code, "_krnln_fnVariantCopy")) {
        return fail("variant_temp_transfer: 临时返回仍走 VariantCopy 克隆");
    }
    return {};
}

// 全局/静态 Variant：程序退出清理例程 VariantClear + MFree。
Status test_variant_global_cleanup() {
    constexpr std::uint32_t kGlobalTag = 0x255E0401u;
    constexpr std::uint32_t kStaticTag = 0x255E0402u;
    constexpr std::uint32_t kMethodTag = 0x045E0401u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, kGlobalTag, kObjTestVariant, "gv"));
    ast::VarDecl local =
        w17_var_decl(builder, kStaticTag, kObjTestVariant, "sv");
    local.flags = 1;  // 静态局部
    program.vars.push_back(local);
    program.globals = ast::Range{0, 1};

    ast::Method method;
    method.name = builder.intern("启动");
    method.tag = kMethodTag;
    method.locals = ast::Range{1, 1};
    method.body =
        w17_block(builder, {w17_return(builder, w17_int_literal(builder, 0))});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::MethodCodegenOptions options;
    options.init_global_arrays = true;
    options.global_cleanup = true;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) {
        return fail("variant_global_cleanup: " +
                    generated.status().message());
    }
    const codegen::GeneratedMethod& code = generated.value();
    if (!w25_has_fixup(code, "_krnln_fnVariantClear") ||
        !w25_has_fixup(code, "_krnl_MFree")) {
        return fail("variant_global_cleanup: 缺少退出清理");
    }
    bool global_symbol = false;
    for (const codegen::GlobalFixup& fixup : code.fixups) {
        if (fixup.symbol.rfind("__ecxx_v_", 0) == 0 ||
            fixup.symbol.rfind("__ecxx_static_", 0) == 0) {
            global_symbol = true;
            break;
        }
    }
    if (!global_symbol) {
        return fail("variant_global_cleanup: 清理未引用全局/静态槽");
    }
    return {};
}

// B106 缺陷 A：变体型数组元素赋值。owned 临时源（用户方法返回变体型）走
// ECL OBJ 的“转移安装”：清/放旧元素后直接装源块，**不** VariantCopy；借用
// 源（变体型局部变量）仍 clone-new(VariantCopy)。断言生成代码的调用序列。
Status test_variant_array_assign_owned_transfer() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kVariant = 0x00010031u;
    constexpr std::uint32_t kLocalX = 0x256E0001u;
    constexpr std::uint32_t kArr = 0x026E0002u;
    constexpr std::uint32_t kLocalV = 0x256E0003u;
    constexpr std::uint32_t kGetterTag = 0x046E0001u;
    constexpr std::uint32_t kTransferTag = 0x046E0002u;
    constexpr std::uint32_t kBorrowTag = 0x046E0003u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, kLocalX, kVariant, "x"));
    ast::VarDecl arr = w17_var_decl(builder, kArr, kVariant, "arr");
    arr.dims = 1;
    const std::uint32_t lengths[] = {1};
    arr.dim_lens = builder.add_dim_lens(lengths);
    program.vars.push_back(arr);
    program.vars.push_back(w17_var_decl(builder, kLocalV, kVariant, "v"));

    ast::Method getter;
    getter.name = builder.intern("造变体");
    getter.tag = kGetterTag;
    getter.ret_type = kVariant;
    getter.locals = ast::Range{0, 1};
    getter.body = w17_block(
        builder, {w17_return(builder, w17_variable(builder, kLocalX))});

    const ast::ExprId element = w50b_index(
        builder, w17_variable(builder, kArr), w17_int_literal(builder, 1));
    ast::Method transfer;
    transfer.name = builder.intern("主转移");
    transfer.tag = kTransferTag;
    transfer.ret_type = kInt;
    transfer.locals = ast::Range{1, 2};  // arr, v
    transfer.body = w17_block(
        builder,
        {w17_assign(builder, element,
                    w50_user_call(builder, kGetterTag, 0, {})),
         w17_return(builder, w17_int_literal(builder, 0))});

    const ast::ExprId element2 = w50b_index(
        builder, w17_variable(builder, kArr), w17_int_literal(builder, 1));
    ast::Method borrow;
    borrow.name = builder.intern("主借用");
    borrow.tag = kBorrowTag;
    borrow.ret_type = kInt;
    borrow.locals = ast::Range{1, 2};
    borrow.body = w17_block(
        builder,
        {w17_assign(builder, element2, w17_variable(builder, kLocalV)),
         w17_return(builder, w17_int_literal(builder, 0))});

    program.methods.push_back(getter);
    program.methods.push_back(transfer);
    program.methods.push_back(borrow);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;

    auto generated = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), options);
    if (!generated.ok()) {
        return fail("variant_array_assign_owned_transfer: " +
                    generated.status().message());
    }
    const codegen::GeneratedMethod& code = generated.value();
    if (!w25_has_fixup(code, "_krnln_fnVariantClear") ||
        !w25_has_fixup(code, "_krnl_MFree")) {
        return fail("variant_array_assign_owned_transfer: 缺少旧元素释放");
    }
    if (w25_has_fixup(code, "_krnln_fnVariantCopy")) {
        return fail(
            "variant_array_assign_owned_transfer: owned 源仍走 VariantCopy");
    }

    auto borrowed = codegen::generate_method_ex(
        program, program.methods[2], layout.value(), options);
    if (!borrowed.ok()) {
        return fail("variant_array_assign_owned_transfer(borrow): " +
                    borrowed.status().message());
    }
    if (!w25_has_fixup(borrowed.value(), "_krnln_fnVariantCopy")) {
        return fail(
            "variant_array_assign_owned_transfer: 借用源应走 VariantCopy");
    }
    return {};
}

// B106 缺陷 C：`参考 通用型` 形参接收 owned 变体型临时实参（用户方法返回）。
// 实参块存入 4B 临时槽后仅传槽地址，被调方只借用；调用后调用方必须
// VariantClear+MFree（ECL OBJ tmp/b106/refall 黄金）。调用方无变体型局部，
// 生成的 VariantClear 只可能来自该释放路径。
Status test_variant_ref_all_owned_release() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kVariant = 0x00010031u;
    constexpr std::uint32_t kAll = 0x80000000u;
    constexpr std::uint32_t kLocalX = 0x256F0001u;
    constexpr std::uint32_t kParamA = 0x256F0002u;
    constexpr std::uint32_t kGetterTag = 0x046F0001u;
    constexpr std::uint32_t kCalleeTag = 0x046F0002u;
    constexpr std::uint32_t kCallerTag = 0x046F0003u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, kLocalX, kVariant, "x"));
    program.vars.push_back(w50_param(builder, kParamA, kAll, "a", 2u));  // 参考

    ast::Method getter;
    getter.name = builder.intern("造变体");
    getter.tag = kGetterTag;
    getter.ret_type = kVariant;
    getter.locals = ast::Range{0, 1};
    getter.body = w17_block(
        builder, {w17_return(builder, w17_variable(builder, kLocalX))});

    ast::Method callee;
    callee.name = builder.intern("看考");
    callee.tag = kCalleeTag;
    callee.params = ast::Range{1, 1};
    callee.ret_type = kInt;
    callee.body = w17_block(
        builder, {w17_return(builder, w17_int_literal(builder, 0))});

    ast::Method caller;
    caller.name = builder.intern("主");
    caller.tag = kCallerTag;
    caller.ret_type = kInt;
    caller.body = w17_block(
        builder,
        {w50_user_call_stmt(builder, kCalleeTag, 0,
                            {w50_user_call(builder, kGetterTag, 0, {})}),
         w17_return(builder, w17_int_literal(builder, 0))});

    program.methods.push_back(getter);
    program.methods.push_back(callee);
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    auto generated = codegen::generate_method_ex(
        program, program.methods[2], layout.value(), options);
    if (!generated.ok()) {
        return fail("variant_ref_all_owned_release: " +
                    generated.status().message());
    }
    const codegen::GeneratedMethod& code = generated.value();
    if (!w25_has_fixup(code, "_krnln_fnVariantClear") ||
        !w25_has_fixup(code, "_krnl_MFree")) {
        return fail(
            "variant_ref_all_owned_release: 参考通用型变体型临时未释放");
    }
    return {};
}

// ---------- P2/P2b/P2c/P3：窗口.控件对象引用与组件多项选择赋值 ----------
//
// 接单工程 `窗口_主界面.[控件TAG]` 被属性表当成“没有属性”；组件型目标
// （编辑框/高级表格 0x00010005/0x00060001）整体赋值源是 `多项选择` 的
// 通用型 0x80000000。这里用 krnln 编辑框类型（0x00010005）覆盖：
//   - `窗口.控件` 0x16 成员不是属性，对象引用解析出控件类型码；
//   - 8B {obj,unit} 相等比较（obj 相同、unit 不同必须不等）；
//   - `组件 ＝ 多项选择(索引, 窗口.控件…)` 运行期按索引选对象；
//   - 通用型源不是多项选择时保留原类型不匹配诊断。


namespace {
constexpr std::uint32_t kW39EditType = 0x00010005u;  // krnln 编辑框
constexpr std::uint32_t kW39DstTag = 0x15390001u;
constexpr std::uint32_t kW39AllTag = 0x15390002u;
constexpr std::uint32_t kW39ControlA = 0x16000101u;
constexpr std::uint32_t kW39ControlB = 0x16000102u;
constexpr std::uint32_t kW39WindowObject = 0x52000001u;
constexpr std::uint32_t kW39MethodTag = 0x04390001u;
constexpr std::uint16_t kW39Eq = 38;
}  // namespace

namespace {
W25WindowFixture w39_prepare(ast::Program& program,
                             ast::AstBuilder& builder) {
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, kW39DstTag, kW39EditType, "dst"));
    program.globals = ast::Range{0, 1};
    W25WindowFixture fixture = w25_window_fixture(builder, 0x19000001u);
    r_barectrl_add_component(fixture, kW39ControlA, kW39EditType, "编辑框1");
    r_barectrl_add_component(fixture, kW39ControlB, kW39EditType, "编辑框2");
    program.windows.push_back(fixture.window);
    return fixture;
}
}  // namespace

namespace {
ast::ExprId w39_control(ast::AstBuilder& builder, std::uint32_t tag) {
    return w25_member_expr(builder, w17_variable(builder, kW39WindowObject),
                           tag, 0);
}
}  // namespace

namespace {
ast::ExprId w39_control_compare(ast::AstBuilder& builder,
                                std::uint32_t tag) {
    return w17_binary(builder, kW39Eq, w17_variable(builder, kW39DstTag),
                      w39_control(builder, tag));
}
}  // namespace

namespace {
ast::Method w39_method(ast::AstBuilder& builder, ast::StmtId body) {
    ast::Method method;
    method.name = builder.intern("_窗口1_创建完毕");
    method.tag = kW39MethodTag;
    method.owner = 0x19000001u;
    method.ret_type = 0;
    method.body = body;
    return method;
}
}  // namespace

// 生成并 JIT 执行 program.methods[0]（返回 eax 整数）。
namespace {
Status w39_run(ast::Program& program,
               const codegen::MethodCodegenOptions& options, int& result,
               codegen::GeneratedMethod* generated_out = nullptr) {
    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) return generated.status();
    if (generated_out != nullptr) *generated_out = generated.value();
    W17JitMemory memory;
    if (auto status =
            w17_prepare(generated.value(), layout.value(), memory);
        !status.ok()) {
        return status;
    }
    result = ecxx_jit_invoke0(memory.code);
    return {};
}
}  // namespace


// 0x16 控件成员不再是窗口属性：`dst ＝ 窗口.控件A` + `dst ＝ 窗口.控件A`
// 生成成功（旧路径报“没有属性”），且比较按 8B 对象引用为真。
Status test_w39_control_member_object_ref() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};
    }
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    W25WindowFixture fixture = w39_prepare(program, builder);
    const ast::ExprId dst = w17_variable(builder, kW39DstTag);
    const ast::ExprId control = w39_control(builder, kW39ControlA);
    const ast::StmtId assign = w17_assign(builder, dst, control);
    const ast::ExprId compare = w17_binary(builder, kW39Eq, dst, control);
    program.methods.push_back(w39_method(
        builder, w17_block(builder, {assign, w17_return(builder, compare)})));

    codegen::MethodCodegenOptions options;
    options.windows = &fixture.refs;
    codegen::GeneratedMethod code;
    int result = -1;
    if (auto status = w39_run(program, options, result, &code);
        !status.ok()) {
        return fail("w39_control_member_object_ref: " +
                    status.message());
    }
    if (result != 1) {
        return fail("w39_control_member_object_ref: 对象比较结果 " +
                    std::to_string(result));
    }
    if (!w25_has_u32(code, kW39WindowObject) ||
        !w25_has_u32(code, kW39ControlA)) {
        return fail("w39_control_member_object_ref: 缺少 {窗口,控件} 常量");
    }
    if (w25_has_fixup(code, "_krnl_MReadProperty") ||
        w25_has_fixup(code, "_krnl_MWriteProperty")) {
        return fail("w39_control_member_object_ref: 控件对象引用误走属性 API");
    }
    return {};
}

// 8B {obj,unit} 比较：同一窗口的控件 obj 相同、unit 不同。赋值控件A 后
// 与控件B 比较必须为假（只比 obj 的实现会误判为真）。
Status test_w39_control_member_compare_unit() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};
    }
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    W25WindowFixture fixture = w39_prepare(program, builder);
    const ast::ExprId dst = w17_variable(builder, kW39DstTag);
    const ast::StmtId assign =
        w17_assign(builder, dst, w39_control(builder, kW39ControlA));
    const ast::ExprId compare = w39_control_compare(builder, kW39ControlB);
    program.methods.push_back(w39_method(
        builder, w17_block(builder, {assign, w17_return(builder, compare)})));

    codegen::MethodCodegenOptions options;
    options.windows = &fixture.refs;
    int result = -1;
    if (auto status = w39_run(program, options, result); !status.ok()) {
        return fail("w39_control_member_compare_unit: " +
                    status.message());
    }
    if (result != 0) {
        return fail("w39_control_member_compare_unit: 不同 unit 比较结果 " +
                    std::to_string(result));
    }
    return {};
}

// `dst ＝ 多项选择(index, 窗口.控件A, 窗口.控件B)`：索引 1/2 各选一个，
// 运行期写回目标 8B 对象标识后用对象比较读回。
Status test_w39_component_choose_assign() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};
    }
    const auto run_index = [](int index, int& result) -> Status {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        W25WindowFixture fixture = w39_prepare(program, builder);
        const ast::ExprId dst = w17_variable(builder, kW39DstTag);
        const ast::ExprId choose = w17_core_call(
            builder, 202,
            {w17_int_literal(builder, index),
             w39_control(builder, kW39ControlA),
             w39_control(builder, kW39ControlB)});
        const ast::StmtId assign = w17_assign(builder, dst, choose);
        const ast::ExprId compare =
            w39_control_compare(builder, kW39ControlB);
        program.methods.push_back(w39_method(
            builder,
            w17_block(builder, {assign, w17_return(builder, compare)})));
        codegen::MethodCodegenOptions options;
        options.windows = &fixture.refs;
        return w39_run(program, options, result);
    };
    int first = -1;
    if (auto status = run_index(1, first); !status.ok()) {
        return fail("w39_component_choose_assign[1]: " +
                    status.message());
    }
    if (first != 0) {
        return fail("w39_component_choose_assign[1]: 索引 1 未选中控件A，"
                    "比较控件B 结果 " + std::to_string(first));
    }
    int second = -1;
    if (auto status = run_index(2, second); !status.ok()) {
        return fail("w39_component_choose_assign[2]: " +
                    status.message());
    }
    if (second != 1) {
        return fail("w39_component_choose_assign[2]: 索引 2 未选中控件B，"
                    "比较控件B 结果 " + std::to_string(second));
    }
    return {};
}

// 通用型（0x80000000）源不是多项选择：保留原类型不匹配诊断，不静默接受。
Status test_w39_component_assign_all_source_rejected() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};
    }
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    W25WindowFixture fixture = w39_prepare(program, builder);
    program.vars.push_back(
        w17_var_decl(builder, kW39AllTag, 0x80000000u, "all"));
    program.globals = ast::Range{0, 2};
    const ast::StmtId assign = w17_assign(
        builder, w17_variable(builder, kW39DstTag),
        w17_variable(builder, kW39AllTag));
    program.methods.push_back(w39_method(
        builder,
        w17_block(builder, {assign, w17_return(builder, w17_int_literal(
                                                builder, 0))})));

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::MethodCodegenOptions options;
    options.windows = &fixture.refs;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (generated.ok()) {
        return fail("w39_component_assign_all_source_rejected: "
                    "通用型源被静默接受");
    }
    if (generated.status().message().find(
            "组件型对象整体赋值类型不匹配") == std::string::npos) {
        return fail("w39_component_assign_all_source_rejected: 诊断不符: " +
                    generated.status().message());
    }
    return {};
}

// ---------- W54：结构/类 `多项选择` 整体赋值（ECL 1.2.5.7 OBJ） ----------

// POD 结构：`s ＝ 多项选择(i, g1, g2)`，索引 1/2 各选一个，JIT 读回。
Status test_w54_struct_choose_pod() {
    if (sizeof(void*) != 4) return {};
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kPointTag = 0x0A540001u;
    constexpr std::uint32_t kFieldX = 0x0B540001u;
    constexpr std::uint32_t kFieldY = 0x0B540002u;
    constexpr std::uint32_t kG1 = 0x03540001u;
    constexpr std::uint32_t kG2 = 0x03540002u;
    constexpr std::uint32_t kS = 0x25540001u;
    constexpr std::uint32_t kI = 0x25540002u;

    const auto run_index = [&](int index, int& result) -> Status {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        program.libraries.push_back(builder.intern("krnln"));
        w20c1_add_type(program, builder, kPointTag, "点",
                       {{kFieldX, kInt, "x"}, {kFieldY, kInt, "y"}});
        program.vars.push_back(w17_var_decl(builder, kG1, kPointTag, "g1"));
        program.vars.push_back(w17_var_decl(builder, kG2, kPointTag, "g2"));
        program.vars.push_back(w17_var_decl(builder, kS, kPointTag, "s"));
        program.vars.push_back(w17_var_decl(builder, kI, kInt, "i"));
        program.globals = ast::Range{2, 2};

        ast::Method method;
        method.name = builder.intern("_启动子程序");
        method.tag = 0x01540001u;
        method.ret_type = kInt;
        method.locals = ast::Range{4, 2};
        const ast::ExprId g1x = w20c1_member(builder, kG1, kFieldX, "x");
        const ast::ExprId g2x = w20c1_member(builder, kG2, kFieldX, "x");
        const ast::ExprId sx = w20c1_member(builder, kS, kFieldX, "x");
        const ast::ExprId choose = w17_core_call(
            builder, 202,
            {w17_variable(builder, kI), w17_variable(builder, kG1),
             w17_variable(builder, kG2)});
        method.body = w17_block(
            builder, {w17_assign(builder, g1x, w17_int_literal(builder, 11)),
                      w17_assign(builder, g2x, w17_int_literal(builder, 22)),
                      w17_assign(builder, w17_variable(builder, kI),
                                 w17_int_literal(builder, index)),
                      w17_assign(builder, w17_variable(builder, kS), choose),
                      w17_return(builder, sx)});
        program.methods.push_back(method);
        return w22_run_int_with_globals(program, result);
    };

    int first = -1;
    if (auto status = run_index(1, first); !status.ok()) {
        return fail("w54_struct_choose_pod[1]: " + status.message());
    }
    if (first != 11) {
        return fail("w54_struct_choose_pod[1]: 读回 " +
                    std::to_string(first) + " expected 11");
    }
    int second = -1;
    if (auto status = run_index(2, second); !status.ok()) {
        return fail("w54_struct_choose_pod[2]: " + status.message());
    }
    if (second != 22) {
        return fail("w54_struct_choose_pod[2]: 读回 " +
                    std::to_string(second) + " expected 22");
    }
    return {};
}

// `选择(cond, s1, s2)` 结构整体赋值（ECL 模块预编译体实测形态）：
// 选中分支借用后 clone-new 深拷贝，运行期按条件真/假各选一个。
Status test_w54_struct_select_pod() {
    if (sizeof(void*) != 4) return {};
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kPointTag = 0x0A540101u;
    constexpr std::uint32_t kFieldX = 0x0B540101u;
    constexpr std::uint32_t kFieldY = 0x0B540102u;
    constexpr std::uint32_t kG1 = 0x03540101u;
    constexpr std::uint32_t kG2 = 0x03540102u;
    constexpr std::uint32_t kS = 0x25540101u;
    constexpr std::uint32_t kI = 0x25540102u;

    const auto run_index = [&](int index, int expected) -> Status {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        program.libraries.push_back(builder.intern("krnln"));
        w20c1_add_type(program, builder, kPointTag, "点sel",
                       {{kFieldX, kInt, "x"}, {kFieldY, kInt, "y"}});
        program.vars.push_back(w17_var_decl(builder, kG1, kPointTag, "g1"));
        program.vars.push_back(w17_var_decl(builder, kG2, kPointTag, "g2"));
        program.vars.push_back(w17_var_decl(builder, kS, kPointTag, "s"));
        program.vars.push_back(w17_var_decl(builder, kI, kInt, "i"));
        program.globals = ast::Range{2, 2};

        ast::Method method;
        method.name = builder.intern("_启动子程序");
        method.tag = 0x01540101u;
        method.ret_type = kInt;
        method.locals = ast::Range{4, 2};
        const ast::ExprId g1x = w20c1_member(builder, kG1, kFieldX, "x");
        const ast::ExprId g2x = w20c1_member(builder, kG2, kFieldX, "x");
        const ast::ExprId sx = w20c1_member(builder, kS, kFieldX, "x");
        const ast::ExprId cond = w17_core_call(
            builder, 38,
            {w17_variable(builder, kI), w17_int_literal(builder, 1)});
        const ast::ExprId select = w17_core_call(
            builder, 201,
            {cond, w17_variable(builder, kG1), w17_variable(builder, kG2)});
        method.body = w17_block(
            builder,
            {w17_assign(builder, g1x, w17_int_literal(builder, 11)),
             w17_assign(builder, g2x, w17_int_literal(builder, 22)),
             w17_assign(builder, w17_variable(builder, kI),
                        w17_int_literal(builder, index)),
             w17_assign(builder, w17_variable(builder, kS), select),
             w17_return(builder, sx)});
        program.methods.push_back(method);
        int result = -1;
        if (auto status = w22_run_int_with_globals(program, result);
            !status.ok()) {
            return status;
        }
        if (result != expected) {
            return common::Status::failure(
                "w54_struct_select_pod: 读回 " + std::to_string(result) +
                " expected " + std::to_string(expected));
        }
        return {};
    };
    if (auto status = run_index(1, 11); !status.ok()) {
        return fail("w54_struct_select_pod[真]: " + status.message());
    }
    if (auto status = run_index(2, 22); !status.ok()) {
        return fail("w54_struct_select_pod[假]: " + status.message());
    }
    return {};
}

// 含文本+嵌套结构：选中分支必须深拷贝；修改目标不得污染源全局。
Status test_w54_struct_choose_deep_copy() {
    if (sizeof(void*) != 4) return {};
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kNestedTag = 0x0A540002u;
    constexpr std::uint32_t kNX = 0x0B540011u;
    constexpr std::uint32_t kNT2 = 0x0B540012u;
    constexpr std::uint32_t kStructTag = 0x0A540001u;
    constexpr std::uint32_t kSA = 0x0B540001u;
    constexpr std::uint32_t kST = 0x0B540002u;
    constexpr std::uint32_t kSN = 0x0B540003u;
    constexpr std::uint32_t kG1 = 0x03540011u;
    constexpr std::uint32_t kG2 = 0x03540012u;
    constexpr std::uint32_t kS = 0x25540011u;
    constexpr std::uint32_t kI = 0x25540012u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    w20c1_add_type(program, builder, kNestedTag, "内",
                   {{kNX, kInt, "x"}, {kNT2, kText, "t2"}});
    w20c1_add_type(program, builder, kStructTag, "外",
                   {{kSA, kInt, "a"},
                    {kST, kText, "t"},
                    {kSN, kNestedTag, "n"}});
    program.vars.push_back(w17_var_decl(builder, kG1, kStructTag, "g1"));
    program.vars.push_back(w17_var_decl(builder, kG2, kStructTag, "g2"));
    program.vars.push_back(w17_var_decl(builder, kS, kStructTag, "s"));
    program.vars.push_back(w17_var_decl(builder, kI, kInt, "i"));
    program.globals = ast::Range{5, 2};

    const ast::ExprId g1a = w20c1_member(builder, kG1, kSA, "a");
    const ast::ExprId g1t = w20c1_member(builder, kG1, kST, "t");
    const ast::ExprId g1n = w20c1_member(builder, kG1, kSN, "n");
    const ast::ExprId g1nx = w22_member_of(builder, g1n, kNX);
    const ast::ExprId g1nt = w22_member_of(builder, g1n, kNT2);
    const ast::ExprId g2a = w20c1_member(builder, kG2, kSA, "a");
    const ast::ExprId sa = w20c1_member(builder, kS, kSA, "a");
    const ast::ExprId st = w20c1_member(builder, kS, kST, "t");
    const ast::ExprId sn = w20c1_member(builder, kS, kSN, "n");
    const ast::ExprId snx = w22_member_of(builder, sn, kNX);
    const ast::ExprId snt = w22_member_of(builder, sn, kNT2);
    const ast::ExprId choose = w17_core_call(
        builder, 202,
        {w17_variable(builder, kI), w17_variable(builder, kG1),
         w17_variable(builder, kG2)});

    ast::Method method;
    method.name = builder.intern("_启动子程序");
    method.tag = 0x01540011u;
    method.ret_type = kStructTag;
    method.locals = ast::Range{7, 2};
    method.body = w17_block(
        builder,
        {w17_assign(builder, g1a, w17_int_literal(builder, 11)),
         w17_assign(builder, g1t, w25_text_literal(builder, "g1text")),
         w17_assign(builder, g1nx, w17_int_literal(builder, 101)),
         w17_assign(builder, g1nt, w25_text_literal(builder, "n1")),
         w17_assign(builder, g2a, w17_int_literal(builder, 22)),
         w17_assign(builder, w17_variable(builder, kI),
                    w17_int_literal(builder, 1)),
         w17_assign(builder, w17_variable(builder, kS), choose),
         w17_assign(builder, sa, w17_int_literal(builder, 99)),
         w17_assign(builder, st, w25_text_literal(builder, "changed")),
         w17_assign(builder, snx, w17_int_literal(builder, 999)),
         w17_assign(builder, snt, w25_text_literal(builder, "changednested")),
         w17_return(builder, w17_variable(builder, kS))});
    program.methods.push_back(method);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    const codegen::ProgramDataLayout& layout = built.value();
    const codegen::DataVariable* g1data = layout.find(kG1);
    if (g1data == nullptr || !g1data->is_struct) {
        return fail("w54_struct_choose_deep: g1 布局缺失");
    }
    codegen::MethodCodegenOptions options;
    options.init_global_arrays = true;
    options.global_cleanup = false;  // 返回值后仍要检查源全局原始字节
    auto generated =
        codegen::generate_method_ex(program, program.methods[0], layout,
                                    options);
    if (!generated.ok()) {
        return fail("w54_struct_choose_deep: " + generated.status().message());
    }
    codegen::GeneratedMethod code = generated.take();
    W17JitMemory memory;
    if (auto status = w17_prepare(code, layout, memory); !status.ok()) {
        return status;
    }
    const std::uint32_t block =
        ecxx_jit_invoke0(memory.code);
    if (block == 0) {
        return fail("w54_struct_choose_deep: 返回结构块为空");
    }
    const auto read_u32 = [](std::uint32_t address) {
        std::uint32_t value = 0;
        std::memcpy(&value,
                    reinterpret_cast<const void*>(
                        static_cast<std::uintptr_t>(address)),
                    sizeof(value));
        return value;
    };
    const auto read_text = [](std::uint32_t address) {
        return address == 0
                   ? std::string()
                   : std::string(reinterpret_cast<const char*>(
                         static_cast<std::uintptr_t>(address)));
    };
    std::uint32_t g1_block = 0;
    std::memcpy(&g1_block,
                static_cast<const std::uint8_t*>(memory.data) +
                    g1data->offset,
                sizeof(g1_block));
    if (g1_block == 0 || g1_block == block) {
        return fail("w54_struct_choose_deep: 源/目标块未分离");
    }
    // 目标（返回的结构克隆）已修改。
    if (read_u32(block) != 99 ||
        read_text(read_u32(block + 4)) != "changed") {
        return fail("w54_struct_choose_deep: 目标字段未更新");
    }
    const std::uint32_t nested = read_u32(block + 8);
    if (nested == 0 || read_u32(nested) != 999 ||
        read_text(read_u32(nested + 4)) != "changednested") {
        return fail("w54_struct_choose_deep: 目标嵌套结构未更新");
    }
    // 源全局不受目标修改影响（文本/嵌套文本都必须独立分配）。
    if (read_u32(g1_block) != 11 ||
        read_text(read_u32(g1_block + 4)) != "g1text") {
        return fail("w54_struct_choose_deep: 源全局字段被污染");
    }
    const std::uint32_t source_nested = read_u32(g1_block + 8);
    if (source_nested == 0 || source_nested == nested ||
        read_u32(source_nested) != 101 ||
        read_text(read_u32(source_nested + 4)) != "n1") {
        return fail("w54_struct_choose_deep: 源嵌套结构被污染");
    }
    return {};
}

// 类对象：`c ＝ 多项选择(i, c1, c2)` 选中对象 clone 后替换旧目标。
Status test_w54_class_choose_assign() {
    if (sizeof(void*) != 4) return {};
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kClassTag = 0x49540001u;
    constexpr std::uint32_t kFieldV = 0x0B540021u;
    constexpr std::uint32_t kFieldT = 0x0B540022u;
    constexpr std::uint32_t kC = 0x25540021u;
    constexpr std::uint32_t kC1 = 0x25540022u;
    constexpr std::uint32_t kC2 = 0x25540023u;
    constexpr std::uint32_t kI = 0x25540024u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, kFieldV, kInt, "v"));
    program.vars.push_back(w17_var_decl(builder, kFieldT, kText, "t"));
    ast::Assembly klass;
    klass.name = builder.intern("选择探针类");
    klass.tag = kClassTag;
    klass.members = ast::Range{0, 2};
    program.assemblies.push_back(klass);
    program.vars.push_back(w17_var_decl(builder, kC, kClassTag, "c"));
    program.vars.push_back(w17_var_decl(builder, kC1, kClassTag, "c1"));
    program.vars.push_back(w17_var_decl(builder, kC2, kClassTag, "c2"));
    program.vars.push_back(w17_var_decl(builder, kI, kInt, "i"));

    const ast::ExprId cv = w20c1_member(builder, kC, kFieldV, "v");
    const ast::ExprId c1v = w20c1_member(builder, kC1, kFieldV, "v");
    const ast::ExprId c2v = w20c1_member(builder, kC2, kFieldV, "v");
    const ast::ExprId choose = w17_core_call(
        builder, 202,
        {w17_variable(builder, kI), w17_variable(builder, kC1),
         w17_variable(builder, kC2)});
    // 返回 c.v*1000 + c1.v，同时校验选中 c2 且源 c1 未被析构污染。
    const ast::ExprId result = w17_binary(
        builder, 19, w17_binary(builder, 15, cv,
                                 w17_int_literal(builder, 1000)),
        c1v);

    ast::Method method;
    method.name = builder.intern("_启动子程序");
    method.tag = 0x01540021u;
    method.ret_type = kInt;
    method.locals = ast::Range{2, 4};
    method.body = w17_block(
        builder,
        {w17_assign(builder, cv, w17_int_literal(builder, 999)),
         w17_assign(builder, c1v, w17_int_literal(builder, 111)),
         w17_assign(builder, c2v, w17_int_literal(builder, 222)),
         w17_assign(builder, w17_variable(builder, kI),
                    w17_int_literal(builder, 2)),
         w17_assign(builder, w17_variable(builder, kC), choose),
         w17_return(builder, result)});
    program.methods.push_back(method);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    const codegen::ProgramDataLayout& layout = built.value();
    if (layout.find_class(kClassTag) == nullptr) {
        return fail("w54_class_choose: 类布局缺失");
    }
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout);
    if (!generated.ok()) {
        return fail("w54_class_choose: " + generated.status().message());
    }
    codegen::GeneratedMethod code = generated.take();
    W17JitMemory memory;
    if (auto status = w17_prepare(code, layout, memory); !status.ok()) {
        return status;
    }
    const int result_value = ecxx_jit_invoke0(memory.code);
    if (result_value != 222111) {
        return fail("w54_class_choose: 读回 " +
                    std::to_string(result_value) + " expected 222111");
    }
    return {};
}

// 定长结构数组元素目标：`arr[1] ＝ 多项选择(i, g1, g2)`。
Status test_w54_struct_array_choose_assign() {
    if (sizeof(void*) != 4) return {};
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kPointTag = 0x0A540031u;
    constexpr std::uint32_t kFieldX = 0x0B540031u;
    constexpr std::uint32_t kFieldY = 0x0B540032u;
    constexpr std::uint32_t kG1 = 0x03540031u;
    constexpr std::uint32_t kG2 = 0x03540032u;
    constexpr std::uint32_t kArr = 0x25540031u;
    constexpr std::uint32_t kI = 0x25540032u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    w20c1_add_type(program, builder, kPointTag, "点",
                   {{kFieldX, kInt, "x"}, {kFieldY, kInt, "y"}});
    program.vars.push_back(w17_var_decl(builder, kG1, kPointTag, "g1"));
    program.vars.push_back(w17_var_decl(builder, kG2, kPointTag, "g2"));
    ast::VarDecl array = w17_var_decl(builder, kArr, kPointTag, "arr");
    array.dims = 1;
    const std::uint32_t lens[1] = {3};
    array.dim_lens = builder.add_dim_lens(lens);
    program.vars.push_back(array);
    program.vars.push_back(w17_var_decl(builder, kI, kInt, "i"));
    program.globals = ast::Range{2, 2};

    const ast::ExprId g1x = w20c1_member(builder, kG1, kFieldX, "x");
    const ast::ExprId g2x = w20c1_member(builder, kG2, kFieldX, "x");
    const ast::ExprId element = w50b_index(
        builder, w17_variable(builder, kArr), w17_int_literal(builder, 1));
    const ast::ExprId element_x = w22_member_of(builder, element, kFieldX);
    const ast::ExprId choose = w17_core_call(
        builder, 202,
        {w17_variable(builder, kI), w17_variable(builder, kG1),
         w17_variable(builder, kG2)});
    ast::Stmt assign_element = [&]() {
        ast::Stmt stmt;
        stmt.kind = ast::StmtKind::Assign;
        stmt.expr_a = element;
        stmt.expr_b = choose;
        return stmt;
    }();

    ast::Method method;
    method.name = builder.intern("_启动子程序");
    method.tag = 0x01540031u;
    method.ret_type = kInt;
    method.locals = ast::Range{4, 2};
    method.body = w17_block(
        builder, {w17_assign(builder, g1x, w17_int_literal(builder, 11)),
                  w17_assign(builder, g2x, w17_int_literal(builder, 22)),
                  w17_assign(builder, w17_variable(builder, kI),
                             w17_int_literal(builder, 2)),
                  builder.add_stmt(assign_element),
                  w17_return(builder, element_x)});
    program.methods.push_back(method);

    int result = -1;
    if (auto status = w22_run_int_with_globals(program, result);
        !status.ok()) {
        return fail("w54_struct_array_choose: " + status.message());
    }
    if (result != 22) {
        return fail("w54_struct_array_choose: 读回 " +
                    std::to_string(result) + " expected 22");
    }
    return {};
}

// ---------- 批 3：8B 元素块 / receive-var bit4 / 窗口限定接收者 ----------

// E：元素型支持库对象的 8B 标量元素（日期/双精度/长整数）按成员槽宽
// 合成布局（docs/reference/support-object-lifecycle-plan.md §2.1：ECL 元素
// 块槽宽 = 4B 默认、8B double/date/int64，顺序紧凑无填充）。用本机
// eziputils2 `ZIP项目信息2`（3 个日期时间 + 5 个整数，无数组/默认值）
// 验证：布局 44B、字段宽度/偏移、JIT 写入 8B 日期 + 未赋值字段零初始化。
Status test_b3_element_8b_struct() {
    if (sizeof(void*) != 4) return {};
    auto loaded = libmeta::load_library("eziputils2");
    if (!loaded.ok()) return {};  // 本机缺库：跳过。
    const auto& library = *loaded.value();
    if (library.types.empty()) return {};
    const libmeta::DataTypeInfo& element_type = library.types.front();
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kTypeCode = 0x00020001u;  // 库下标 2，类型 1
    constexpr std::uint32_t kGlobalTag = 0x03310031u;

    // 期望槽宽：日期/长整数/双精度 8B，其余 4B（数组元素不支持，本库没有）。
    struct SlotInfo {
        std::uint32_t offset = 0;
        std::uint32_t size = 4;
        std::uint32_t type_code = 0;
    };
    std::vector<SlotInfo> slots;
    std::uint32_t cursor = 0;
    bool saw_date = false;
    for (const libmeta::DataTypeElementInfo& element : element_type.elements) {
        if (element.is_array) return {};  // 本用例只覆盖标量元素。
        const std::uint32_t size =
            (element.type == 0x80000003u || element.type == 0x80000401u)
                ? 8u
                : 4u;
        saw_date = saw_date || element.type == 0x80000003u;
        slots.push_back(SlotInfo{cursor, size, element.type});
        cursor += size;
    }
    if (!saw_date || slots.empty()) return {};

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("eziputils2"));
    program.vars.push_back(
        w17_var_decl(builder, kGlobalTag, kTypeCode, "g"));
    program.globals = ast::Range{0, 1};

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) {
        return fail("b3_element_8b: 布局失败: " + built.status().message());
    }
    const codegen::ProgramDataLayout& layout = built.value();
    const codegen::StructLayout* structure = layout.find_struct(kTypeCode);
    if (structure == nullptr) {
        return fail("b3_element_8b: 8B 元素类型没有合成布局");
    }
    if (!structure->support_unsupported_reason.empty()) {
        return fail("b3_element_8b: 支持库元素布局仍被拒绝: " +
                    structure->support_unsupported_reason);
    }
    if (structure->size != cursor) {
        return fail("b3_element_8b: 块大小 " +
                    std::to_string(structure->size) + " expected " +
                    std::to_string(cursor));
    }
    if (structure->fields.size() != slots.size()) {
        return fail("b3_element_8b: 字段数不匹配");
    }
    std::vector<std::size_t> date_slots;
    for (std::size_t i = 0; i < slots.size(); ++i) {
        const codegen::StructField* field =
            structure->field_by_tag(static_cast<std::uint32_t>(i + 1));
        if (field == nullptr || field->size != slots[i].size ||
            field->offset != slots[i].offset) {
            return fail("b3_element_8b: 元素 " + std::to_string(i) +
                        " 槽宽/偏移不匹配");
        }
        const codegen::ValueType expected =
            slots[i].type_code == 0x80000003u ? codegen::ValueType::Double
            : slots[i].type_code == 0x80000401u ? codegen::ValueType::Long
                                                : (slots[i].type_code ==
                                                           0x80000004u
                                                       ? codegen::ValueType::Text
                                                       : codegen::ValueType::Int);
        if (field->type != expected) {
            return fail("b3_element_8b: 元素 " + std::to_string(i) +
                        " 值类型不匹配");
        }
        if (slots[i].type_code == 0x80000003u) date_slots.push_back(i);
    }
    if (date_slots.size() < 2) return {};  // 库版本变化：跳过。
    const std::size_t first_date = date_slots[0];
    const std::size_t second_date = date_slots[1];
    const bool has_third_date = date_slots.size() >= 3;
    const std::size_t third_date =
        has_third_date ? date_slots[2] : date_slots[0];

    const ast::ExprId index_member =
        w22_member(builder, kGlobalTag, 1u);
    const ast::ExprId date_a = w22_member(
        builder, kGlobalTag, static_cast<std::uint32_t>(first_date + 1));
    const ast::ExprId date_b = w22_member(
        builder, kGlobalTag, static_cast<std::uint32_t>(second_date + 1));

    ast::Method method;
    method.name = builder.intern("_启动子程序");
    method.tag = 0x01310031u;
    method.ret_type = kInt;
    method.body = w17_block(
        builder,
        {w17_assign(builder, date_a, w17_double_literal(builder, 2.5)),
         w17_assign(builder, date_b, w17_double_literal(builder, -1.25)),
         w17_assign(builder, index_member, w17_int_literal(builder, 7)),
         w17_return(builder, index_member)});
    program.methods.push_back(method);

    codegen::MethodCodegenOptions options;
    options.init_global_arrays = true;
    options.global_cleanup = false;  // 保留块以检查原始字节。
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout, options);
    if (!generated.ok()) {
        return fail("b3_element_8b: 生成失败: " +
                    generated.status().message());
    }
    codegen::GeneratedMethod code = generated.take();
    W17JitMemory memory;
    if (auto status = w17_prepare(code, layout, memory); !status.ok()) {
        return status;
    }
    const int result = ecxx_jit_invoke0(memory.code);
    if (result != 7) {
        return fail("b3_element_8b: 整数元素读回 " +
                    std::to_string(result) + " expected 7");
    }
    const codegen::DataVariable* data = layout.find(kGlobalTag);
    if (data == nullptr || data->size != 4) {
        return fail("b3_element_8b: 全局结构槽布局缺失");
    }
    const auto* data_bytes = static_cast<const std::uint8_t*>(memory.data);
    std::uint32_t block = 0;
    std::memcpy(&block, data_bytes + data->offset, sizeof(block));
    if (block == 0) {
        return fail("b3_element_8b: 结构块未分配");
    }
    const auto* raw =
        reinterpret_cast<const std::uint8_t*>(static_cast<std::uintptr_t>(block));
    double date_value = 0.0;
    std::memcpy(&date_value, raw + slots[first_date].offset, sizeof(double));
    if (date_value != 2.5) {
        return fail("b3_element_8b: 日期元素写回错误");
    }
    double second_value = 0.0;
    std::memcpy(&second_value, raw + slots[second_date].offset, sizeof(double));
    if (second_value != -1.25) {
        return fail("b3_element_8b: 第二日期元素写回错误");
    }
    // 未赋值的第 3 个日期元素必须零初始化（整 8B）。
    const std::uint8_t zeros[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    if (has_third_date &&
        std::memcmp(raw + slots[third_date].offset, zeros, 8) != 0) {
        return fail("b3_element_8b: 未赋值 8B 日期元素未零初始化");
    }
    return {};
}

// R：库命令 receive-var 的 state bit4（AS_RECEIVE_VAR_OR_ARRAY）按实际
// 表达式分派。krnln 171 `读入数据` 第二参 state=0x10：
//   标量局部变量 → 传变量槽地址（bit2 路径，{lo=&slot,hi=0,dt=实际类型}）；
//   整个变量数组 → 传数组槽地址（bit3 路径，dt=声明类型）。
// JIT 替身记录两参并在标量槽写 marker（方法返回值验证写回）。
Status test_b3_bit4_receive_var() {
    if (sizeof(void*) != 4) return {};
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) return {};
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kArrayTag = 0x03310041u;
    constexpr std::uint32_t kTargetTag = 0x03310042u;
    constexpr std::uint32_t kMethodTag = 0x01310041u;
    constexpr std::uint32_t kRead = 171u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    ast::VarDecl array = w17_var_decl(builder, kArrayTag, kInt, "ga");
    array.dims = 1;
    const std::uint32_t lengths[1] = {3};
    array.dim_lens = builder.add_dim_lens(lengths);
    program.vars.push_back(array);  // 0：全局数组
    program.vars.push_back(
        w17_var_decl(builder, kTargetTag, kInt, "target"));  // 1：局部
    program.globals = ast::Range{0, 1};

    ast::Method method;
    method.name = builder.intern("_启动子程序");
    method.tag = kMethodTag;
    method.ret_type = kInt;
    method.locals = ast::Range{1, 1};
    method.body = w17_block(
        builder,
        {w53_core_call_stmt(
             builder, kRead,
             {w17_int_literal(builder, 1), w17_variable(builder, kTargetTag)}),
         w53_core_call_stmt(
             builder, kRead,
             {w17_int_literal(builder, 2), w17_variable(builder, kArrayTag)}),
         w17_return(builder, w17_variable(builder, kTargetTag))});
    program.methods.push_back(method);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    const codegen::ProgramDataLayout& layout = built.value();
    auto generated =
        codegen::generate_method_ex(program, program.methods[0], layout);
    if (!generated.ok()) {
        return fail("b3_bit4: 生成失败: " + generated.status().message());
    }
    codegen::GeneratedMethod code = generated.take();
    W17JitMemory memory;
    if (auto status = w17_prepare(code, layout, memory); !status.ok()) {
        return status;
    }
    g_b3_receive[0] = B3ReceiveRecord{};
    g_b3_receive[1] = B3ReceiveRecord{};
    g_b3_receive_count = 0;
    const int result = ecxx_jit_invoke0(memory.code);
    if (g_b3_receive_count != 2) {
        return fail("b3_bit4: 库命令调用次数 " +
                    std::to_string(g_b3_receive_count) + " expected 2");
    }
    // 标量：bit2 接收槽路径，dt=实际类型，marker 经槽写回。
    if (result != 0x5A5A) {
        return fail("b3_bit4: 标量接收槽未写回 marker，读回 " +
                    std::to_string(result));
    }
    if (g_b3_receive[0].hi != 0 || g_b3_receive[0].dt != kInt ||
        g_b3_receive[0].lo == 0) {
        return fail("b3_bit4: 标量 MDATA 不是 {lo=&slot, hi=0, dt=实际类型}");
    }
    // 数组：bit3 路径，lo=数组槽地址，dt=声明类型（通用型）。
    const codegen::DataVariable* array_data = layout.find(kArrayTag);
    if (array_data == nullptr || !array_data->is_array) {
        return fail("b3_bit4: 全局数组布局缺失");
    }
    const std::uint32_t expected_lo =
        static_cast<std::uint32_t>(
            reinterpret_cast<std::uintptr_t>(memory.data)) +
        array_data->offset;
    if (g_b3_receive[1].lo != expected_lo || g_b3_receive[1].hi != 0 ||
        g_b3_receive[1].dt != 0x80000000u) {
        return fail("b3_bit4: 数组实参未走 bit3 数组槽路径");
    }
    return {};
}

// B100-T9：bit16 接收变量位置的数值算术临时值（`读入数据(fno, i ＋ 1)`）。
// ECL 静态 OBJ（tmp/t9）实测：表达式物化到 8B 双精度临时槽，MDATA =
// {lo=&tmp8, hi=0, dt=0x80000601}，调用后写回丢弃。JIT 替身记录
// MDATA；临时槽地址不得等于任何数据布局中的变量槽。
Status test_t9_receive_temp_expr_abi() {
    if (sizeof(void*) != 4) return {};
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) return {};
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kDoubleDt = 0x80000601u;
    constexpr std::uint32_t kRead = 171u;
    constexpr std::uint32_t kLocalTag = 0x0B310001u;
    constexpr std::uint32_t kMethodTag = 0x01310071u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, kLocalTag, kInt, "i"));

    ast::Method method;
    method.name = builder.intern("_启动子程序");
    method.tag = kMethodTag;
    method.ret_type = kInt;
    method.locals = ast::Range{0, 1};
    const ast::ExprId i = w17_variable(builder, kLocalTag);
    const ast::ExprId sum =
        w17_binary(builder, 19, i, w17_int_literal(builder, 1));
    method.body = w17_block(
        builder,
        {w17_assign(builder, i, w17_int_literal(builder, 1)),
         w53_core_call_stmt(builder, kRead,
                            {w17_int_literal(builder, 1), sum}),
         w17_return(builder, i)});
    program.methods.push_back(method);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    const codegen::ProgramDataLayout& layout = built.value();
    auto generated =
        codegen::generate_method_ex(program, program.methods[0], layout);
    if (!generated.ok()) {
        return fail("t9_receive_temp: 生成失败: " +
                    generated.status().message());
    }
    codegen::GeneratedMethod code = generated.take();
    W17JitMemory memory;
    if (auto status = w17_prepare(code, layout, memory); !status.ok()) {
        return status;
    }
    g_b3_receive[0] = B3ReceiveRecord{};
    g_b3_receive_count = 0;
    const int result = ecxx_jit_invoke0(memory.code);
    if (result != 1) {
        return fail("t9_receive_temp: 局部 i 被临时接收槽写回覆盖，读回 " +
                    std::to_string(result));
    }
    if (g_b3_receive_count != 1) {
        return fail("t9_receive_temp: 调用次数 " +
                    std::to_string(g_b3_receive_count));
    }
    if (g_b3_receive[0].hi != 0 || g_b3_receive[0].dt != kDoubleDt ||
        g_b3_receive[0].lo == 0) {
        return fail("t9_receive_temp: MDATA 不是 {lo=&tmp8, hi=0, dt=Double}");
    }
    const codegen::DataVariable* local = layout.find(kLocalTag);
    if (local != nullptr) {
        const std::uint32_t local_addr =
            static_cast<std::uint32_t>(
                reinterpret_cast<std::uintptr_t>(memory.data)) +
            local->offset;
        if (g_b3_receive[0].lo == local_addr) {
            return fail("t9_receive_temp: 实参仍指向变量槽而非临时槽");
        }
    }
    return {};
}

// B100-T9：`取数组下标(数值表达式, 维)` —— ECL 接受非数组实参，先求值
// 实参（保留副作用）再固定返回 0。
Status test_t9_ubound_temp_expr() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kLocalTag = 0x0B310002u;
    constexpr std::uint32_t kMethodTag = 0x01310072u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.vars.push_back(w17_var_decl(builder, kLocalTag, kInt, "i"));

    ast::Method method;
    method.name = builder.intern("_启动子程序");
    method.tag = kMethodTag;
    method.ret_type = kInt;
    method.locals = ast::Range{0, 1};
    const ast::ExprId i = w17_variable(builder, kLocalTag);
    const ast::ExprId sum =
        w17_binary(builder, 19, i, w17_int_literal(builder, 1));
    const ast::ExprId call = w50e_call_expr(
        builder, ast::RefKind::Core, 57u, {sum, w17_int_literal(builder, 1)});
    method.body = w17_block(
        builder,
        {w17_assign(builder, i, w17_int_literal(builder, 5)),
         w17_return(builder, call)});
    program.methods.push_back(method);

    int result = -1;
    if (auto status = w17_run_int(program, result); !status.ok()) {
        return status;
    }
    if (result != 0) {
        return fail("t9_ubound_temp: 期望 0，得到 " +
                    std::to_string(result));
    }
    return {};
}

// B100-T9：`交换变量(双精度变量, 数值表达式)` —— 表达式按 8B Double
// 物化后参与交换，左值得到表达式值、临时槽丢弃。
extern "C" double ecxx_jit_invoke_d(void* fn);
Status test_t9_xchg_temp_expr() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kDouble = 0x80000601u;
    constexpr std::uint32_t kITag = 0x0B310003u;
    constexpr std::uint32_t kDblTag = 0x0B310004u;
    constexpr std::uint32_t kMethodTag = 0x01310073u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.vars.push_back(w17_var_decl(builder, kITag, kInt, "i"));
    program.vars.push_back(w17_var_decl(builder, kDblTag, kDouble, "sd"));

    ast::Method method;
    method.name = builder.intern("_启动子程序");
    method.tag = kMethodTag;
    method.ret_type = kDouble;
    method.locals = ast::Range{0, 2};
    const ast::ExprId i = w17_variable(builder, kITag);
    const ast::ExprId sd = w17_variable(builder, kDblTag);
    const ast::ExprId sum =
        w17_binary(builder, 19, i, w17_int_literal(builder, 1));
    method.body = w17_block(
        builder,
        {w17_assign(builder, i, w17_int_literal(builder, 1)),
         w17_assign(builder, sd, w17_double_literal(builder, 2.5)),
         w53_core_call_stmt(builder, 669u, {sd, sum}),
         w17_return(builder, sd)});
    program.methods.push_back(method);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    const codegen::ProgramDataLayout& layout = built.value();
    auto generated =
        codegen::generate_method_ex(program, program.methods[0], layout);
    if (!generated.ok()) {
        return fail("t9_xchg_temp: 生成失败: " +
                    generated.status().message());
    }
    codegen::GeneratedMethod code = generated.take();
    W17JitMemory memory;
    if (auto status = w17_prepare(code, layout, memory); !status.ok()) {
        return status;
    }
    const double result = ecxx_jit_invoke_d(memory.code);
    if (result != 2.0) {
        return fail("t9_xchg_temp: 期望 2.0，得到 " +
                    std::to_string(result));
    }
    return {};
}

// B100-R8 Q1：含 `强制交换变量` 的方法退出清理走 HeapValidate 门控
// （`_ecxx_safe_text_free`），文本槽可能是非堆值；不含该命令的普通方法
// 必须保持原字节（仍直接 `_krnl_MFree`，不发射门控 helper）。
Status test_b100r8_force_xchg_cleanup_scope() {
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kTextTag = 0x0B800001u;
    constexpr std::uint32_t kIntTag = 0x0B800002u;
    constexpr std::uint32_t kMethodTag = 0x01800001u;

    const auto build = [&](bool force_swap,
                           codegen::GeneratedMethod& out) -> Status {
        ast::Program program;
        ast::AstBuilder builder(program.arena);
        program.libraries.push_back(builder.intern("krnln"));
        program.vars.push_back(w17_var_decl(builder, kTextTag, kText, "t"));
        program.vars.push_back(w17_var_decl(builder, kIntTag, kInt, "i"));
        ast::Method method;
        method.name = builder.intern("_启动子程序");
        method.tag = kMethodTag;
        method.ret_type = kInt;
        method.locals = ast::Range{0, 2};
        std::vector<ast::StmtId> stmts = {
            w17_assign(builder, w17_variable(builder, kTextTag),
                       w25_text_literal(builder, "abc")),
            w17_assign(builder, w17_variable(builder, kIntTag),
                       w17_int_literal(builder, 42)),
        };
        if (force_swap) {
            stmts.push_back(w53_core_call_stmt(
                builder, 670u,
                {w17_variable(builder, kTextTag),
                 w17_variable(builder, kIntTag)}));
        }
        stmts.push_back(w17_return(builder, w17_int_literal(builder, 0)));
        method.body = w17_block(builder, stmts);
        program.methods.push_back(method);
        auto layout = codegen::build_program_data_layout(program);
        if (!layout.ok()) return layout.status();
        auto generated = codegen::generate_method_ex(
            program, program.methods[0], layout.value());
        if (!generated.ok()) return generated.status();
        out = generated.take();
        return {};
    };

    codegen::GeneratedMethod with_swap;
    if (auto status = build(true, with_swap); !status.ok()) {
        return fail("b100r8_force_xchg_cleanup_scope: 生成失败: " +
                    status.message());
    }
    if (!w25_has_fixup(with_swap, "_GetProcessHeap@0") ||
        !w25_has_fixup(with_swap, "_HeapValidate@12")) {
        return fail(
            "b100r8_force_xchg_cleanup_scope: 含强制交换变量时清理未走"
            "HeapValidate 门控");
    }
    codegen::GeneratedMethod without_swap;
    if (auto status = build(false, without_swap); !status.ok()) {
        return fail("b100r8_force_xchg_cleanup_scope: 生成失败: " +
                    status.message());
    }
    if (w25_has_fixup(without_swap, "_GetProcessHeap@0") ||
        w25_has_fixup(without_swap, "_HeapValidate@12")) {
        return fail(
            "b100r8_force_xchg_cleanup_scope: 普通方法不应启用门控清理");
    }
    if (!w25_has_fixup(without_swap, "_krnl_MFree")) {
        return fail(
            "b100r8_force_xchg_cleanup_scope: 普通方法缺少 _krnl_MFree");
    }
    return {};
}

// G：目标 owner 是 0x19 窗口程序集、方法没有类 self 时，`窗口_主界面.方法()`
// 的接收者只是名字限定，不是 self 对象；按平坦调用发射（不传接收者）。
// JIT 验证目标方法返回值（marker）直接成为调用结果。
Status test_b3_window_receiver_flat_call() {
    if (sizeof(void*) != 4) return {};
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kWindowAsm = 0x19000001u;
    constexpr std::uint32_t kCallerAsm = 0x19000002u;
    constexpr std::uint32_t kTargetTag = 0x04310051u;
    constexpr std::uint32_t kCallerTag = 0x04310052u;
    constexpr std::uint32_t kWindowObj = 0x52000001u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    ast::Assembly window_assembly;
    window_assembly.name = builder.intern("窗口程序集_主界面");
    window_assembly.tag = kWindowAsm;
    program.assemblies.push_back(window_assembly);

    ast::Method target;
    target.name = builder.intern("组合框_列表项被选择");
    target.tag = kTargetTag;
    target.owner = kWindowAsm;
    target.ret_type = kInt;
    target.body = w17_block(
        builder, {w17_return(builder, w17_int_literal(builder, 0x4321))});
    ast::Method caller;
    caller.name = builder.intern("调用方");
    caller.tag = kCallerTag;
    caller.owner = kCallerAsm;
    caller.ret_type = kInt;
    caller.body = w17_block(
        builder,
        {w17_return(builder,
                    w50_user_call(builder, kTargetTag,
                                  w17_variable(builder, kWindowObj), {}))});
    program.methods.push_back(caller);
    program.methods.push_back(target);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    codegen::UserMethodTable table = w50_user_table(program);
    // 目标方法在 program.methods[1]：替换为测试专用 JIT 替身符号。
    table.methods[1].symbol = "_ecxx_b3_window_target";
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], built.value(), options);
    if (!generated.ok()) {
        return fail("b3_window_receiver: 生成失败: " +
                    generated.status().message());
    }
    codegen::GeneratedMethod code = generated.take();
    W17JitMemory memory;
    if (auto status = w17_prepare(code, built.value(), memory);
        !status.ok()) {
        return status;
    }
    const int result = ecxx_jit_invoke0(memory.code);
    if (result != 0x4321) {
        return fail("b3_window_receiver: 平坦调用返回值 " +
                    std::to_string(result) + " expected 0x4321");
    }
    return {};
}

// B98：导入模块隐藏程序集（`__ecmod*`，owner 0x09）里的普通方法不是类
// 方法。ECL 实测（b98-real-project-blockers §2.2）：源码 `X.方法(a,b)` 的
// X 只是名字限定，目标 thunk 只收 2 个实参并 `ret 8`，receiver 不求值也
// 不传递。接收者无副作用且丢弃后实参个数正好吻合时按平坦调用发射；
// 个数不吻合仍保持原诊断（不猜测 receiver 是否是漏写的实参）。
Status test_b98_module_receiver_dropped() {
    if (sizeof(void*) != 4) return {};
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kModuleAsm = 0x09E09801u;
    constexpr std::uint32_t kCallerAsm = 0x09000001u;
    constexpr std::uint32_t kTargetTag = 0x04E09801u;
    constexpr std::uint32_t kCallerTag = 0x04E09802u;
    constexpr std::uint32_t kBadCallerTag = 0x04E09803u;
    constexpr std::uint32_t kReceiverTag = 0x25E09801u;
    constexpr std::uint32_t kParamA = 0x25E09802u;
    constexpr std::uint32_t kParamB = 0x25E09803u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    ast::Assembly module_assembly;
    module_assembly.name = builder.intern("__ecmod0_asm_09E09801");
    module_assembly.tag = kModuleAsm;
    program.assemblies.push_back(module_assembly);

    program.vars.push_back(
        w17_var_decl(builder, kReceiverTag, kInt, "x"));
    const std::uint32_t receiver_index = 0;
    const std::uint32_t params_begin =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w50_param(builder, kParamA, kInt, "a"));
    program.vars.push_back(w50_param(builder, kParamB, kInt, "b"));

    ast::Method target;
    target.name = builder.intern("__ecmod0_m_04E09801");
    target.tag = kTargetTag;
    target.owner = kModuleAsm;  // 0x09 隐藏程序集（非 0x49 类）
    target.ret_type = kInt;
    target.params = ast::Range{params_begin, 2};
    target.body = w17_block(
        builder, {w17_return(builder, w17_int_literal(builder, 0))});

    ast::Method caller;
    caller.name = builder.intern("caller");
    caller.tag = kCallerTag;
    caller.owner = kCallerAsm;
    caller.ret_type = kInt;
    caller.locals = ast::Range{receiver_index, 1};
    caller.body = w17_block(
        builder,
        {w17_assign(builder, w17_variable(builder, kReceiverTag),
                    w17_int_literal(builder, 1000)),
         w17_return(
             builder,
             w50_user_call(builder, kTargetTag,
                           w17_variable(builder, kReceiverTag),
                           {w17_int_literal(builder, 7),
                            w17_int_literal(builder, 5)}))});

    ast::Method bad_caller;
    bad_caller.name = builder.intern("bad_caller");
    bad_caller.tag = kBadCallerTag;
    bad_caller.owner = kCallerAsm;
    bad_caller.ret_type = kInt;
    bad_caller.locals = ast::Range{receiver_index, 1};
    bad_caller.body = w17_block(
        builder,
        {w17_return(
            builder,
            w50_user_call(builder, kTargetTag,
                          w17_variable(builder, kReceiverTag),
                          {w17_int_literal(builder, 7)}))});

    program.methods.push_back(caller);
    program.methods.push_back(target);
    program.methods.push_back(bad_caller);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    codegen::UserMethodTable table = w50_user_table(program);
    // 目标方法在 program.methods[1]：替换为 2 参 cdecl 求和替身；若
    // receiver 仍被压栈，结果就不再是 7+5。
    table.methods[1].symbol = "_ecxx_b98_flat_sum";
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], built.value(), options);
    if (!generated.ok()) {
        return fail("b98_module_receiver: 生成失败: " +
                    generated.status().message());
    }
    codegen::GeneratedMethod code = generated.take();
    W17JitMemory memory;
    if (auto status = w17_prepare(code, built.value(), memory);
        !status.ok()) {
        return status;
    }
    const int result = ecxx_jit_invoke0(memory.code);
    if (result != 12) {
        return fail("b98_module_receiver: 平坦调用返回值 " +
                    std::to_string(result) + " expected 12（receiver 被误传）");
    }

    // 丢弃后实参个数（1）与形参（2）不吻合：保持原诊断，不丢弃 receiver。
    auto bad = codegen::generate_method_ex(
        program, program.methods[2], built.value(), options);
    if (bad.ok()) {
        return fail("b98_module_receiver: 实参数不吻合仍未报错");
    }
    if (bad.status().message().find(
            "receiver is given but user method is not a class method") ==
        std::string::npos) {
        return fail("b98_module_receiver: 诊断文案不正确: " +
                    bad.status().message());
    }
    return {};
}

// ---------- 批 4：数组元素的元素块布局 / Module 回绑消歧 ----------

// E 续：元素型支持库对象里的**数组元素**只占 4B 指针槽（ECL 元素块按槽宽
// 紧凑排列，support-object-lifecycle-plan.md §2.1）。布局必须合成成功；真正
// 访问数组元素时由 StructField::array_unsupported 给出明确诊断（懒拒绝），
// 不能把整个元素布局判为不受支持。
Status test_b4_element_array_slot_layout() {
    if (sizeof(void*) != 4) return {};
    auto loaded = libmeta::load_library("pop3");
    if (!loaded.ok()) return {};  // 本机缺 pop3：跳过。
    const auto& library = *loaded.value();
    if (library.types.empty()) return {};
    const libmeta::DataTypeInfo& element_type = library.types.front();
    std::size_t array_index = 0;
    bool has_array = false;
    std::uint32_t cursor = 0;
    std::vector<std::uint32_t> offsets;
    for (std::size_t i = 0; i < element_type.elements.size(); ++i) {
        const libmeta::DataTypeElementInfo& element = element_type.elements[i];
        if (element.is_array && !has_array) {
            has_array = true;
            array_index = i;
        }
        const std::uint32_t size =
            element.is_array
                ? 4u
                : ((element.type == 0x80000003u ||
                    element.type == 0x80000401u)
                       ? 8u
                       : 4u);
        offsets.push_back(cursor);
        cursor += size;
    }
    if (!has_array) return {};  // 库版本变化：跳过。

    constexpr std::uint32_t kTypeCode = 0x00020001u;  // 库下标 2，类型 1
    constexpr std::uint32_t kStructTag = 0x03320001u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("pop3"));
    program.vars.push_back(
        w17_var_decl(builder, kStructTag, kTypeCode, "邮件"));
    program.globals = ast::Range{0, 1};

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) {
        return fail("b4_element_array: 布局失败: " +
                    built.status().message());
    }
    const codegen::ProgramDataLayout& layout = built.value();
    const codegen::StructLayout* structure = layout.find_struct(kTypeCode);
    if (structure == nullptr) {
        return fail("b4_element_array: 元素类型没有合成布局");
    }
    if (!structure->support_unsupported_reason.empty()) {
        return fail("b4_element_array: 含数组元素的布局仍被拒绝: " +
                    structure->support_unsupported_reason);
    }
    if (structure->size != cursor ||
        structure->fields.size() != element_type.elements.size()) {
        return fail("b4_element_array: 块大小 " +
                    std::to_string(structure->size) + " expected " +
                    std::to_string(cursor));
    }
    for (std::size_t i = 0; i < offsets.size(); ++i) {
        const codegen::StructField* field =
            structure->field_by_tag(static_cast<std::uint32_t>(i + 1));
        if (field == nullptr || field->offset != offsets[i]) {
            return fail("b4_element_array: 元素 " + std::to_string(i) +
                        " 偏移错误");
        }
        if (i == array_index) {
            if (!field->is_array || !field->array_unsupported ||
                field->size != 4 || field->array_element_size != 4) {
                return fail("b4_element_array: 数组元素未按 4B 指针槽+懒拒绝标记");
            }
        } else if (field->is_array) {
            return fail("b4_element_array: 标量元素被误标为数组");
        }
    }

    // 访问数组元素必须走明确的“成员数组不支持”诊断，而不是笼统失败。
    const ast::ExprId base = w17_variable(builder, kStructTag);
    const ast::ExprId member = w22_member_of(
        builder, base, static_cast<std::uint32_t>(array_index + 1));
    const ast::ExprId element =
        w50b_index(builder, member, w17_int_literal(builder, 1));
    ast::Method method;
    method.name = builder.intern("_启动子程序");
    method.tag = 0x01320001u;
    method.ret_type = 0;
    method.body = w17_block(builder,
                            {w17_assign(builder, element,
                                        w17_int_literal(builder, 1))});
    program.methods.push_back(method);
    codegen::MethodCodegenOptions options;
    options.init_global_arrays = true;
    options.global_cleanup = false;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout, options);
    if (generated.ok()) {
        return fail("b4_element_array: 数组元素访问没有被拒绝");
    }
    const std::string message = generated.status().message();
    if (message.find("成员数组") == std::string::npos ||
        message.find("不支持") == std::string::npos) {
        return fail("b4_element_array: 数组元素诊断不明确: " + message);
    }
    return {};
}

// D2 之一：同名候选里既有消费者 19B 声明桩又有模块实现体时，必须排除桩
// 绑定到实现体（而不是报歧义，更不能绑定空桩）。
Status test_b4_module_rebind_prefers_implementation() {
    constexpr std::uint32_t kClass = 0x49000101u;
    constexpr std::uint32_t kStub = 0x04B40001u;
    constexpr std::uint32_t kImpl = 0x04B40002u;
    constexpr std::uint32_t kReceiver = 0x25B40001u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    ast::Assembly assembly;
    assembly.tag = kClass;
    assembly.name = builder.intern("边缘类");
    assembly.base = 0xFFFFFFFFu;
    program.assemblies.push_back(assembly);

    const auto add_method = [&](std::uint32_t tag, bool stub) {
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        ast::Method method;
        method.name = builder.intern("创建");
        method.tag = tag;
        method.owner = kClass;
        method.params = {0, 0};
        if (stub) {
            // 19B 声明桩：六段只剩 code_len，其余为空。
            method.extra.code_len = 19;
        }
        method.body = builder.add_stmt(block);
        program.methods.push_back(method);
    };
    add_method(kStub, true);
    add_method(kImpl, false);

    program.vars.push_back(
        w17_var_decl(builder, kReceiver, kClass, "m_edge"));

    const ast::ExprId receiver = w17_variable(builder, kReceiver);
    ast::Ref call_ref;
    call_ref.kind = ast::RefKind::Module;
    call_ref.tag = 0x04B400FFu;
    call_ref.lib = 0xFFFEu;
    call_ref.name = builder.intern("创建");
    call_ref.bound = 1;
    call_ref.symbol_named = 1;
    ast::NodeExtra extra;
    extra.call_kind =
        static_cast<std::uint8_t>(ast::CallKind::ReceiverStmt);
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.ref = builder.add_ref(call_ref);
    call.extra = builder.add_extra(extra);
    call.expr_a = receiver;
    call.kids = builder.add_expr_children(
        std::span<const ast::ExprId>(&receiver, 1));

    ast::Method caller;
    caller.name = builder.intern("caller");
    caller.tag = 0x04B40101u;
    caller.body = w17_block(builder, {builder.add_stmt(call)});
    program.methods.push_back(caller);

    const bind::SymbolNameRebindStats stats =
        bind::resolve_symbol_name_refs(program);
    if (stats.module_method_refs != 1 || stats.ambiguous_module_refs != 0) {
        return fail("b4_module_impl_pref: bound=" +
                    std::to_string(stats.module_method_refs) + " ambiguous=" +
                    std::to_string(stats.ambiguous_module_refs));
    }
    const ast::Stmt* block = ast::stmt_at(program, caller.body);
    if (block == nullptr || block->kids.count == 0 ||
        block->kids.begin >= program.arena.stmt_children.size()) {
        return fail("b4_module_impl_pref: 调用语句缺失");
    }
    const ast::Stmt* stmt = ast::stmt_at(
        program, program.arena.stmt_children[block->kids.begin]);
    const ast::Ref* ref =
        stmt != nullptr ? ast::ref_at(program, stmt->ref) : nullptr;
    if (ref == nullptr || ref->kind != ast::RefKind::Method ||
        ref->tag != kImpl) {
        return fail("b4_module_impl_pref: 未绑定到实现体（期望 " +
                    std::to_string(kImpl) + "）");
    }
    return {};
}

// D2 之二：链式接收者 `m_edge.get_WebView().AddScript(...)` 的接收者不能
// 算进实参数；且前序遍历下外层先于内层处理，必须重跑一轮才能绑定外层。
Status test_b4_module_rebind_chain_receiver() {
    constexpr std::uint32_t kEdge = 0x49000201u;
    constexpr std::uint32_t kWebView = 0x49000202u;
    constexpr std::uint32_t kGetWebView = 0x04B40201u;
    constexpr std::uint32_t kAddScript = 0x04B40202u;
    constexpr std::uint32_t kReceiver = 0x25B40201u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    for (const std::uint32_t tag :
         {kEdge, kWebView}) {
        ast::Assembly assembly;
        assembly.tag = tag;
        assembly.name = builder.intern("链式类" + std::to_string(tag));
        assembly.base = 0xFFFFFFFFu;
        program.assemblies.push_back(assembly);
    }
    const auto add_method = [&](std::uint32_t tag, std::uint32_t owner,
                                std::string_view name, std::uint32_t ret,
                                ast::Range params) {
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        ast::Method method;
        method.name = builder.intern(name);
        method.tag = tag;
        method.owner = owner;
        method.ret_type = ret;
        method.params = params;
        method.body = builder.add_stmt(block);
        program.methods.push_back(method);
    };
    add_method(kGetWebView, kEdge, "get_WebView", kWebView, ast::Range{0, 0});
    const std::uint32_t script_param =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, 0x25B40202u, 0x80000004u, "script"));
    add_method(kAddScript, kWebView, "AddScript", 0,
               ast::Range{script_param, 1});
    program.vars.push_back(
        w17_var_decl(builder, kReceiver, kEdge, "m_edge"));

    const ast::ExprId receiver = w17_variable(builder, kReceiver);
    ast::Ref inner_ref;
    inner_ref.kind = ast::RefKind::Module;
    inner_ref.tag = 0x04B402FFu;
    inner_ref.lib = 0xFFFEu;
    inner_ref.name = builder.intern("get_WebView");
    inner_ref.bound = 1;
    inner_ref.symbol_named = 1;
    ast::NodeExtra inner_extra;
    inner_extra.call_kind =
        static_cast<std::uint8_t>(ast::CallKind::ReceiverExpr);
    ast::Expr inner;
    inner.kind = ast::ExprKind::CallExpr;
    inner.ref = builder.add_ref(inner_ref);
    inner.extra = builder.add_extra(inner_extra);
    inner.expr_a = receiver;
    inner.kids = builder.add_expr_children(
        std::span<const ast::ExprId>(&receiver, 1));
    const ast::ExprId inner_id = builder.add_expr(inner);

    // 外层：复合接收者留在 kids[0]，expr_a=0、call_kind=Stmt、style=Dot。
    ast::Ref outer_ref;
    outer_ref.kind = ast::RefKind::Module;
    outer_ref.tag = 0x04B402FEu;
    outer_ref.lib = 0xFFFEu;
    outer_ref.name = builder.intern("AddScript");
    outer_ref.bound = 1;
    outer_ref.symbol_named = 1;
    const ast::ExprId arg = w17_int_literal(builder, 7);
    ast::NodeExtra outer_extra;
    outer_extra.call_kind = static_cast<std::uint8_t>(ast::CallKind::Stmt);
    outer_extra.member_style =
        static_cast<std::uint8_t>(ast::MemberStyle::Dot);
    ast::Stmt outer;
    outer.kind = ast::StmtKind::CallStmt;
    outer.ref = builder.add_ref(outer_ref);
    outer.extra = builder.add_extra(outer_extra);
    const ast::ExprId outer_kids[2] = {inner_id, arg};
    outer.kids = builder.add_expr_children(
        std::span<const ast::ExprId>(outer_kids, 2));

    ast::Method caller;
    caller.name = builder.intern("caller");
    caller.tag = 0x04B40203u;
    caller.body = w17_block(builder, {builder.add_stmt(outer)});
    program.methods.push_back(caller);

    const bind::SymbolNameRebindStats stats =
        bind::resolve_symbol_name_refs(program);
    if (stats.module_method_refs != 2 || stats.ambiguous_module_refs != 0) {
        return fail("b4_chain_receiver: bound=" +
                    std::to_string(stats.module_method_refs) + " ambiguous=" +
                    std::to_string(stats.ambiguous_module_refs));
    }
    const ast::Stmt* block = ast::stmt_at(program, caller.body);
    if (block == nullptr || block->kids.count == 0 ||
        block->kids.begin >= program.arena.stmt_children.size()) {
        return fail("b4_chain_receiver: 调用语句缺失");
    }
    const ast::Stmt* stmt = ast::stmt_at(
        program, program.arena.stmt_children[block->kids.begin]);
    const ast::Ref* ref =
        stmt != nullptr ? ast::ref_at(program, stmt->ref) : nullptr;
    if (ref == nullptr || ref->kind != ast::RefKind::Method ||
        ref->tag != kAddScript) {
        return fail("b4_chain_receiver: 外层链式调用未绑定到实现方法");
    }
    return {};
}

// ---------- krnln high=1（窗口/控件）返回值 ABI ----------
//
// ECL OBJ 实测（docs/reference/krnln-window-return-abi.md §0.1/§2.1）：
// 与 high>=2 同协议，EDX:EAX = {obj,unit}，无隐藏返回槽、普通 ret；
// 窗口 obj=0x52 对象 TAG、unit=0x06 自身 TAG；控件 obj=所属窗口对象
// 0x52 TAG、unit=控件 0x16 TAG。调用方赋值按 8B 覆盖目标槽。


namespace {
std::string kwinret_hex(std::uint32_t value) {
    static constexpr char kDigits[] = "0123456789ABCDEF";
    std::string out;
    bool started = false;
    for (int shift = 28; shift >= 0; shift -= 4) {
        const std::uint32_t digit = (value >> shift) & 0xFu;
        if (digit != 0) started = true;
        if (started || shift == 0) out.push_back(kDigits[digit]);
    }
    return out;
}
}  // namespace

// 窗口对象引用（RefKind::Window）与裸控件名（RefKind::Variable，tag 在
// 0x16 控件空间）——与 bind 产出的引用形态一致。
namespace {
ast::ExprId kwinret_object_expr(ast::AstBuilder& builder, ast::RefKind kind,
                                std::uint32_t tag, const char* name) {
    ast::Ref ref;
    ref.kind = kind;
    ref.tag = tag;
    ref.name = builder.intern(name);
    ref.bound = 1;
    ast::Expr expr;
    expr.kind = ast::ExprKind::RefExpr;
    expr.ref = builder.add_ref(ref);
    return builder.add_expr(expr);
}
}  // namespace

namespace {
constexpr std::uint32_t kWinretWindowType = 0x00010001u;
constexpr std::uint32_t kWinretButtonType = 0x0001000Bu;
}  // namespace
// 与 w25_window_fixture 的窗口 TAG 一致（对象 0x52、自身 0x06）。
namespace {
constexpr std::uint32_t kWinretObjectTag = 0x52000001u;
constexpr std::uint32_t kWinretSelfTag = 0x06000001u;
constexpr std::uint32_t kWinretButtonTag = 0x16010003u;
}  // namespace

// `control=false`：返回(窗口对象)；`control=true`：返回(控件)。
namespace {
Status kwinret_return_assign_jit(bool control) {
    if (sizeof(void*) != 4) return {};
    if (!libmeta::load_library("krnln").ok()) return {};
    constexpr std::uint32_t kOwner = 0x19C10001u;
    constexpr std::uint32_t kGetterTag = 0x04C10001u;
    constexpr std::uint32_t kCallerTag = 0x04C10002u;
    constexpr std::uint32_t kTargetTag = 0x15C10001u;
    const std::uint32_t unit_type =
        control ? kWinretButtonType : kWinretWindowType;
    const std::uint32_t expected_obj =
        control ? kWinretObjectTag : kWinretObjectTag;
    const std::uint32_t expected_unit =
        control ? kWinretButtonTag : kWinretSelfTag;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, kTargetTag, unit_type, "g_target"));
    program.globals = ast::Range{0, 1};

    ast::Method getter;
    getter.name = builder.intern(control ? "取按钮" : "取窗口");
    getter.tag = kGetterTag;
    getter.owner = kOwner;
    getter.ret_type = unit_type;
    getter.body = w17_block(
        builder,
        {w17_return(
            builder,
            kwinret_object_expr(builder,
                                control ? ast::RefKind::Variable
                                        : ast::RefKind::Window,
                                control ? kWinretButtonTag
                                        : kWinretObjectTag,
                                control ? "按钮1" : "窗口1"))});
    ast::Method caller;
    caller.name = builder.intern("调用方");
    caller.tag = kCallerTag;
    caller.owner = kOwner;
    caller.ret_type = 0x80000301u;
    caller.body = w17_block(
        builder,
        {w17_assign(builder, w17_variable(builder, kTargetTag),
                    w50_user_call(builder, kGetterTag, 0, {})),
         w17_return(builder, w17_int_literal(builder, 1))});
    program.methods.push_back(getter);
    program.methods.push_back(caller);

    W25WindowFixture fixture = w25_window_fixture(builder, kOwner);
    if (control) {
        r_barectrl_add_component(fixture, kWinretButtonTag,
                                 kWinretButtonType, "按钮1");
    }
    program.windows.push_back(fixture.window);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    codegen::UserMethodTable table = w50_user_table(program);
    // 被调方 JIT 代码经此符号转发（避免手写符号解析）。
    table.methods[0].symbol = "_ecxx_component_return";
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    options.windows = &fixture.refs;
    auto getter_code = codegen::generate_method_ex(
        program, program.methods[0], built.value(), options);
    if (!getter_code.ok()) return getter_code.status();
    auto caller_code = codegen::generate_method_ex(
        program, program.methods[1], built.value(), options);
    if (!caller_code.ok()) return caller_code.status();

    W17JitMemory getter_mem;
    W17JitMemory caller_mem;
    if (auto status =
            w17_prepare(getter_code.value(), built.value(), getter_mem);
        !status.ok()) {
        return status;
    }
    if (auto status =
            w17_prepare(caller_code.value(), built.value(), caller_mem);
        !status.ok()) {
        return status;
    }
    const codegen::DataVariable* target = built.value().find(kTargetTag);
    if (target == nullptr) {
        return fail("kwinret_return_assign: 目标组件槽布局缺失");
    }

    g_ecxx_jit_component_target =
        reinterpret_cast<std::uint64_t (*)()>(getter_mem.code);
    const int result = ecxx_jit_invoke0(caller_mem.code);
    g_ecxx_jit_component_target = nullptr;
    if (result != 1) {
        return fail("kwinret_return_assign: 调用返回 " +
                    std::to_string(result) + " expected 1");
    }
    const auto* target_slot = reinterpret_cast<const std::uint32_t*>(
        static_cast<const std::uint8_t*>(caller_mem.data) + target->offset);
    if (target_slot[0] != expected_obj ||
        target_slot[1] != expected_unit) {
        return fail("kwinret_return_assign: 目标槽 obj/unit 错误 0x" +
                    kwinret_hex(target_slot[0]) + "/0x" +
                    kwinret_hex(target_slot[1]) + "，期望 0x" +
                    kwinret_hex(expected_obj) + "/0x" +
                    kwinret_hex(expected_unit));
    }
    return {};
}
}  // namespace


// 用户方法 `返回(窗口对象)`：调用方赋值读回 8B obj=0x52、unit=0x06。
Status test_kwinret_window_return_assign_jit() {
    return kwinret_return_assign_jit(false);
}

// 用户方法 `返回(控件)`：obj=所属窗口对象 0x52、unit=控件 0x16。
Status test_kwinret_control_return_assign_jit() {
    return kwinret_return_assign_jit(true);
}

// `返回(f())` 直接转发 high=1 返回值：被调 EAX/EDX 原样透传。
Status test_kwinret_forward_return_jit() {
    if (sizeof(void*) != 4) return {};
    if (!libmeta::load_library("krnln").ok()) return {};
    constexpr std::uint32_t kOwner = 0x19C10002u;
    constexpr std::uint32_t kGetterTag = 0x04C10003u;
    constexpr std::uint32_t kForwardTag = 0x04C10004u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));

    ast::Method getter;
    getter.name = builder.intern("取窗口");
    getter.tag = kGetterTag;
    getter.owner = kOwner;
    getter.ret_type = kWinretWindowType;
    getter.body = w17_block(
        builder,
        {w17_return(builder,
                    kwinret_object_expr(builder, ast::RefKind::Window,
                                        kWinretObjectTag, "窗口1"))});
    ast::Method forwarder;
    forwarder.name = builder.intern("转发");
    forwarder.tag = kForwardTag;
    forwarder.owner = kOwner;
    forwarder.ret_type = kWinretWindowType;
    forwarder.body = w17_block(
        builder,
        {w17_return(builder, w50_user_call(builder, kGetterTag, 0, {}))});
    program.methods.push_back(getter);
    program.methods.push_back(forwarder);

    W25WindowFixture fixture = w25_window_fixture(builder, kOwner);
    program.windows.push_back(fixture.window);

    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    codegen::UserMethodTable table = w50_user_table(program);
    table.methods[0].symbol = "_ecxx_component_return";
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    options.windows = &fixture.refs;
    auto getter_code = codegen::generate_method_ex(
        program, program.methods[0], built.value(), options);
    if (!getter_code.ok()) return getter_code.status();
    auto forward_code = codegen::generate_method_ex(
        program, program.methods[1], built.value(), options);
    if (!forward_code.ok()) return forward_code.status();

    W17JitMemory getter_mem;
    W17JitMemory forward_mem;
    if (auto status =
            w17_prepare(getter_code.value(), built.value(), getter_mem);
        !status.ok()) {
        return status;
    }
    if (auto status =
            w17_prepare(forward_code.value(), built.value(), forward_mem);
        !status.ok()) {
        return status;
    }
    g_ecxx_jit_component_target =
        reinterpret_cast<std::uint64_t (*)()>(getter_mem.code);
    const std::uint64_t pair =
        static_cast<std::uint64_t>(ecxx_jit_invoke_i64(forward_mem.code));
    g_ecxx_jit_component_target = nullptr;
    if (static_cast<std::uint32_t>(pair) != kWinretObjectTag ||
        static_cast<std::uint32_t>(pair >> 32) != kWinretSelfTag) {
        return fail("kwinret_forward_return: 转发 obj/unit 错误 0x" +
                    kwinret_hex(static_cast<std::uint32_t>(pair)) + "/0x" +
                    kwinret_hex(static_cast<std::uint32_t>(pair >> 32)));
    }
    return {};
}

// ---------- C9-5：通用型（ALL, 0x80000000）运行期类型码 ----------
//
// 证据：docs/reference/generic-runtime-type-plan.md §2–§4。
//   ALL 返回值 = {lo=EAX, hi=EDX, dt=ECX}；
//   文本消费点 = `cmp ecx,0x80000004; je ok; MReportError(5,…)`；
//   数值消费点 = 按 dt 分派，未知 dt → MReportError(2,…)；
//   语句丢弃 = dt∈{文本,字节集} 时 MFree。

namespace {
constexpr std::uint32_t kC95Bin = 0x80000005u;
}  // namespace
namespace {
constexpr std::uint32_t kC95CalleeInt = 0x04C95002u;
constexpr std::uint32_t kC95Consumer = 0x04C95003u;
}  // namespace

// 生成一个 ALL 返回方法：body_expr 作为 `返回 (...)`。




// ALL 用户方法返回文本常量：默认复刻 ECL 1.2.5.7（只写 EAX，不写
// ECX=dt）；`--strict-all-return` 时写正确 ABI ECX=0x80000004。
// 文本赋值消费点（调用侧）始终发射运行期校验。
Status test_c95_all_user_text_return() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, 0x25C95001u, kC95Text, "t"));
    program.methods.push_back(c95_all_callee(
        builder, kC95Callee, w25_text_literal(builder, "X")));
    program.methods.push_back(c95_main(
        builder,
        {w17_assign(builder, w17_variable(builder, 0x25C95001u),
                    w50_user_call(builder, kC95Callee, 0, {}))},
        ast::Range{local_index, 1}));
    auto callee = c95_generate(program, 0, {});
    if (!callee.ok()) return callee.status();
    if (w25_has_u32(callee.value(), kC95Text)) {
        return fail("c95_all_user_text_return: 默认（ECL）不应写 ECX=dt");
    }
    codegen::MethodCodegenOptions strict;
    strict.strict_all_return = true;
    auto strict_callee = c95_generate(program, 0, strict);
    if (!strict_callee.ok()) return strict_callee.status();
    if (!w25_has_u32(strict_callee.value(), kC95Text)) {
        return fail("c95_all_user_text_return: strict 未写 ECX=0x80000004");
    }
    auto main = c95_generate(program, 1, {});
    if (!main.ok()) return main.status();
    if (!w25_has_fixup(main.value(), "_krnl_MReportError") ||
        !w25_has_u32(main.value(), kC95Text)) {
        return fail("c95_all_user_text_return: 文本赋值缺少运行期类型校验");
    }
    if (!w25_has_fixup(main.value(), "w50_m0")) {
        return fail("c95_all_user_text_return: 缺少 ALL 用户方法调用");
    }
    return {};
}

// ALL 文本作**用户文本形参**：调用点发射 cmp ecx/错误路径（ECL p20）。
Status test_c95_all_text_param_check() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t param_index =
        static_cast<std::uint32_t>(program.vars.size());
    ast::VarDecl param =
        w17_var_decl(builder, 0x25C95002u, kC95Text, "p");
    program.vars.push_back(param);
    program.methods.push_back(c95_all_callee(
        builder, kC95Callee, w25_text_literal(builder, "X")));
    ast::Method consumer;
    consumer.name = builder.intern("消费文本");
    consumer.tag = kC95Consumer;
    consumer.ret_type = 0;
    consumer.params = ast::Range{param_index, 1};
    consumer.body = w17_block(builder, {});
    program.methods.push_back(consumer);
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    {
        ast::Ref ref;
        ref.kind = ast::RefKind::Method;
        ref.tag = kC95Consumer;
        ref.name = builder.intern("消费文本");
        ref.bound = 1;
        call.ref = builder.add_ref(ref);
    }
    call.kids = builder.add_expr_children(std::vector<ast::ExprId>{
        w50_user_call(builder, kC95Callee, 0, {})});
    program.methods.push_back(
        c95_main(builder, {builder.add_stmt(call)}));
    auto main = c95_generate(program, 2, {});
    if (!main.ok()) return main.status();
    if (!w25_has_fixup(main.value(), "_krnl_MReportError") ||
        !w25_has_u32(main.value(), kC95Text)) {
        return fail("c95_all_text_param_check: 文本形参缺少运行期类型校验");
    }
    return {};
}

// ALL 文本进入文本拼接：校验后按文本指针使用（"x" + ALLtext）。
Status test_c95_all_concat_check() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, 0x25C95003u, kC95Text, "s"));
    program.methods.push_back(c95_all_callee(
        builder, kC95Callee, w25_text_literal(builder, "X")));
    const ast::ExprId concat = w17_binary(
        builder, 19 /* kOpAdd */, w25_text_literal(builder, "x"),
        w50_user_call(builder, kC95Callee, 0, {}));
    program.methods.push_back(c95_main(
        builder,
        {w17_assign(builder, w17_variable(builder, 0x25C95003u), concat)},
        ast::Range{local_index, 1}));
    auto main = c95_generate(program, 1, {});
    if (!main.ok()) return main.status();
    if (!w25_has_fixup(main.value(), "_krnl_MReportError") ||
        !w25_has_u32(main.value(), kC95Text)) {
        return fail("c95_all_concat_check: 拼接操作数缺少运行期类型校验");
    }
    return {};
}

// ALL 返回值作为语句丢弃：dt∈{文本,字节集} 时 MFree（ECL p3）。
Status test_c95_all_discard_release() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.methods.push_back(c95_all_callee(
        builder, kC95Callee, w25_text_literal(builder, "X")));
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    {
        ast::Ref ref;
        ref.kind = ast::RefKind::Method;
        ref.tag = kC95Callee;
        ref.name = builder.intern("c95_all");
        ref.bound = 1;
        call.ref = builder.add_ref(ref);
    }
    call.kids = builder.add_expr_children(std::vector<ast::ExprId>{});
    program.methods.push_back(
        c95_main(builder, {builder.add_stmt(call)}));
    auto main = c95_generate(program, 1, {});
    if (!main.ok()) return main.status();
    if (!w25_has_fixup(main.value(), "_krnl_MFree") ||
        !w25_has_u32(main.value(), kC95Text) ||
        !w25_has_u32(main.value(), kC95Bin)) {
        return fail("c95_all_discard_release: 丢弃未按 dt 释放临时块");
    }
    return {};
}

// ALL 整数赋给整数左值：按 dt 分派（cmp 0x80000301）并保留错误码 2 路径。
Status test_c95_all_numeric_dispatch() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, 0x25C95004u, kC95Int, "n"));
    program.methods.push_back(c95_all_callee(
        builder, kC95CalleeInt, w17_int_literal(builder, 42)));
    program.methods.push_back(c95_main(
        builder,
        {w17_assign(builder, w17_variable(builder, 0x25C95004u),
                    w50_user_call(builder, kC95CalleeInt, 0, {}))},
        ast::Range{local_index, 1}));
    auto callee = c95_generate(program, 0, {});
    if (!callee.ok()) return callee.status();
    if (w25_has_u32(callee.value(), kC95Int)) {
        return fail("c95_all_numeric_dispatch: 默认（ECL）不应写 ECX=dt");
    }
    codegen::MethodCodegenOptions strict;
    strict.strict_all_return = true;
    auto strict_callee = c95_generate(program, 0, strict);
    if (!strict_callee.ok()) return strict_callee.status();
    if (!w25_has_u32(strict_callee.value(), kC95Int)) {
        return fail("c95_all_numeric_dispatch: strict 未写 ECX=0x80000301");
    }
    auto main = c95_generate(program, 1, {});
    if (!main.ok()) return main.status();
    if (!w25_has_fixup(main.value(), "_krnl_MReportError") ||
        !w25_has_u32(main.value(), kC95Int)) {
        return fail("c95_all_numeric_dispatch: 数值消费点缺少 dt 分派");
    }
    return {};
}

// ---------- C10-3：通用型（ALL）进入字节集消费点 ----------
//
// 证据：docs/reference/generic-runtime-type-plan.md §11（ECL p29/p32 OBJ）。
//   字节集消费点 = `cmp ecx,0x80000005; je ok; MReportError(5,…)`；
//   连续赋值 = 源只求值一次为 12B {lo,hi,dt}，每目标各自校验/分派。


namespace {
ast::StmtId c103_assign_chain(ast::AstBuilder& builder, ast::ExprId source,
                              const std::vector<ast::ExprId>& targets) {
    ast::Stmt stmt;
    stmt.kind = ast::StmtKind::AssignChain;
    stmt.expr_a = source;
    stmt.kids = builder.add_expr_children(targets);
    return builder.add_stmt(stmt);
}
}  // namespace


// `b(字节集) ＝ ALL()`：字节集赋值消费点发射 dt 校验。
Status test_c103_all_bin_assign_check() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, 0x25C95101u, kC95Bin, "b"));
    program.methods.push_back(c95_all_callee(
        builder, kC95Callee, w25_text_literal(builder, "X")));
    program.methods.push_back(c95_main(
        builder,
        {w17_assign(builder, w17_variable(builder, 0x25C95101u),
                    w50_user_call(builder, kC95Callee, 0, {}))},
        ast::Range{local_index, 1}));
    auto main = c95_generate(program, 1, {});
    if (!main.ok()) return main.status();
    if (!w25_has_fixup(main.value(), "_krnl_MReportError") ||
        !w25_has_u32(main.value(), kC95Bin)) {
        return fail("c103_all_bin_assign_check: 字节集赋值缺少 "
                    "ECX==0x80000005 运行期校验");
    }
    if (!w25_has_fixup(main.value(), "w50_m0")) {
        return fail("c103_all_bin_assign_check: 缺少 ALL 用户方法调用");
    }
    return {};
}

// `b ＝ ALL() ＋ {1,2}`：ALL 操作数在字节集拼接点按字节集处理。
Status test_c103_all_bin_concat_check() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, 0x25C95102u, kC95Bin, "b"));
    program.methods.push_back(c95_all_callee(
        builder, kC95Callee, w25_text_literal(builder, "X")));
    const ast::ExprId concat = w17_binary(
        builder, 19 /* kOpAdd */, w50_user_call(builder, kC95Callee, 0, {}),
        w50f_byteset_literal(builder, {1, 2}));
    program.methods.push_back(c95_main(
        builder,
        {w17_assign(builder, w17_variable(builder, 0x25C95102u), concat)},
        ast::Range{local_index, 1}));
    auto main = c95_generate(program, 1, {});
    if (!main.ok()) return main.status();
    if (!w25_has_fixup(main.value(), "_krnl_MReportError") ||
        !w25_has_u32(main.value(), kC95Bin)) {
        return fail("c103_all_bin_concat_check: ALL 拼接缺少 "
                    "ECX==0x80000005 运行期校验");
    }
    return {};
}

// `用户字节集形参(ALL())`：调用点发射 dt 校验。
Status test_c103_all_bin_param_check() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t param_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w50_param(builder, 0x25C95103u, kC95Bin, "b"));
    program.methods.push_back(c95_all_callee(
        builder, kC95Callee, w25_text_literal(builder, "X")));
    ast::Method sink;
    sink.name = builder.intern("接收字节集");
    sink.tag = kC95Consumer;
    sink.ret_type = 0;
    sink.params = ast::Range{param_index, 1};
    sink.body = w17_block(builder, {});
    program.methods.push_back(sink);
    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.ref = w50_method_ref(builder, kC95Consumer);
    const std::vector<ast::ExprId> call_args = {
        w50_user_call(builder, kC95Callee, 0, {})};
    call.kids = builder.add_expr_children(call_args);
    program.methods.push_back(c95_main(builder, {builder.add_stmt(call)}));
    auto main = c95_generate(program, 2, {});
    if (!main.ok()) return main.status();
    if (!w25_has_fixup(main.value(), "_krnl_MReportError") ||
        !w25_has_u32(main.value(), kC95Bin)) {
        return fail("c103_all_bin_param_check: 字节集形参缺少 "
                    "ECX==0x80000005 运行期校验");
    }
    return {};
}

// `连续赋值(ALL(), b1, b2)`：每个目标独立深拷贝，链尾释放源临时块。
Status test_c103_all_chain_bin_check() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, 0x25C95104u, kC95Bin, "b1"));
    program.vars.push_back(
        w17_var_decl(builder, 0x25C95105u, kC95Bin, "b2"));
    program.methods.push_back(c95_all_callee(
        builder, kC95Callee, w25_text_literal(builder, "X")));
    program.methods.push_back(c95_main(
        builder,
        {c103_assign_chain(builder, w50_user_call(builder, kC95Callee, 0, {}),
                           {w17_variable(builder, 0x25C95104u),
                            w17_variable(builder, 0x25C95105u)})},
        ast::Range{local_index, 2}));
    auto main = c95_generate(program, 1, {});
    if (!main.ok()) return main.status();
    if (!w25_has_fixup(main.value(), "_krnl_MReportError") ||
        !w25_has_u32(main.value(), kC95Bin)) {
        return fail("c103_all_chain_bin_check: 字节集连续赋值缺少 dt 校验");
    }
    return {};
}

// `连续赋值(ALL整数, n1, n2)`：每目标各自做数值 dt 分派（p32 OBJ 0x203+）。
Status test_c103_all_chain_numeric_check() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(
        w17_var_decl(builder, 0x25C95106u, kC95Int, "n1"));
    program.vars.push_back(
        w17_var_decl(builder, 0x25C95107u, kC95Int, "n2"));
    program.methods.push_back(c95_all_callee(
        builder, kC95CalleeInt, w17_int_literal(builder, 42)));
    program.methods.push_back(c95_main(
        builder,
        {c103_assign_chain(
            builder, w50_user_call(builder, kC95CalleeInt, 0, {}),
            {w17_variable(builder, 0x25C95106u),
             w17_variable(builder, 0x25C95107u)})},
        ast::Range{local_index, 2}));
    auto main = c95_generate(program, 1, {});
    if (!main.ok()) return main.status();
    if (!w25_has_fixup(main.value(), "_krnl_MReportError") ||
        !w25_has_u32(main.value(), 0x80000101u)) {
        return fail("c103_all_chain_numeric_check: 数值连续赋值缺少 dt 分派");
    }
    return {};
}

// 批 101c：默认复刻 ECL 1.2.5.7（具体类型返回只写自然宽度寄存器），
// `--strict-all-return` 恢复正确 ABI（同时写 EDX/ECX）。
Status test_c103_strict_all_return() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.methods.push_back(c95_all_callee(
        builder, kC95Callee, w25_text_literal(builder, "X")));
    auto normal = c95_generate(program, 0, {});
    if (!normal.ok()) return normal.status();
    if (w25_has_u32(normal.value(), kC95Text)) {
        return fail("c103_strict_all_return: 默认（ECL）不应写 ECX=dt");
    }
    codegen::MethodCodegenOptions strict;
    strict.strict_all_return = true;
    auto legacy = c95_generate(program, 0, strict);
    if (!legacy.ok()) return legacy.status();
    if (!w25_has_u32(legacy.value(), kC95Text)) {
        return fail("c103_strict_all_return: strict 未写 ECX=0x80000004");
    }
    if (legacy.value().code.size() <= normal.value().code.size()) {
        return fail("c103_strict_all_return: strict 未增加 EDX/ECX 写入");
    }
    return {};
}

// ---------- N5-1：选择/多项选择 混合分支与 ALL→ALL ----------
//
// 证据：tmp/n5-all/p1-select/ecl2.objdump、p1b、p1c、p1d（ECL 1.2.5.7）：
//   混合分支 → 结果取具体分支类型；ALL 分支在**选中路径**做 dt 检查后
//   深拷贝并释放临时块；两侧全 ALL → 12B {lo,hi,dt} 且无类型检查。

// 混合文本：ALL 分支 + 文本字面量。dt 检查/深拷贝/释放都要有，且检查只
// 出现一次（未选分支不得提前 MReportError）。
Status test_n51_select_mixed_text() {
    constexpr std::uint32_t kLocal = 0x25D51001u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, kLocal, kC95Text, "t"));
    program.methods.push_back(c95_all_callee(
        builder, kC95Callee, w25_text_literal(builder, "ABC")));
    const ast::ExprId select = w50e_call_expr(
        builder, ast::RefKind::Core, 201u,
        {w50b_bool_literal(builder, true),
         w50_user_call(builder, kC95Callee, 0, {}),
         w25_text_literal(builder, "X")});
    program.methods.push_back(c95_main(
        builder, {w17_assign(builder, w17_variable(builder, kLocal), select)},
        ast::Range{local_index, 1}));
    auto main = c95_generate(program, 1, {});
    if (!main.ok()) return main.status();
    const auto& code = main.value();
    if (!w25_has_fixup(code, "_krnl_MReportError") ||
        !w25_has_fixup(code, "_krnl_MMalloc") ||
        !w25_has_fixup(code, "_krnl_MFree")) {
        return fail("n51_select_mixed_text: 缺少 dt 检查/深拷贝/释放");
    }
    // 一个 ALL 分支恰好两处 kDtText 立即数：选中路径的类型检查 + 释放
    // 临时块时的 dt∈{4,5} 判断（ECL p1 OBJ 0x188 / 0x1d3 同款）。两个分支
    // 各提前检查会得到 3+，因此 2 能守住“只在选中路径检查”。
    const std::size_t text_checks = w25_count_u32(code, kC95Text);
    if (text_checks != 2) {
        return fail("n51_select_mixed_text: dt 检查次数不符（期望 2，实际 " +
                    std::to_string(text_checks) + "）");
    }
    return {};
}

// 混合数值：ALL(double 100) + 整数字面量 42；结果 Int，选中 ALL 时按
// dt 分派（ECL p1b 输出 100），不产生文本/字节集拷贝。
Status test_n51_select_mixed_numeric() {
    constexpr std::uint32_t kLocal = 0x25D51002u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t local_index =
        static_cast<std::uint32_t>(program.vars.size());
    program.vars.push_back(w17_var_decl(builder, kLocal, kC95Int, "n"));
    program.methods.push_back(
        c95_all_callee(builder, kC95Callee,
                       w17_double_literal(builder, 100.0)));
    const ast::ExprId select = w50e_call_expr(
        builder, ast::RefKind::Core, 201u,
        {w50b_bool_literal(builder, true),
         w50_user_call(builder, kC95Callee, 0, {}),
         w17_int_literal(builder, 42)});
    program.methods.push_back(c95_main(
        builder, {w17_assign(builder, w17_variable(builder, kLocal), select)},
        ast::Range{local_index, 1}));
    auto main = c95_generate(program, 1, {});
    if (!main.ok()) return main.status();
    const auto& code = main.value();
    if (!w25_has_u32(code, kC95Double) ||
        !w25_has_fixup(code, "_krnl_MReportError")) {
        return fail("n51_select_mixed_numeric: 缺少数值 dt 分派");
    }
    if (w25_count_u32(code, kC95Double) != 1) {
        return fail("n51_select_mixed_numeric: dt 分派应仅在选中路径一次");
    }
    if (w25_has_fixup(code, "_krnl_MMalloc")) {
        return fail("n51_select_mixed_numeric: 数值结果不应深拷贝");
    }
    return {};
}

// 两侧全 ALL：结果保留 12B {lo,hi,dt}（ECL p1d dt=0x80000004）；选中点
// 按 dt∈{4,5} 深拷贝并释放两侧临时块，不做目标类型检查（无 MReportError）。
Status test_n51_select_all_all_dt() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.methods.push_back(c95_all_callee(
        builder, kC95Callee, w25_text_literal(builder, "ABC")));
    const ast::ExprId select = w50e_call_expr(
        builder, ast::RefKind::Core, 201u,
        {w50b_bool_literal(builder, true),
         w50_user_call(builder, kC95Callee, 0, {}),
         w50_user_call(builder, kC95Callee, 0, {})});
    program.methods.push_back(c95_all_callee(builder, kC95Main, select));
    auto main = c95_generate(program, 1, {});
    if (!main.ok()) return main.status();
    const auto& code = main.value();
    if (!w25_has_u32(code, kC95Text) || !w25_has_u32(code, kC95Bin) ||
        !w25_has_fixup(code, "_krnl_MMalloc") ||
        !w25_has_fixup(code, "_krnl_MFree")) {
        return fail("n51_select_all_all_dt: 缺少 12B 深拷贝/释放");
    }
    if (w25_has_fixup(code, "_krnl_MReportError")) {
        return fail("n51_select_all_all_dt: ALL→ALL 不应做目标类型检查");
    }
    if (!w25_has_fixup(code, "w50_m0")) {
        return fail("n51_select_all_all_dt: 缺少 ALL 分支调用");
    }
    return {};
}

// ---------- N5-2：复制易包常量（krnln 662，CloneConstData） ----------
//
// 证据 docs/reference/n5-all-residual-plan.md §1.1 p4/p4b、§2.2：
//   普通 exe 直通（dt 保持实参运行期类型）；模块模式文本/字节集深拷贝。
//   662 在静态库没有命令符号，不得产生 CloneConstData 调用。


// 检查 `mov reg32, imm32`（opcode = 0xB8+reg）形态。


namespace {
enum class N5bArgKind { Text, Binary, Int, Double, IntegralDouble };
}  // namespace

namespace {
ast::ExprId n5b_arg_expr(ast::AstBuilder& builder, N5bArgKind kind) {
    switch (kind) {
        case N5bArgKind::Text:
            return w25_text_literal(builder, "abc");
        case N5bArgKind::Binary:
            return w50f_byteset_literal(builder, {1, 2});
        case N5bArgKind::Int:
            return w17_int_literal(builder, 42);
        case N5bArgKind::Double:
            return w17_double_literal(builder, 3.5);
        case N5bArgKind::IntegralDouble:
            // `.e` 把 `42`/`42.0` 都存成 double 字面量；ECL 对整数值且在
            // int32 范围内的数值字面量按整数型处理（p4b/p4c 实测）。
            return w17_double_literal(builder, 42.0);
    }
    return 0;
}
}  // namespace

// 生成一个 ALL 方法：`返回 (复制易包常量(<arg>))`。方法返回类型是 ALL，
// 返回路径原样转发 EAX/EDX/ECX，因此产物只包含 662 内联本身，不会被
// 赋值/实参消费点的深拷贝干扰。
namespace {
common::Result<codegen::GeneratedMethod> n5b_generate_concrete(
    N5bArgKind kind, codegen::MethodCodegenOptions options) {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const ast::ExprId arg = n5b_arg_expr(builder, kind);
    const ast::ExprId call = w50e_call_expr(
        builder, ast::RefKind::Core, 662u, {arg});
    program.methods.push_back(c95_all_callee(builder, kC95Callee, call));
    return c95_generate(program, 0, options);
}
}  // namespace

// 生成一个 ALL 方法：`返回 (复制易包常量(用户ALL方法()))`，用于验证
// 模块模式下 ALL 源 owned 临时块被释放。
namespace {
common::Result<codegen::GeneratedMethod> n5b_generate_all_source(
    codegen::MethodCodegenOptions options) {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.methods.push_back(c95_all_callee(
        builder, kC95Callee, w25_text_literal(builder, "X")));
    const ast::ExprId call = w50e_call_expr(
        builder, ast::RefKind::Core, 662u,
        {w50_user_call(builder, kC95Callee, 0, {})});
    program.methods.push_back(c95_all_callee(builder, kC95Main, call));
    return c95_generate(program, 1, options);
}
}  // namespace

// B26：日期时间型（kDtDate，8B OLE double）。662 的日期实参必须保持该
// 类型码，不能落成 Double(0x80000601)/Int(0x80000301)。

// 日期字面量 `[2020年1月2日3时4分5秒]` = 43832.127835648149。


// C28-1：类 662 语句位置夹具。
//   类 0x49C95021（成员 text t + `造类` 返回 类T + `_销毁`）。
//   main：`复制易包常量(<arg>)` 作为语句。borrowed=true 时 arg 是 main 的
//   类局部变量（借用直通，不得销毁）；false 时 arg 是 `造类()`（owned 新块，
//   语句位置必须按 `_销毁` + 字段 + MFree 清理）。
// main 体形态：0=空；1=`复制易包常量(<arg>)` 语句。borrowed=true 时 arg 是
// main 的**类形参**（无局部构造/退出析构，基线差值只反映该语句本身）。


// 普通 exe 直通：文本/字节集/整数/双精度分别携带对应 dt，三寄存器 ABI
// {lo=EAX,hi=EDX,dt=ECX}；无深拷贝、无 CloneConstData 外部调用。
Status test_n5b_clone_const_concrete_dt() {
    struct Case {
        N5bArgKind kind;
        std::uint32_t dt;
        const char* name;
    };
    const Case cases[] = {
        {N5bArgKind::Text, kC95Text, "text"},
        {N5bArgKind::Binary, kC95Bin, "binary"},
        {N5bArgKind::Int, kC95Int, "int"},
        {N5bArgKind::Double, kC95Double, "double"},
        {N5bArgKind::IntegralDouble, kC95Int, "integral_double"},
    };
    for (const Case& item : cases) {
        auto generated = n5b_generate_concrete(item.kind, {});
        if (!generated.ok()) {
            return fail(std::string("n5b_clone_const_concrete_dt[") +
                        item.name + "]: " + generated.status().to_string());
        }
        const auto& code = generated.value();
        if (!n5b_has_reg_imm32(code, 0xB9, item.dt)) {
            return fail(std::string("n5b_clone_const_concrete_dt[") +
                        item.name + "]: 未写 ECX=dt " +
                        std::to_string(item.dt));
        }
        // 文本/字节集/整数的 hi=EDX 必须清零；双精度 hi 是数值高半。
        if (item.kind != N5bArgKind::Double &&
            !n5b_has_reg_imm32(code, 0xBA, 0)) {
            return fail(std::string("n5b_clone_const_concrete_dt[") +
                        item.name + "]: EDX 高半未清零");
        }
        if (n5b_has_clone_symbol(code)) {
            return fail(std::string("n5b_clone_const_concrete_dt[") +
                        item.name + "]: 不应调用 CloneConstData");
        }
        // 普通 exe 直通：字面量不产生堆拷贝。
        if (w25_has_fixup(code, "_krnl_MMalloc") ||
            w25_has_fixup(code, "_krnl_MFree")) {
            return fail(std::string("n5b_clone_const_concrete_dt[") +
                        item.name + "]: 普通 exe 不应深拷贝/释放");
        }
    }
    return {};
}

// 普通 exe 的 ALL 实参直通：ECX 由实参运行期值提供，内联不得改写 dt，
// 也不得拷贝/释放临时块。
Status test_n5b_clone_const_all_passthrough() {
    auto generated = n5b_generate_all_source({});
    if (!generated.ok()) return generated.status();
    const auto& code = generated.value();
    if (!w25_has_fixup(code, "w50_m0")) {
        return fail("n5b_clone_const_all_passthrough: 缺少 ALL 实参调用");
    }
    if (w25_count_u32(code, kC95Text) != 0 ||
        w25_count_u32(code, kC95Bin) != 0) {
        return fail("n5b_clone_const_all_passthrough: 直通不应写死 dt");
    }
    if (w25_has_fixup(code, "_krnl_MMalloc") ||
        w25_has_fixup(code, "_krnl_MFree")) {
        return fail("n5b_clone_const_all_passthrough: 直通不应拷贝/释放");
    }
    if (n5b_has_clone_symbol(code)) {
        return fail("n5b_clone_const_all_passthrough: 不应调用 CloneConstData");
    }
    return {};
}

// 模块模式：文本/字节集字面量必须深拷贝为独立副本（MMalloc helper），
// 常量源不需要释放。
Status test_n5b_clone_const_module_copy() {
    for (const N5bArgKind kind : {N5bArgKind::Text, N5bArgKind::Binary}) {
        const char* name = kind == N5bArgKind::Text ? "text" : "binary";
        const std::uint32_t dt =
            kind == N5bArgKind::Text ? kC95Text : kC95Bin;
        codegen::MethodCodegenOptions options;
        options.module_mode = true;
        auto generated = n5b_generate_concrete(kind, options);
        if (!generated.ok()) {
            return fail(std::string("n5b_clone_const_module_copy[") + name +
                        "]: " + generated.status().to_string());
        }
        const auto& code = generated.value();
        if (!w25_has_fixup(code, "_krnl_MMalloc") ||
            !n5b_has_reg_imm32(code, 0xB9, dt)) {
            return fail(std::string("n5b_clone_const_module_copy[") + name +
                        "]: 缺少深拷贝或 dt");
        }
        if (n5b_has_clone_symbol(code)) {
            return fail(std::string("n5b_clone_const_module_copy[") + name +
                        "]: 不应调用 CloneConstData");
        }
    }
    // ALL owned 源：拷贝后必须释放原临时块。
    codegen::MethodCodegenOptions options;
    options.module_mode = true;
    auto all_source = n5b_generate_all_source(options);
    if (!all_source.ok()) return all_source.status();
    const auto& code = all_source.value();
    if (!w25_has_fixup(code, "_krnl_MMalloc") ||
        !w25_has_fixup(code, "_krnl_MFree") ||
        !n5b_has_reg_imm32(code, 0xB9, kC95Text)) {
        return fail("n5b_clone_const_module_copy[all]: 缺少拷贝/释放");
    }
    return {};
}

// ---------- C39-1：文本实参位置的 662（复制易包常量）透明解包 ----------


namespace {
bool r39_has_bytes(const codegen::GeneratedMethod& code,
                   const std::vector<std::uint8_t>& marker) {
    return std::search(code.code.begin(), code.code.end(), marker.begin(),
                       marker.end()) != code.code.end();
}
}  // namespace


// C39-1：`写回(复制易包常量(t))` 在 EPK 消费者路径按 t 的左值槽直传，
// 被调方写回 t（ECL q1c/c2 语义）。
Status test_r39_text_arg_clone_const_variable() {
    constexpr std::uint32_t kLocal = 0x025F0A01u;
    constexpr std::uint32_t kTarget = 0x045F0A01u;
    // 复用夹具的固定 tag：这里重建同构 program 以构造 662 实参。
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kParam = 0x255F0A01u;
    constexpr std::uint32_t kOwner = 0x095F0A01u;
    constexpr std::uint32_t kCaller = 0x045F0A02u;
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w50_param(builder, kParam, kText, "s", 0u));
    program.vars.push_back(w17_var_decl(builder, kLocal, kText, "t"));
    ast::Assembly assembly;
    assembly.name = builder.intern("R39TextArg");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method target;
    target.name = builder.intern("写回");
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
    const ast::ExprId clone = w50e_call_expr(
        builder, ast::RefKind::Core, codegen::detail::kCommandCloneConstData,
        {w17_variable(builder, kLocal)});
    caller.body = w17_block(
        builder, {w50_user_call_stmt(builder, kTarget, 0, {clone})});
    program.methods.push_back(target);
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::ExternalEpkDispatch dispatch;
    dispatch.epk_name = "modx";
    dispatch.key_utf8 = "MODX.WB@0x045F0A01";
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
        return fail("r39_text_arg_clone_const_variable: " +
                    generated.status().message());
    }
    if (!w25_has_fixup(generated.value(), "_ecxx_epk_dispatch")) {
        return fail("r39_text_arg_clone_const_variable: 未走 EPK 派发");
    }
    if (r39_has_bytes(generated.value(), {0x8D, 0x14, 0x24}) ||
        r39_has_bytes(generated.value(), {0x8D, 0x54, 0x24, 0x00})) {
        return fail(
            "r39_text_arg_clone_const_variable: 662 文本左值仍物化 external"
            " 临时槽（未解包）");
    }
    return {};
}

// B131：EPK 派发表同时按模块侧 module_tag 建键，可能与消费者自身同数值的
// 方法 TAG 撞车（关检融合：模块 13 的 module_tag 0x04010003 与消费者
// `取命令行参数` 同 TAG）。Method 引用的合法派发只可能指向其消费者声明桩
// （consumer_tag==ref.tag）；键撞车时必须按普通用户方法调用发射，不能被
// 模块桩劫持（否则实参个数/签名按错误模块桩校验）。
Status test_b131_epk_method_ref_consumer_tag_guard() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kParam = 0x255B0C01u;
    constexpr std::uint32_t kOwner = 0x095B0C01u;
    constexpr std::uint32_t kTarget = 0x045B0C01u;    // 普通用户方法 TAG
    constexpr std::uint32_t kCaller = 0x045B0C02u;
    constexpr std::uint32_t kOtherStub = 0x045B0C03u;  // 派发目标的声明桩 TAG

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w50_param(builder, kParam, kInt, "x", 0u));
    ast::Assembly assembly;
    assembly.name = builder.intern("B131EpkGuard");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method target;
    target.name = builder.intern("取命令行参数");
    target.tag = kTarget;
    target.owner = kOwner;
    target.params = ast::Range{0, 1};
    target.ret_type = 0;
    target.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用");
    caller.tag = kCaller;
    caller.owner = kOwner;
    caller.body = w17_block(
        builder,
        {w50_user_call_stmt(builder, kTarget, 0,
                            {w17_int_literal(builder, 7)})});
    program.methods.push_back(target);
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::ExternalEpkDispatch dispatch;
    dispatch.epk_name = "modx";
    dispatch.key_utf8 = "MODX.X@0x045B0C03";
    dispatch.consumer_tag = kOtherStub;  // != kTarget：说明是另一模块桩
    dispatch.consumer_index = 0;
    std::unordered_map<std::uint32_t, codegen::ExternalEpkDispatch> epk_map;
    // 键 = 撞车的模块侧 TAG（数值等于消费者方法 TAG），值指向另一声明桩。
    epk_map.emplace(kTarget, dispatch);
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    options.epk_dispatch = &epk_map;
    auto generated = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), options);
    if (!generated.ok()) {
        return fail("b131_epk_method_ref_consumer_tag_guard: " +
                    generated.status().message());
    }
    if (w25_has_fixup(generated.value(), "_ecxx_epk_dispatch")) {
        return fail(
            "b131_epk_method_ref_consumer_tag_guard: Method 引用被撞车 "
            "module_tag 误派发到 EPK");
    }
    if (!w25_has_fixup(generated.value(), "w50_m0")) {
        return fail(
            "b131_epk_method_ref_consumer_tag_guard: 缺少普通用户方法调用");
    }
    return {};
}

// C39-1：文本数组元素作 662 实参同样解包为元素槽地址。
Status test_r39_text_arg_clone_const_array_element() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kParam = 0x255F0B01u;
    constexpr std::uint32_t kArr = 0x025F0B01u;
    constexpr std::uint32_t kOwner = 0x095F0B01u;
    constexpr std::uint32_t kTarget = 0x045F0B01u;
    constexpr std::uint32_t kCaller = 0x045F0B02u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w50_param(builder, kParam, kText, "s", 0u));
    ast::VarDecl arr = w17_var_decl(builder, kArr, kText, "arr");
    arr.dims = 1;
    const std::uint32_t lengths[] = {4};
    arr.dim_lens = builder.add_dim_lens(lengths);
    program.vars.push_back(arr);
    ast::Assembly assembly;
    assembly.name = builder.intern("R39TextArrArg");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method target;
    target.name = builder.intern("写回");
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
    const ast::ExprId element = w50b_index(
        builder, w17_variable(builder, kArr), w17_int_literal(builder, 1));
    const ast::ExprId clone = w50e_call_expr(
        builder, ast::RefKind::Core, codegen::detail::kCommandCloneConstData,
        {element});
    caller.body = w17_block(
        builder, {w50_user_call_stmt(builder, kTarget, 0, {clone})});
    program.methods.push_back(target);
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    codegen::ExternalEpkDispatch dispatch;
    dispatch.epk_name = "modx";
    dispatch.key_utf8 = "MODX.WB@0x045F0B01";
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
        return fail("r39_text_arg_clone_const_array_element: " +
                    generated.status().message());
    }
    if (r39_has_bytes(generated.value(), {0x8D, 0x14, 0x24}) ||
        r39_has_bytes(generated.value(), {0x8D, 0x54, 0x24, 0x00})) {
        return fail(
            "r39_text_arg_clone_const_array_element: 文本数组元素实参仍物化"
            " external 临时槽（未解包）");
    }
    return {};
}

// C39-1：全局结构体文本成员作 662 实参，模块模式（私有方法）下同样
// 解包为成员槽地址。
Status test_r39_text_arg_clone_const_member() {
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kStructType = 0x0A5F0C01u;
    constexpr std::uint32_t kFieldText = 0x035F0C01u;
    constexpr std::uint32_t kGlobalVar = 0x025F0C01u;
    constexpr std::uint32_t kParam = 0x255F0C01u;
    constexpr std::uint32_t kOwner = 0x095F0C01u;
    constexpr std::uint32_t kTarget = 0x045F0C01u;
    constexpr std::uint32_t kCaller = 0x045F0C02u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    w20c1_add_type(program, builder, kStructType, "文本结构",
                   {{kFieldText, kText, "t"}});
    program.vars.push_back(
        w17_var_decl(builder, kGlobalVar, kStructType, "p"));
    program.globals = ast::Range{
        static_cast<std::uint32_t>(program.vars.size() - 1), 1};
    program.vars.push_back(w50_param(builder, kParam, kText, "s", 0u));
    ast::Assembly assembly;
    assembly.name = builder.intern("R39TextMemArg");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method target;
    target.name = builder.intern("写回");
    target.tag = kTarget;
    target.owner = kOwner;
    target.params = ast::Range{2, 1};
    target.ret_type = kInt;
    target.body = w17_block(builder, {});
    ast::Method caller;
    caller.name = builder.intern("调用");
    caller.tag = kCaller;
    caller.owner = kOwner;
    const ast::ExprId member =
        w20c1_member(builder, kGlobalVar, kFieldText, "t");
    const ast::ExprId clone = w50e_call_expr(
        builder, ast::RefKind::Core, codegen::detail::kCommandCloneConstData,
        {member});
    caller.body = w17_block(
        builder, {w50_user_call_stmt(builder, kTarget, 0, {clone})});
    program.methods.push_back(target);
    program.methods.push_back(caller);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    std::unordered_set<std::uint32_t> export_tags;  // 私有模块方法
    codegen::MethodCodegenOptions options;
    options.user_methods = &table;
    options.call_abi = codegen::CallAbi::kLinkImage;
    options.module_mode = true;
    options.link_image_export_tags = &export_tags;
    auto generated = codegen::generate_method_ex(
        program, program.methods[1], layout.value(), options);
    if (!generated.ok()) {
        return fail("r39_text_arg_clone_const_member: " +
                    generated.status().message());
    }
    if (r39_has_bytes(generated.value(), {0x8D, 0x14, 0x24}) ||
        r39_has_bytes(generated.value(), {0x8D, 0x54, 0x24, 0x00})) {
        return fail(
            "r39_text_arg_clone_const_member: 结构体文本成员实参仍物化"
            " external 临时槽（未解包）");
    }
    return {};
}

// C39-1 回归：模块模式的 662 **赋值**仍必须深拷贝（MMalloc + dt），
// 不受实参位置解包影响；不得调用 CloneConstData。
Status test_r39_module_clone_const_assign_keeps_copy() {
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kSrc = 0x025F0D01u;
    constexpr std::uint32_t kDst = 0x025F0D02u;
    constexpr std::uint32_t kOwner = 0x095F0D01u;
    constexpr std::uint32_t kMain = 0x045F0D01u;

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(w17_var_decl(builder, kSrc, kText, "t"));
    program.vars.push_back(w17_var_decl(builder, kDst, kText, "u"));
    ast::Assembly assembly;
    assembly.name = builder.intern("R39ModuleCopy");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method main;
    main.name = builder.intern("_启动子程序");
    main.tag = kMain;
    main.owner = kOwner;
    main.ret_type = 0x80000301u;
    main.locals = ast::Range{0, 2};
    const ast::ExprId clone = w50e_call_expr(
        builder, ast::RefKind::Core, codegen::detail::kCommandCloneConstData,
        {w17_variable(builder, kSrc)});
    main.body = w17_block(
        builder, {w17_assign(builder, w17_variable(builder, kDst), clone),
                  w17_return(builder, w17_int_literal(builder, 0))});
    program.methods.push_back(main);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::MethodCodegenOptions options;
    options.module_mode = true;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) {
        return fail("r39_module_clone_const_assign_keeps_copy: " +
                    generated.status().message());
    }
    if (!w25_has_fixup(generated.value(), "_krnl_MMalloc")) {
        return fail(
            "r39_module_clone_const_assign_keeps_copy: 模块 662 赋值未深拷贝");
    }
    if (!n5b_has_reg_imm32(generated.value(), 0xB9, kText)) {
        return fail(
            "r39_module_clone_const_assign_keeps_copy: 深拷贝缺少文本 dt");
    }
    if (n5b_has_clone_symbol(generated.value())) {
        return fail(
            "r39_module_clone_const_assign_keeps_copy: 不应调用"
            " CloneConstData");
    }
    return {};
}

// ---------- C39-3：EPK 消费者跨包类型注册 ----------

// 全类型“仅名字”注册：+0/+4/+0x14 写入，+0x24/+0x28/+0x2C 保持 0；
// 只为新填条目发 +0/+4 的 DIR32 重定位（缺失会把 extra 偏移当指针）。
Status test_r39c_names_only_typeinfos() {
    std::vector<codegen::StaticLibraryInfo> libraries;
    libraries.push_back(c28_krnln_with_types());
    std::vector<codegen::TypeInfoRelocation> relocations;
    std::vector<std::string> warnings;
    auto built = codegen::build_names_only_type_table(
        libraries, {}, &relocations, &warnings);
    if (!built.ok()) return built.status();
    const auto& table = built.value();
    if (table.typeinfos.size() != 51u * 56u) {
        return fail("r39c_names_only_typeinfos: typeinfos 尺寸不符");
    }
    const std::size_t variant = 48u * 56u;
    if (c28_read_u32(table.typeinfos, variant + 0x00) == 0 ||
        c28_read_u32(table.typeinfos, variant + 0x04) == 0) {
        return fail("r39c_names_only_typeinfos: 变体型名字/egName 未写");
    }
    if (c28_read_u32(table.typeinfos, variant + 0x24) != 0 ||
        c28_read_u32(table.typeinfos, variant + 0x28) != 0 ||
        c28_read_u32(table.typeinfos, variant + 0x2c) != 0) {
        return fail("r39c_names_only_typeinfos: 误写属性表/接口字段");
    }
    // 仅 47/48 两个类型有名字；各有 +0/+4 两个重定位。
    if (relocations.size() != 2) {
        return fail("r39c_names_only_typeinfos: 重定位数量=" +
                    std::to_string(relocations.size()) + "（期望 2）");
    }
    // 变体型 GBK = B1 E4 CC E5 D0 CD（uint8_t 避免 char 符号扩展）。
    const std::vector<std::uint8_t> variant_gbk = {
        0xB1, 0xE4, 0xCC, 0xE5, 0xD0, 0xCD};
    if (std::search(table.typeinfos_extra.begin(),
                    table.typeinfos_extra.end(), variant_gbk.begin(),
                    variant_gbk.end()) == table.typeinfos_extra.end()) {
        return fail("r39c_names_only_typeinfos: extra 缺变体型 GBK 名字");
    }
    return {};
}

// 已由窗口后端/实际使用类型填好的条目不被全类型注册覆盖。
Status test_r39c_names_only_keeps_filled_entries() {
    std::vector<codegen::StaticLibraryInfo> libraries;
    libraries.push_back(c28_krnln_with_types());
    codegen::TypeInfoTable table;
    table.typeinfos.assign(51u * 56u, 0);
    const std::size_t variant = 48u * 56u;
    table.typeinfos[variant + 0] = 0x44;
    table.typeinfos[variant + 4] = 0x55;
    std::vector<codegen::TypeInfoRelocation> relocations;
    auto built = codegen::build_names_only_type_table(
        libraries, std::move(table), &relocations, nullptr);
    if (!built.ok()) return built.status();
    const auto& built_table = built.value();
    if (built_table.typeinfos[variant + 0] != 0x44 ||
        built_table.typeinfos[variant + 4] != 0x55) {
        return fail("r39c_names_only_keeps_filled_entries: 覆盖了已填条目");
    }
    if (relocations.size() != 1 ||
        relocations.front().index != 47u) {
        return fail(
            "r39c_names_only_keeps_filled_entries: 只应为下标 47 发重定位");
    }
    return {};
}

// `取对象类型` 命令表项替换为 `_ecxx_epk_get_object_type`；运行期桩定义
// 该包装并引用静态 `_krnln_fnGetObjectType`（高字 ≤1 回退）。
Status test_r39c_epk_command_table_wraps_get_object_type() {
    auto loaded = libmeta::load_library("krnln");
    if (!loaded.ok()) return {};  // 本机缺 krnln.fne：跳过
    std::uint32_t index = 0xFFFFFFFFu;
    const auto& info = *loaded.value();
    for (std::size_t i = 0; i < info.commands.size(); ++i) {
        if (info.commands[i].eg_name == "GetObjectType") {
            index = static_cast<std::uint32_t>(i);
            break;
        }
    }
    if (index == 0xFFFFFFFFu) {
        return fail("r39c_epk_command_table: krnln 缺 GetObjectType");
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r39c_epk_command_table: cannot create temp dir");
    }
    const std::string table_path =
        common::path_join(directory, "krnln_table.obj");
    auto compiled = codegen::compile_epk_krnln_table(table_path, false);
    if (!compiled.ok()) {
        remove_directory_tree(directory);
        return fail("r39c_epk_command_table: " +
                    compiled.status().message());
    }
    auto file = common::read_all(table_path);
    const std::string runtime_path =
        common::path_join(directory, "epk_rt.obj");
    auto runtime = codegen::compile_epk_runtime(runtime_path);
    std::optional<std::vector<std::uint8_t>> runtime_file;
    if (runtime.ok()) {
        auto read = common::read_all(runtime_path);
        if (read.ok()) runtime_file = std::move(read.value());
    }
    remove_directory_tree(directory);
    if (!file.ok()) return file.status();
    auto parsed = parse_coff_object(file.value());
    if (!parsed.ok()) return parsed.status();
    const ParsedCoffSection* rdata = nullptr;
    for (const ParsedCoffSection& section : parsed.value().sections) {
        if (section.name == ".rdata") rdata = &section;
    }
    if (rdata == nullptr) {
        return fail("r39c_epk_command_table: 缺 .rdata 命令表");
    }
    bool found = false;
    for (const ParsedCoffRelocation& relocation : rdata->relocations) {
        if (relocation.offset != index * 4u) continue;
        if (relocation.symbol_index >= parsed.value().symbols.size()) continue;
        if (parsed.value().symbols[relocation.symbol_index].name ==
            "_ecxx_epk_get_object_type") {
            found = true;
        }
    }
    if (!found) {
        return fail(
            "r39c_epk_command_table: GetObjectType 表项未指向 EPK 包装");
    }
    if (!runtime.ok() || !runtime_file.has_value()) {
        return fail("r39c_epk_command_table: EPK 运行期桩读取失败");
    }
    // 运行期桩 OBJ 的 COFF 布局含链接器生成节，测试解析器只做名字级
    // 断言：符号表字符串必须同时含包装名与静态回退名。
    const std::string runtime_text(runtime_file->begin(),
                                   runtime_file->end());
    if (runtime_text.find("_ecxx_epk_get_object_type") ==
            std::string::npos ||
        runtime_text.find("_krnln_fnGetObjectType") == std::string::npos) {
        return fail(
            "r39c_epk_command_table: 运行期桩缺包装或静态回退符号");
    }
    return {};
}

// 658/659 挂接门控：普通 exe/--no-epk-dispatch 不引用桩符号；显式
// load-only（epk_runtime_enabled）与派发模式才挂接。
Status test_r39c_epk_load_hook_gate() {
    constexpr std::uint32_t kOwner = 0x095F2A01u;
    constexpr std::uint32_t kMain = 0x045F2A01u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    ast::Assembly assembly;
    assembly.name = builder.intern("R39EpkLoad");
    assembly.tag = kOwner;
    program.assemblies.push_back(assembly);
    ast::Method main;
    main.name = builder.intern("_启动子程序");
    main.tag = kMain;
    main.owner = kOwner;
    main.ret_type = 0x80000301u;
    main.body = w17_block(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Core, 658u,
                        {w25_text_literal(builder, "mod.epk")})});
    program.methods.push_back(main);
    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();

    codegen::MethodCodegenOptions off;
    auto normal = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), off);
    if (!normal.ok()) return normal.status();
    if (w25_has_fixup(normal.value(), "_ecxx_epk_after_load")) {
        return fail("r39c_epk_load_hook_gate: 普通路径误挂 658 桩");
    }
    codegen::MethodCodegenOptions lite;
    lite.epk_runtime_enabled = true;
    auto load_only = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), lite);
    if (!load_only.ok()) return load_only.status();
    if (!w25_has_fixup(load_only.value(), "_ecxx_epk_after_load")) {
        return fail("r39c_epk_load_hook_gate: load-only 未挂 658 桩");
    }
    return {};
}

// need_value=false：语句位置只求值并释放 owned 临时块，不产生副本。
Status test_n5b_clone_const_discard_release() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.methods.push_back(c95_all_callee(
        builder, kC95Callee, w25_text_literal(builder, "X")));
    program.methods.push_back(c95_main(
        builder,
        {w50e_call_stmt(builder, ast::RefKind::Core, 662u,
                        {w50_user_call(builder, kC95Callee, 0, {})})}));
    codegen::MethodCodegenOptions options;
    options.module_mode = true;
    auto main = c95_generate(program, 1, options);
    if (!main.ok()) return main.status();
    const auto& code = main.value();
    if (!w25_has_fixup(code, "_krnl_MFree")) {
        return fail("n5b_clone_const_discard_release: owned 临时块未释放");
    }
    if (w25_has_fixup(code, "_krnl_MMalloc")) {
        return fail("n5b_clone_const_discard_release: 语句位置不应深拷贝");
    }
    if (n5b_has_clone_symbol(code)) {
        return fail("n5b_clone_const_discard_release: 不应调用 CloneConstData");
    }
    return {};
}

// B141：0x500 符号名变量（Ref::symbol_named，声明表无 TAG）作为库成员
// 命令接收者。ECL 对“容器字节码与源码不一致”的旧引用按外部占位符号放行
// （上海/舟山大样本 全局_数据库连接.执行SQL）；ecxx 用成员命令类型表唯一
// 反查接收者类型码，并按零初始化占位对象编组 {lo=0, hi=0, dt}。
// 负例：没有 0x500 名字（symbol_named=0）的真实未知接收者仍须硬错误。
Status test_b141_symbol_named_zero_receiver() {
    if (sizeof(void*) != 4) return {};
    if (auto loaded = libmeta::load_library("eDB"); !loaded.ok()) return {};

    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kReceiverTag = 0x05028170u;
    constexpr std::uint32_t kMethodTag = 0x04B14101u;

    const auto build = [&](ast::Program& program, bool symbol_named) {
        ast::AstBuilder builder(program.arena);
        program.libraries.push_back(builder.intern("krnln"));
        program.libraries.push_back(builder.intern("eDB"));

        ast::Ref receiver_ref;
        receiver_ref.kind = ast::RefKind::Variable;
        receiver_ref.tag = kReceiverTag;
        receiver_ref.name = builder.intern("全局_数据库连接");
        receiver_ref.bound = 1;
        receiver_ref.symbol_named = symbol_named ? 1 : 0;
        ast::Expr receiver_expr;
        receiver_expr.kind = ast::ExprKind::RefExpr;
        receiver_expr.ref = builder.add_ref(receiver_ref);
        const ast::ExprId receiver = builder.add_expr(receiver_expr);

        ast::Expr sql;
        sql.kind = ast::ExprKind::Literal;
        sql.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Text);
        sql.text = builder.intern("SELECT 1");
        const ast::ExprId sql_id = builder.add_expr(sql);
        ast::Expr timeout;
        timeout.kind = ast::ExprKind::Literal;
        timeout.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Empty);
        const ast::ExprId timeout_id = builder.add_expr(timeout);

        ast::Ref call_ref;
        call_ref.kind = ast::RefKind::Lib;
        call_ref.tag = 4u;  // eDB 数据库连接.执行SQL
        call_ref.lib = 1;
        call_ref.name = builder.intern("执行SQL");
        call_ref.bound = 1;
        ast::Stmt call;
        call.kind = ast::StmtKind::CallStmt;
        call.ref = builder.add_ref(call_ref);
        call.expr_a = receiver;
        call.kids = builder.add_expr_children(
            std::vector<ast::ExprId>{sql_id, timeout_id});

        ast::Method method;
        method.name = builder.intern("占位接收者");
        method.tag = kMethodTag;
        method.ret_type = kInt;
        method.body = w17_block(
            builder, {builder.add_stmt(call),
                      w17_return(builder, w17_int_literal(builder, 1))});
        program.methods.push_back(method);
    };

    ast::Program positive;
    build(positive, true);
    auto positive_layout = codegen::build_program_data_layout(positive);
    if (!positive_layout.ok()) return positive_layout.status();
    codegen::MethodCodegenOptions options;
    auto generated = codegen::generate_method_ex(
        positive, positive.methods[0], positive_layout.value(), options);
    if (!generated.ok()) {
        return fail("b141_symbol_named_zero_receiver: 0x500 占位接收者被拒: " +
                    generated.status().message());
    }
    if (generated.value().code.empty()) {
        return fail("b141_symbol_named_zero_receiver: 未发射方法码");
    }

    ast::Program negative;
    build(negative, false);
    auto negative_layout = codegen::build_program_data_layout(negative);
    if (!negative_layout.ok()) return negative_layout.status();
    auto rejected = codegen::generate_method_ex(
        negative, negative.methods[0], negative_layout.value(), options);
    if (rejected.ok()) {
        return fail("b141_symbol_named_zero_receiver: 无 0x500 名字的未知"
                    "接收者不应放行");
    }
    if (rejected.status().message().find("接收者 TAG 无法识别") ==
        std::string::npos) {
        return fail("b141_symbol_named_zero_receiver: 负例诊断不明确: " +
                    rejected.status().message());
    }
    return {};
}

// B142：库形参声明为本库类型表下标（eDB `置连接` 的 `连接` 声明 type=1）
// 时，实参可能是窗口上的**组件引用**（裸 0x16 控件 TAG，如
// `数据库连接_登录`）。这类引用不在 AST 变量表里，expression_type_code
// 只查变量/数据/字段槽会返回“未知”；必须回退到窗口变量表的控件类型码
// （与实参发射 resolve_object_ref_expr 同源）再判同库同下标，不能把合法
// `记录集_登录.置连接 (数据库连接_登录)` 误报为类型不匹配。
// 负例：可解析的整数实参仍必须拒绝（保留 B134 语义）。
Status test_b142_control_ref_own_library_arg() {
    if (sizeof(void*) != 4) return {};
    if (auto loaded = libmeta::load_library("eDB"); !loaded.ok()) return {};

    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kMethodTag = 0x04B14201u;
    constexpr std::uint32_t kReceiverTag = 0x16010003u;  // 记录集_登录
    constexpr std::uint32_t kConnTag = 0x16010004u;      // 数据库连接_登录
    constexpr std::uint32_t kWindowTag = 0x52010001u;
    constexpr std::uint32_t kRecordsetType = 0x00020002u;
    constexpr std::uint32_t kConnectionType = 0x00020001u;

    const auto build = [&](ast::Program& program, bool int_arg) {
        ast::AstBuilder builder(program.arena);
        program.libraries.push_back(builder.intern("krnln"));
        program.libraries.push_back(builder.intern("eDB"));

        const auto make_ref_expr = [&](std::uint32_t tag) {
            ast::Ref ref;
            ref.kind = ast::RefKind::Variable;
            ref.tag = tag;
            ref.bound = 1;
            ast::Expr expr;
            expr.kind = ast::ExprKind::RefExpr;
            expr.ref = builder.add_ref(ref);
            return builder.add_expr(expr);
        };
        const ast::ExprId receiver = make_ref_expr(kReceiverTag);
        const ast::ExprId arg =
            int_arg ? w17_int_literal(builder, 7) : make_ref_expr(kConnTag);

        ast::Ref call_ref;
        call_ref.kind = ast::RefKind::Lib;
        call_ref.tag = 12u;  // eDB 记录集/数据库连接.置连接(连接)
        call_ref.lib = 1;
        call_ref.name = builder.intern("置连接");
        call_ref.bound = 1;
        ast::Stmt call;
        call.kind = ast::StmtKind::CallStmt;
        call.ref = builder.add_ref(call_ref);
        call.expr_a = receiver;
        call.kids = builder.add_expr_children(
            std::vector<ast::ExprId>{arg});

        ast::Method method;
        method.name = builder.intern("连接数据库");
        method.tag = kMethodTag;
        method.ret_type = kInt;
        method.body = w17_block(
            builder, {builder.add_stmt(call),
                      w17_return(builder, w17_int_literal(builder, 1))});
        program.methods.push_back(method);
    };

    std::vector<window::WindowVariableRef> refs;
    window::WindowVariableRef recordset;
    recordset.tag = kReceiverTag;
    recordset.object_tag = kReceiverTag;
    recordset.type_code = kRecordsetType;
    recordset.owner_object_tag = kWindowTag;
    recordset.name = "记录集_登录";
    refs.push_back(recordset);
    window::WindowVariableRef connection;
    connection.tag = kConnTag;
    connection.object_tag = kConnTag;
    connection.type_code = kConnectionType;
    connection.owner_object_tag = kWindowTag;
    connection.name = "数据库连接_登录";
    refs.push_back(connection);

    codegen::MethodCodegenOptions options;
    options.windows = &refs;

    ast::Program positive;
    build(positive, false);
    auto positive_layout = codegen::build_program_data_layout(positive);
    if (!positive_layout.ok()) return positive_layout.status();
    auto generated = codegen::generate_method_ex(
        positive, positive.methods[0], positive_layout.value(), options);
    if (!generated.ok()) {
        return fail("b142_control_ref_own_library_arg: 组件引用实参被拒: " +
                    generated.status().message());
    }
    if (generated.value().code.empty()) {
        return fail("b142_control_ref_own_library_arg: 未发射方法码");
    }

    ast::Program negative;
    build(negative, true);
    auto negative_layout = codegen::build_program_data_layout(negative);
    if (!negative_layout.ok()) return negative_layout.status();
    auto rejected = codegen::generate_method_ex(
        negative, negative.methods[0], negative_layout.value(), options);
    if (rejected.ok()) {
        return fail("b142_control_ref_own_library_arg: 整数实参未按类型"
                    "不匹配拒绝");
    }
    if (rejected.status().message().find("参数类型不匹配") ==
        std::string::npos) {
        return fail("b142_control_ref_own_library_arg: 拒绝诊断不是参数"
                    "类型不匹配: " + rejected.status().message());
    }
    return {};
}

// B143：0x500 符号名变量接收者的模块方法调用表达式。上海/舟山大样本
// `全局_Dic_自动确认.Exists(...)` / `委托单协议.取委托协议内容(...)` 的
// 接收者声明已从容器中删除，只剩 0x500 符号名。ECL 动态编译对该陈旧引用
// 按外部占位符号放行，且实测编译产物在该方法体内不发射模块调用机器码
// （见任务报告）；ecxx 改为：类型推断沿用同名方法返回类型，发射占位值
// （EAX=0），不伪造某个类实现的调用。
// 负例：接收者没有 0x500 符号名（symbol_named=0）的真实未知接收者仍须
// 硬错误，不得放宽。
Status test_b143_symbol_placeholder_module_call() {
    if (sizeof(void*) != 4) return {};

    constexpr std::uint32_t kBool = 0x80000002u;
    constexpr std::uint32_t kMethodTag = 0x04B14301u;
    constexpr std::uint32_t kCallTag = 0x0405F674u;   // 旧模块方法 TAG
    constexpr std::uint32_t kReceiverTag = 0x0505F68Fu;

    const auto build = [&](ast::Program& program, bool symbol_named) {
        ast::AstBuilder builder(program.arena);

        ast::Ref receiver_ref;
        receiver_ref.kind = ast::RefKind::Variable;
        receiver_ref.tag = kReceiverTag;
        receiver_ref.name = builder.intern("全局_Dic_自动确认");
        receiver_ref.bound = 1;
        receiver_ref.symbol_named = symbol_named ? 1 : 0;
        ast::Expr receiver_expr;
        receiver_expr.kind = ast::ExprKind::RefExpr;
        receiver_expr.ref = builder.add_ref(receiver_ref);
        const ast::ExprId receiver = builder.add_expr(receiver_expr);

        ast::Ref call_ref;
        call_ref.kind = ast::RefKind::Module;
        call_ref.tag = kCallTag;
        call_ref.lib = 0xFFFEu;
        call_ref.name = builder.intern("Exists");
        call_ref.bound = 1;
        call_ref.symbol_named = 1;
        ast::Expr call;
        call.kind = ast::ExprKind::CallExpr;
        call.ref = builder.add_ref(call_ref);
        call.expr_a = receiver;
        const ast::ExprId call_id = builder.add_expr(call);

        ast::Method method;
        method.name = builder.intern("占位接收者");
        method.tag = kMethodTag;
        method.attr = 0x8;  // 公开：不走 T9 私有旧 TAG 降级
        method.ret_type = kBool;
        method.body = w17_block(
            builder, {w17_return(builder, call_id)});
        program.methods.push_back(method);

        // 同名模块方法：类型推断据此得到 Bool（不参与本次发射）。
        ast::Method exists;
        exists.name = builder.intern("Exists");
        exists.tag = 0x04287861u;
        exists.ret_type = kBool;
        exists.body = w17_block(
            builder, {w17_return(builder, w17_int_literal(builder, 0))});
        program.methods.push_back(exists);
    };

    codegen::MethodCodegenOptions options;
    ast::Program positive;
    build(positive, true);
    auto positive_layout = codegen::build_program_data_layout(positive);
    if (!positive_layout.ok()) return positive_layout.status();
    auto generated = codegen::generate_method_ex(
        positive, positive.methods[0], positive_layout.value(), options);
    if (!generated.ok()) {
        return fail("b143_symbol_placeholder_module_call: 0x500 占位接收者"
                    "模块调用被拒: " + generated.status().message());
    }
    if (generated.value().code.empty()) {
        return fail("b143_symbol_placeholder_module_call: 未发射方法码");
    }

    ast::Program negative;
    build(negative, false);
    auto negative_layout = codegen::build_program_data_layout(negative);
    if (!negative_layout.ok()) return negative_layout.status();
    auto rejected = codegen::generate_method_ex(
        negative, negative.methods[0], negative_layout.value(), options);
    if (rejected.ok()) {
        return fail("b143_symbol_placeholder_module_call: 无 0x500 符号名的"
                    "未知接收者不应放行");
    }
    return {};
}

// B-array-from-struct-member：声明为标量的结构成员在运行期按数组块使用
// （真实样本 `参_返回申报要素数组 ＝ tmpInfo.goodModelLs`、
// `参_返回数据.表体 ＝ 局部表体数组`）。JIT 直接构造 AST，覆盖：
//   标量成员 ← 数组变量（emit_member_array_assign 宽松成员路径）；
//   数组变量 ← 标量成员（emit_array_variable_assign 宽松源路径）；
//   文本/整数两种元素；空动态数组。
// 返回 5720 = 5*1000 + 7*100 + 2*10 + 0。
Status test_b_array_from_struct_member_jit() {
    if (sizeof(void*) != 4) return {};
    constexpr std::uint32_t kStruct = 0x0A200011u;
    constexpr std::uint32_t kTextMember = 0x0B200011u;
    constexpr std::uint32_t kIntMember = 0x0B200012u;
    constexpr std::uint32_t kText = 0x80000004u;
    constexpr std::uint32_t kInt = 0x80000301u;
    constexpr std::uint32_t kC = 0x15200001u;
    constexpr std::uint32_t kT = 0x15200002u;
    constexpr std::uint32_t kT2 = 0x15200003u;
    constexpr std::uint32_t kN = 0x15200004u;
    constexpr std::uint32_t kN2 = 0x15200005u;
    constexpr std::uint32_t kE = 0x15200006u;
    constexpr std::uint32_t kCount = 0x15200007u;
    constexpr std::uint32_t kEmpty = 0x15200008u;
    constexpr std::uint32_t kAdd = 19;   // krnln 相加
    constexpr std::uint32_t kMul = 15;   // krnln 相乘
    constexpr std::uint32_t kCountOp = 56;  // 取数组成员数

    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    w20c1_add_type(program, builder, kStruct, "容器",
                   {{kTextMember, kText, "文本项"},
                    {kIntMember, kInt, "整数项"}});
    const std::uint32_t locals_begin =
        static_cast<std::uint32_t>(program.vars.size());
    const auto array_decl = [&](std::uint32_t tag, std::uint32_t type,
                                std::string_view name, std::uint32_t length) {
        ast::VarDecl decl = w17_var_decl(builder, tag, type, name);
        decl.dims = 1;
        const std::uint32_t lens[1] = {length};
        decl.dim_lens = builder.add_dim_lens(
            std::span<const std::uint32_t>(lens, 1));
        return decl;
    };
    program.vars.push_back(w17_var_decl(builder, kC, kStruct, "c"));
    program.vars.push_back(array_decl(kT, kText, "t", 2));
    program.vars.push_back(array_decl(kT2, kText, "t2", 2));
    program.vars.push_back(array_decl(kN, kInt, "n", 2));
    program.vars.push_back(array_decl(kN2, kInt, "n2", 2));
    // 维长 0 = 动态数组，初始为空块。
    program.vars.push_back(array_decl(kE, kText, "e", 0));
    program.vars.push_back(w17_var_decl(builder, kCount, kInt, "count2"));
    program.vars.push_back(w17_var_decl(builder, kEmpty, kInt, "empty"));

    const ast::ExprId t = w17_variable(builder, kT);
    const ast::ExprId t2 = w17_variable(builder, kT2);
    const ast::ExprId n = w17_variable(builder, kN);
    const ast::ExprId n2 = w17_variable(builder, kN2);
    const ast::ExprId e = w17_variable(builder, kE);
    const ast::ExprId c_text = w20c1_member(builder, kC, kTextMember, "文本项");
    const ast::ExprId c_int = w20c1_member(builder, kC, kIntMember, "整数项");
    const auto index1 = [&](ast::ExprId base) {
        return w22_index_const(builder, base, 1);
    };
    const auto index2 = [&](ast::ExprId base) {
        return w22_index_const(builder, base, 2);
    };
    const std::vector<ast::StmtId> body = {
        w17_assign(builder, index1(t), w25_text_literal(builder, "a")),
        w17_assign(builder, index2(t), w25_text_literal(builder, "b")),
        // 标量成员 ← 文本数组变量。
        w17_assign(builder, c_text, t),
        // 文本数组变量 ← 标量成员。
        w17_assign(builder, t2, c_text),
        w17_assign(builder, w17_variable(builder, kCount),
                   w17_core_call(builder, kCountOp, {t2})),
        // 标量成员 ← 空动态数组 → 槽清空（文本析构安全）。
        w17_assign(builder, c_text, e),
        w17_assign(builder, t2, c_text),
        w17_assign(builder, w17_variable(builder, kEmpty),
                   w17_core_call(builder, kCountOp, {t2})),
        w17_assign(builder, index1(n), w17_int_literal(builder, 5)),
        w17_assign(builder, index2(n), w17_int_literal(builder, 7)),
        // 标量成员 ← 整数数组变量；数组变量 ← 标量成员。
        w17_assign(builder, c_int, n),
        w17_assign(builder, n2, c_int),
    };
    const ast::ExprId v1 =
        w17_binary(builder, static_cast<std::uint16_t>(kMul),
                   index1(n2), w17_int_literal(builder, 1000));
    const ast::ExprId v2 =
        w17_binary(builder, static_cast<std::uint16_t>(kMul),
                   index2(n2), w17_int_literal(builder, 100));
    const ast::ExprId v3 =
        w17_binary(builder, static_cast<std::uint16_t>(kMul),
                   w17_variable(builder, kCount), w17_int_literal(builder, 10));
    const ast::ExprId sum1 =
        w17_binary(builder, static_cast<std::uint16_t>(kAdd), v1, v2);
    const ast::ExprId sum2 =
        w17_binary(builder, static_cast<std::uint16_t>(kAdd), sum1, v3);
    const ast::ExprId total = w17_binary(
        builder, static_cast<std::uint16_t>(kAdd), sum2,
        w17_variable(builder, kEmpty));

    std::vector<ast::StmtId> all = body;
    all.push_back(w17_return(builder, total));
    ast::Method method;
    method.name = builder.intern("数组结构成员");
    method.tag = 0x01200011u;
    method.ret_type = kInt;
    method.locals = ast::Range{
        locals_begin,
        static_cast<std::uint32_t>(program.vars.size()) - locals_begin};
    method.body = w17_block(builder, all);
    program.methods.push_back(method);

    int result = 0;
    if (auto status = w17_run_int(program, result); !status.ok()) {
        return status;
    }
    if (result != 5720) {
        return fail("b_array_from_struct_member_jit: 返回 " +
                    std::to_string(result) + " expected 5720");
    }
    return {};
}

}  // namespace detail
}  // namespace ecxx::cli
