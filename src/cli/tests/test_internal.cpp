// ecxx — test_internal.cpp 批 51：跨 TU 共享 helper 定义
#include "cli/tests/test_internal.h"

namespace ecxx::cli {
namespace detail {

Status count_u64(std::size_t& count, std::uint64_t actual,
                 std::uint64_t expected, std::string_view what) {
    Status status = expect_u64(actual, expected, what);
    if (status.ok()) ++count;
    return status;
}

Status count_bytes(std::size_t& count, std::span<const std::uint8_t> actual,
                   std::span<const std::uint8_t> expected,
                   std::string_view what) {
    Status status = expect_bytes_equal(actual, expected, what);
    if (status.ok()) ++count;
    return status;
}

bool read_u16_at(std::span<const std::uint8_t> bytes, std::size_t offset,
                 std::uint16_t& value) {
    if (offset + 2 > bytes.size()) return false;
    value = static_cast<std::uint16_t>(
        bytes[offset] | (static_cast<std::uint16_t>(bytes[offset + 1]) << 8));
    return true;
}

bool read_u32_at(std::span<const std::uint8_t> bytes, std::size_t offset,
                 std::uint32_t& value) {
    if (offset + 4 > bytes.size()) return false;
    value = static_cast<std::uint32_t>(bytes[offset]) |
            (static_cast<std::uint32_t>(bytes[offset + 1]) << 8) |
            (static_cast<std::uint32_t>(bytes[offset + 2]) << 16) |
            (static_cast<std::uint32_t>(bytes[offset + 3]) << 24);
    return true;
}

common::Result<ParsedCoff> parse_coff_object(
    std::span<const std::uint8_t> bytes) {
    if (bytes.size() < 20) {
        return common::Status::failure("COFF: file shorter than 20B header");
    }
    ParsedCoff parsed;
    read_u16_at(bytes, 0, parsed.machine);
    read_u16_at(bytes, 2, parsed.section_count);
    read_u32_at(bytes, 4, parsed.timestamp);
    read_u32_at(bytes, 8, parsed.symbol_table_pointer);
    read_u32_at(bytes, 12, parsed.symbol_count);
    read_u16_at(bytes, 16, parsed.optional_header_size);
    read_u16_at(bytes, 18, parsed.characteristics);

    const std::uint64_t section_table_end = 20ull + 40ull * parsed.section_count;
    if (section_table_end > bytes.size()) {
        return common::Status::failure("COFF: section table out of bounds");
    }
    const std::uint64_t string_table_offset =
        static_cast<std::uint64_t>(parsed.symbol_table_pointer) +
        18ull * parsed.symbol_count;
    if (string_table_offset + 4 > bytes.size()) {
        return common::Status::failure("COFF: symbol/string table out of bounds");
    }
    read_u32_at(bytes, static_cast<std::size_t>(string_table_offset),
                parsed.string_table_size);
    if (parsed.string_table_size < 4 ||
        string_table_offset + parsed.string_table_size > bytes.size()) {
        return common::Status::failure("COFF: string table size invalid");
    }
    const std::size_t string_table_end =
        static_cast<std::size_t>(string_table_offset) +
        parsed.string_table_size;

    auto long_name = [&](std::uint32_t offset) -> std::string {
        if (offset < 4) return {};
        const std::size_t begin =
            static_cast<std::size_t>(string_table_offset) + offset;
        if (begin >= string_table_end) return {};
        std::size_t end = begin;
        while (end < string_table_end && bytes[end] != 0) ++end;
        if (end == string_table_end) return {};
        return std::string(reinterpret_cast<const char*>(bytes.data() + begin),
                           end - begin);
    };

    parsed.sections.reserve(parsed.section_count);
    for (std::uint16_t i = 0; i < parsed.section_count; ++i) {
        const std::size_t base = 20 + static_cast<std::size_t>(i) * 40;
        std::uint8_t raw_name[8] = {};
        std::memcpy(raw_name, bytes.data() + base, 8);
        std::string name;
        if (raw_name[0] == '/') {
            std::uint32_t offset = 0;
            bool has_digit = false;
            for (std::size_t k = 1; k < 8 && raw_name[k] != 0; ++k) {
                if (raw_name[k] < '0' || raw_name[k] > '9') break;
                offset = offset * 10 + (raw_name[k] - '0');
                has_digit = true;
            }
            if (has_digit) name = long_name(offset);
        } else if (raw_name[0] == 0 && (raw_name[4] | raw_name[5] |
                                        raw_name[6] | raw_name[7]) != 0) {
            std::uint32_t offset = 0;
            read_u32_at(bytes, base + 4, offset);
            name = long_name(offset);
        } else {
            std::size_t length = 0;
            while (length < 8 && raw_name[length] != 0) ++length;
            name.assign(reinterpret_cast<const char*>(raw_name), length);
        }

        ParsedCoffSection section;
        section.name = std::move(name);
        std::uint32_t size = 0;
        std::uint32_t raw_pointer = 0;
        std::uint32_t reloc_pointer = 0;
        std::uint16_t reloc_count = 0;
        read_u32_at(bytes, base + 16, size);
        read_u32_at(bytes, base + 20, raw_pointer);
        read_u32_at(bytes, base + 24, reloc_pointer);
        read_u16_at(bytes, base + 32, reloc_count);
        read_u32_at(bytes, base + 36, section.characteristics);
        if (size != 0) {
            if (static_cast<std::uint64_t>(raw_pointer) + size > bytes.size()) {
                return common::Status::failure(
                    "COFF: section raw data out of bounds");
            }
            section.data.assign(bytes.begin() + raw_pointer,
                                bytes.begin() + raw_pointer + size);
        }
        if (reloc_count != 0) {
            if (static_cast<std::uint64_t>(reloc_pointer) +
                    10ull * reloc_count >
                bytes.size()) {
                return common::Status::failure(
                    "COFF: relocation table out of bounds");
            }
            section.relocations.reserve(reloc_count);
            for (std::uint16_t r = 0; r < reloc_count; ++r) {
                const std::size_t offset =
                    reloc_pointer + static_cast<std::size_t>(r) * 10;
                ParsedCoffRelocation relocation;
                read_u32_at(bytes, offset, relocation.offset);
                read_u32_at(bytes, offset + 4, relocation.symbol_index);
                read_u16_at(bytes, offset + 8, relocation.type);
                section.relocations.push_back(relocation);
            }
        }
        parsed.sections.push_back(std::move(section));
    }

    if (parsed.symbol_count != 0) {
        if (static_cast<std::uint64_t>(parsed.symbol_table_pointer) +
                18ull * parsed.symbol_count >
            bytes.size()) {
            return common::Status::failure("COFF: symbol table out of bounds");
        }
        parsed.symbols.resize(parsed.symbol_count);
        std::size_t index = 0;
        while (index < parsed.symbol_count) {
            const std::size_t base =
                parsed.symbol_table_pointer + index * 18;
            std::uint8_t raw_name[8] = {};
            std::memcpy(raw_name, bytes.data() + base, 8);
            ParsedCoffSymbol symbol;
            if (raw_name[0] == 0 && (raw_name[4] | raw_name[5] | raw_name[6] |
                                     raw_name[7]) != 0) {
                std::uint32_t offset = 0;
                read_u32_at(bytes, base + 4, offset);
                symbol.name = long_name(offset);
            } else {
                std::size_t length = 0;
                while (length < 8 && raw_name[length] != 0) ++length;
                symbol.name.assign(reinterpret_cast<const char*>(raw_name),
                                   length);
            }
            read_u32_at(bytes, base + 8, symbol.value);
            std::uint16_t section_number = 0;
            read_u16_at(bytes, base + 12, section_number);
            symbol.section_number = static_cast<std::int16_t>(section_number);
            read_u16_at(bytes, base + 14, symbol.type);
            symbol.storage_class = bytes[base + 16];
            const std::uint8_t aux_count = bytes[base + 17];
            parsed.symbols[index] = std::move(symbol);
            index += 1 + aux_count;
            if (index > parsed.symbol_count) {
                return common::Status::failure("COFF: aux symbol overflow");
            }
        }
    }

    for (const ParsedCoffSection& section : parsed.sections) {
        for (const ParsedCoffRelocation& relocation : section.relocations) {
            if (relocation.symbol_index >= parsed.symbol_count) {
                return common::Status::failure(
                    "COFF: relocation symbol index out of range");
            }
        }
    }
    return parsed;
}

std::size_t coff_find_symbol(const ParsedCoff& coff, std::string_view name) {
    for (std::size_t i = 0; i < coff.symbols.size(); ++i) {
        if (coff.symbols[i].name == name) return i;
    }
    return static_cast<std::size_t>(-1);
}

std::string relocation_target_name(const ParsedCoff& coff,
                                   const ParsedCoffRelocation& relocation) {
    if (relocation.symbol_index >= coff.symbols.size()) return {};
    return coff.symbols[relocation.symbol_index].name;
}

W17Stats g_w17_stats;

std::uint64_t w17_double_bits(double value) {
    std::uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

ast::ExprId w17_int_literal(ast::AstBuilder& builder, std::int64_t value) {
    ast::Expr expr;
    expr.kind = ast::ExprKind::Literal;
    expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
    expr.value = static_cast<std::uint64_t>(value);
    return builder.add_expr(expr);
}

ast::ExprId w17_double_literal(ast::AstBuilder& builder, double value) {
    ast::Expr expr;
    expr.kind = ast::ExprKind::Literal;
    expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Double);
    expr.value = w17_double_bits(value);
    return builder.add_expr(expr);
}

ast::ExprId w17_variable(ast::AstBuilder& builder, std::uint32_t tag) {
    ast::Ref ref;
    ref.kind = ast::RefKind::Variable;
    ref.tag = tag;
    ref.name = builder.intern("v" + std::to_string(tag));
    ref.bound = 1;
    ast::Expr expr;
    expr.kind = ast::ExprKind::RefExpr;
    expr.ref = builder.add_ref(ref);
    return builder.add_expr(expr);
}

ast::ExprId w17_binary(ast::AstBuilder& builder, std::uint16_t op,
                       ast::ExprId left, ast::ExprId right) {
    ast::Expr expr;
    expr.kind = ast::ExprKind::Binary;
    expr.u16a = op;
    const ast::ExprId kids[] = {left, right};
    expr.kids = builder.add_expr_children(kids);
    return builder.add_expr(expr);
}

ast::ExprId w17_core_call(ast::AstBuilder& builder, std::uint32_t op,
                          const std::vector<ast::ExprId>& args) {
    ast::Ref ref;
    ref.kind = ast::RefKind::Core;
    ref.tag = op;
    ref.name = builder.intern("core#" + std::to_string(op));
    ref.bound = 1;
    ast::Expr expr;
    expr.kind = ast::ExprKind::CallExpr;
    expr.ref = builder.add_ref(ref);
    expr.kids = builder.add_expr_children(args);
    return builder.add_expr(expr);
}

ast::StmtId w17_assign(ast::AstBuilder& builder, ast::ExprId lhs,
                       ast::ExprId rhs) {
    ast::Stmt stmt;
    stmt.kind = ast::StmtKind::Assign;
    stmt.expr_a = lhs;
    stmt.expr_b = rhs;
    return builder.add_stmt(stmt);
}

ast::StmtId w17_return(ast::AstBuilder& builder, ast::ExprId value) {
    ast::Stmt stmt;
    stmt.kind = ast::StmtKind::Return;
    stmt.expr_a = value;
    return builder.add_stmt(stmt);
}

ast::StmtId w17_block(ast::AstBuilder& builder,
                      const std::vector<ast::StmtId>& statements) {
    ast::Stmt stmt;
    stmt.kind = ast::StmtKind::Block;
    stmt.kids = builder.add_stmt_children(statements);
    return builder.add_stmt(stmt);
}

ast::VarDecl w17_var_decl(ast::AstBuilder& builder, std::uint32_t tag,
                          std::uint32_t type, std::string_view name) {
    ast::VarDecl decl;
    decl.tag = tag;
    decl.type = type;
    decl.name = builder.intern(name);
    return decl;
}

#if defined(__i386__) && defined(_WIN32)
asm(
    ".text\n"
    ".globl _ecxx_jit_invoke0\n"
    "_ecxx_jit_invoke0:\n"
    "pushl %ebx\n"
    "pushl %esi\n"
    "pushl %edi\n"
    "call *16(%esp)\n"
    "popl %edi\n"
    "popl %esi\n"
    "popl %ebx\n"
    "ret\n"
    ".globl _ecxx_jit_invoke1\n"
    "_ecxx_jit_invoke1:\n"
    "pushl %ebx\n"
    "pushl %esi\n"
    "pushl %edi\n"
    "pushl 20(%esp)\n"
    "call *20(%esp)\n"
    "addl $4, %esp\n"
    "popl %edi\n"
    "popl %esi\n"
    "popl %ebx\n"
    "ret\n"
    ".globl _ecxx_jit_invoke_eax\n"
    "_ecxx_jit_invoke_eax:\n"
    "pushl %ebx\n"
    "pushl %esi\n"
    "pushl %edi\n"
    "movl 20(%esp), %eax\n"
    "call *16(%esp)\n"
    "popl %edi\n"
    "popl %esi\n"
    "popl %ebx\n"
    "ret\n"
    ".globl _ecxx_jit_invoke_d\n"
    "_ecxx_jit_invoke_d:\n"
    "pushl %ebx\n"
    "pushl %esi\n"
    "pushl %edi\n"
    "call *16(%esp)\n"
    "popl %edi\n"
    "popl %esi\n"
    "popl %ebx\n"
    "ret\n"
    ".globl _ecxx_jit_invoke_i64\n"
    "_ecxx_jit_invoke_i64:\n"
    "pushl %ebx\n"
    "pushl %esi\n"
    "pushl %edi\n"
    "call *16(%esp)\n"
    "popl %edi\n"
    "popl %esi\n"
    "popl %ebx\n"
    "ret\n"
    ".globl _ecxx_jit_invoke_ptri\n"
    "_ecxx_jit_invoke_ptri:\n"
    "pushl %ebx\n"
    "pushl %esi\n"
    "pushl %edi\n"
    "pushl 24(%esp)\n"
    "pushl 24(%esp)\n"
    "call *24(%esp)\n"
    "addl $8, %esp\n"
    "popl %edi\n"
    "popl %esi\n"
    "popl %ebx\n"
    "ret\n"
    ".globl _ecxx_jit_invoke_ll3\n"
    "_ecxx_jit_invoke_ll3:\n"
    "pushl %ebx\n"
    "pushl %esi\n"
    "pushl %edi\n"
    "pushl 40(%esp)\n"
    "pushl 40(%esp)\n"
    "pushl 40(%esp)\n"
    "pushl 40(%esp)\n"
    "pushl 40(%esp)\n"
    "pushl 40(%esp)\n"
    "call *40(%esp)\n"
    "addl $24, %esp\n"
    "popl %edi\n"
    "popl %esi\n"
    "popl %ebx\n"
    "ret\n"
    ".globl _ecxx_jit_invoke_i64_ll3\n"
    "_ecxx_jit_invoke_i64_ll3:\n"
    "pushl %ebx\n"
    "pushl %esi\n"
    "pushl %edi\n"
    "pushl 40(%esp)\n"
    "pushl 40(%esp)\n"
    "pushl 40(%esp)\n"
    "pushl 40(%esp)\n"
    "pushl 40(%esp)\n"
    "pushl 40(%esp)\n"
    "call *40(%esp)\n"
    "addl $24, %esp\n"
    "popl %edi\n"
    "popl %esi\n"
    "popl %ebx\n"
    "ret\n"
    ".globl _ecxx_jit_invoke3i\n"
    "_ecxx_jit_invoke3i:\n"
    "pushl %ebx\n"
    "pushl %esi\n"
    "pushl %edi\n"
    "pushl 28(%esp)\n"
    "pushl 28(%esp)\n"
    "pushl 28(%esp)\n"
    "call *28(%esp)\n"
    "popl %edi\n"
    "popl %esi\n"
    "popl %ebx\n"
    "ret\n"
    ".globl _ecxx_jit_invoke_closure\n"
    "_ecxx_jit_invoke_closure:\n"
    "pushl %ebp\n"
    "movl %esp, %ebp\n"
    "pushl %ebx\n"
    "pushl %esi\n"
    "pushl %edi\n"
    "movl 16(%ebp), %esi\n"   /* out[3] */
    "movl 12(%ebp), %eax\n"   /* EAX = env */
    "call *8(%ebp)\n"         /* code(env) */
    "movl %eax, 0(%esi)\n"    /* lo */
    "movl %edx, 4(%esi)\n"    /* hi */
    "movl %ecx, 8(%esi)\n"    /* dt */
    "popl %edi\n"
    "popl %esi\n"
    "popl %ebx\n"
    "popl %ebp\n"
    "ret\n");
#else
// 非 i386 构建（工具场景）：生成码只在 32 位 JIT 下执行，直接调用即可。
extern "C" int ecxx_jit_invoke0(void* fn) {
    return reinterpret_cast<int (*)()>(fn)();
}
extern "C" int ecxx_jit_invoke1(void* fn, int value) {
    return reinterpret_cast<int (*)(int)>(fn)(value);
}
extern "C" void* ecxx_jit_invoke_eax(void* fn, void* argument) {
    return reinterpret_cast<void* (*)(void*)>(fn)(argument);
}
extern "C" double ecxx_jit_invoke_d(void* fn) {
    return reinterpret_cast<double (*)()>(fn)();
}
extern "C" std::int64_t ecxx_jit_invoke_i64(void* fn) {
    return reinterpret_cast<std::int64_t (*)()>(fn)();
}
extern "C" int ecxx_jit_invoke_ptri(void* fn, const void* ptr, int value) {
    return reinterpret_cast<int (*)(const void*, int)>(fn)(ptr, value);
}
extern "C" int ecxx_jit_invoke_ll3(void* fn, long long a, long long b,
                                   long long c) {
    return reinterpret_cast<int (*)(long long, long long, long long)>(fn)(a, b,
                                                                          c);
}
extern "C" std::int64_t ecxx_jit_invoke_i64_ll3(void* fn, long long a,
                                                 long long b, long long c) {
    return reinterpret_cast<std::int64_t (*)(long long, long long, long long)>(
        fn)(a, b, c);
}
extern "C" void ecxx_jit_invoke_closure(void* fn, void* env,
                                        std::uint32_t out[3]) {
    out[0] = reinterpret_cast<std::uint32_t (*)(void*)>(fn)(env);
    out[1] = 0;
    out[2] = 0;
}
extern "C" int ecxx_jit_invoke3i(void* fn, int a, int b, int c) {
    return reinterpret_cast<int (*)(int, int, int)>(fn)(a, b, c);
}
#endif

const codegen::DataVariable* w17_find_symbol(
    const codegen::ProgramDataLayout& layout, std::string_view symbol) {
    for (const codegen::DataVariable& variable : layout.variables) {
        if (variable.symbol == symbol) return &variable;
    }
    return nullptr;
}

std::int32_t g_w17_free_count = 0;

void* g_w17_last_free_pointer = nullptr;

std::int32_t g_w17_malloc_count = 0;

extern "C" void* ecxx_jit_malloc(std::uint32_t size) {
    ++g_w17_malloc_count;
    return std::malloc(size == 0 ? 1u : size);
}

namespace {
// C98-1：用例登记的外部块（HeapAlloc）。被 JIT 释放替身命中时只记录，
// 不真正 free（见 test_internal.h）。
std::vector<void*> g_w17_protected_external;

bool w17_is_protected_external(void* pointer) {
    for (void* item : g_w17_protected_external) {
        if (item == pointer) return true;
    }
    return false;
}
}  // namespace

void* g_w17_freed_external_pointer = nullptr;

void w17_jit_protect_external(void* pointer) {
    g_w17_protected_external.push_back(pointer);
}

void w17_jit_clear_external() {
    g_w17_protected_external.clear();
    g_w17_freed_external_pointer = nullptr;
}

std::int32_t g_w17_constant_free_hits = 0;

namespace {
struct W17ConstantZone {
    std::uintptr_t begin = 0;
    std::uintptr_t end = 0;
};

std::vector<W17ConstantZone> g_w17_constant_zones;
}  // namespace

void w17_jit_add_constant_zone(void* begin, std::size_t size) {
    if (begin == nullptr || size == 0) return;
    const std::uintptr_t start =
        reinterpret_cast<std::uintptr_t>(begin);
    g_w17_constant_zones.push_back({start, start + size});
}

void w17_jit_clear_constant_zones() {
    g_w17_constant_zones.clear();
}

namespace {
bool w17_is_constant_zone(const void* pointer) {
    const std::uintptr_t address =
        reinterpret_cast<std::uintptr_t>(pointer);
    for (const W17ConstantZone& zone : g_w17_constant_zones) {
        if (address >= zone.begin && address < zone.end) return true;
    }
    return false;
}
}  // namespace

extern "C" void ecxx_jit_free(void* pointer) {
    if (w17_is_constant_zone(pointer)) {
        ++g_w17_constant_free_hits;
        return;
    }
    if (w17_is_protected_external(pointer)) {
        g_w17_freed_external_pointer = pointer;
        return;
    }
    ++g_w17_free_count;
    g_w17_last_free_pointer = pointer;
    std::free(pointer);
}

extern "C" std::uint32_t ecxx_jit_other_help(std::uint32_t, void*,
                                             std::uint32_t) {
    return 0;
}

extern "C" void* ecxx_jit_realloc(void* old_block, std::uint32_t size) {
    return std::realloc(old_block, size == 0 ? 1u : size);
}

std::int32_t g_w17_fn_str_count = 0;

extern "C" std::int32_t ecxx_jit_fn_str(void* ret, std::int32_t,
                                        void* /*args*/) {
    ++g_w17_fn_str_count;
    if (ret != nullptr) std::memset(ret, 0, 12);
    char* text = static_cast<char*>(ecxx_jit_malloc(3));
    if (text == nullptr) return 1;
    text[0] = '4';
    text[1] = '2';
    text[2] = '\0';
    auto* out = static_cast<EcxxJitMdata*>(ret);
    out->lo = reinterpret_cast<std::uintptr_t>(text);
    out->dt = 0x80000401u;  // 文本
    return 0;
}

extern "C" std::int32_t ecxx_jit_variant_copy(void* ret, std::int32_t argc,
                                              void* args) {
    if (ret != nullptr) std::memset(ret, 0, 12);
    if (argc < 2 || args == nullptr) return 0;
    const EcxxJitMdata* items = static_cast<const EcxxJitMdata*>(args);
    if (items[0].lo != 0 && items[1].lo != 0) {
        std::memcpy(reinterpret_cast<void*>(items[0].lo),
                    reinterpret_cast<const void*>(items[1].lo), 16);
    }
    return 0;
}

std::int32_t g_w17_variant_clear_count = 0;

std::int32_t g_w17_get_property_count = 0;

extern "C" std::int32_t ecxx_jit_variant_clear(void* ret, std::int32_t argc,
                                               void* args) {
    ++g_w17_variant_clear_count;
    if (ret != nullptr) std::memset(ret, 0, 12);
    if (argc < 1 || args == nullptr) return 0;
    const EcxxJitMdata* items = static_cast<const EcxxJitMdata*>(args);
    if (items[0].lo != 0) {
        std::memset(reinterpret_cast<void*>(items[0].lo), 0, 16);
    }
    return 0;
}

extern "C" std::int32_t ecxx_jit_idiv(void* ret, std::int32_t argc,
                                      void* args) {
    if (ret != nullptr) std::memset(ret, 0, 12);
    if (argc < 2 || args == nullptr) return 0;
    const EcxxJitMdata* items = static_cast<const EcxxJitMdata*>(args);
    double dividend = 0.0;
    double divisor = 0.0;
    std::memcpy(&dividend, &items[0].lo, sizeof(double));
    std::memcpy(&divisor, &items[1].lo, sizeof(double));
    const double quotient = std::trunc(dividend / divisor);
    if (ret != nullptr) std::memcpy(ret, &quotient, sizeof(quotient));
    return 0;
}

extern "C" std::int32_t ecxx_jit_mod(void* ret, std::int32_t argc,
                                     void* args) {
    if (ret != nullptr) std::memset(ret, 0, 12);
    if (argc < 2 || args == nullptr) return 0;
    const EcxxJitMdata* items = static_cast<const EcxxJitMdata*>(args);
    double dividend = 0.0;
    double divisor = 0.0;
    std::memcpy(&dividend, &items[0].lo, sizeof(double));
    std::memcpy(&divisor, &items[1].lo, sizeof(double));
    const double remainder = std::fmod(dividend, divisor);
    if (ret != nullptr) std::memcpy(ret, &remainder, sizeof(remainder));
    return 0;
}

extern "C" std::int32_t ecxx_jit_obj_get_property(void* ret,
                                                  std::int32_t argc,
                                                  void* args) {
    (void)argc;
    (void)args;
    ++g_w17_get_property_count;
    if (ret != nullptr) std::memset(ret, 0, 12);
    auto* block = static_cast<std::uint32_t*>(ecxx_jit_malloc(16));
    if (block == nullptr) return 1;
    std::memset(block, 0, 16);
    block[0] = 3;  // VT_I4
    if (ret != nullptr) {
        static_cast<EcxxJitMdata*>(ret)->lo =
            reinterpret_cast<std::uintptr_t>(block);
    }
    return 0;
}

std::int32_t g_w22_array_error_code = 0;

extern "C" void ecxx_jit_report_error(std::int32_t code, std::int32_t,
                                      std::int32_t) {
    g_w22_array_error_code = code;
}

extern "C" void ecxx_jit_exit_process(std::int32_t) {
    g_w22_array_error_code = -1;
    std::abort();
}

std::size_t g_r21_dll_calls = 0;

std::int32_t g_r21_dll_result = 0;

extern "C" std::int32_t __stdcall ecxx_jit_call_dll_cmd(const void* arg0) {
    g_r21_dll_arg = arg0;
    ++g_r21_dll_calls;
    return g_r21_dll_result;
}

B3ReceiveRecord g_b3_receive[2];

std::int32_t g_b3_receive_count = 0;

extern "C" std::int32_t ecxx_jit_b3_receive(void* ret, std::int32_t argc,
                                            void* args) {
    if (ret != nullptr) std::memset(ret, 0, 12);
    if (argc < 2 || args == nullptr) return 0;
    const EcxxJitMdata* items = static_cast<const EcxxJitMdata*>(args);
    const std::int32_t index = g_b3_receive_count < 2 ? g_b3_receive_count : 1;
    g_b3_receive[index] = B3ReceiveRecord{items[1].lo, items[1].hi,
                                         items[1].dt};
    if (g_b3_receive_count == 0 && items[1].lo != 0) {
        *reinterpret_cast<std::uint32_t*>(
            static_cast<std::uintptr_t>(items[1].lo)) = 0x5A5A;
    }
    ++g_b3_receive_count;
    return 0;
}

extern "C" std::int32_t ecxx_jit_b3_window_target() { return 0x4321; }

// B98：模块 receiver 丢弃 —— 2 参平坦调用替身（cdecl）。
extern "C" std::int32_t ecxx_jit_b98_flat_sum(std::int32_t a,
                                              std::int32_t b) {
    return a + b;
}

// 批 101：普通 ALL 可空形参 present 实参的帧探针（6 个参数，4B/8B value
// + 4B flag）。按 cdecl 帧 dword 校验自然宽度与高低 dword 顺序。
extern "C" std::int32_t ecxx_jit_b100_all_opt_probe(
    std::int32_t d0, std::int32_t d1, std::int32_t d2, std::int32_t d3,
    std::int32_t d4, std::int32_t d5, std::int32_t d6, std::int32_t d7,
    std::int32_t d8, std::int32_t d9, std::int32_t d10, std::int32_t d11,
    std::int32_t d12, std::int32_t d13) {
    std::uint32_t mask = 0;
    // p1 整数 0x11223344
    if (static_cast<std::uint32_t>(d0) == 0x11223344u &&
        static_cast<std::uint32_t>(d1) == 1u) {
        mask |= 1u << 0;
    }
    // p2 文本：指针非 0 + flag=1
    if (d2 != 0 && static_cast<std::uint32_t>(d3) == 1u) mask |= 1u << 1;
    // p3 字节集：块指针非 0 + flag=1
    if (d4 != 0 && static_cast<std::uint32_t>(d5) == 1u) mask |= 1u << 2;
    // p4 小数 1.5 = 0x3FC00000
    if (static_cast<std::uint32_t>(d6) == 0x3FC00000u &&
        static_cast<std::uint32_t>(d7) == 1u) {
        mask |= 1u << 3;
    }
    // p5 长整数 0x0000000112345678：低 dword、高 dword、flag
    if (static_cast<std::uint32_t>(d8) == 0x12345678u &&
        static_cast<std::uint32_t>(d9) == 0x00000001u &&
        static_cast<std::uint32_t>(d10) == 1u) {
        mask |= 1u << 4;
    }
    // p6 双精度 2.5 = 0x4004000000000000：低/高/flag
    if (static_cast<std::uint32_t>(d11) == 0u &&
        static_cast<std::uint32_t>(d12) == 0x40040000u &&
        static_cast<std::uint32_t>(d13) == 1u) {
        mask |= 1u << 5;
    }
    return static_cast<std::int32_t>(mask);
}

// 批 101：普通 ALL **不可空**形参 present 实参（无 flag）：4B/8B value。
extern "C" std::int32_t ecxx_jit_b100_all_req_probe(
    std::int32_t d0, std::int32_t d1, std::int32_t d2, std::int32_t d3,
    std::int32_t d4, std::int32_t d5, std::int32_t d6, std::int32_t d7) {
    std::uint32_t mask = 0;
    if (static_cast<std::uint32_t>(d0) == 0x11223344u) mask |= 1u << 0;
    if (d1 != 0) mask |= 1u << 1;                 // 文本指针
    if (d2 != 0) mask |= 1u << 2;                 // 字节集块指针
    if (static_cast<std::uint32_t>(d3) == 0x3FC00000u) mask |= 1u << 3;
    if (static_cast<std::uint32_t>(d4) == 0x12345678u &&
        static_cast<std::uint32_t>(d5) == 0x00000001u) {
        mask |= 1u << 4;
    }
    if (static_cast<std::uint32_t>(d6) == 0u &&
        static_cast<std::uint32_t>(d7) == 0x40040000u) {
        mask |= 1u << 5;
    }
    return static_cast<std::int32_t>(mask);
}

std::uint64_t (*g_ecxx_jit_component_target)() = nullptr;

extern "C" std::uint64_t ecxx_jit_component_return() {
    return g_ecxx_jit_component_target != nullptr
               ? g_ecxx_jit_component_target()
               : 0;
}

extern "C" std::uint64_t ecxx_jit_component_const() {
    return (static_cast<std::uint64_t>(kJitComponentUnit) << 32) |
           kJitComponentObj;
}

std::uint32_t g_ecxx_jit_component_obj = 0;

std::uint32_t g_ecxx_jit_component_unit = 0;

std::int32_t g_ecxx_jit_component_args = 0;

extern "C" std::int32_t ecxx_jit_component_record(std::uint32_t obj,
                                                  std::uint32_t unit) {
    g_ecxx_jit_component_obj = obj;
    g_ecxx_jit_component_unit = unit;
    ++g_ecxx_jit_component_args;
    return 0;
}

std::uint32_t g_ecxx_jit_component_ref_addr = 0;

std::uint32_t g_ecxx_jit_component_ref_lo = 0xFFFFFFFFu;

std::uint32_t g_ecxx_jit_component_ref_hi = 0xFFFFFFFFu;

extern "C" std::uint64_t ecxx_jit_component_ref_echo(std::uint32_t address) {
    const auto* slot = reinterpret_cast<const std::uint32_t*>(
        static_cast<std::uintptr_t>(address));
    g_ecxx_jit_component_ref_addr = address;
    g_ecxx_jit_component_ref_lo = slot[0];
    g_ecxx_jit_component_ref_hi = slot[1];
    return (static_cast<std::uint64_t>(slot[1]) << 32) | slot[0];
}

std::int32_t g_ecxx_jit_b101e_flag = -1;

std::uint32_t g_ecxx_jit_b101e_ptr = 0;

std::int32_t g_ecxx_jit_b101e_lo = 0;

// 批 101e：`参考 通用型 可空` 的 ECL 调用帧 = 4B 存在标志 + 4B 地址。
// cdecl 替身按 (p, flag) 接收；返回 present 位（1）+ 地址非空位（2）。
extern "C" std::int32_t ecxx_jit_b101e_refall_opt_probe(void* p,
                                                       std::int32_t flag) {
    g_ecxx_jit_b101e_flag = flag;
    g_ecxx_jit_b101e_ptr =
        static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(p));
    g_ecxx_jit_b101e_lo =
        p != nullptr ? *static_cast<std::int32_t*>(p) : -1;
    return (flag != 0 ? 1 : 0) + (p != nullptr ? 2 : 0);
}

std::int32_t g_ecxx_jit_get_connection_argc = -1;

extern "C" std::int32_t ecxx_jit_edb_get_connection(void* ret,
                                                    std::int32_t argc,
                                                    void* args) {
    g_ecxx_jit_get_connection_argc = argc;
    (void)args;
    if (ret != nullptr) {
        auto* mdata = static_cast<std::uint32_t*>(ret);
        mdata[0] = kJitComponentObj;   // pRet.lo = obj
        mdata[1] = kJitComponentUnit;  // pRet.hi = unit
        mdata[2] = 0;                  // pRet.dt 保持 0
    }
    return 0;
}

EcxxJitMdata g_ecxx_jit_lib_mdata[2];

std::int32_t g_ecxx_jit_lib_argc = -1;

extern "C" std::int32_t ecxx_jit_edb_set_connection(void* ret,
                                                    std::int32_t argc,
                                                    void* args) {
    if (ret != nullptr) std::memset(ret, 0, 12);
    g_ecxx_jit_lib_argc = argc;
    if (args != nullptr) {
        const EcxxJitMdata* items = static_cast<const EcxxJitMdata*>(args);
        for (std::int32_t i = 0; i < argc && i < 2; ++i) {
            g_ecxx_jit_lib_mdata[i] = items[i];
        }
    }
    return 0;
}

std::int32_t g_edb_close_argc = -1;

EcxxJitMdata g_edb_close_mdata[2];

extern "C" std::int32_t ecxx_jit_edb_close_rs(void* ret, std::int32_t argc,
                                              void* args) {
    if (ret != nullptr) std::memset(ret, 0, 12);
    g_edb_close_argc = argc;
    if (args != nullptr) {
        const EcxxJitMdata* items = static_cast<const EcxxJitMdata*>(args);
        for (std::int32_t i = 0; i < argc && i < 2; ++i) {
            g_edb_close_mdata[i] = items[i];
        }
    }
    return 0;
}

std::int32_t g_w22_prop_read_obj = -1;

std::int32_t g_w22_prop_read_unit = -1;

std::int32_t g_w22_prop_read_index = -1;

std::int32_t g_w22_prop_read_flag = 0;

std::int32_t g_w22_prop_read_count = 0;

std::int32_t g_w22_prop_write_obj = -1;

std::int32_t g_w22_prop_write_unit = -1;

std::int32_t g_w22_prop_write_index = -1;

std::int32_t g_w22_prop_write_flag = 0;

std::int32_t g_w22_prop_write_lo = 0;

std::int32_t g_w22_prop_write_hi = 0;

std::int32_t g_w22_prop_write_count = 0;

extern "C" std::int32_t ecxx_jit_read_property(std::int32_t obj,
                                               std::int32_t unit,
                                               std::int32_t index,
                                               std::int32_t flag) {
    g_w22_prop_read_obj = obj;
    g_w22_prop_read_unit = unit;
    g_w22_prop_read_index = index;
    g_w22_prop_read_flag = flag;
    ++g_w22_prop_read_count;
    // 字体整体属性（propIdx 12）的子元素 6 = 字体名称：返回合法 GBK 串
    // 借用指针，供嵌套读的文本深拷贝路径在 JIT 中可执行。
    if (index == 12 && flag == 6) {
        static char kFontName[] = "\xcb\xce\xcc\xe5";  // GBK "宋体"
        return static_cast<std::int32_t>(
            reinterpret_cast<std::uintptr_t>(kFontName));
    }
    return 42;
}

extern "C" void ecxx_jit_write_property(std::int32_t obj, std::int32_t unit,
                                        std::int32_t index,
                                        std::int32_t flag,
                                        std::int32_t lo,
                                        std::int32_t hi) {
    g_w22_prop_write_obj = obj;
    g_w22_prop_write_unit = unit;
    g_w22_prop_write_index = index;
    g_w22_prop_write_flag = flag;
    g_w22_prop_write_lo = lo;
    g_w22_prop_write_hi = hi;
    ++g_w22_prop_write_count;
}

Status w17_prepare(codegen::GeneratedMethod& generated,
                   const codegen::ProgramDataLayout& layout,
                   W17JitMemory& memory) {
    if (sizeof(void*) != 4) {
        return fail("w17: JIT execution requires a 32-bit build");
    }
    if (generated.code.empty()) {
        return fail("w17: generated method is empty");
    }
    if (!layout.data.empty()) {
        memory.data = VirtualAlloc(nullptr, layout.data.size(),
                                   MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (memory.data == nullptr) {
            return fail("w17: VirtualAlloc(data) failed");
        }
        std::memcpy(memory.data, layout.data.data(), layout.data.size());
    }
    // 方法级文本/数组字面量常量：固定到 W17JitMemory 拥有的缓冲，
    // 供 fixup 解析（此前只有程序数据区的变量符号能解析）。
    std::vector<std::pair<std::string, std::uint32_t>> constant_addresses;
    const auto add_constant = [&](const std::string& symbol,
                                  const std::vector<std::uint8_t>& bytes) {
        memory.constants.push_back(bytes);
        constant_addresses.emplace_back(
            symbol, static_cast<std::uint32_t>(
                        reinterpret_cast<std::uintptr_t>(
                            memory.constants.back().data())));
    };
    memory.constants.reserve(generated.text_constants.size() +
                             generated.static_blocks.size());
    for (const codegen::TextConstant& constant :
         generated.text_constants) {
        add_constant(constant.symbol, constant.bytes);
    }
    for (const codegen::StaticBlock& block : generated.static_blocks) {
        add_constant(block.symbol, block.bytes);
    }
    const auto find_constant = [&](std::string_view symbol) {
        for (const auto& entry : constant_addresses) {
            if (entry.first == symbol) return entry.second;
        }
        return std::uint32_t{0};
    };
    for (const codegen::GlobalFixup& fixup : generated.fixups) {
        if (static_cast<std::size_t>(fixup.code_offset) + 4 >
            generated.code.size()) {
            return fail("w17: global fixup offset out of range");
        }
        if (fixup.type == 0x0014) {  // REL32：外部调用（JIT 只支持堆函数）
            continue;                // 代码段分配后再回填
        }
        // 清除/重定义数组后的空数组头（R17-6：12B = [nDims=1][dim0=0][元素0=0]）。
        // 优先使用方法自带的 static block：同一符号的尺寸/内容以发射端为准；
        // 只有未登记的旧符号才回退到共享常量。
        static std::uint8_t empty_array[12] = {1, 0, 0, 0, 0, 0,
                                               0, 0, 0, 0, 0, 0};
        const codegen::DataVariable* variable =
            w17_find_symbol(layout, fixup.symbol);
        std::uint32_t base = 0;
        const std::uint32_t constant = find_constant(fixup.symbol);
        if (variable != nullptr && memory.data != nullptr) {
            base = static_cast<std::uint32_t>(
                       reinterpret_cast<std::uintptr_t>(memory.data)) +
                   variable->offset;
        } else if (constant != 0) {
            base = constant;
        } else if (fixup.symbol.rfind("__ecxx_bin_empty_array_", 0) == 0) {
            base = static_cast<std::uint32_t>(
                reinterpret_cast<std::uintptr_t>(empty_array));
        } else {
            return fail("w17: global fixup symbol not found: " +
                        std::string(fixup.symbol));
        }
        // COFF DIR32 的加数就是指令里原有的 disp32（结构成员偏移）；
        // 链接器会在符号地址上再加它。JIT 这里必须同样保留。
        std::int32_t addend = 0;
        std::memcpy(&addend, generated.code.data() + fixup.code_offset,
                    sizeof(addend));
        const std::uint32_t address =
            base + static_cast<std::uint32_t>(addend);
        std::memcpy(generated.code.data() + fixup.code_offset, &address,
                    sizeof(address));
    }
    memory.code = VirtualAlloc(nullptr, generated.code.size(),
                               MEM_COMMIT | MEM_RESERVE,
                               PAGE_EXECUTE_READWRITE);
    if (memory.code == nullptr) {
        return fail("w17: VirtualAlloc(code) failed");
    }
    // REL32 外部调用：_krnl_MMalloc/_krnl_MFree 映射到测试进程的
    // malloc/free 替身；其余符号在 JIT 中不可解析。
    for (const codegen::GlobalFixup& fixup : generated.fixups) {
        if (fixup.type != 0x0014) continue;
        std::uintptr_t target = 0;
        if (fixup.symbol == "_krnl_MMalloc") {
            target = reinterpret_cast<std::uintptr_t>(&ecxx_jit_malloc);
        } else if (fixup.symbol == "_krnl_MFree") {
            target = reinterpret_cast<std::uintptr_t>(&ecxx_jit_free);
        } else if (fixup.symbol == "_krnl_MReadProperty") {
            target =
                reinterpret_cast<std::uintptr_t>(&ecxx_jit_read_property);
        } else if (fixup.symbol == "_krnl_MWriteProperty") {
            target =
                reinterpret_cast<std::uintptr_t>(&ecxx_jit_write_property);
        } else if (fixup.symbol == "_krnl_MOtherHelp") {
            target = reinterpret_cast<std::uintptr_t>(&ecxx_jit_other_help);
        } else if (fixup.symbol == "_krnl_MRealloc") {
            target = reinterpret_cast<std::uintptr_t>(&ecxx_jit_realloc);
        } else if (fixup.symbol == "_krnln_fnStr") {
            target = reinterpret_cast<std::uintptr_t>(&ecxx_jit_fn_str);
        } else if (fixup.symbol == "_krnln_fnVariantCopy") {
            target = reinterpret_cast<std::uintptr_t>(&ecxx_jit_variant_copy);
        } else if (fixup.symbol == "_krnln_fnVariantClear") {
            target = reinterpret_cast<std::uintptr_t>(&ecxx_jit_variant_clear);
        } else if (fixup.symbol == "_krnln_fnIDiv") {
            target = reinterpret_cast<std::uintptr_t>(&ecxx_jit_idiv);
        } else if (fixup.symbol == "_krnln_fnMod") {
            target = reinterpret_cast<std::uintptr_t>(&ecxx_jit_mod);
        } else if (fixup.symbol == "_krnln_fnObjGetProperty" ||
                   fixup.symbol == "_krnln_fnVariantGetVariant") {
            target =
                reinterpret_cast<std::uintptr_t>(&ecxx_jit_obj_get_property);
        } else if (fixup.symbol == "_krnl_MCallDllCmd") {
            target = reinterpret_cast<std::uintptr_t>(
                &ecxx_jit_call_dll_cmd);
        } else if (fixup.symbol == "_krnl_MReportError") {
            target = reinterpret_cast<std::uintptr_t>(&ecxx_jit_report_error);
        } else if (fixup.symbol == "_krnl_MExitProcess") {
            target = reinterpret_cast<std::uintptr_t>(&ecxx_jit_exit_process);
        } else if (fixup.symbol == "_krnln_fnRead") {
            target = reinterpret_cast<std::uintptr_t>(&ecxx_jit_b3_receive);
        } else if (fixup.symbol == "_ecxx_b3_window_target") {
            target =
                reinterpret_cast<std::uintptr_t>(&ecxx_jit_b3_window_target);
        } else if (fixup.symbol == "_ecxx_b98_flat_sum") {
            target =
                reinterpret_cast<std::uintptr_t>(&ecxx_jit_b98_flat_sum);
        } else if (fixup.symbol == "_ecxx_b100_all_opt_probe") {
            target = reinterpret_cast<std::uintptr_t>(
                &ecxx_jit_b100_all_opt_probe);
        } else if (fixup.symbol == "_ecxx_b100_all_req_probe") {
            target = reinterpret_cast<std::uintptr_t>(
                &ecxx_jit_b100_all_req_probe);
        } else if (fixup.symbol == "_ecxx_component_return") {
            target = reinterpret_cast<std::uintptr_t>(
                &ecxx_jit_component_return);
        } else if (fixup.symbol == "_ecxx_component_const") {
            target =
                reinterpret_cast<std::uintptr_t>(&ecxx_jit_component_const);
        } else if (fixup.symbol == "_ecxx_component_record") {
            target = reinterpret_cast<std::uintptr_t>(
                &ecxx_jit_component_record);
        } else if (fixup.symbol == "_ecxx_b101e_refall_opt_probe") {
            target = reinterpret_cast<std::uintptr_t>(
                &ecxx_jit_b101e_refall_opt_probe);
        } else if (fixup.symbol == "_ecxx_component_ref_echo") {
            target = reinterpret_cast<std::uintptr_t>(
                &ecxx_jit_component_ref_echo);
        } else if (fixup.symbol == "_edb_GetConnection") {
            target = reinterpret_cast<std::uintptr_t>(
                &ecxx_jit_edb_get_connection);
        } else if (fixup.symbol == "_edb_SetConnection") {
            target = reinterpret_cast<std::uintptr_t>(
                &ecxx_jit_edb_set_connection);
        } else if (fixup.symbol == "_edb_Close_RS") {
            target = reinterpret_cast<std::uintptr_t>(
                &ecxx_jit_edb_close_rs);
        } else {
            return fail("w17: JIT cannot resolve call symbol " +
                        std::string(fixup.symbol));
        }
        const std::uintptr_t field =
            reinterpret_cast<std::uintptr_t>(memory.code) +
            fixup.code_offset;
        const std::int32_t displacement =
            static_cast<std::int32_t>(target - (field + 4));
        std::memcpy(generated.code.data() + fixup.code_offset,
                    &displacement, sizeof(displacement));
    }
    std::memcpy(memory.code, generated.code.data(), generated.code.size());
    FlushInstructionCache(GetCurrentProcess(), memory.code,
                          generated.code.size());
    return {};
}

Status w17_generate(ast::Program& program, codegen::GeneratedMethod& generated,
                    codegen::ProgramDataLayout& layout) {
    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    layout = built.take();
    auto code = codegen::generate_method_ex(program, program.methods[0], layout);
    if (!code.ok()) return code.status();
    generated = code.take();
    ++g_w17_stats.methods;
    return {};
}

Status w17_run_int(ast::Program& program, int& result) {
    codegen::GeneratedMethod generated;
    codegen::ProgramDataLayout layout;
    if (auto status = w17_generate(program, generated, layout); !status.ok()) {
        return status;
    }
    W17JitMemory memory;
    if (auto status = w17_prepare(generated, layout, memory);
        !status.ok()) {
        return status;
    }
    result = ecxx_jit_invoke0(memory.code);
    return {};
}

Status w17_run_int_arg(ast::Program& program, int argument, int& result) {
    codegen::GeneratedMethod generated;
    codegen::ProgramDataLayout layout;
    if (auto status = w17_generate(program, generated, layout); !status.ok()) {
        return status;
    }
    W17JitMemory memory;
    if (auto status = w17_prepare(generated, layout, memory);
        !status.ok()) {
        return status;
    }
    result = ecxx_jit_invoke1(memory.code, argument);
    return {};
}

Status w17_run_long(ast::Program& program, std::int64_t& result) {
    codegen::GeneratedMethod generated;
    codegen::ProgramDataLayout layout;
    if (auto status = w17_generate(program, generated, layout); !status.ok()) {
        return status;
    }
    W17JitMemory memory;
    if (auto status = w17_prepare(generated, layout, memory);
        !status.ok()) {
        return status;
    }
    result = ecxx_jit_invoke_i64(memory.code);
    return {};
}

Status w22_run_int_with_globals(ast::Program& program, int& result) {
    auto built = codegen::build_program_data_layout(program);
    if (!built.ok()) return built.status();
    codegen::MethodCodegenOptions options;
    options.init_global_arrays = true;
    options.global_cleanup = true;
    auto code = codegen::generate_method_ex(
        program, program.methods[0], built.value(), options);
    if (!code.ok()) return code.status();
    W17JitMemory memory;
    if (auto status = w17_prepare(code.value(), built.value(), memory);
        !status.ok()) {
        return status;
    }
    result = ecxx_jit_invoke0(memory.code);
    return {};
}

ast::ExprId w22_member(ast::AstBuilder& builder, std::uint32_t base_tag,
                       std::uint32_t member_tag) {
    const ast::ExprId base = w17_variable(builder, base_tag);
    ast::Ref ref;
    ref.kind = ast::RefKind::Variable;
    ref.tag = member_tag;
    ref.name = 0;  // 让解析器按 TAG（1 基库内下标）反查元素/属性。
    ref.bound = 1;
    ast::Expr expr;
    expr.kind = ast::ExprKind::Member;
    expr.expr_a = base;
    expr.ref = builder.add_ref(ref);
    return builder.add_expr(expr);
}

std::uint32_t w20c1_add_type(ast::Program& program,
                             ast::AstBuilder& builder,
                             std::uint32_t type_tag, std::string_view name,
                             const std::vector<W20c1FieldSpec>& fields) {
    const std::uint32_t begin = static_cast<std::uint32_t>(program.vars.size());
    for (const W20c1FieldSpec& field : fields) {
        program.vars.push_back(
            w17_var_decl(builder, field.tag, field.type, field.name));
    }
    ast::TypeDecl decl;
    decl.tag = type_tag;
    decl.name = builder.intern(name);
    decl.members = ast::Range{
        begin, static_cast<std::uint32_t>(fields.size())};
    program.types.push_back(decl);
    return type_tag;
}

ast::ExprId w20c1_member(ast::AstBuilder& builder, std::uint32_t base_tag,
                         std::uint32_t member_tag, std::string_view name) {
    const ast::ExprId base = w17_variable(builder, base_tag);
    ast::Ref ref;
    ref.kind = ast::RefKind::Variable;
    ref.tag = member_tag;
    ref.name = builder.intern(name);
    ref.bound = 1;
    ast::Expr expr;
    expr.kind = ast::ExprKind::Member;
    expr.expr_a = base;
    expr.ref = builder.add_ref(ref);
    return builder.add_expr(expr);
}

ast::ExprId w22_member_of(ast::AstBuilder& builder, ast::ExprId base,
                          std::uint32_t member_tag) {
    ast::Ref ref;
    ref.kind = ast::RefKind::Variable;
    ref.tag = member_tag;
    ref.name = 0;
    ref.bound = 1;
    ast::Expr expr;
    expr.kind = ast::ExprKind::Member;
    expr.expr_a = base;
    expr.ref = builder.add_ref(ref);
    return builder.add_expr(expr);
}

ast::ExprId w22_index_const(ast::AstBuilder& builder, ast::ExprId base,
                            std::uint32_t index) {
    ast::Expr expr;
    expr.kind = ast::ExprKind::Index;
    expr.expr_a = base;
    expr.u8a = static_cast<std::uint8_t>(ast::IndexKind::Const);
    expr.u32a = index;
    return builder.add_expr(expr);
}

ast::ExprId w25_text_literal(ast::AstBuilder& builder,
                             std::string_view text) {
    ast::Expr expr;
    expr.kind = ast::ExprKind::Literal;
    expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Text);
    std::vector<std::uint8_t> bytes(text.begin(), text.end());
    bytes.push_back(0);
    expr.kids = builder.add_blob(bytes);
    expr.text = builder.intern(text);
    return builder.add_expr(expr);
}

ast::ExprId w25_member_expr(ast::AstBuilder& builder, ast::ExprId base,
                            std::uint32_t member_tag,
                            std::uint32_t receiver_type) {
    ast::Ref ref;
    ref.kind = ast::RefKind::Member;
    ref.tag = member_tag;
    ref.name = 0;
    ref.bound = 1;
    ast::Expr expr;
    expr.kind = ast::ExprKind::Member;
    expr.expr_a = base;
    expr.ref = builder.add_ref(ref);
    expr.u32a = receiver_type;
    return builder.add_expr(expr);
}

bool w25_has_u32(const codegen::GeneratedMethod& code, std::uint32_t value) {
    const std::uint8_t bytes[4] = {
        static_cast<std::uint8_t>(value & 0xFFu),
        static_cast<std::uint8_t>((value >> 8) & 0xFFu),
        static_cast<std::uint8_t>((value >> 16) & 0xFFu),
        static_cast<std::uint8_t>((value >> 24) & 0xFFu)};
    return std::search(code.code.begin(), code.code.end(), bytes,
                       bytes + 4) != code.code.end();
}

bool w25_has_fixup(const codegen::GeneratedMethod& code,
                   std::string_view symbol) {
    for (const codegen::GlobalFixup& fixup : code.fixups) {
        if (fixup.symbol == symbol) return true;
    }
    return false;
}

std::size_t w25_count_fixups(const codegen::GeneratedMethod& code,
                             std::string_view symbol) {
    std::size_t count = 0;
    for (const codegen::GlobalFixup& fixup : code.fixups) {
        if (fixup.symbol == symbol) ++count;
    }
    return count;
}

std::size_t w25_count_u32(const codegen::GeneratedMethod& code,
                          std::uint32_t value) {
    std::size_t count = 0;
    for (std::size_t i = 0; i + 4 <= code.code.size(); ++i) {
        std::uint32_t raw = 0;
        std::memcpy(&raw, code.code.data() + i, sizeof(raw));
        if (raw == value) ++count;
    }
    return count;
}

W25WindowFixture w25_window_fixture(ast::AstBuilder& builder,
                                    std::uint32_t asm_tag) {
    constexpr std::uint32_t kObjectTag = 0x52000001u;
    constexpr std::uint32_t kSelfTag = 0x06000001u;
    W25WindowFixture fixture;
    window::WindowVariableRef ref;
    ref.tag = kObjectTag;
    ref.object_tag = kObjectTag;
    ref.self_tag = kSelfTag;
    ref.name = "窗口1";
    fixture.refs.push_back(ref);
    fixture.window.asm_tag = asm_tag;
    fixture.window.self_tag = kSelfTag;
    fixture.window.name = builder.intern("窗口1");
    return fixture;
}

ast::RefId w50_method_ref(ast::AstBuilder& builder, std::uint32_t method_tag) {
    ast::Ref ref;
    ref.kind = ast::RefKind::Method;
    ref.tag = method_tag;
    ref.name = builder.intern("m" + std::to_string(method_tag));
    ref.bound = 1;
    return builder.add_ref(ref);
}

ast::ExprId w50_user_call(ast::AstBuilder& builder, std::uint32_t method_tag,
                          ast::ExprId receiver,
                          const std::vector<ast::ExprId>& args) {
    ast::Expr expr;
    expr.kind = ast::ExprKind::CallExpr;
    expr.ref = w50_method_ref(builder, method_tag);
    expr.expr_a = receiver;
    expr.kids = builder.add_expr_children(args);
    return builder.add_expr(expr);
}

ast::StmtId w50_user_call_stmt(ast::AstBuilder& builder,
                               std::uint32_t method_tag,
                               ast::ExprId receiver,
                               const std::vector<ast::ExprId>& args) {
    ast::Stmt stmt;
    stmt.kind = ast::StmtKind::CallStmt;
    stmt.ref = w50_method_ref(builder, method_tag);
    stmt.expr_a = receiver;
    stmt.kids = builder.add_expr_children(args);
    return builder.add_stmt(stmt);
}

codegen::UserMethodTable w50_user_table(const ast::Program& program) {
    codegen::UserMethodTable table;
    table.methods.reserve(program.methods.size());
    for (std::size_t i = 0; i < program.methods.size(); ++i) {
        const ast::Method& method = program.methods[i];
        codegen::UserMethodTarget target;
        target.tag = method.tag;
        target.index = static_cast<std::uint32_t>(i);
        target.params = method.params;
        target.ret_type = method.ret_type;
        target.name = std::string(ast::string_at(program, method.name));
        target.symbol = "w50_m" + std::to_string(i);
        target.emitted = true;
        table.by_tag.emplace(method.tag, i);
        table.methods.push_back(std::move(target));
    }
    return table;
}

ast::ExprId w50b_bool_literal(ast::AstBuilder& builder, bool value) {
    ast::Expr expr;
    expr.kind = ast::ExprKind::Literal;
    expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Bool);
    expr.value = value ? 0xFFFFu : 0u;
    return builder.add_expr(expr);
}

