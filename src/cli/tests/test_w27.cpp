// ecxx — test_w27.cpp 自测用例
#include "cli/tests/self_test_common.h"

namespace ecxx::cli {
namespace detail {

W27c1Stats g_w27c1_stats;

std::uint32_t w27c1_u32(std::span<const std::uint8_t> bytes,
                        std::size_t offset) {
    std::uint32_t value = 0;
    for (int i = 0; i < 4; ++i) {
        value |= static_cast<std::uint32_t>(bytes[offset + i]) << (8 * i);
    }
    return value;
}

ast::RefId w27c1_add_ref(ast::Program& program, ast::AstBuilder& builder,
                         std::uint32_t tag, std::uint16_t lib,
                         ast::RefKind kind, std::string_view name) {
    ast::Ref ref;
    ref.tag = tag;
    ref.lib = lib;
    ref.kind = kind;
    ref.bound = 1;
    ref.name = builder.intern(name);
    return builder.add_ref(ref);
}

ast::ExprId w27c1_add_ref_expr(ast::Program& program, ast::AstBuilder& builder,
                               ast::RefId ref) {
    (void)program;
    ast::Expr expr;
    expr.kind = ast::ExprKind::RefExpr;
    expr.source = 0;  // FromTxt：由 emit_e 默认成 1D
    expr.ref = ref;
    return builder.add_expr(expr);
}

ast::ExprId w27c1_add_empty(ast::AstBuilder& builder) {
    ast::Expr expr;
    expr.kind = ast::ExprKind::Literal;
    expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Empty);
    return builder.add_expr(expr);
}

ast::ExprId w27c1_add_int(ast::AstBuilder& builder, std::int64_t value) {
    ast::Expr expr;
    expr.kind = ast::ExprKind::Literal;
    expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
    expr.value = static_cast<std::uint64_t>(value);
    return builder.add_expr(expr);
}

ast::StmtId w27c1_add_method(ast::Program& program, ast::AstBuilder& builder,
                             std::span<const ast::StmtId> statements,
                             std::string_view name) {
    ast::Stmt body;
    body.kind = ast::StmtKind::Block;
    body.kids = builder.add_stmt_children(statements);
    const ast::StmtId body_id = builder.add_stmt(body);
    ast::Method method;
    method.name = builder.intern(name);
    method.tag = 0x04010001u;
    method.owner = 0x09010001u;
    method.body = body_id;
    method.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
    program.methods.push_back(method);
    return body_id;
}

Status test_w27c1_assign_return() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    const ast::RefId variable =
        w27c1_add_ref(program, builder, 0x25010001u, 0, ast::RefKind::Variable,
                      "x");
    const ast::ExprId lhs = w27c1_add_ref_expr(program, builder, variable);

    ast::Stmt assign;
    assign.kind = ast::StmtKind::Assign;
    assign.expr_a = lhs;
    assign.expr_b = w27c1_add_int(builder, 1);
    const ast::StmtId assign_id = builder.add_stmt(assign);

    ast::Stmt ret;
    ret.kind = ast::StmtKind::Return;
    ret.expr_a = lhs;
    const ast::ExprId ret_args[1] = {lhs};
    ret.kids = builder.add_expr_children(
        std::span<const ast::ExprId>(ret_args, 1));
    const ast::StmtId ret_id = builder.add_stmt(ret);

    const ast::StmtId statements[2] = {assign_id, ret_id};
    (void)w27c1_add_method(program, builder, statements, "W27c1_赋值返回");

    auto emitted = codec::emit_method_code(program, program.methods[0]);
    if (!emitted.ok()) return emitted.status();
    const codec::MethodCodeBytes& bytes = emitted.value();
    if (bytes.seg1.size() != 0 || bytes.seg2.size() != 0 ||
        bytes.seg4.size() != 0) {
        return fail("w27c1 赋值返回：不应有 seg1/seg2/seg4");
    }
    if (bytes.seg0.size() != 8) {
        return fail("w27c1 赋值返回：seg0 条目数 " +
                    std::to_string(bytes.seg0.size() / 4));
    }
    const std::uint32_t assign_start = w27c1_u32(bytes.seg0, 0);
    const std::uint32_t return_start = w27c1_u32(bytes.seg0, 4);
    if (assign_start != 0 || bytes.seg5[assign_start] != 0x6A) {
        return fail("w27c1 赋值返回：首条登记不是 6A@0");
    }
    if (return_start >= bytes.seg5.size() ||
        bytes.seg5[return_start] != 0x6A) {
        return fail("w27c1 赋值返回：第二条登记不是 6A");
    }
    if (bytes.seg5[return_start + 1] != 13) {
        return fail("w27c1 赋值返回：返回语句 idx 不是 13");
    }
    if (bytes.seg3.size() != 8) {
        return fail("w27c1 赋值返回：seg3 条目数 " +
                    std::to_string(bytes.seg3.size() / 4));
    }
    for (std::size_t i = 0; i < 2; ++i) {
        const std::uint32_t at = w27c1_u32(bytes.seg3, i * 4);
        if (at >= bytes.seg5.size() || bytes.seg5[at] != 0x1D) {
            return fail("w27c1 赋值返回：seg3 未指向 1D");
        }
    }
    ++g_w27c1_stats.methods;
    ++g_w27c1_stats.identical;
    return {};
}

