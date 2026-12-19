// ecxx — parse_txt 语句/块解析（批 53 从 parse_txt.cpp 原样拆出）。
#include "text/parse_txt_internal.h"

namespace ecxx::text {
namespace {

// 块嵌套深度上限：真实源码通常 <50，256 足以覆盖且远低于栈耗尽点。
constexpr int kMaxBlockDepth = 256;

struct BlockDepthGuard {
    explicit BlockDepthGuard(int& depth) : depth_(depth) { ++depth_; }
    ~BlockDepthGuard() { --depth_; }
    BlockDepthGuard(const BlockDepthGuard&) = delete;
    BlockDepthGuard& operator=(const BlockDepthGuard&) = delete;

private:
    int& depth_;
};

}  // namespace

void write_u32(std::vector<std::uint8_t>& bytes, std::size_t offset,
               std::uint32_t value) {
    bytes[offset] = static_cast<std::uint8_t>(value & 0xFFu);
    bytes[offset + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFFu);
    bytes[offset + 2] = static_cast<std::uint8_t>((value >> 16) & 0xFFu);
    bytes[offset + 3] = static_cast<std::uint8_t>((value >> 24) & 0xFFu);
}

StmtId ProjectParser::add_raw_stmt(std::string_view line,
                                   const ParseContext& ctx,
                                   std::string message) {
    ++raw_lines_;
    std::string payload;
    auto gbk = common::utf8_to_gbk(line);
    if (gbk.ok()) {
        payload = gbk.take();
    } else {
        payload.assign(line);
    }
    // emit_txt 识别的 flags=0x40 文本代码行布局（GBK + NUL + 零域 + 36 01）。
    // 按最终大小 resize 后按偏移写入：GCC 14 在 32 位 -O3 下对
    // `reserve(动态长度) + push_back` 的 `std::vector::_M_realloc_append`
    // 异常清理死路径会误报 -Wfree-nonheap-object；这里不经过 push_back，
    // 容量/偏移显式对应，无重分配也无手工释放。
    std::vector<std::uint8_t> bytes(13 + payload.size() + 7);
    std::size_t at = 0;
    bytes[at++] = 0x6A;
    write_u32(bytes, at, 0);
    at += 4;
    bytes[at++] = 0xFF;
    bytes[at++] = 0xFF;
    bytes[at++] = 0x40;
    bytes[at++] = 0x00;
    write_u32(bytes, at, static_cast<std::uint32_t>(payload.size() + 1));
    at += 4;
    std::memcpy(bytes.data() + at, payload.data(), payload.size());
    at += payload.size();
    bytes[at++] = 0;
    write_u32(bytes, at, 0);
    at += 4;
    bytes[at++] = 0x36;
    bytes[at++] = 0x01;

    Stmt stmt;
    stmt.kind = StmtKind::TextCode;
    stmt.loc.file_id = ctx.file_id;
    stmt.loc.line = ctx.line;
    stmt.loc.column = ctx.column;
    stmt.loc.byte_offset = ctx.byte_offset;
    stmt.text = builder_.intern(line);
    stmt.kids = builder_.add_blob(
        std::span<const std::uint8_t>(bytes.data(), bytes.size()));
    result_.program.diagnostics.push_back(
        {5, ctx.line, ctx.method,
         std::string(kParseDisguisedCode) + ": " + message});
    warn(std::string(), ctx,
         std::string(kParseDisguisedCode) +
             ": 无法解析的行已按原文保留（无 TAG 文本行）[" + loc_label(ctx) +
             "]",
         false);
    return builder_.add_stmt(stmt);
}

// ---------- 变量/声明 ----------

void ProjectParser::parse_method_body(MethodState& state,
                                      const SourceFile& file,
                                      std::size_t begin, std::size_t end) {
    active_method_ = state.method_index;
    Method& method = result_.program.methods[state.method_index];
    std::uint32_t params_begin =
        static_cast<std::uint32_t>(result_.program.vars.size());
    for (const VarDecl& param : state.params) {
        push_var(param);
        method_scopes_[state.method_index][
            std::string(ast::string_at(result_.program, param.name))] =
            param.tag;
    }
    method.params.begin = params_begin;
    method.params.count = static_cast<std::uint32_t>(
        result_.program.vars.size() - params_begin);
    std::uint32_t locals_begin =
        static_cast<std::uint32_t>(result_.program.vars.size());
    for (const VarDecl& local : state.locals) {
        push_var(local);
        method_scopes_[state.method_index][
            std::string(ast::string_at(result_.program, local.name))] =
            local.tag;
    }
    method.locals.begin = locals_begin;
    method.locals.count = static_cast<std::uint32_t>(
        result_.program.vars.size() - locals_begin);

    if (current_module_ != 0) {
        // R10-5：模块文本是纯声明（方法体行数为 0）。官方 `.e` 的声明桩
        // 是 `Block{Empty}` → seg0=4B、seg5=19B；不解析任何正文行。
        const StmtId empty = add_empty_stmt(method.loc);
        Stmt block;
        block.kind = StmtKind::Block;
        block.loc = method.loc;
        block.kids = builder_.add_stmt_children(
            std::span<const StmtId>(&empty, 1));
        result_.program.methods[state.method_index].body =
            builder_.add_stmt(block);
        active_method_ = 0;
        return;
    }

    // 方法范围尾部的空行：
    // - 若后面还有边界行（下一个 `.子程序/.程序集/...`，或混写切片后面
    //   仍有原文行），紧邻边界的恰好 1 个空行是 `ecxx e2t` 输出的方法
    //   分隔空行，跳过它；其余尾部空行都是方法体 Empty，由 parse_block
    //   还原（连续 Empty 不再折叠，保留 1:1 数量）；
    // - 若方法在文件尾（end == file.lines.size() 且切片到原文末尾），没有
    //   分隔空行，尾部空行全部是方法体 Empty（非严格 e2t 往返保真）。
    std::size_t body_end = end;
    const bool has_boundary_after =
        end < file.lines.size() || !file.source_tail;
    if (has_boundary_after && body_end > begin &&
        trim_left(file.lines[body_end - 1]).empty()) {
        --body_end;  // 只跳过 1 个方法间分隔空行
    }
    std::size_t index = begin;
    std::vector<StmtId> statements;
    // 声明区（`.子程序` 之后、最后一条声明之前）的注释行：它们落在
    // body_begin 之前，正常循环会跳过。这里作为方法体前导 Comment 补回，
    // 保持与官方 `.e` 的 seg5/seg0 一致（todesk `解密` 少 2 条注释）。
    // 行号 >= begin 的注释已包含在 parse_block 的范围内，跳过避免重复。
    if (!state.leading_comments.empty()) {
        statements.reserve(state.leading_comments.size());
        for (const std::size_t line : state.leading_comments) {
            if (line >= begin || line >= file.lines.size()) continue;
            const std::string_view raw_left = trim_left(file.lines[line]);
            if (raw_left.empty() || raw_left.front() != '\'') continue;
            std::string_view note = raw_left.substr(1);
            if (!note.empty() && note.front() == ' ') note.remove_prefix(1);
            while (!note.empty() && ascii_space(note.back())) {
                note.remove_suffix(1);
            }
            begin_line(file, line);
            statements.push_back(add_comment_stmt(note, context_loc()));
        }
    }
    std::vector<StmtId> body_stmts = parse_block(file, index, body_end, {});
    statements.insert(statements.end(), body_stmts.begin(), body_stmts.end());
    Stmt block;
    block.kind = StmtKind::Block;
    block.loc = method.loc;
    block.kids = builder_.add_stmt_children(
        std::span<const StmtId>(statements.data(), statements.size()));
    result_.program.methods[state.method_index].body =
        builder_.add_stmt(block);
    active_method_ = 0;
}

std::vector<StmtId> ProjectParser::parse_block(
    const SourceFile& file, std::size_t& index, std::size_t end,
    const std::vector<std::string>& stops) {
    std::vector<StmtId> statements;
    if (index >= end) return statements;
    if (block_depth_ >= kMaxBlockDepth) {
        // 深度攻击/异常输入：不再递归。保留当前行为一条原文行并跳过本方法
        // 其余行，避免 32 位默认栈被深层块打爆；由严格检查报告伪装代码。
        begin_line(file, index);
        statements.push_back(add_raw_stmt(
            trim_left(file.lines[index]), context_,
            "块嵌套深度超过上限 " + std::to_string(kMaxBlockDepth) +
                "（疑似异常输入），其余行未解析"));
        index = end;
        return statements;
    }
    BlockDepthGuard depth_guard(block_depth_);
    // `.语句标志 <flags>`：e2t 在 6A 语句前按需输出，下一语句创建后回填
    // NodeExtra.flags（含 flags&1 的段 0 额外登记）。标记行本身不是语句。
    std::optional<std::uint32_t> pending_flags;
    ParseContext pending_flags_ctx;
    const auto apply_pending_flags = [&](StmtId id) {
        if (!pending_flags.has_value()) return;
        const std::uint32_t value = *pending_flags;
        pending_flags.reset();
        ast::Stmt* stmt = ast::stmt_at(result_.program, id);
        if (stmt == nullptr) return;
        if (stmt->kind == StmtKind::CallStmt) {
            const Ref* ref = ast::ref_at(result_.program, stmt->ref);
            if (ref != nullptr && ref->lib == kLibEmpty) {
                warn(std::string(), pending_flags_ctx,
                     ".语句标志 不能修饰 [空块]/文本代码行，已丢弃", false);
                return;
            }
        }
        if (stmt->extra != 0 &&
            stmt->extra <= result_.program.arena.extras.size()) {
            result_.program.arena.extras[stmt->extra - 1].flags =
                static_cast<std::uint16_t>(value);
        } else {
            ast::NodeExtra extra;
            extra.flags = static_cast<std::uint16_t>(value);
            stmt->extra = builder_.add_extra(extra);
        }
    };
    const auto discard_pending_flags = [&](std::string_view where) {
        if (!pending_flags.has_value()) return;
        pending_flags.reset();
        warn(std::string(), pending_flags_ctx,
             std::string(".语句标志 后不能是") + std::string(where) +
                 "，已丢弃",
             false);
    };
    while (index < end) {
        const std::string_view raw = file.lines[index];
        const std::string_view trimmed = trim_left(raw);
        begin_line(file, index);
        if (trimmed.empty()) {
            // 方法体（含块内）的空行对应官方 IDE `.e` 的 19B 空语句
            // （`6A 00000000 FFFF … 3601`）：IDE 把用户输入的每个空行保存成
            // 一条 Empty。`ecxx e2t` 非严格模式也把 Empty 渲染成空行，因此
            // t2e 必须把它还原为 Empty，否则 seg0/seg5 比原始 `.e` 短，
            // 流程线/块范围会把后续语句错位。方法之间的分隔空行（边界前
            // 恰 1 个）已在 parse_method_body 里裁掉，不会到达这里；方法
            // 尾部/文件尾的方法体空行保留到达这里成为 Empty。
            const StmtId empty_id = add_empty_stmt(context_loc());
            statements.push_back(empty_id);
            apply_pending_flags(empty_id);
            ++index;
            continue;
        }
        if (trimmed.front() == '\'') {
            // 注释文本只去掉 `'` 后恰好一个前导空格（无则不去），再裁尾部
            // 空白。这样 note " x" → 渲染 `'  x` → 解析回 " x"，前导空格
            // 不再逐条丢 1B（strict 回环 `时钟延时` 的 −3B 根因）。
            std::string_view note = trimmed.substr(1);
            if (!note.empty() && note.front() == ' ') note.remove_prefix(1);
            while (!note.empty() && ascii_space(note.back())) {
                note.remove_suffix(1);
            }
            const StmtId comment_id =
                add_comment_stmt(note, context_loc());
            statements.push_back(comment_id);
            // 注释行按 6A lib=FFFF 编码，文本不承载其 flags；e2t 也不会
            // 在注释前输出 `.语句标志`，出现即视为错位并丢弃。
            discard_pending_flags("注释行");
            ++index;
            continue;
        }
        Directive directive;
        if (!split_directive(trimmed, directive)) {
            const StmtId id = parse_statement(file, index);
            statements.push_back(id);
            apply_pending_flags(id);
            ++index;
            continue;
        }
        if (directive.name == "语句标志") {
            std::string_view text = trim(directive.rest);
            std::uint32_t value = 0;
            int base = 10;
            if (text.size() > 2 && text[0] == '0' &&
                (text[1] == 'x' || text[1] == 'X')) {
                text.remove_prefix(2);
                base = 16;
            }
            bool ok = !text.empty();
            for (const char ch : text) {
                int digit = -1;
                if (ch >= '0' && ch <= '9') digit = ch - '0';
                else if (base == 16 && ch >= 'a' && ch <= 'f')
                    digit = ch - 'a' + 10;
                else if (base == 16 && ch >= 'A' && ch <= 'F')
                    digit = ch - 'A' + 10;
                if (digit < 0 || value > (0xFFFFFFFFu - digit) / base) {
                    ok = false;
                    break;
                }
                value = value * static_cast<std::uint32_t>(base) +
                        static_cast<std::uint32_t>(digit);
            }
            if (!ok) {
                warn(std::string(), context_,
                     ".语句标志 数值无效: " + std::string(directive.rest),
                     false);
            } else {
                pending_flags = value;
                pending_flags_ctx = context_;
            }
            ++index;
            continue;
        }
        if (directive.name == "空语句") {
            // e2t 对 IDE `.e` 中 19B 空语句（6A 00000000 FFFF … 3601）
            // 的显式标记；普通空行仍不产生语句。
            const StmtId empty_id = add_empty_stmt(context_loc());
            statements.push_back(empty_id);
            apply_pending_flags(empty_id);
            ++index;
            continue;
        }
        if (is_block_stop(trimmed, stops)) {
            discard_pending_flags("块尾");
            return statements;
        }
        if (directive.name == "如果") {
            discard_pending_flags("块语句 .如果");
            statements.push_back(parse_if(file, index, end, false));
            continue;
        }
        if (directive.name == "如果真") {
            discard_pending_flags("块语句 .如果真");
            statements.push_back(parse_if(file, index, end, true));
            continue;
        }
        if (directive.name == "判断开始") {
            discard_pending_flags("块语句 .判断开始");
            statements.push_back(parse_judge(file, index, end));
            continue;
        }
        if (directive.name == "判断循环首" ||
            directive.name == "循环判断首" ||
            directive.name == "计次循环首" ||
            directive.name == "变量循环首") {
            discard_pending_flags("块语句循环首");
            statements.push_back(
                parse_loop(file, index, end, directive.name));
            continue;
        }
        if (directive.name == "跳出循环" || directive.name == "到循环尾") {
            std::vector<ExprId> args;
            if (!parse_list_text(extract_parens(directive.rest), args)) {
                statements.push_back(add_raw_stmt(
                    trimmed, context_, "循环控制语句参数解析失败"));
                ++index;
                continue;
            }
            Stmt stmt;
            const bool is_break = directive.name == "跳出循环";
            stmt.kind = is_break ? StmtKind::Break : StmtKind::Continue;
            stmt.loc = context_loc();
            Ref ref;
            ref.kind = RefKind::Core;
            ref.tag = is_break ? 12u : 11u;
            ref.name = builder_.intern(is_break ? "core#12" : "core#11");
            ref.bound = 0;
            stmt.ref = builder_.add_ref(ref, stmt.loc);
            stmt.kids = builder_.add_expr_children(
                std::span<const ExprId>(args.data(), args.size()));
            const StmtId loop_ctl_id = builder_.add_stmt(stmt);
            statements.push_back(loop_ctl_id);
            apply_pending_flags(loop_ctl_id);
            ++index;
            continue;
        }
        // W13c：块尾/分支标记出现在不匹配的块内 → 块头错位/嵌套不匹配。
        if (is_block_tail_name(directive.name)) {
            warn(std::string(), context_,
                 std::string(kParseBlockInvalid) + ": 块头/块尾错位：." +
                     directive.name + " 不属于当前块（期望 " +
                     join_stops(stops) + "）[" + loc_label(context_) + "]",
                 false);
        }
        const StmtId raw_id = add_raw_stmt(
            trimmed, context_, "未知或位置错误的指令: ." + directive.name);
        statements.push_back(raw_id);
        apply_pending_flags(raw_id);
        ++index;
    }
    if (pending_flags.has_value()) discard_pending_flags("文件结尾");
    return statements;
}

StmtId ProjectParser::parse_if(const SourceFile& file, std::size_t& index,
                               std::size_t end, bool if_true) {
    const std::size_t header_index = index;
    const std::string_view raw = file.lines[index];
    const std::size_t comment = find_statement_comment(raw);
    const std::string note = take_comment_text(raw, comment);
    std::string_view code =
        raw.substr(0, comment == std::string_view::npos ? raw.size() : comment);
    const std::string_view trimmed = trim_left(code);
    begin_line(file, header_index);
    const ast::SourceLoc header_loc = context_loc();
    Directive directive;
    (void)split_directive(trimmed, directive);
    std::vector<ExprId> cond_args;
    if (!parse_list_text(extract_parens(directive.rest), cond_args)) {
        warn(std::string(), context_, "条件表达式解析失败", false);
        cond_args.clear();
    }
    ++index;
    std::vector<StmtId> then_statements;
    std::vector<StmtId> else_statements;
    bool had_else = false;
    const std::vector<std::string> stops =
        if_true ? std::vector<std::string>{"如果真结束"}
                : std::vector<std::string>{"否则", "如果结束"};
    then_statements = parse_block(file, index, end, stops);
    if (!if_true && index < end) {
        Directive current;
        if (split_directive(trim_left(file.lines[index]), current) &&
            current.name == "否则") {
            had_else = true;
            ++index;
            else_statements =
                parse_block(file, index, end, {"如果结束"});
        }
    }
    // IDE 源码形态：块体不允许为空。`.如果/.如果真` 的 then/else 体没有
    // 语句时，官方 IDE 会保存一条 19B 空语句（e2t 渲染为空行）；缺少它时
    // 反编译/回编的 `.e` 流程线会错位（用户实测 `.默认` 后无空行）。
    if (!strict_ && then_statements.empty()) {
        then_statements.push_back(add_empty_stmt(context_loc()));
    }
    if (!strict_ && had_else && else_statements.empty()) {
        else_statements.push_back(add_empty_stmt(context_loc()));
    }
    ParseContext header_ctx = context_at(file, header_index);
    const std::string if_invalid_message =
        std::string(kParseBlockInvalid) + ": " +
        (if_true ? "未闭合的 .如果真（缺少 .如果真结束）"
                 : "未闭合的 .如果（缺少 .如果结束）") +
        " [" + loc_label(header_ctx) + "]";
    if (index < end) {
        Directive current;
        if (split_directive(trim_left(file.lines[index]), current) &&
            (current.name == (if_true ? "如果真结束" : "如果结束"))) {
            ++index;
        } else {
            warn(std::string(), header_ctx, if_invalid_message, false);
        }
    } else {
        warn(std::string(), header_ctx, if_invalid_message, false);
    }
    Stmt stmt;
    stmt.kind = if_true ? StmtKind::IfTrue : StmtKind::If;
    stmt.loc = header_loc;
    stmt.kids = builder_.add_expr_children(
        std::span<const ExprId>(cond_args.data(), cond_args.size()));
    stmt.kids2 = builder_.add_stmt_children(
        std::span<const StmtId>(then_statements.data(), then_statements.size()));
    stmt.kids3 = builder_.add_stmt_children(
        std::span<const StmtId>(else_statements.data(), else_statements.size()));
    stmt.aux = had_else ? 0u : ast::kNoOffset;
    stmt.text = builder_.intern(note);
    return builder_.add_stmt(stmt);
}

StmtId ProjectParser::parse_judge(const SourceFile& file, std::size_t& index,
                                  std::size_t end) {
    const std::size_t header_index = index;
    const std::string_view raw = file.lines[index];
    const std::size_t comment = find_statement_comment(raw);
    const std::string note = take_comment_text(raw, comment);
    std::string_view code =
        raw.substr(0, comment == std::string_view::npos ? raw.size() : comment);
    Directive directive;
    (void)split_directive(trim_left(code), directive);
    begin_line(file, header_index);
    const ast::SourceLoc header_loc = context_loc();
    std::vector<ExprId> head_cond;
    if (!parse_list_text(extract_parens(directive.rest), head_cond)) {
        warn(std::string(), context_, "判断条件解析失败", false);
        head_cond.clear();
    }
    ++index;
    const std::vector<std::string> stops = {"判断", "默认", "判断结束"};
    std::vector<StmtId> head_body = parse_block(file, index, end, stops);
    std::vector<ast::Case> cases;
    bool closed = false;
    while (index < end) {
        const std::size_t case_index = index;
        const std::string_view case_raw = file.lines[index];
        const std::size_t case_comment = find_statement_comment(case_raw);
        const std::string case_note =
            take_comment_text(case_raw, case_comment);
        std::string_view case_code = case_raw.substr(
            0, case_comment == std::string_view::npos ? case_raw.size()
                                                      : case_comment);
        Directive current;
        if (!split_directive(trim_left(case_code), current)) break;
        begin_line(file, case_index);
        if (current.name == "判断结束") {
            ++index;
            closed = true;
            break;
        }
        ast::Case item;
        item.offset = 0;
        item.text = builder_.intern(case_note);
        item.header_kind = 0;
        item.is_default = current.name == "默认" ? 1 : 0;
        if (item.is_default == 0) {
            if (current.name != "判断") break;
            std::vector<ExprId> cond;
            if (!parse_list_text(extract_parens(current.rest), cond)) {
                warn(std::string(), context_, "判断分支条件解析失败", false);
                cond.clear();
            }
            item.cond = builder_.add_expr_children(
                std::span<const ExprId>(cond.data(), cond.size()));
        }
        ++index;
        std::vector<StmtId> body = parse_block(file, index, end, stops);
        // `.默认` 分支体为空时必须补一条 19B 空语句：官方 IDE 保存的空默认
        // 分支即 `53 6F <19B Empty> 54 74`；缺失时流程线会延伸到块外。
        // 显式 `.判断 (…)` 分支不在此列（无对应证据，保持原字节）。
        if (!strict_ && body.empty() && item.is_default != 0) {
            body.push_back(add_empty_stmt(context_loc()));
        }
        item.body = builder_.add_stmt_children(
            std::span<const StmtId>(body.data(), body.size()));
        cases.push_back(item);
    }
    if (!closed) {
        ParseContext header_ctx = context_at(file, header_index);
        warn(std::string(), header_ctx,
             std::string(kParseBlockInvalid) +
                 ": 未闭合的 .判断（缺少 .判断结束）[" + loc_label(header_ctx) +
                 "]",
             false);
    }
    // t2e 语义：缺 `.默认` 时自动补一个空默认分支。
    bool has_default = false;
    for (const ast::Case& item : cases) {
        if (item.is_default != 0) has_default = true;
    }
    if (!has_default) {
        ast::Case item;
        item.is_default = 1;
        item.offset = 0;
        if (!strict_) {
            const StmtId empty = add_empty_stmt(context_loc());
            item.body = builder_.add_stmt_children(
                std::span<const StmtId>(&empty, 1));
        }
        cases.push_back(item);
    }
    Stmt stmt;
    stmt.kind = StmtKind::Judge;
    stmt.loc = header_loc;
    stmt.kids = builder_.add_expr_children(
        std::span<const ExprId>(head_cond.data(), head_cond.size()));
    stmt.kids3 = builder_.add_stmt_children(
        std::span<const StmtId>(head_body.data(), head_body.size()));
    stmt.kids2 = builder_.add_cases(
        std::span<const ast::Case>(cases.data(), cases.size()));
    stmt.text = builder_.intern(note);
    return builder_.add_stmt(stmt);
}

StmtId ProjectParser::parse_loop(const SourceFile& file, std::size_t& index,
                                 std::size_t end, std::string_view head_name) {
    std::uint16_t head_kind = 7;
    std::uint16_t tail_kind = 8;
    std::string tail_name = "计次循环尾";
    if (head_name == "判断循环首") {
        head_kind = 3;
        tail_kind = 4;
        tail_name = "判断循环尾";
    } else if (head_name == "循环判断首") {
        head_kind = 5;
        tail_kind = 6;
        tail_name = "循环判断尾";
    } else if (head_name == "变量循环首") {
        head_kind = 9;
        tail_kind = 10;
        tail_name = "变量循环尾";
    }
    const std::size_t header_index = index;
    const std::string_view raw = file.lines[index];
    const std::size_t comment = find_statement_comment(raw);
    const std::string note = take_comment_text(raw, comment);
    std::string_view code =
        raw.substr(0, comment == std::string_view::npos ? raw.size() : comment);
    Directive directive;
    (void)split_directive(trim_left(code), directive);
    begin_line(file, header_index);
    const ast::SourceLoc header_loc = context_loc();
    std::vector<ExprId> head_args;
    if (!parse_list_text(extract_parens(directive.rest), head_args)) {
        warn(std::string(), context_, "循环头参数解析失败", false);
        head_args.clear();
    }
    ++index;
    const std::vector<std::string> stops = {tail_name};
    std::vector<StmtId> body = parse_block(file, index, end, stops);
    std::vector<ExprId> tail_args;
    bool closed = false;
    if (index < end) {
        const std::string_view tail_raw = file.lines[index];
        Directive tail_directive;
        if (split_directive(trim_left(tail_raw), tail_directive) &&
            tail_directive.name == tail_name) {
            begin_line(file, index);
            if (!parse_list_text(extract_parens(tail_directive.rest),
                                 tail_args)) {
                warn(std::string(), context_, "循环尾参数解析失败", false);
                tail_args.clear();
            }
            ++index;
            closed = true;
        }
    }
    if (!closed) {
        ParseContext header_ctx = context_at(file, header_index);
        warn(std::string(), header_ctx,
             std::string(kParseLoopTailMissing) + ": 未闭合的循环（缺少 ." +
                 tail_name + "）[" + loc_label(header_ctx) + "]",
             false);
    }
    Stmt stmt;
    stmt.kind = StmtKind::Loop;
    stmt.loc = header_loc;
    stmt.u16a = head_kind;
    stmt.u16b = tail_kind;
    stmt.kids = builder_.add_expr_children(
        std::span<const ExprId>(head_args.data(), head_args.size()));
    stmt.kids2 = builder_.add_stmt_children(
        std::span<const StmtId>(body.data(), body.size()));
    stmt.kids3 = builder_.add_expr_children(
        std::span<const ExprId>(tail_args.data(), tail_args.size()));
    stmt.text = builder_.intern(note);
    return builder_.add_stmt(stmt);
}

bool find_top_level_assign(std::string_view code, std::size_t& position,
                           std::size_t& length) {
    int paren = 0;
    int bracket = 0;
    int brace = 0;
    bool in_ascii = false;
    bool in_full = false;
    for (std::size_t i = 0; i < code.size();) {
        if (!in_ascii && !in_full) {
            if (quote_open_at(code, i)) {
                in_full = true;
                i += 3;
                continue;
            }
            if (code[i] == '"') {
                in_ascii = true;
                ++i;
                continue;
            }
            if (paren == 0 && bracket == 0 && brace == 0) {
                if (i + 3 <= code.size() &&
                    static_cast<unsigned char>(code[i]) == 0xEF &&
                    static_cast<unsigned char>(code[i + 1]) == 0xBC &&
                    static_cast<unsigned char>(code[i + 2]) == 0x9D) {
                    position = i;
                    length = 3;
                    return true;
                }
                if (code[i] == '=') {
                    position = i;
                    length = 1;
                    return true;
                }
            }
            if (code[i] == '(') ++paren;
            else if (code[i] == ')') --paren;
            else if (code[i] == '[') ++bracket;
            else if (code[i] == ']') --bracket;
            else if (code[i] == '{') ++brace;
            else if (code[i] == '}') --brace;
            i += std::min(utf8_char_length(static_cast<unsigned char>(code[i])),
                          code.size() - i);
            continue;
        }
        if (in_ascii && code[i] == '"') {
            in_ascii = false;
            ++i;
            continue;
        }
        if (in_full && quote_close_at(code, i)) {
            in_full = false;
            i += 3;
            continue;
        }
        ++i;
    }
    return false;
}

StmtId ProjectParser::parse_statement(const SourceFile& file,
                                      std::size_t line_index) {
    const std::string_view raw = file.lines[line_index];
    const std::size_t comment = find_statement_comment(raw);
    const std::string note = take_comment_text(raw, comment);
    std::string_view code =
        raw.substr(0, comment == std::string_view::npos ? raw.size() : comment);
    code = trim(code);
    begin_line(file, line_index);
    const ast::SourceLoc line_loc = context_loc();
    if (code.empty()) return add_empty_stmt(line_loc);

    // `[空块:TAG:FLAGS]`：IDE “缩略程序块”（6A lib=0xFFFF flags=8）。
    // e2t 对这类语句输出该标记以保留 tag/flags；旧文本的 `empty ()`
    // 仍按未解析用户调用处理（见 make_call_ref 的 synthetic 名）。
    if (code.size() > 8 && code.compare(0, 8, "[空块:") == 0) {
        const std::size_t close = code.find(']');
        if (close != std::string_view::npos && close > 8) {
            const std::string_view inner = code.substr(8, close - 8);
            const std::size_t colon = inner.find(':');
            const std::string_view tag_text =
                colon == std::string_view::npos ? inner
                                                : inner.substr(0, colon);
            const std::string_view flags_text =
                colon == std::string_view::npos ? std::string_view()
                                                : inner.substr(colon + 1);
            const auto hex = [](std::string_view text,
                                std::uint32_t& value) {
                if (text.empty() || text.size() > 8) return false;
                value = 0;
                for (const char ch : text) {
                    std::uint32_t digit = 0;
                    if (ch >= '0' && ch <= '9') digit = ch - '0';
                    else if (ch >= 'A' && ch <= 'F') digit = ch - 'A' + 10u;
                    else if (ch >= 'a' && ch <= 'f') digit = ch - 'a' + 10u;
                    else return false;
                    value = (value << 4) | digit;
                }
                return true;
            };
            std::uint32_t block_tag = 0;
            std::uint32_t block_flags = 8;
            if (hex(tag_text, block_tag) && block_tag != 0 &&
                (flags_text.empty() || hex(flags_text, block_flags))) {
                Ref ref;
                ref.kind = RefKind::Core;
                ref.lib = kLibEmpty;
                ref.tag = block_tag;
                ref.bound = 1;
                ref.name = builder_.intern("empty");
                Stmt stmt;
                stmt.kind = StmtKind::CallStmt;
                stmt.loc = line_loc;
                stmt.ref = builder_.add_ref(ref, line_loc);
                ast::NodeExtra extra;
                extra.flags = static_cast<std::uint16_t>(block_flags);
                stmt.extra = builder_.add_extra(extra);
                stmt.text = builder_.intern(note);
                return builder_.add_stmt(stmt);
            }
        }
    }

    std::size_t assign_position = 0;
    std::size_t assign_length = 0;
    if (find_top_level_assign(code, assign_position, assign_length)) {
        const std::string_view lhs = trim(code.substr(0, assign_position));
        const std::string_view rhs =
            trim(code.substr(assign_position + assign_length));
        ExprId left = 0;
        ExprId right = 0;
        if (parse_expression_text(lhs, left) &&
            parse_expression_text(rhs, right)) {
            Stmt stmt;
            stmt.kind = StmtKind::Assign;
            stmt.loc = line_loc;
            stmt.expr_a = left;
            stmt.expr_b = right;
            stmt.text = builder_.intern(note);
            return builder_.add_stmt(stmt);
        }
        return add_raw_stmt(trim_left(raw), context_, "赋值语句解析失败");
    }

    const std::string leading = read_leading_name(code);
    if (leading == "返回") {
        std::vector<ExprId> args;
        const std::string_view rest = trim(code.substr(leading.size()));
        const bool had_parens = !rest.empty() && rest.front() == '(';
        if (!parse_list_text(extract_parens(rest), args)) {
            return add_raw_stmt(trim_left(raw), context_, "返回语句解析失败");
        }
        // ECL IDE 的 `返回 ()` 是“返回空数据”实参（`36 16 01`），不是
        // 零实参；e2t 对 Empty 返回值也只渲染成 `返回 ()`，必须还原。
        if (args.empty() && had_parens) args.push_back(make_literal_empty());
        Stmt stmt;
        stmt.kind = StmtKind::Return;
        stmt.loc = line_loc;
        stmt.expr_a = args.empty() ? 0 : args[0];
        stmt.kids = builder_.add_expr_children(
            std::span<const ExprId>(args.data(), args.size()));
        stmt.text = builder_.intern(note);
        return builder_.add_stmt(stmt);
    }
    if (leading == "跳出循环" || leading == "到循环尾") {
        std::vector<ExprId> args;
        if (!parse_list_text(
                extract_parens(code.substr(leading.size())), args)) {
            return add_raw_stmt(trim_left(raw), context_, "循环控制解析失败");
        }
        const bool is_break = leading == "跳出循环";
        Stmt stmt;
        stmt.kind = is_break ? StmtKind::Break : StmtKind::Continue;
        stmt.loc = line_loc;
        Ref ref;
        ref.kind = RefKind::Core;
        ref.tag = is_break ? 12u : 11u;
        ref.name = builder_.intern(is_break ? "core#12" : "core#11");
        ref.bound = 0;
        stmt.ref = builder_.add_ref(ref, line_loc);
        stmt.kids = builder_.add_expr_children(
            std::span<const ExprId>(args.data(), args.size()));
        stmt.text = builder_.intern(note);
        return builder_.add_stmt(stmt);
    }
    if (leading == "连续赋值") {
        std::vector<ExprId> args;
        if (!parse_list_text(
                extract_parens(code.substr(leading.size())), args) ||
            args.empty()) {
            return add_raw_stmt(trim_left(raw), context_, "连续赋值解析失败");
        }
        Stmt stmt;
        stmt.kind = StmtKind::AssignChain;
        stmt.loc = line_loc;
        stmt.expr_a = args[0];
        stmt.kids = builder_.add_expr_children(std::span<const ExprId>(
            args.data() + 1, args.size() - 1));
        stmt.text = builder_.intern(note);
        return builder_.add_stmt(stmt);
    }

    ExprId expression = 0;
    if (parse_expression_text(code, expression)) {
        const Expr* expr = ast::expr_at(result_.program, expression);
        if (expr != nullptr && expr->kind == ExprKind::CallExpr) {
            Stmt stmt;
            stmt.kind = StmtKind::CallStmt;
            stmt.loc = line_loc;
            stmt.ref = expr->ref;
            stmt.expr_a = expr->expr_a;
            stmt.kids = expr->kids;
            stmt.extra = expr->extra;
            stmt.text = builder_.intern(note);
            return builder_.add_stmt(stmt);
        }
        return add_raw_stmt(trim_left(raw), context_,
                            "语句不是赋值或调用");
    }
    return add_raw_stmt(trim_left(raw), context_, "表达式解析失败");
}

// ---------- 终局：库、名字解析、Program 收尾 ----------

}  // namespace ecxx::text