ast::ExprId w50b_array_literal(ast::AstBuilder& builder,
                               const std::vector<std::int64_t>& values) {
    std::vector<ast::ExprId> elements;
    elements.reserve(values.size());
    for (const std::int64_t value : values) {
        elements.push_back(w17_int_literal(builder, value));
    }
    ast::Expr expr;
    expr.kind = ast::ExprKind::Array;
    expr.u8a = 20;  // close byte（与 .e 一致，不参与语义）
    expr.u8b = 0;   // ArrayHint::Unknown
    expr.kids = builder.add_expr_children(elements);
    return builder.add_expr(expr);
}

ast::ExprId w50b_index(ast::AstBuilder& builder, ast::ExprId base,
                       ast::ExprId index) {
    ast::Expr expr;
    expr.kind = ast::ExprKind::Index;
    expr.expr_a = base;
    expr.expr_b = index;
    expr.u8a = 0;  // IndexKind::Expr
    return builder.add_expr(expr);
}

ast::ExprId w50b_select(ast::AstBuilder& builder, ast::ExprId cond,
                        ast::ExprId true_value, ast::ExprId false_value) {
    return w17_core_call(builder, 201, {cond, true_value, false_value});
}

ast::RefId w50d_core_ref(ast::AstBuilder& builder, std::uint32_t tag) {
    ast::Ref ref;
    ref.kind = ast::RefKind::Core;
    ref.tag = tag;
    ref.name = builder.intern("core#" + std::to_string(tag));
    ref.bound = 1;
    return builder.add_ref(ref);
}