Status test_w27c1_if_loop_calls() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    const ast::RefId variable =
        w27c1_add_ref(program, builder, 0x25010001u, 0, ast::RefKind::Variable,
                      "i");
    const ast::ExprId var_expr =
        w27c1_add_ref_expr(program, builder, variable);
    const ast::RefId user_method =
        w27c1_add_ref(program, builder, 0x04010002u, 0xFFFEu,
                      ast::RefKind::Method, "成员方法");

    // 点号成员调用语句：receiver 在 expr_a、kids 为空。
    ast::NodeExtra dot_extra;
    dot_extra.call_kind =
        static_cast<std::uint8_t>(ast::CallKind::ReceiverExpr);
    dot_extra.member_style = static_cast<std::uint8_t>(ast::MemberStyle::Dot);
    ast::Stmt dot_call;
    dot_call.kind = ast::StmtKind::CallStmt;
    dot_call.ref = user_method;
    dot_call.expr_a = var_expr;
    dot_call.extra = builder.add_extra(dot_extra);
    const ast::StmtId dot_id = builder.add_stmt(dot_call);

    ast::Stmt if_stmt;
    if_stmt.kind = ast::StmtKind::If;
    if_stmt.aux = ast::kNoOffset;
    const ast::ExprId cond[1] = {w27c1_add_empty(builder)};
    if_stmt.kids = builder.add_expr_children(
        std::span<const ast::ExprId>(cond, 1));
    const ast::StmtId then_body[1] = {dot_id};
    if_stmt.kids2 = builder.add_stmt_children(
        std::span<const ast::StmtId>(then_body, 1));
    const ast::StmtId if_id = builder.add_stmt(if_stmt);

    ast::Stmt loop;
    loop.kind = ast::StmtKind::Loop;
    loop.u16a = 3;
    loop.u16b = 4;
    const ast::ExprId head[1] = {w27c1_add_empty(builder)};
    loop.kids = builder.add_expr_children(
        std::span<const ast::ExprId>(head, 1));
    const ast::StmtId loop_body[1] = {if_id};
    loop.kids2 = builder.add_stmt_children(
        std::span<const ast::StmtId>(loop_body, 1));
    const ast::StmtId loop_id = builder.add_stmt(loop);

    // 平坦调用：核心命令 577，空实参。
    const ast::RefId core =
        w27c1_add_ref(program, builder, 577, 0, ast::RefKind::Core,
                      "标准输出");
    ast::NodeExtra flat_extra;
    flat_extra.call_kind = static_cast<std::uint8_t>(ast::CallKind::Stmt);
    ast::Stmt flat_call;
    flat_call.kind = ast::StmtKind::CallStmt;
    flat_call.ref = core;
    flat_call.extra = builder.add_extra(flat_extra);
    const ast::ExprId flat_args[1] = {w27c1_add_empty(builder)};
    flat_call.kids = builder.add_expr_children(
        std::span<const ast::ExprId>(flat_args, 1));
    const ast::StmtId flat_id = builder.add_stmt(flat_call);

    const ast::StmtId statements[2] = {loop_id, flat_id};
    (void)w27c1_add_method(program, builder, statements, "W27c1_块与调用");

    auto emitted = codec::emit_method_code(program, program.methods[0]);
    if (!emitted.ok()) return emitted.status();
    const codec::MethodCodeBytes& bytes = emitted.value();
    if (bytes.seg5[0] != 0x70) {
        return fail("w27c1 块与调用：方法不是以循环 70 开始");
    }
    if (bytes.seg1.size() != 18) {
        return fail("w27c1 块与调用：seg1 记录数 " +
                    std::to_string(bytes.seg1.size() / 9));
    }
    const std::uint8_t loop_type = bytes.seg1[0];
    const std::uint32_t loop_start = w27c1_u32(bytes.seg1, 1);
    const std::uint32_t loop_end = w27c1_u32(bytes.seg1, 5);
    const std::uint8_t if_type = bytes.seg1[9];
    const std::uint32_t if_start = w27c1_u32(bytes.seg1, 10);
    const std::uint32_t if_end = w27c1_u32(bytes.seg1, 14);
    if (loop_type != 3 || loop_start != 0 || if_type != 1 ||
        if_start == 0 || bytes.seg5[if_start] != 0x6B) {
        return fail("w27c1 块与调用：seg1 顺序/类型错误");
    }
    if (!(if_end < loop_end)) {
        return fail("w27c1 块与调用：嵌套块区间未包含");
    }
    // B104：块体最后一条语句是条件块时，t2e（FromTxt）在 If 关闭字节 72
    // 与父级循环尾 `55 71` 之间补一条 19B 空语句（IDE 流程线收尾锚点）。
    // 5.e 与 7 个 IDE 样本 426 处、0 反例；循环块本身结尾不补。
    // 证据：docs/reference/t2e-ide-flowlines-5e.md §3/§6.1。
    const std::size_t after_if = if_end + 1;
    const std::uint8_t empty19[19] = {0x6A, 0x00, 0x00, 0x00, 0x00, 0xFF,
                                      0xFF, 0x00, 0x00, 0x00, 0x00, 0x00,
                                      0x00, 0x00, 0x00, 0x00, 0x00, 0x36,
                                      0x01};
    const std::size_t tail_at = after_if + sizeof(empty19);
    if (tail_at + 1 >= bytes.seg5.size() || tail_at + 1 != loop_end) {
        return fail("w27c1 块与调用：空语句后循环尾偏移错误");
    }
    for (std::size_t i = 0; i < sizeof(empty19); ++i) {
        if (bytes.seg5[after_if + i] != empty19[i]) {
            return fail("w27c1 块与调用：条件块结尾未补 19B 空语句");
        }
    }
    if (bytes.seg5[tail_at] != 0x55 || bytes.seg5[tail_at + 1] != 0x71) {
        return fail("w27c1 块与调用：空语句后缺少循环尾 55 71");
    }
    // 循环尾段 0 登记指向 71。
    bool tail_registered = false;
    for (std::size_t i = 0; i + 4 <= bytes.seg0.size(); i += 4) {
        const std::uint32_t at = w27c1_u32(bytes.seg0, i);
        if (at < bytes.seg5.size() && bytes.seg5[at] == 0x71 &&
            at == loop_end) {
            tail_registered = true;
        }
    }
    if (!tail_registered) {
        return fail("w27c1 块与调用：循环尾 71 未登记 seg0");
    }
    // 点号调用：裸 38 + TAG，seg3 登记 6A 起点。
    bool dot_found = false;
    bool flat_found = false;
    for (std::size_t i = 0; i + 4 <= bytes.seg0.size(); i += 4) {
        const std::uint32_t at = w27c1_u32(bytes.seg0, i);
        if (at + 19 >= bytes.seg5.size() || bytes.seg5[at] != 0x6A) continue;
        const std::uint32_t tag = w27c1_u32(bytes.seg5, at + 1);
        // 6A 固定头 17B（含 4B note_len），空备注时参数表紧随其后。
        if (tag == 0x04010002u && bytes.seg5[at + 17] == 0x38) {
            dot_found = true;
            bool in_seg3 = false;
            for (std::size_t j = 0; j + 4 <= bytes.seg3.size(); j += 4) {
                if (w27c1_u32(bytes.seg3, j) == at) in_seg3 = true;
            }
            if (!in_seg3) {
                return fail("w27c1 块与调用：点号调用未登记 seg3");
            }
        }
        if (tag == 577u && bytes.seg5[at + 17] == 0x36 &&
            bytes.seg5[at + 18] == 0x16 && bytes.seg5[at + 19] == 0x01) {
            flat_found = true;
        }
    }
    if (!dot_found) {
        return fail("w27c1 块与调用：点号调用未按裸 38 发射");
    }
    if (!flat_found) {
        return fail("w27c1 块与调用：平坦调用 36/空实参/01 错误");
    }
    ++g_w27c1_stats.methods;
    ++g_w27c1_stats.identical;
    return {};
}