ast::ExprId w50d_core_call(ast::AstBuilder& builder, std::uint32_t tag,
                           ast::ExprId receiver,
                           const std::vector<ast::ExprId>& args) {
    ast::Expr expr;
    expr.kind = ast::ExprKind::CallExpr;
    expr.ref = w50d_core_ref(builder, tag);
    expr.expr_a = receiver;
    expr.kids = builder.add_expr_children(args);
    return builder.add_expr(expr);
}

codegen::StaticLibraryInfo c28_krnln_with_types() {
    codegen::StaticLibraryInfo lib = codegen::default_krnln_library();
    lib.short_name = "krnln";
    lib.interface_prefix = "krnln";
    lib.type_count = 51;
    lib.types.assign(51, codegen::StaticTypeInfo{});
    // 下标 47 = 对象（type_code 0x00010030），48 = 变体型（0x00010031）。
    lib.types[47].name = "对象";
    lib.types[47].eg_name = "ComObject";
    lib.types[47].state = 0x80000000u;
    lib.types[48].name = "变体型";
    lib.types[48].eg_name = "Variant";
    lib.types[48].state = 0x80000000u;
    return lib;
}

std::uint32_t c28_read_u32(std::span<const std::uint8_t> data,
                           std::size_t offset) {
    if (offset + 4 > data.size()) return 0;
    return static_cast<std::uint32_t>(data[offset]) |
           (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(data[offset + 3]) << 24);
}

ast::StmtId w50e_call_stmt(ast::AstBuilder& builder, ast::RefKind kind,
                           std::uint32_t tag,
                           const std::vector<ast::ExprId>& args) {
    ast::Ref ref;
    ref.kind = kind;
    ref.tag = tag;
    ref.bound = 1;
    ast::Stmt stmt;
    stmt.kind = ast::StmtKind::CallStmt;
    stmt.ref = builder.add_ref(ref);
    stmt.kids = builder.add_expr_children(args);
    return builder.add_stmt(stmt);
}

ast::ExprId w50e_call_expr(ast::AstBuilder& builder, ast::RefKind kind,
                           std::uint32_t tag,
                           const std::vector<ast::ExprId>& args) {
    ast::Ref ref;
    ref.kind = kind;
    ref.tag = tag;
    ref.bound = 1;
    ast::Expr expr;
    expr.kind = ast::ExprKind::CallExpr;
    expr.ref = builder.add_ref(ref);
    expr.kids = builder.add_expr_children(args);
    return builder.add_expr(expr);
}

ast::ExprId w50f_byteset_literal(ast::AstBuilder& builder,
                                 const std::vector<int>& values) {
    std::vector<ast::ExprId> kids;
    kids.reserve(values.size());
    for (const int value : values) {
        kids.push_back(w17_int_literal(builder, value));
    }
    ast::Expr expr;
    expr.kind = ast::ExprKind::Array;
    expr.u8b = static_cast<std::uint8_t>(ast::ArrayHint::ByteSet);
    expr.kids = builder.add_expr_children(kids);
    return builder.add_expr(expr);
}