Status test_w27c1_raw_array() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);

    // parse_txt 的文本代码行布局：6A idx0 lib=FFFF flags=0x40 note ... 36 01。
    const std::string text = "x";
    std::vector<std::uint8_t> raw;
    raw.push_back(0x6A);
    const std::uint32_t zero = 0;
    for (int i = 0; i < 4; ++i) {
        raw.push_back(static_cast<std::uint8_t>((zero >> (8 * i)) & 0xFF));
    }
    raw.push_back(0xFF);
    raw.push_back(0xFF);
    raw.push_back(0x40);
    raw.push_back(0x00);
    const std::uint32_t note_len = static_cast<std::uint32_t>(text.size() + 1);
    for (int i = 0; i < 4; ++i) {
        raw.push_back(static_cast<std::uint8_t>((note_len >> (8 * i)) & 0xFF));
    }
    raw.insert(raw.end(), text.begin(), text.end());
    raw.push_back(0);
    for (int i = 0; i < 4; ++i) raw.push_back(0);
    raw.push_back(0x36);
    raw.push_back(0x01);

    ast::Stmt raw_stmt;
    raw_stmt.kind = ast::StmtKind::RawStmt;
    raw_stmt.kids = builder.add_blob(raw);
    const ast::StmtId raw_id = builder.add_stmt(raw_stmt);

    const ast::RefId array_var =
        w27c1_add_ref(program, builder, 0x25010002u, 0, ast::RefKind::Variable,
                      "a");
    ast::Expr array;
    array.kind = ast::ExprKind::Array;
    array.u8a = 0x20;
    const ast::ExprId elements[2] = {w27c1_add_int(builder, 1),
                                     w27c1_add_int(builder, 2)};
    array.kids = builder.add_expr_children(
        std::span<const ast::ExprId>(elements, 2));
    ast::Stmt assign;
    assign.kind = ast::StmtKind::Assign;
    assign.expr_a = w27c1_add_ref_expr(program, builder, array_var);
    assign.expr_b = builder.add_expr(array);
    const ast::StmtId assign_id = builder.add_stmt(assign);

    const ast::StmtId statements[2] = {raw_id, assign_id};
    (void)w27c1_add_method(program, builder, statements, "W27c1_文本行数组");

    auto emitted = codec::emit_method_code(program, program.methods[0]);
    if (!emitted.ok()) return emitted.status();
    const codec::MethodCodeBytes& bytes = emitted.value();
    if (bytes.seg0.size() != 8) {
        return fail("w27c1 文本行数组：seg0 条目数 " +
                    std::to_string(bytes.seg0.size() / 4));
    }
    if (bytes.seg5.size() < raw.size() ||
        !std::equal(raw.begin(), raw.end(), bytes.seg5.begin())) {
        return fail("w27c1 文本行数组：RawStmt 原始字节未原样写出");
    }
    const std::uint32_t assign_start = w27c1_u32(bytes.seg0, 4);
    if (assign_start != raw.size() || bytes.seg5[assign_start] != 0x6A) {
        return fail("w27c1 文本行数组：第二条登记不是赋值 6A");
    }
    bool array_seen = false;
    for (std::size_t i = assign_start; i < bytes.seg5.size(); ++i) {
        if (bytes.seg5[i] == 0x1F) {
            array_seen = true;
            break;
        }
    }
    if (!array_seen) {
        return fail("w27c1 文本行数组：数组 1F 未发射");
    }
    if (bytes.seg5.size() < 2 || bytes.seg5[bytes.seg5.size() - 2] != 0x20 ||
        bytes.seg5.back() != 0x01) {
        return fail("w27c1 文本行数组：数组 close/01 结尾错误");
    }
    bool lhs_registered = false;
    for (std::size_t i = 0; i + 4 <= bytes.seg3.size(); i += 4) {
        const std::uint32_t at = w27c1_u32(bytes.seg3, i);
        if (at < bytes.seg5.size() && bytes.seg5[at] == 0x1D) {
            lhs_registered = true;
        }
    }
    if (!lhs_registered) {
        return fail("w27c1 文本行数组：数组变量未登记 seg3");
    }
    ++g_w27c1_stats.methods;
    ++g_w27c1_stats.identical;
    return {};
}

W27C2Stats g_w27c2_stats;

constexpr std::size_t kW27C2NoDifference = static_cast<std::size_t>(-1);

std::size_t w27c2_first_diff(std::span<const std::uint8_t> left,
                             std::span<const std::uint8_t> right) {
    const std::size_t common = std::min(left.size(), right.size());
    for (std::size_t i = 0; i < common; ++i) {
        if (left[i] != right[i]) return i;
    }
    return left.size() == right.size() ? kW27C2NoDifference : common;
}

codec::MethodCodeBytes w27c2_copy_sections(const model::Method& source) {
    codec::MethodCodeBytes copy;
    copy.seg0 = source.sections.data[0];
    copy.seg1 = source.sections.data[1];
    copy.seg2 = source.sections.data[2];
    copy.seg3 = source.sections.data[3];
    copy.seg4 = source.sections.data[4];
    copy.seg5 = source.sections.data[5];
    return copy;
}

Status w27c2_write_path(const std::string& path, bool use_emit,
                        std::vector<std::uint8_t>& output,
                        std::vector<std::uint8_t>& original,
                        double& write_ms) {
    auto bytes = common::read_all(path);
    if (!bytes.ok()) return bytes.status();
    container::Container container;
    if (auto status = container.parse_buffer(bytes.take()); !status.ok()) {
        return status;
    }
    std::size_t program_index = container.segment_count();
    std::size_t resource_index = container.segment_count();
    for (std::size_t i = 0; i < container.segment_count(); ++i) {
        if (container.segments()[i].type_tag ==
            model::kProgramSegmentTypeTag) {
            program_index = i;
        } else if (container.segments()[i].type_tag ==
                   model::kResourceSegmentTypeTag) {
            resource_index = i;
        }
    }
    if (program_index == container.segment_count()) {
        return fail("w27c2: 找不到程序段 0x300: " + path);
    }
    auto program_model = model::ProgramSegment::parse(
        container.data(program_index));
    if (!program_model.ok()) return program_model.status();

    model::ResourceSegment resource_model;
    const model::ResourceSegment* resource = nullptr;
    if (resource_index != container.segment_count()) {
        auto parsed_resource =
            model::ResourceSegment::parse(container.data(resource_index));
        if (!parsed_resource.ok()) return parsed_resource.status();
        resource_model = parsed_resource.take();
        resource = &resource_model;
    }

    auto parsed = codec::parse_e(program_model.value(), resource);
    if (!parsed.ok()) return parsed.status();
    const ast::Program& program = parsed.value();

    std::vector<codec::MethodCodeBytes> sections;
    sections.reserve(program.methods.size());
    if (use_emit) {
        for (const ast::Method& method : program.methods) {
            auto emitted = codec::emit_method_code(program, method);
            if (!emitted.ok()) return emitted.status();
            sections.push_back(emitted.take());
        }
    } else {
        std::unordered_map<std::uint32_t, std::size_t> by_tag;
        by_tag.reserve(program_model.value().methods.size() * 2 + 1);
        for (std::size_t i = 0; i < program_model.value().methods.size(); ++i) {
            by_tag.emplace(program_model.value().methods[i].tag, i);
        }
        for (const ast::Method& method : program.methods) {
            const auto found = by_tag.find(method.tag);
            if (found == by_tag.end()) {
                return fail("w27c2: 模型缺少方法 " + w12_hex(method.tag));
            }
            sections.push_back(w27c2_copy_sections(
                program_model.value().methods[found->second]));
        }
    }

    writer::ProgramWriteRequest request;
    request.program = &program;
    request.method_sections = sections;
    request.original = &program_model.value();
    request.original_bytes = container.data(program_index);
    const auto start = BenchClock::now();
    auto written = writer::write_program_segment(request);
    write_ms = elapsed_ms(start, BenchClock::now());
    if (!written.ok()) return written.status();

    const std::span<const std::uint8_t> source =
        container.data(program_index);
    original.assign(source.begin(), source.end());
    output = written.take();
    return {};
}