bool cret_has_edb() { return libmeta::load_library("eDB").ok(); }

ast::ExprId cretb_constant_ref(ast::AstBuilder& builder, std::uint32_t tag) {
    ast::Ref ref;
    ref.kind = ast::RefKind::Constant;
    ref.tag = tag;
    ref.name = builder.intern("c" + std::to_string(tag));
    ref.bound = 1;
    ast::Expr expr;
    expr.kind = ast::ExprKind::Literal;
    expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Const);
    expr.ref = builder.add_ref(ref);
    return builder.add_expr(expr);
}

bool w53_has_bytes(const codegen::GeneratedMethod& code,
                    std::initializer_list<std::uint8_t> pattern) {
    const std::vector<std::uint8_t> needle(pattern);
    return std::search(code.code.begin(), code.code.end(), needle.begin(),
                       needle.end()) != code.code.end();
}

ast::Method c95_all_callee(ast::AstBuilder& builder, std::uint32_t tag,
                           ast::ExprId body_expr) {
    ast::Method method;
    method.name = builder.intern("c95_all_" + std::to_string(tag));
    method.tag = tag;
    method.ret_type = kC95All;
    method.body = w17_block(builder, {w17_return(builder, body_expr)});
    return method;
}

common::Result<codegen::GeneratedMethod> c95_generate(
    ast::Program& program, std::uint32_t method_index,
    codegen::MethodCodegenOptions options) {
    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    const codegen::UserMethodTable table = w50_user_table(program);
    options.user_methods = &table;
    return codegen::generate_method_ex(program, program.methods[method_index],
                                       layout.value(), options);
}

bool n5b_has_reg_imm32(const codegen::GeneratedMethod& code,
                       std::uint8_t opcode, std::uint32_t value) {
    const std::uint8_t target[5] = {
        opcode,
        static_cast<std::uint8_t>(value & 0xFFu),
        static_cast<std::uint8_t>((value >> 8) & 0xFFu),
        static_cast<std::uint8_t>((value >> 16) & 0xFFu),
        static_cast<std::uint8_t>((value >> 24) & 0xFFu)};
    return std::search(code.code.begin(), code.code.end(), target,
                       target + 5) != code.code.end();
}

bool n5b_has_clone_symbol(const codegen::GeneratedMethod& code) {
    for (const codegen::GlobalFixup& fixup : code.fixups) {
        if (fixup.symbol.find("CloneConstData") != std::string::npos) {
            return true;
        }
    }
    return false;
}

ast::ExprId n5b_date_literal(ast::AstBuilder& builder, double value) {
    ast::Expr expr;
    expr.kind = ast::ExprKind::Literal;
    expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Date);
    expr.value = w17_double_bits(value);
    return builder.add_expr(expr);
}

ast::ConstDecl n5b_date_const(ast::AstBuilder& builder, std::uint32_t tag,
                              std::string_view name, double value) {
    ast::ConstDecl decl;
    decl.tag = tag;
    decl.kind = ast::LitKind::Date;
    decl.name = builder.intern(name);
    decl.value = w17_double_bits(value);
    return decl;
}