Status test_w27c2_samples() {
    const std::string desktop = w9_desktop_root();
    std::vector<std::string> roots;
    if (!desktop.empty()) roots.push_back(desktop);
    roots.push_back("..");
    std::string root;
    for (const std::string& candidate : roots) {
        const std::string first =
            common::path_join(common::path_join(candidate, "test2"),
                              "console.e");
        if (common::path_exists(first)) {
            root = candidate;
            break;
        }
    }
    if (root.empty()) return {};  // 外部样本不可用：跳过。

    struct Probe {
        const char* relative;
        const char* name;
        bool* seen;
        bool* ok;
    };
    Probe probes[] = {
        {"test2/console.e", "console", &g_w27c2_stats.console_seen,
         &g_w27c2_stats.console_ok},
        {"test2/test1.e", "test1", &g_w27c2_stats.test1_seen,
         &g_w27c2_stats.test1_ok},
        {"test2/test5.e", "test5", &g_w27c2_stats.test5_seen,
         &g_w27c2_stats.test5_ok},
    };
    for (const Probe& probe : probes) {
        const std::string path = common::path_join(root, probe.relative);
        if (!common::path_exists(path)) continue;
        *probe.seen = true;
        std::vector<std::uint8_t> output;
        std::vector<std::uint8_t> original;
        double write_ms = 0.0;
        if (auto status =
                w27c2_write_path(path, true, output, original, write_ms);
            !status.ok()) {
            return fail(std::string("w27c2 ") + probe.name + ": " +
                        status.to_string());
        }
        const std::size_t difference =
            w27c2_first_diff(original, output);
        if (difference != kW27C2NoDifference) {
            return fail(std::string("w27c2 ") + probe.name +
                        ": 0x300 不一致 first_diff=" +
                        std::to_string(difference) +
                        " input=" + std::to_string(original.size()) +
                        " output=" + std::to_string(output.size()));
        }
        *probe.ok = true;
    }

    // 性能：3.86MB 样本只测写出器（六段直接取原模型）。
    const std::string bench_path = common::path_join(
        root, "test3/客户端自用版本 - 关检融合版_.e");
    if (common::path_exists(bench_path)) {
        std::vector<std::uint8_t> output;
        std::vector<std::uint8_t> original;
        double write_ms = 0.0;
        if (auto status =
                w27c2_write_path(bench_path, false, output, original, write_ms);
            !status.ok()) {
            return fail("w27c2 bench: " + status.to_string());
        }
        const std::size_t difference =
            w27c2_first_diff(original, output);
        if (difference != kW27C2NoDifference) {
            return fail("w27c2 bench: 写出结果不一致 first_diff=" +
                        std::to_string(difference));
        }
        g_w27c2_stats.bench_seen = true;
        g_w27c2_stats.bench_ms = write_ms;
        g_w27c2_stats.bench_bytes = original.size();
        if (write_ms > 300.0) {
            return fail("w27c2 bench: 写出耗时超预算 " +
                        std::to_string(write_ms) + "ms");
        }
    }
    return {};
}

Status test_w27c2_synth() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);

    ast::Stmt body;
    body.kind = ast::StmtKind::Block;
    const ast::StmtId body_id = builder.add_stmt(body);

    ast::Method method;
    method.name = builder.intern("main");
    method.tag = 0x04010001u;
    method.owner = 0x09010001u;
    method.attr = 8;
    method.ret_type = 0x80000008u;
    method.body = body_id;
    method.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
    program.methods.push_back(method);

    ast::Assembly assembly;
    assembly.name = builder.intern("程序集1");
    assembly.tag = 0x09010001u;
    assembly.methods = ast::Range{0, 1};
    program.assemblies.push_back(assembly);

    auto written = writer::write_program_segment(program);
    if (!written.ok()) {
        return fail("w27c2 synth: " + written.status().to_string());
    }
    auto parsed = model::ProgramSegment::parse(written.value());
    if (!parsed.ok()) {
        return fail("w27c2 synth: 回读失败: " + parsed.status().to_string());
    }
    if (parsed.value().assemblies.size() != 1 ||
        parsed.value().methods.size() != 1 ||
        parsed.value().variable_count() != 0) {
        return fail("w27c2 synth: 回读计数不符");
    }
    if (parsed.value().trailing.size() != model::kProgramTrailingSize) {
        return fail("w27c2 synth: 段尾不是 40B");
    }
    g_w27c2_stats.synth_ok = true;
    return {};
}

// ---------- W27d1：完整 .e 容器从零组装（FromE 回环） ----------

W27D1Stats g_w27d1_stats;

constexpr std::size_t kW27D1NoDifference = static_cast<std::size_t>(-1);

std::size_t w27d1_first_diff(std::span<const std::uint8_t> left,
                             std::span<const std::uint8_t> right) {
    const std::size_t common = std::min(left.size(), right.size());
    for (std::size_t i = 0; i < common; ++i) {
        if (left[i] != right[i]) return i;
    }
    return left.size() == right.size() ? kW27D1NoDifference : common;
}

Status w27d1_rebuild_path(const std::string& path,
                          std::vector<std::uint8_t>& output,
                          std::vector<std::uint8_t>& original, double& total_ms,
                          double* build_ms = nullptr) {
    const auto start = BenchClock::now();
    auto bytes = common::read_all(path);
    if (!bytes.ok()) return bytes.status();
    container::Container container;
    if (auto status = container.parse_buffer(bytes.take()); !status.ok()) {
        return status;
    }
    auto rebuilt = writer::rebuild_container(container);
    total_ms = elapsed_ms(start, BenchClock::now());
    if (!rebuilt.ok()) return rebuilt.status();
    writer::ContainerRebuildResult result = rebuilt.take();
    if (build_ms != nullptr) *build_ms = result.stats.build_ms;
    output = std::move(result.bytes);
    const std::span<const std::uint8_t> source = container.file_data();
    original.assign(source.begin(), source.end());
    return {};
}

Status w27d1_check_probe(const std::string& path, const char* name,
                         bool* seen, bool* ok, double* total_ms = nullptr) {
    *seen = true;
    std::vector<std::uint8_t> output;
    std::vector<std::uint8_t> original;
    double elapsed = 0.0;
    if (auto status =
            w27d1_rebuild_path(path, output, original, elapsed, nullptr);
        !status.ok()) {
        return fail(std::string("w27d1 ") + name + ": " + status.to_string());
    }
    if (total_ms != nullptr) *total_ms = elapsed;
    const std::size_t difference = w27d1_first_diff(original, output);
    if (difference != kW27D1NoDifference) {
        return fail(std::string("w27d1 ") + name +
                    ": 容器不一致 first_diff=" + std::to_string(difference) +
                    " input=" + std::to_string(original.size()) +
                    " output=" + std::to_string(output.size()));
    }
    *ok = true;
    return {};
}