common::Result<codegen::GeneratedMethod> n5b_generate_class_662(
    bool borrowed, int stmt_kind) {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const std::uint32_t member_tag = 0x03C95021u;
    const std::uint32_t callee_local_tag = 0x25C95022u;
    const std::uint32_t main_param_tag = 0x25C95023u;
    program.vars.push_back(w17_var_decl(builder, member_tag, kC95Text, "t"));
    program.vars.push_back(
        w17_var_decl(builder, callee_local_tag, kC28Class, "c"));
    program.vars.push_back(w50_param(builder, main_param_tag, kC28Class, "p"));
    ast::Assembly klass;
    klass.name = builder.intern("类662");
    klass.tag = kC28Class;
    klass.members = ast::Range{0, 1};
    klass.methods = ast::Range{1, 1};  // 仅 `_销毁`
    program.assemblies.push_back(klass);
    // `造类` 是普通（非类）方法，返回类对象；这样 main 无需 receiver。
    ast::Method make;
    make.name = builder.intern("造类");
    make.tag = kC28Make;
    make.ret_type = kC28Class;
    make.locals = ast::Range{1, 1};
    make.body = w17_block(
        builder, {w17_return(builder, w17_variable(builder, callee_local_tag))});
    ast::Method dtor;
    dtor.name = builder.intern("_销毁");
    dtor.tag = kC28Dtor;
    dtor.owner = kC28Class;
    dtor.body = w17_block(builder, {});
    std::vector<ast::StmtId> body;
    if (stmt_kind == 1) {
        const ast::ExprId arg =
            borrowed ? w17_variable(builder, main_param_tag)
                     : w50_user_call(builder, kC28Make, 0, {});
        body.push_back(
            w50e_call_stmt(builder, ast::RefKind::Core, 662u, {arg}));
    }
    ast::Method main = c95_main(builder, body);
    if (borrowed) main.params = ast::Range{2, 1};
    program.methods.push_back(make);
    program.methods.push_back(dtor);
    program.methods.push_back(main);
    return c95_generate(program, 2, {});
}

Status w19_write_file(const std::string& path, std::string_view content) {
    auto wide = common::utf8_to_wide(path);
    if (!wide.ok()) return wide.status();
    const std::filesystem::path native(wide.value());
    std::error_code error;
    if (!native.parent_path().empty()) {
        std::filesystem::create_directories(native.parent_path(), error);
        if (error) {
            return fail("w19 create directory failed: " +
                        std::to_string(error.value()));
        }
    }
    return common::write_all(
        path, std::span<const std::uint8_t>(
                  reinterpret_cast<const std::uint8_t*>(content.data()),
                  content.size()));
}

W20DStats g_w20d_stats;

Status w20d_build_project(const std::string& project,
                          const std::string& title,
                          const std::string& methods,
                          const std::string& startup) {
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w20d_synth\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W20d 用户方法调用用例\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    if (auto status =
            w19_write_file(common::path_join(project, "配置.config.json"),
                           config);
        !status.ok()) {
        return status;
    }
    const std::string body =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main, , " + title + "\n"
        "\n" + methods + "\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n" +
        startup + "    返回 (0)\n";
    return w19_write_file(
        common::path_join(common::path_join(project, "代码"),
                          "main.static.e.txt"),
        body);
}

Status w20d_compile_run(std::string_view label, std::string_view input,
                        std::string_view expected, std::string& actual_out) {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20d: cannot create temp directory");
    const std::string exe_path =
        common::path_join(directory, std::string(label) + ".exe");
    auto result = run_cli({"exe", std::string(input), exe_path});
    if (result.code != 0 ||
        !exe_build_ok(result.out)) {
        remove_directory_tree(directory);
        return fail("w20d " + std::string(label) + ": exe failed code=" +
                    std::to_string(result.code) + " out=" + result.out +
                    " err=" + result.err);
    }
    int exit_code = -1;
    std::string stdout_bytes;
    const Status run_status =
        run_executable_capture(exe_path, exit_code, stdout_bytes);
    remove_directory_tree(directory);
    if (!run_status.ok()) return run_status;
    if (exit_code != 0) {
        return fail("w20d " + std::string(label) + ": exe exit code " +
                    std::to_string(exit_code));
    }
    actual_out = stdout_bytes;
    if (stdout_bytes != expected) {
        return fail("w20d " + std::string(label) + ": stdout " +
                    w18_escape(stdout_bytes) + " != " +
                    w18_escape(expected));
    }
    ++g_w20d_stats.outputs;
    return {};
}

W20C2AStats g_w20c2a_stats;

Status w20c2a_write_project_file(const std::string& project,
                                 const std::string& relative,
                                 std::string_view content) {
    return w19_write_file(common::path_join(project, relative),
                          std::string(content));
}

Status w20c2a_build_project(const std::string& project,
                            const std::string& title,
                            const std::string& class_file,
                            const std::string& class_body,
                            const std::string& main_code) {
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w20c2a_synth\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W20c2a 类实例用例\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    if (auto status = w20c2a_write_project_file(
            project, "配置.config.json", config);
        !status.ok()) {
        return status;
    }
    if (auto status = w20c2a_write_project_file(
            project, common::path_join("代码", class_file), class_body);
        !status.ok()) {
        return status;
    }
    const std::string main_text =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main, , " + title + "\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n" +
        main_code + "    返回 (0)\n";
    return w20c2a_write_project_file(
        project, common::path_join("代码", "main.static.e.txt"), main_text);
}

Status w20c2a_compile_run(std::string_view label, std::string_view input,
                          std::string_view expected, std::string& actual_out) {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c2a: cannot create temp directory");
    const std::string exe_path =
        common::path_join(directory, std::string(label) + ".exe");
    auto result = run_cli({"exe", std::string(input), exe_path});
    if (result.code != 0 ||
        !exe_build_ok(result.out)) {
        remove_directory_tree(directory);
        return fail("w20c2a " + std::string(label) + ": exe failed code=" +
                    std::to_string(result.code) + " out=" + result.out +
                    " err=" + result.err);
    }
    // 从 exe 日志的 `methods=N` 统计真实发射的方法数。
    const std::string marker = "methods=";
    const std::size_t found = result.out.find(marker);
    if (found != std::string::npos) {
        std::size_t position = found + marker.size();
        std::size_t value = 0;
        while (position < result.out.size() &&
               result.out[position] >= '0' && result.out[position] <= '9') {
            value = value * 10 +
                    static_cast<std::size_t>(result.out[position] - '0');
            ++position;
        }
        g_w20c2a_stats.methods += value;
    }
    int exit_code = -1;
    std::string stdout_bytes;
    const Status run_status =
        run_executable_capture(exe_path, exit_code, stdout_bytes);
    remove_directory_tree(directory);
    if (!run_status.ok()) return run_status;
    if (exit_code != 0) {
        return fail("w20c2a " + std::string(label) + ": exe exit code " +
                    std::to_string(exit_code));
    }
    actual_out = stdout_bytes;
    if (stdout_bytes != expected) {
        return fail("w20c2a " + std::string(label) + ": stdout " +
                    w18_escape(stdout_bytes) + " != " +
                    w18_escape(expected));
    }
    ++g_w20c2a_stats.outputs;
    return {};
}

Status w20c2c_compile_run(std::string_view label, std::string_view input,
                          std::string_view expected) {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c2c: cannot create temp directory");
    const std::string exe_path =
        common::path_join(directory, std::string(label) + ".exe");
    auto result = run_cli({"exe", std::string(input), exe_path});
    if (result.code != 0 ||
        !exe_build_ok(result.out)) {
        remove_directory_tree(directory);
        return fail("w20c2c " + std::string(label) + ": exe failed code=" +
                    std::to_string(result.code) + " out=" + result.out +
                    " err=" + result.err);
    }
    int exit_code = -1;
    std::string stdout_bytes;
    const Status run_status =
        run_executable_capture(exe_path, exit_code, stdout_bytes);
    remove_directory_tree(directory);
    if (!run_status.ok()) return run_status;
    if (exit_code != 0) {
        return fail("w20c2c " + std::string(label) + ": exe exit code " +
                    std::to_string(exit_code));
    }
    if (stdout_bytes != expected) {
        return fail("w20c2c " + std::string(label) + ": stdout " +
                    w18_escape(stdout_bytes) + " != " +
                    w18_escape(expected));
    }
    return {};
}

Status w20c1_class_struct_write_project(
    const std::string& project, const std::string& title,
    const std::string& types,
    const std::vector<std::pair<std::string, std::string>>& class_files,
    const std::string& main_code) {
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w20c1_class_struct\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W20c1 结构返回/参数类元素\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string main_text =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main, , " + title + "\n" + main_code;
    std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", config},
        {"代码/main.static.e.txt", main_text},
        {"代码/自定义类型.e.txt", types},
    };
    for (const auto& [name, body] : class_files) {
        files.emplace_back(common::path_join("代码", name), body);
    }
    return w13b_write_project(project, files);
}

Status w24_write_project(const std::string& project,
                         const std::string& form_json,
                         const std::string& window_code,
                         const std::string& startup_code) {
    const std::string config =
        "{\n"
        "    \"程序类型\": 0,\n"
        "    \"名称\": \"w24\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W24 window runtime\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::pair<const char*, std::string> files[] = {
        {"配置.config.json", config},
        {"常量.e.txt", ".版本 2\n\n"},
        {"自定义类型.e.txt", ".版本 2\n\n"},
        {"DLL.e.txt", ".版本 2\n"},
        {"全局变量.e.txt", ".版本 2\n\n"},
        {"代码/程序集1.static.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 程序集1\n"
         ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n" +
             startup_code + "    返回 (0)\n"},
        {"代码/窗口程序集_窗口1.form.e.txt",
         ".版本 2\n"
         ".支持库 krnln\n"
         ".程序集 窗口程序集_窗口1\n" +
             window_code},
        {"窗口/窗口1.form.json", form_json},
    };
    for (const auto& file : files) {
        if (auto status = w19_write_file(common::path_join(project, file.first),
                                         file.second);
            !status.ok()) {
            return status;
        }
    }
    return {};
}

bool w24_wait_file(const std::string& path, int attempts, int interval_ms) {
    for (int i = 0; i < attempts; ++i) {
        if (common::path_exists(path)) return true;
        Sleep(static_cast<DWORD>(interval_ms));
    }
    return common::path_exists(path);
}

BOOL CALLBACK w24_enum_window_proc(HWND hwnd, LPARAM param) {
    auto* search = reinterpret_cast<W24WindowSearch*>(param);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != search->pid || !IsWindowVisible(hwnd)) return TRUE;
    char class_name[64] = {};
    GetClassNameA(hwnd, class_name, sizeof(class_name) - 1);
    if (std::strcmp(class_name, "WTWindow") != 0) return TRUE;
    search->hwnd = hwnd;
    return FALSE;
}

HWND w24_find_main_window(DWORD pid, int attempts, int interval_ms) {
    W24WindowSearch search;
    search.pid = pid;
    for (int i = 0; i < attempts; ++i) {
        EnumWindows(&w24_enum_window_proc,
                    reinterpret_cast<LPARAM>(&search));
        if (search.hwnd != nullptr) return search.hwnd;
        Sleep(static_cast<DWORD>(interval_ms));
    }
    return nullptr;
}

BOOL CALLBACK w24_enum_child_proc(HWND hwnd, LPARAM param) {
    auto* search = reinterpret_cast<W24ChildSearch*>(param);
    char class_name[64] = {};
    GetClassNameA(hwnd, class_name, sizeof(class_name) - 1);
    if (std::strcmp(class_name, "Button") == 0) {
        search->buttons.push_back(hwnd);
    }
    return TRUE;
}

std::vector<HWND> w24_child_buttons(HWND parent) {
    W24ChildSearch search;
    EnumChildWindows(parent, &w24_enum_child_proc,
                     reinterpret_cast<LPARAM>(&search));
    return search.buttons;
}