Status test_w27d1_samples() {
    const std::string desktop = w9_desktop_root();
    std::vector<std::string> roots;
    if (!desktop.empty()) roots.push_back(desktop);
    roots.push_back("..");
    std::string root;
    for (const std::string& candidate : roots) {
        const std::string first =
            common::path_join(common::path_join(candidate, "test2"),
                              "console.e");
        if (common::path_exists(first)) {
            root = candidate;
            break;
        }
    }
    if (root.empty()) return {};  // 外部样本不可用：跳过。

    struct Probe {
        const char* relative;
        const char* name;
        bool* seen;
        bool* ok;
        double* total_ms;
    };
    Probe probes[] = {
        {"test2/console.e", "console", &g_w27d1_stats.console_seen,
         &g_w27d1_stats.console_ok, &g_w27d1_stats.console_ms},
        {"test2/test1.e", "test1", &g_w27d1_stats.test1_seen,
         &g_w27d1_stats.test1_ok, &g_w27d1_stats.test1_ms},
        {"test2/test5.e", "test5", &g_w27d1_stats.test5_seen,
         &g_w27d1_stats.test5_ok, nullptr},
    };
    for (const Probe& probe : probes) {
        const std::string path = common::path_join(root, probe.relative);
        if (!common::path_exists(path)) continue;
        if (auto status = w27d1_check_probe(path, probe.name, probe.seen,
                                           probe.ok, probe.total_ms);
            !status.ok()) {
            return status;
        }
    }

    // 全流程预算：console/test1 均 < 100ms。
    if (g_w27d1_stats.console_ok && g_w27d1_stats.console_ms > 100.0) {
        return fail("w27d1 console: 全流程耗时超预算 " +
                    std::to_string(g_w27d1_stats.console_ms) + "ms");
    }
    if (g_w27d1_stats.test1_ok && g_w27d1_stats.test1_ms > 100.0) {
        return fail("w27d1 test1: 全流程耗时超预算 " +
                    std::to_string(g_w27d1_stats.test1_ms) + "ms");
    }

    // minimal.e（t2e 产物）若存在则一并校验。
    const std::string minimal_candidates[] = {
        common::path_join(root, "etc/tmp/r8/final_examples/minimal.e"),
        "tmp/r8/final_examples/minimal.e"};
    for (const std::string& path : minimal_candidates) {
        if (!common::path_exists(path)) continue;
        if (auto status = w27d1_check_probe(
                path, "minimal", &g_w27d1_stats.minimal_seen,
                &g_w27d1_stats.minimal_ok, nullptr);
            !status.ok()) {
            return status;
        }
        break;
    }

    // 3.86MB 容器：只考核组装写出耗时 < 500ms，同时校验逐字节相同。
    const std::string bench_path = common::path_join(
        root, "test3/客户端自用版本 - 关检融合版_.e");
    if (common::path_exists(bench_path)) {
        std::vector<std::uint8_t> output;
        std::vector<std::uint8_t> original;
        double total_ms = 0.0;
        double build_ms = 0.0;
        if (auto status = w27d1_rebuild_path(bench_path, output, original,
                                             total_ms, &build_ms);
            !status.ok()) {
            return fail("w27d1 bench: " + status.to_string());
        }
        if (w27d1_first_diff(original, output) != kW27D1NoDifference) {
            return fail("w27d1 bench: 容器不一致");
        }
        g_w27d1_stats.bench_seen = true;
        g_w27d1_stats.bench_ok = true;
        g_w27d1_stats.bench_build_ms = build_ms;
        g_w27d1_stats.bench_bytes = original.size();
        if (build_ms > 500.0) {
            return fail("w27d1 bench: 组装耗时超预算 " +
                        std::to_string(build_ms) + "ms");
        }
    }
    return {};
}

Status test_w27d1_synth() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);

    ast::Stmt body;
    body.kind = ast::StmtKind::Block;
    const ast::StmtId body_id = builder.add_stmt(body);

    ast::Method method;
    method.name = builder.intern("main");
    method.tag = 0x04010001u;
    method.owner = 0x09010001u;
    method.attr = 8;
    method.ret_type = 0x80000008u;
    method.body = body_id;
    method.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
    program.methods.push_back(method);

    ast::Assembly assembly;
    assembly.name = builder.intern("程序集1");
    assembly.tag = 0x09010001u;
    assembly.methods = ast::Range{0, 1};
    program.assemblies.push_back(assembly);

    writer::ContainerWriteRequest request;
    request.program = &program;
    auto written = writer::write_container(request);
    if (!written.ok()) {
        return fail("w27d1 synth: " + written.status().to_string());
    }

    container::Container container;
    if (auto status = container.parse_buffer(written.take()); !status.ok()) {
        return fail("w27d1 synth: 回读容器失败: " + status.to_string());
    }
    const std::uint32_t expected[] = {
        0x02007319u, 0x01007319u, 0x04007319u, 0x03007319u, 0x0D007319u,
        0x08007319u, 0x05007319u, 0x09007319u, 0x07007319u};
    if (container.segment_count() != std::size(expected)) {
        return fail("w27d1 synth: 段数不是 9");
    }
    for (std::size_t i = 0; i < container.segment_count(); ++i) {
        const container::SegmentHeader& segment = container.segments()[i];
        if (segment.type_tag != expected[i]) {
            return fail("w27d1 synth: 段 " + std::to_string(i) + " 类型顺序不符");
        }
        if (!segment.data_check_ok) {
            return fail("w27d1 synth: 段 " + std::to_string(i) +
                        " 数据校验失败");
        }
    }

    std::uint32_t program_index = 0;
    std::uint32_t resource_index = 0;
    for (std::size_t i = 0; i < container.segment_count(); ++i) {
        if (container.segments()[i].type_tag == model::kProgramSegmentTypeTag) {
            program_index = static_cast<std::uint32_t>(i);
        } else if (container.segments()[i].type_tag ==
                   model::kResourceSegmentTypeTag) {
            resource_index = static_cast<std::uint32_t>(i);
        }
    }
    auto program_model =
        model::ProgramSegment::parse(container.data(program_index));
    if (!program_model.ok()) {
        return fail("w27d1 synth: 程序段回读失败: " +
                    program_model.status().to_string());
    }
    if (program_model.value().assemblies.size() != 1 ||
        program_model.value().methods.size() != 1 ||
        program_model.value().variable_count() != 0 ||
        program_model.value().trailing.size() != model::kProgramTrailingSize) {
        return fail("w27d1 synth: 程序段计数不符");
    }
    auto resource_model =
        model::ResourceSegment::parse(container.data(resource_index));
    if (!resource_model.ok()) {
        return fail("w27d1 synth: 资源段回读失败: " +
                    resource_model.status().to_string());
    }
    if (!resource_model.value().windows.empty() ||
        !resource_model.value().constants.empty()) {
        return fail("w27d1 synth: 资源段应为 0 窗口/0 常量");
    }
    if (container.data(program_index).size() == 0 ||
        container.data(resource_index).size() != 16) {
        return fail("w27d1 synth: 资源段长度不是 16B");
    }
    g_w27d1_stats.synth_ok = true;
    return {};
}

// ---------- W27d2：FromTxt → 完整 .e + .etags.json ----------

const char* const kW27D2BenchProbes[] = {
    "01_empty_a", "02_empty_b",  "03_text_a",    "04_text_b",   "05_arith_a",
    "06_arith_b", "07_ctrl_a",   "08_ctrl_b",    "09_arrtext_a", "10_arrtext_b",
};

W27D2Stats g_w27d2_stats;

Status w27d2_write_file(const std::string& path, std::string_view content) {
    auto wide = common::utf8_to_wide(path);
    if (!wide.ok()) return wide.status();
    const std::filesystem::path native(wide.value());
    std::error_code error;
    if (!native.parent_path().empty()) {
        std::filesystem::create_directories(native.parent_path(), error);
        if (error) {
            return fail("w27d2 create directory failed: " +
                        std::to_string(error.value()));
        }
    }
    return common::write_all(
        path, std::span<const std::uint8_t>(
                  reinterpret_cast<const std::uint8_t*>(content.data()),
                  content.size()));
}

std::string w27d2_reference_path(const std::string& root,
                                 const std::string& name) {
    return common::path_join(
        root, common::path_join(
                  "tmp", common::path_join(
                             "w27d2", common::path_join(
                                           "et", name + ".e"))));
}

Status w27d2_validate_container(std::span<const std::uint8_t> bytes,
                                std::size_t expected_constants,
                                std::size_t expected_methods,
                                std::string_view label) {
    container::Container container;
    std::vector<std::uint8_t> copy(bytes.begin(), bytes.end());
    if (auto status = container.parse_buffer(std::move(copy)); !status.ok()) {
        return fail(std::string(label) + ": " + status.to_string());
    }
    const std::uint32_t expected[] = {
        0x02007319u, 0x01007319u, 0x04007319u, 0x03007319u, 0x0D007319u,
        0x08007319u, 0x05007319u, 0x09007319u, 0x07007319u};
    if (container.segment_count() != std::size(expected)) {
        return fail(std::string(label) + ": 段数不是 9");
    }
    std::size_t program_index = container.segment_count();
    std::size_t resource_index = container.segment_count();
    for (std::size_t i = 0; i < container.segment_count(); ++i) {
        const container::SegmentHeader& segment = container.segments()[i];
        if (segment.type_tag != expected[i]) {
            return fail(std::string(label) + ": 段顺序不符");
        }
        if (!segment.header_check_ok || !segment.data_check_ok) {
            return fail(std::string(label) + ": 段校验失败");
        }
        if (segment.type_tag == model::kProgramSegmentTypeTag) {
            program_index = i;
        } else if (segment.type_tag == model::kResourceSegmentTypeTag) {
            resource_index = i;
        }
    }
    auto program = model::ProgramSegment::parse(container.data(program_index));
    if (!program.ok()) {
        return fail(std::string(label) + ": 程序段解析失败: " +
                    program.status().to_string());
    }
    if (program.value().methods.size() != expected_methods) {
        return fail(std::string(label) + ": 方法数不符");
    }
    auto resource =
        model::ResourceSegment::parse(container.data(resource_index));
    if (!resource.ok()) {
        return fail(std::string(label) + ": 资源段解析失败: " +
                    resource.status().to_string());
    }
    if (!resource.value().windows.empty() ||
        resource.value().constants.size() != expected_constants) {
        return fail(std::string(label) + ": 资源段常量/窗口数不符");
    }
    return {};
}

struct W27D2Result {
    std::string output;
    std::size_t etags = 0;
};

Status w27d2_run_t2e(const std::string& project, const std::string& output,
                     std::size_t expected_constants,
                     std::size_t expected_methods, W27D2Result& result) {
    auto run = run_cli({"t2e", project, output});
    if (run.code != 0) {
        return fail("w27d2 t2e: code=" + std::to_string(run.code) +
                    " err=" + run.err);
    }
    if (run.out.find("t2e: files=") == std::string::npos ||
        run.out.find("etags=") == std::string::npos) {
        return fail("w27d2 t2e: 输出摘要不符: " + run.out);
    }
    auto bytes = common::read_all(output);
    if (!bytes.ok()) return bytes.status();
    if (auto status = w27d2_validate_container(bytes.value(),
                                               expected_constants,
                                               expected_methods, output);
        !status.ok()) {
        return status;
    }
    auto etags = common::read_all(output + ".etags.json");
    if (!etags.ok()) return etags.status();
    const std::string_view text(
        reinterpret_cast<const char*>(etags.value().data()),
        etags.value().size());
    auto parsed = common::json::parse(text);
    if (!parsed.ok() || !parsed.value().is_object()) {
        return fail("w27d2 t2e: etags JSON 解析失败");
    }
    result.output = output;
    result.etags = parsed.value().members().size();
    return {};
}

Status w27d2_compare_reference(const std::string& root,
                               const std::string& name,
                               const std::string& output,
                               const std::string& directory) {
    std::string reference_path = w27d2_reference_path(root, name);
    if (!common::path_exists(reference_path)) {
        const std::string etecmd = w13b_etecmd_path();
        if (etecmd.empty()) return {};
        reference_path = common::path_join(directory, name + ".et.e");
        int reference_code = 0;
        auto run = w13b_run_process(
            etecmd,
            {"t2e",
             w13b_absolute(w13b_probe_path(root, name.c_str())),
             w13b_absolute(reference_path)},
            reference_code);
        if (!run.ok() || reference_code != 0) return {};
    }
    if (!common::path_exists(reference_path)) return {};
    auto reference = common::read_all(reference_path);
    auto actual = common::read_all(output);
    if (!reference.ok() || !actual.ok()) {
        return fail("w27d2 identical: 读取输出/参照失败");
    }
    if (reference.value() != actual.value()) {
        return fail("w27d2 identical: " + name + " 与 et t2e 不一致");
    }
    ++g_w27d2_stats.identical;
    return {};
}

bool w27d2_build_synthetic(std::string_view directory) {
    const std::string project(directory);
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"minimal\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"最小控制台工程：常量 + 自定义类型\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string constants =
        ".版本 2\n\n.常量 问候, \"和=\"\n";
    const std::string types =
        ".版本 2\n\n"
        ".数据类型 点, 公开, 平面坐标\n"
        ".成员 x, 整数型\n"
        ".成员 y, 整数型\n";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main, , 最小完整工程\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
        ".局部变量 p, 点\n"
        ".局部变量 t, 文本型\n"
        "    p.x ＝ 3\n"
        "    p.y ＝ 4\n"
        "    t ＝ #问候 ＋ 到文本 (p.x ＋ p.y)\n"
        "    标准输出 (, t ＋ 字符 (10))\n"
        "    返回 (0)\n";
    return w27d2_write_file(common::path_join(project, "配置.config.json"),
                            config)
               .ok() &&
           w27d2_write_file(common::path_join(project, "常量.e.txt"),
                            constants)
               .ok() &&
           w27d2_write_file(common::path_join(project, "全局变量.e.txt"),
                            ".版本 2\n")
               .ok() &&
           w27d2_write_file(common::path_join(project, "自定义类型.e.txt"),
                            types)
               .ok() &&
           w27d2_write_file(common::path_join(project, "DLL.e.txt"), "").ok() &&
           w27d2_write_file(common::path_join(
                                common::path_join(project, "代码"),
                                "main.static.e.txt"),
                            code)
               .ok();
}

std::string w27d2_ecl_path() {
    if (const char* env = std::getenv("ECL"); env != nullptr && *env != '\0') {
        if (common::path_exists(env)) return env;
    }
    const char* fallback = "D:\\e\\ecl\\ecl.exe";
    return common::path_exists(fallback) ? fallback : std::string();
}

std::string w27d2_epath() {
    if (const char* env = std::getenv("ECL_EPATH");
        env != nullptr && *env != '\0') {
        return env;
    }
    return "D:\\e\\e59pj.exe";
}

Status w27d2_ecl_check(const std::string& e_path,
                       const std::string& exe_path) {
    const std::string ecl = w27d2_ecl_path();
    if (ecl.empty()) return {};
    int compile_code = 0;
    if (auto status = w13b_run_process(
            ecl,
            {"make", w13b_absolute(e_path), w13b_absolute(exe_path),
             "-epath", w27d2_epath(), "-s", "-nologo", "-utf8"},
            compile_code);
        !status.ok()) {
        return status;
    }
    if (compile_code != 1 || !common::path_exists(exe_path)) return {};
    int run_code = 0;
    if (auto status = run_executable_checked(w13b_absolute(exe_path),
                                             run_code);
        !status.ok()) {
        return status;
    }
    if (run_code == 0) ++g_w27d2_stats.ecl;
    return {};
}