bool w24_click_first_menu(HWND hwnd) {
    HMENU menu = GetMenu(hwnd);
    if (menu == nullptr) return false;
    const int top_count = GetMenuItemCount(menu);
    for (int i = 0; i < top_count; ++i) {
        HMENU sub = GetSubMenu(menu, i);
        if (sub == nullptr) continue;
        const int count = GetMenuItemCount(sub);
        for (int j = 0; j < count; ++j) {
            const UINT id = GetMenuItemID(sub, j);
            if (id == static_cast<UINT>(-1)) continue;
            PostMessageA(hwnd, WM_COMMAND, static_cast<WPARAM>(id), 0);
            return true;
        }
    }
    return false;
}

bool w24_start_process(const std::string& exe_path,
                       PROCESS_INFORMATION& process) {
    auto wide = common::utf8_to_wide(exe_path);
    if (!wide.ok()) return false;
    std::wstring command = L"\"";
    command += wide.value();
    command.push_back(L'"');
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    process = PROCESS_INFORMATION{};
    return CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, 0,
                          nullptr, nullptr, &startup, &process) != 0;
}

void w24_finish_process(PROCESS_INFORMATION& process, HWND hwnd) {
    if (hwnd != nullptr && IsWindow(hwnd)) {
        PostMessageA(hwnd, WM_CLOSE, 0, 0);
    }
    if (process.hProcess != nullptr &&
        WaitForSingleObject(process.hProcess, 5000) == WAIT_TIMEOUT) {
        TerminateProcess(process.hProcess, 1);
        WaitForSingleObject(process.hProcess, 2000);
    }
    if (process.hThread != nullptr) CloseHandle(process.hThread);
    if (process.hProcess != nullptr) CloseHandle(process.hProcess);
    process = PROCESS_INFORMATION{};
}

BOOL CALLBACK w24a2_enum_dialog_proc(HWND hwnd, LPARAM param) {
    auto* search = reinterpret_cast<W24a2DialogSearch*>(param);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != search->pid || !IsWindowVisible(hwnd)) return TRUE;
    char class_name[64] = {};
    GetClassNameA(hwnd, class_name, sizeof(class_name) - 1);
    if (std::strcmp(class_name, "#32770") == 0) {
        // 与 tmp/w23b/check_children.ps1 一致：按 IDOK 关闭配置/错误框。
        PostMessageA(hwnd, WM_COMMAND, static_cast<WPARAM>(6), 0);
        ++search->dialogs;
    }
    return TRUE;
}

BOOL CALLBACK w24a2_enum_windows_proc(HWND hwnd, LPARAM param) {
    auto* list = reinterpret_cast<W24a2WindowList*>(param);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != list->pid || !IsWindowVisible(hwnd)) return TRUE;
    char class_name[64] = {};
    GetClassNameA(hwnd, class_name, sizeof(class_name) - 1);
    if (std::strcmp(class_name, "WTWindow") == 0) {
        list->windows.push_back(hwnd);
    }
    return TRUE;
}

std::string w23_form_json(const std::string& window_name,
                          const std::string& assembly_name) {
    return "{\n"
           "    \"备注\": \"\",\n"
           "    \"鼠标指针\": \"00000000\",\n"
           "    \"组件类型\": \"窗口\",\n"
           "    \"禁止\": false,\n"
           "    \"属性\": {},\n"
           "    \"高度\": 200,\n"
           "    \"宽度\": 300,\n"
           "    \"左边\": 100,\n"
           "    \"名称\": \"" +
           window_name +
           "\",\n"
           "    \"标记\": \"\",\n"
           "    \"顶边\": 100,\n"
           "    \"可视\": true,\n"
           "    \"可获焦点\": false,\n"
           "    \"类名\": \"" +
           assembly_name +
           "\",\n"
           "    \"菜单\": [],\n"
           "    \"子控件\": []\n"
           "}";
}

Status w24_compile_window_project(const std::string& project,
                                  const std::string& e_path,
                                  const std::string& exe_path,
                                  const std::string& dump_prefix,
                                  CliResult& build) {
    auto t2e = run_cli({"t2e", project, e_path});
    if (t2e.code != 0) {
        return fail("w24: t2e code=" + std::to_string(t2e.code) +
                    " err=" + t2e.err);
    }
    // run_cli 是同进程调用；用 CRT 的 _putenv 才能让 getenv 看到转储开关。
    const std::string dump_setting = "ECXX_DUMP_EFORM=" + dump_prefix;
    _putenv(dump_setting.c_str());
    build = run_cli({"exe", e_path, exe_path});
    _putenv("ECXX_DUMP_EFORM=");
    if (build.code != 0 ||
        !exe_build_ok(build.out)) {
        return fail("w24: exe code=" + std::to_string(build.code) +
                    " out=" + build.out + " err=" + build.err);
    }
    return {};
}

std::string w25_forward_slashes(std::string text) {
    for (char& ch : text) {
        if (ch == '\\') ch = '/';
    }
    return text;
}

Status w6b_copy_ec(const std::string& from, const std::string& to) {
    auto copied = common::read_all(from);
    if (!copied.ok()) return copied.status();
    return common::write_all(
        to, std::span<const std::uint8_t>(copied.value()));
}

Status w6b_write_text_project(const std::string& directory,
                              const std::string& name, int program_type,
                              const std::string& modules,
                              const std::string& code) {
    const std::string config =
        "{\n    \"程序类型\": " + std::to_string(program_type) +
        ",\n    \"名称\": \"" + name +
        "\",\n    \"作者\": \"\",\n    \"描述\": \"W6b multi module\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n    \"模块\": " + modules + "\n}";
    return w13b_write_project(
        directory, {{"配置.config.json", config},
                    {"代码/" + name + ".static.e.txt", code}});
}

Status w54_write_source(const std::string& project,
                        const std::string& relative,
                        const std::string& text) {
    return w19_write_file(common::path_join(project, relative), text);
}

Status w54_build_module_epk(const std::string& directory,
                            const std::string& name,
                            const std::string& module_code,
                            const std::string& dll_text,
                            const std::string& class_text,
                            std::string* epk_path,
                            std::string* declaration_path) {
    const std::string project = common::path_join(directory, name);
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"" + name + "\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    if (auto status = w19_write_file(
            common::path_join(project, "配置.config.json"), config);
        !status.ok()) {
        return status;
    }
    if (auto status = w54_write_source(
            project, common::path_join("代码", "程序集1.static.e.txt"),
            module_code);
        !status.ok()) {
        return status;
    }
    if (!dll_text.empty()) {
        if (auto status =
                w54_write_source(project, "DLL.e.txt", dll_text);
            !status.ok()) {
            return status;
        }
    }
    if (!class_text.empty()) {
        if (auto status = w54_write_source(
                project,
                common::path_join("代码", "类_计数器.class.e.txt"),
                class_text);
            !status.ok()) {
            return status;
        }
    }
    *epk_path = common::path_join(directory, name + ".epk");
    *declaration_path = common::path_join(directory, name + ".ec");
    const CliResult built = run_cli({"epk", project, *epk_path});
    if (built.code != 0) {
        return fail("w54 epk " + name + ": exit=" +
                    std::to_string(built.code) + " err=" + built.err);
    }
    return {};
}

Status w54_build_consumer(const std::string& directory,
                          const std::string& name,
                          const std::string& declaration_path,
                          const std::string& epk_path,
                          const std::string& consumer_code,
                          std::string* exe_path) {
    const std::string project = common::path_join(directory, name);
    std::string declaration = declaration_path;
    for (char& ch : declaration) {
        if (ch == '\\') ch = '/';
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 0,\n"
        "    \"名称\": \"" + name + "\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": [\"" + declaration + "\"]\n"
        "}\n";
    if (auto status = w19_write_file(
            common::path_join(project, "配置.config.json"), config);
        !status.ok()) {
        return status;
    }
    // ECL 语义：658 省略名按文件名词干注册（B99），显式名字用于匹配；
    // 载入路径用绝对路径（子进程工作目录不保证是 exe 目录）。
    // 消费者源码统一写 `(“<EPK 文件名>”, )`，这里替换为绝对路径 + 名字。
    std::string code = consumer_code;
    {
        const std::size_t slash = epk_path.find_last_of("\\/");
        const std::string base =
            slash == std::string::npos ? epk_path : epk_path.substr(slash + 1);
        const std::size_t dot = base.find_last_of('.');
        const std::string stem =
            dot == std::string::npos ? base : base.substr(0, dot);
        std::string absolute = epk_path;
        for (char& ch : absolute) {
            if (ch == '\\') ch = '/';
        }
        const std::string needle = "“" + base + "”, )";
        const std::string replacement =
            "“" + absolute + "”, “" + stem + "”)";
        if (const std::size_t at = code.find(needle);
            at != std::string::npos) {
            code.replace(at, needle.size(), replacement);
        }
    }
    if (auto status = w54_write_source(
            project, common::path_join("代码", "程序集1.static.e.txt"),
            code);
        !status.ok()) {
        return status;
    }
    *exe_path = common::path_join(project, name + ".exe");
    const CliResult compiled =
        run_cli({"exe", "--epk-dispatch", project, *exe_path});
    if (compiled.code != 0 ||
        !exe_build_ok(compiled.out)) {
        return fail("w54 consumer " + name + ": exit=" +
                    std::to_string(compiled.code) + " out=" + compiled.out +
                    " err=" + compiled.err);
    }
    auto epk_bytes = common::read_all(epk_path);
    if (!epk_bytes.ok()) return epk_bytes.status();
    // 把 EPK 复制到消费者工程目录（exe 同目录）。
    std::size_t slash = epk_path.find_last_of("\\/");
    const std::string base =
        slash == std::string::npos ? epk_path : epk_path.substr(slash + 1);
    return common::write_all(common::path_join(project, base),
                             epk_bytes.value());
}

const codegen::LinkImageRecordInfo* w54_find_record(
    const codegen::LinkImageSummary& summary, std::string_view name) {
    for (const codegen::LinkImageRecordInfo& record : summary.records) {
        if (record.name == name) return &record;
    }
    return nullptr;
}

std::uint32_t w54_u32(const std::vector<std::uint8_t>& bytes,
                      std::size_t offset) {
    return static_cast<std::uint32_t>(bytes[offset]) |
           (static_cast<std::uint32_t>(bytes[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(bytes[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(bytes[offset + 3]) << 24);
}

const char* w57_c9fix_module_code() {
    return
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 c9add, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 (a ＋ b)\n";
}

Status r_backlog_check_has(std::string_view label, std::string_view input,
                           std::string_view needle) {
    const CliResult result = run_cli({"check", std::string(input)});
    const std::string all = result.out + result.err;
    if (result.code == 0) {
        return fail(std::string(label) + ": expected check failure out=" +
                    all);
    }
    if (all.find(needle) == std::string::npos) {
        return fail(std::string(label) + ": missing \"" +
                    std::string(needle) + "\" in " + all);
    }
    return {};
}

}  // namespace detail
}  // namespace ecxx::cli