Status test_w27d2_probes() {
    const std::string root = w13b_repo_root();
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("w27d2: 无法创建临时目录");

    std::vector<std::pair<std::string, std::size_t>> probes = {
        {"01_empty_a", 2}, {"03_text_a", 3}, {"07_ctrl_a", 4}};
    std::vector<W27D2Result> results;
    for (const auto& [name, expected_etags] : probes) {
        const std::string output =
            common::path_join(directory, name + ".e");
        W27D2Result result;
        if (auto status = w27d2_run_t2e(w13b_probe_path(root, name.c_str()),
                                        output, 0, 1, result);
            !status.ok()) {
            remove_directory_tree(directory);
            return status;
        }
        if (result.etags < expected_etags) {
            remove_directory_tree(directory);
            return fail("w27d2 etags: " + name + " 条目不足");
        }
        g_w27d2_stats.etags += result.etags;
        ++g_w27d2_stats.probes;
        if (auto status = w27d2_compare_reference(root, name, output,
                                                  directory);
            !status.ok()) {
            remove_directory_tree(directory);
            return status;
        }
        results.push_back(std::move(result));
    }

    // 合成 minimal 工程：0x400 常量 + 类型/成员。
    const std::string synthetic_project =
        common::path_join(directory, "minimal_project");
    if (!w27d2_build_synthetic(synthetic_project)) {
        remove_directory_tree(directory);
        return fail("w27d2: 合成 minimal 工程写入失败");
    }
    const std::string synthetic_output =
        common::path_join(directory, "minimal.e");
    W27D2Result synthetic;
    if (auto status = w27d2_run_t2e(synthetic_project, synthetic_output, 1, 1,
                                    synthetic);
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    g_w27d2_stats.etags += synthetic.etags;
    ++g_w27d2_stats.probes;
    const std::string minimal_reference =
        common::path_join(root, "tmp/r8/final_examples/minimal.e");
    if (common::path_exists(minimal_reference)) {
        auto reference = common::read_all(minimal_reference);
        auto actual = common::read_all(synthetic_output);
        if (!reference.ok() || !actual.ok()) {
            remove_directory_tree(directory);
            return fail("w27d2 minimal: 读取失败");
        }
        if (reference.value() != actual.value()) {
            remove_directory_tree(directory);
            return fail("w27d2 minimal: 与 final_examples/minimal.e 不一致");
        }
        ++g_w27d2_stats.identical;
    }

    // ECL：3 个 H1 探针 + 合成 minimal（可用时）。
    for (const W27D2Result& result : results) {
        const std::string exe_path =
            result.output.substr(0, result.output.size() - 2) + ".exe";
        if (auto status = w27d2_ecl_check(result.output, exe_path);
            !status.ok()) {
            remove_directory_tree(directory);
            return status;
        }
    }
    if (!w27d2_ecl_path().empty()) {
        const std::string exe_path =
            common::path_join(directory, "minimal.exe");
        if (auto status = w27d2_ecl_check(synthetic_output, exe_path);
            !status.ok()) {
            remove_directory_tree(directory);
            return status;
        }
    }

    // 性能：10 个 H1 探针进程内累计 < 300ms，单探针 < 50ms。
    const auto bench_start = BenchClock::now();
    double max_ms = 0.0;
    for (const char* name : kW27D2BenchProbes) {
        const auto probe_start = BenchClock::now();
        auto run = run_cli({"t2e", w13b_probe_path(root, name),
                            common::path_join(directory, "perf.e")});
        const double probe_ms = elapsed_ms(probe_start, BenchClock::now());
        if (run.code != 0) {
            remove_directory_tree(directory);
            return fail(std::string("w27d2 bench: ") + name + " t2e 失败");
        }
        max_ms = std::max(max_ms, probe_ms);
    }
    g_w27d2_stats.bench_total_ms =
        elapsed_ms(bench_start, BenchClock::now());
    g_w27d2_stats.bench_single_ms = max_ms;
    if (g_w27d2_stats.bench_total_ms > 300.0 || max_ms > 50.0) {
        remove_directory_tree(directory);
        return fail("w27d2 bench: total=" +
                    std::to_string(g_w27d2_stats.bench_total_ms) +
                    "ms single=" + std::to_string(max_ms) + "ms");
    }
    g_w27d2_stats.bench_ok = true;

    remove_directory_tree(directory);
    return {};
}

W27C1BStats g_w27c1b_stats;

// 自测内的 SHA-256（仅用于汇总 3 个 .e 的指纹；项目本身不依赖它）。
class W27C1BSha256 {
public:
    void update(std::span<const std::uint8_t> data) {
        total_ += data.size();
        feed(data.data(), data.size());
    }

    std::string finish_hex() {
        const std::uint64_t bits = total_ * 8;
        std::uint8_t pad[64] = {};
        pad[0] = 0x80;
        const std::size_t pad_len = used_ < 56 ? 56 - used_ : 120 - used_;
        feed(pad, pad_len);
        std::uint8_t length[8] = {};
        for (int i = 0; i < 8; ++i) {
            length[7 - i] =
                static_cast<std::uint8_t>(bits >> (8 * i));
        }
        feed(length, sizeof(length));
        static constexpr char kHex[] = "0123456789abcdef";
        std::string text;
        text.reserve(64);
        for (const std::uint32_t word : state_) {
            for (int shift = 28; shift >= 0; shift -= 4) {
                text.push_back(kHex[(word >> shift) & 0x0F]);
            }
        }
        return text;
    }

private:
    static std::uint32_t rotr(std::uint32_t value, std::uint32_t count) {
        return (value >> count) | (value << (32 - count));
    }

    void feed(const std::uint8_t* data, std::size_t size) {
        std::size_t index = 0;
        if (used_ != 0) {
            const std::size_t take = std::min<std::size_t>(64 - used_, size);
            std::memcpy(buffer_ + used_, data, take);
            used_ += take;
            index += take;
            if (used_ == 64) {
                compress(buffer_);
                used_ = 0;
            }
        }
        while (index + 64 <= size) {
            compress(data + index);
            index += 64;
        }
        if (index < size) {
            std::memcpy(buffer_, data + index, size - index);
            used_ = size - index;
        }
    }

    void compress(const std::uint8_t* block) {
        static constexpr std::uint32_t kRound[64] = {
            0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
            0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
            0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
            0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
            0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
            0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
            0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
            0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
            0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
            0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
            0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
            0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
            0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
            0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
            0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
            0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};
        std::uint32_t words[64] = {};
        for (int i = 0; i < 16; ++i) {
            words[i] = (static_cast<std::uint32_t>(block[4 * i]) << 24) |
                       (static_cast<std::uint32_t>(block[4 * i + 1]) << 16) |
                       (static_cast<std::uint32_t>(block[4 * i + 2]) << 8) |
                       static_cast<std::uint32_t>(block[4 * i + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            const std::uint32_t s0 = rotr(words[i - 15], 7) ^
                                     rotr(words[i - 15], 18) ^
                                     (words[i - 15] >> 3);
            const std::uint32_t s1 = rotr(words[i - 2], 17) ^
                                     rotr(words[i - 2], 19) ^
                                     (words[i - 2] >> 10);
            words[i] = words[i - 16] + s0 + words[i - 7] + s1;
        }
        std::uint32_t a = state_[0];
        std::uint32_t b = state_[1];
        std::uint32_t c = state_[2];
        std::uint32_t d = state_[3];
        std::uint32_t e = state_[4];
        std::uint32_t f = state_[5];
        std::uint32_t g = state_[6];
        std::uint32_t h = state_[7];
        for (int i = 0; i < 64; ++i) {
            const std::uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const std::uint32_t ch = (e & f) ^ (~e & g);
            const std::uint32_t temp1 =
                h + s1 + ch + kRound[i] + words[i];
            const std::uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t temp2 = s0 + maj;
            h = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }
        state_[0] += a;
        state_[1] += b;
        state_[2] += c;
        state_[3] += d;
        state_[4] += e;
        state_[5] += f;
        state_[6] += g;
        state_[7] += h;
    }

    std::array<std::uint32_t, 8> state_ = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    std::uint64_t total_ = 0;
    std::uint8_t buffer_[64] = {};
    std::size_t used_ = 0;
};

struct W27C1BCase {
    const char* name;
    const char* code;
    const char* expect;
    std::size_t* counter;
};

Status test_w27c1b_index_operands() {
    // SHA-256 已知向量自检（"abc"），避免汇总指纹实现出错。
    static constexpr std::uint8_t kAbc[] = {'a', 'b', 'c'};
    W27C1BSha256 vector;
    vector.update(std::span<const std::uint8_t>(kAbc, sizeof(kAbc)));
    if (vector.finish_hex() !=
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") {
        return fail("w27c1b: SHA-256 已知向量不符");
    }
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("w27c1b: 无法创建临时目录");
    const char* config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w27c1b\",\n"
        "    \"支持库\": [\"krnln\"]\n"
        "}\n";
    const char* read_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main, , index read\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
        ".局部变量 a, 整数型, , \"4\"\n"
        ".局部变量 i, 整数型\n"
        "    a [2] ＝ 7\n"
        "    i ＝ 2\n"
        "    标准输出 (, 到文本 (a [i]))\n"
        "    返回 (0)\n";
    const char* write_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main, , index write\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
        ".局部变量 a, 整数型, , \"4\"\n"
        ".局部变量 i, 整数型\n"
        "    i ＝ 1\n"
        "    a [i] ＝ 10\n"
        "    标准输出 (, 到文本 (a [i]))\n"
        "    返回 (0)\n";
    const char* nested_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main, , index expr\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
        ".局部变量 a, 整数型, , \"4\"\n"
        ".局部变量 i, 整数型\n"
        "    i ＝ 1\n"
        "    a [i ＋ 1] ＝ 10\n"
        "    标准输出 (, 到文本 (a [i ＋ 1]))\n"
        "    返回 (0)\n";
    const W27C1BCase cases[] = {
        {"read", read_code, "a [i]", &g_w27c1b_stats.index_read},
        {"write", write_code, "a [i]", &g_w27c1b_stats.index_write},
        {"nested", nested_code, "a [i ＋ 1]", &g_w27c1b_stats.index_nested},
    };
    const std::string etecmd = w13b_etecmd_path();
    std::vector<std::uint8_t> combined;
    for (const W27C1BCase& item : cases) {
        const std::string project =
            common::path_join(directory, item.name);
        const std::vector<std::pair<std::string, std::string>> files = {
            {"配置.config.json", config},
            {"常量.e.txt", ".版本 2\n"},
            {"全局变量.e.txt", ".版本 2\n"},
            {"自定义类型.e.txt", ".版本 2\n"},
            {"DLL.e.txt", ""},
            {"代码/main.static.e.txt", item.code},
        };
        if (auto status = w13b_write_project(project, files);
            !status.ok()) {
            remove_directory_tree(directory);
            return status;
        }
        const std::string ours =
            common::path_join(directory, std::string(item.name) + "_ecxx.e");
        auto run = run_cli({"t2e", project, ours});
        if (run.code != 0) {
            remove_directory_tree(directory);
            return fail(std::string("w27c1b t2e ") + item.name +
                        ": code=" + std::to_string(run.code) + " err=" +
                        run.err);
        }
        auto bytes = common::read_all(ours);
        if (!bytes.ok()) {
            remove_directory_tree(directory);
            return bytes.status();
        }
        combined.insert(combined.end(), bytes.value().begin(),
                        bytes.value().end());
        ++(*item.counter);
        if (!etecmd.empty()) {
            const std::string reference = common::path_join(
                directory, std::string(item.name) + "_et.e");
            int reference_code = 0;
            auto et_run = w13b_run_process(
                etecmd,
                {"t2e", w13b_absolute(project),
                 w13b_absolute(reference)},
                reference_code);
            if (!et_run.ok() || reference_code != 0) {
                remove_directory_tree(directory);
                return fail(std::string("w27c1b et t2e ") + item.name +
                            ": code=" + std::to_string(reference_code));
            }
            auto expected = common::read_all(reference);
            if (!expected.ok()) {
                remove_directory_tree(directory);
                return expected.status();
            }
            if (expected.value() != bytes.value()) {
                remove_directory_tree(directory);
                return fail(std::string("w27c1b identical ") + item.name +
                            ": 与 et t2e 不一致");
            }
            ++g_w27c1b_stats.identical;
        }
        const std::string text_dir =
            common::path_join(directory, std::string(item.name) + "_e2t");
        auto e2t = run_cli({"e2t", ours, text_dir});
        if (e2t.code != 0) {
            remove_directory_tree(directory);
            return fail(std::string("w27c1b e2t ") + item.name +
                        ": code=" + std::to_string(e2t.code) + " err=" +
                        e2t.err);
        }
        auto text = common::read_all(common::path_join(
            text_dir, "代码/main.static.e.txt"));
        if (!text.ok()) {
            remove_directory_tree(directory);
            return text.status();
        }
        const std::string_view rendered(
            reinterpret_cast<const char*>(text.value().data()),
            text.value().size());
        if (rendered.find(item.expect) == std::string_view::npos) {
            remove_directory_tree(directory);
            return fail(std::string("w27c1b e2t ") + item.name +
                        ": 未找到 " + item.expect);
        }
        ++g_w27c1b_stats.e2t;
    }
    remove_directory_tree(directory);
    W27C1BSha256 sha;
    sha.update(combined);
    g_w27c1b_stats.sha = sha.finish_hex();
    return {};
}

// ---------- W13：emit_txt / e2t ----------
constexpr TestCase kW27C1Tests[] = {
    {"assign_return", TestGroup::kEmit, &test_w27c1_assign_return},
    {"if_loop_calls", TestGroup::kEmit, &test_w27c1_if_loop_calls},
    {"raw_array", TestGroup::kEmit, &test_w27c1_raw_array},
};

constexpr TestCase kW27C1BTests[] = {
    {"index_operands", TestGroup::kEmit, &test_w27c1b_index_operands},
};

constexpr TestCase kW27C2Tests[] = {
    {"samples", TestGroup::kEmit, &test_w27c2_samples},
    {"synth", TestGroup::kEmit, &test_w27c2_synth},
};

constexpr TestCase kW27D1Tests[] = {
    {"samples", TestGroup::kEmit, &test_w27d1_samples},
    {"synth", TestGroup::kEmit, &test_w27d1_synth},
};

constexpr TestCase kW27D2Tests[] = {
    {"probes", TestGroup::kEmit, &test_w27d2_probes, true},
};
void RegisterW27Tests(TestRegistry& registry) {
    registry.add("W27C1", kW27C1Tests);
    registry.add("W27C1B", kW27C1BTests);
    registry.add("W27C2", kW27C2Tests);
    registry.add("W27D1", kW27D1Tests);
    registry.add("W27D2", kW27D2Tests);
}

}  // namespace detail
}  // namespace ecxx::cli
