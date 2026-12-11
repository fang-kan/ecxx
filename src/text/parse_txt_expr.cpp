// ecxx — parse_txt 表达式解析/工厂方法（批 53 从 parse_txt.cpp 原样拆出）。
#include "text/parse_txt_internal.h"

#include <cerrno>

namespace ecxx::text {
namespace {

// 表达式递归深度上限。每个括号层/一元运算符层只占一档；256 档覆盖
// 真实代码（通常 <20）且远低于 1MB 默认栈的耗尽点。
constexpr int kMaxExprDepth = 256;

struct ExprDepthGuard {
    explicit ExprDepthGuard(int& depth) : depth_(depth) { ++depth_; }
    ~ExprDepthGuard() { --depth_; }
    ExprDepthGuard(const ExprDepthGuard&) = delete;
    ExprDepthGuard& operator=(const ExprDepthGuard&) = delete;

private:
    int& depth_;
};

}  // namespace

ExprParser::ExprParser(ProjectParser& owner, std::string_view source,
                       std::size_t base_offset)
    : owner_(owner),
      source_(source),
      tokens_(tokenize(source)),
      base_offset_(base_offset) {}

void ExprParser::pin(std::size_t token_begin) {
    owner_.set_node_loc(base_offset_ + token_begin);
}

bool ExprParser::accept(TokenKind kind) {
    if (peek().kind != kind) return false;
    advance();
    return true;
}

bool ExprParser::expect(TokenKind kind) {
    if (accept(kind)) return true;
    failed_ = true;
    return false;
}

bool ExprParser::parse_expression(ExprId& out) {
    position_ = 0;
    failed_ = false;
    out = parse_expr(0);
    if (out == 0 || failed_ || peek().kind != TokenKind::End) {
        failed_ = true;
        return false;
    }
    return true;
}

bool ExprParser::parse_expression_list(std::vector<ExprId>& out) {
    position_ = 0;
    failed_ = false;
    if (peek().kind == TokenKind::End) return true;
    while (true) {
        if (peek().kind == TokenKind::Comma) {
            out.push_back(0);
            advance();
            if (peek().kind == TokenKind::End) {
                out.push_back(0);
                return true;
            }
            continue;
        }
        const ExprId item = parse_expr(0);
        if (item == 0 || failed_) return false;
        out.push_back(item);
        if (!accept(TokenKind::Comma)) break;
        if (peek().kind == TokenKind::End) {
            out.push_back(0);
            return true;
        }
    }
    if (peek().kind != TokenKind::End) {
        failed_ = true;
        return false;
    }
    return true;
}

int operator_precedence(std::uint32_t op) {
    if (op == 46) return 1;
    if (op == 45) return 2;
    if (op >= 38 && op <= 44) return 3;
    if (op == 19 || op == 20) return 4;
    if (op >= 15 && op <= 18) return 5;
    return 0;
}

ExprId ExprParser::parse_expr(int minimum_precedence) {
    ExprId left = parse_unary();
    if (left == 0 || failed_) return 0;
    while (true) {
        std::uint32_t op = 0;
        if (peek().kind == TokenKind::Operator) {
            op = peek().op;
        } else if (peek().kind == TokenKind::Identifier &&
                   (peek().text == "且" || peek().text == "或")) {
            op = peek().text == "且" ? 45 : 46;
        } else {
            break;
        }
        const int precedence = operator_precedence(op);
        if (precedence == 0 || precedence < minimum_precedence) break;
        const std::size_t op_begin = peek().begin;
        advance();
        const ExprId right = parse_expr(precedence + 1);
        if (right == 0 || failed_) return 0;
        pin(op_begin);
        left = owner_.make_binary(op, left, right);
    }
    return left;
}

ExprId ExprParser::parse_unary() {
    // 所有递归环（括号、运算符右操作数、一元链、调用实参、数组元素）
    // 都会经过 parse_unary，故在此设唯一深度闸门。
    if (depth_ >= kMaxExprDepth) {
        failed_ = true;
        return 0;
    }
    ExprDepthGuard depth_guard(depth_);
    if (peek().kind == TokenKind::Operator &&
        (peek().op == 20)) {
        const std::size_t op_begin = peek().begin;
        advance();
        const ExprId operand = parse_unary();
        if (operand == 0) return 0;
        pin(op_begin);
        return owner_.make_unary(21, operand);
    }
    if (peek().kind == TokenKind::Identifier && peek().text == "取反") {
        const std::size_t op_begin = peek().begin;
        advance();
        const ExprId operand = parse_unary();
        if (operand == 0) return 0;
        pin(op_begin);
        return owner_.make_unary(47, operand);
    }
    const ExprId primary = parse_primary();
    if (primary == 0 || failed_) return 0;
    return parse_postfix(primary);
}

ExprId ExprParser::parse_primary() {
    if (peek().kind == TokenKind::Number) {
        const std::size_t begin = peek().begin;
        const std::string text = peek().text;
        advance();
        pin(begin);
        if (text.find('.') != std::string::npos ||
            text.find('e') != std::string::npos ||
            text.find('E') != std::string::npos) {
            return owner_.make_literal_double(std::strtod(text.c_str(), nullptr));
        }
        errno = 0;
        const long long value = std::strtoll(text.c_str(), nullptr, 10);
        if (errno == ERANGE) {
            // 批 67：超出 int64 的整数字面量按 ECL 的 f64 字面量模型解析，
            // 不再被 strtoll 饱和成 INT64_MAX（batch62 §5.1）。
            return owner_.make_literal_double(
                std::strtod(text.c_str(), nullptr));
        }
        return owner_.make_literal_int(value);
    }
    if (peek().kind == TokenKind::Text) {
        const std::size_t begin = peek().begin;
        const std::string text = peek().text;
        advance();
        pin(begin);
        return owner_.make_literal_text(text);
    }
    if (peek().kind == TokenKind::Identifier) {
        const std::size_t begin = peek().begin;
        const std::string name = peek().text;
        advance();
        pin(begin);
        if (name == "真") return owner_.make_literal_bool(true);
        if (name == "假") return owner_.make_literal_bool(false);
        return owner_.make_ref_expr(owner_.make_var_ref(name));
    }
    if (accept(TokenKind::LParen)) {
        const ExprId inside = parse_expr(0);
        if (inside == 0 || !expect(TokenKind::RParen)) return 0;
        return inside;
    }
    if (peek().kind == TokenKind::Hash) {
        const std::size_t hash_begin = peek().begin;
        advance();
        std::string name;
        if (peek().kind == TokenKind::Identifier ||
            peek().kind == TokenKind::Number) {
            name = peek().text;
            advance();
        } else {
            failed_ = true;
            return 0;
        }
        while (accept(TokenKind::Dot)) {
            if (peek().kind != TokenKind::Identifier) {
                failed_ = true;
                return 0;
            }
            name += ".";
            name += peek().text;
            advance();
        }
        pin(hash_begin);
        // 类型枚举：e2t 渲染为 `#类型<code>:<raw_element>`（新，无损）或
        // 旧格式 `#类型<type_index>:<hi>`。旧格式缺库号与元素低 16 位，
        // 只能按库 0/元素高 16 位近似还原；新格式由 code+raw_element 精确
        // 还原 0x23 字节（见 bytecode.md §2.3）。
        if (name.size() > 6 && name.compare(0, 6, "类型") == 0) {
            const std::size_t colon = name.find(':', 6);
            if (colon != std::string::npos) {
                const std::string first = name.substr(6, colon - 6);
                const std::string second = name.substr(colon + 1);
                const auto all_hex = [](std::string_view text) {
                    if (text.empty()) return false;
                    for (const char ch : text) {
                        const bool digit = ch >= '0' && ch <= '9';
                        const bool upper = ch >= 'A' && ch <= 'F';
                        const bool lower = ch >= 'a' && ch <= 'f';
                        if (!digit && !upper && !lower) return false;
                    }
                    return true;
                };
                const auto all_dec = [](std::string_view text) {
                    if (text.empty()) return false;
                    for (const char ch : text) {
                        if (ch < '0' || ch > '9') return false;
                    }
                    return true;
                };
                const auto dec_value = [](std::string_view text) {
                    std::uint64_t value = 0;
                    for (const char ch : text) {
                        value = value * 10 + static_cast<std::uint64_t>(ch - '0');
                        if (value > 0xFFFFFFFFull) return std::uint64_t{0};
                    }
                    return value;
                };
                const auto hex_value = [](std::string_view text) {
                    std::uint64_t value = 0;
                    for (const char ch : text) {
                        std::uint32_t digit = 0;
                        if (ch >= '0' && ch <= '9') digit = ch - '0';
                        else if (ch >= 'A' && ch <= 'F') digit = ch - 'A' + 10u;
                        else digit = ch - 'a' + 10u;
                        value = (value << 4) | digit;
                        if (value > 0xFFFFFFFFull) return std::uint64_t{0};
                    }
                    return value;
                };
                std::uint64_t code = 0;
                std::uint64_t element = 0;
                bool valid = false;
                if (first.size() >= 6 && all_hex(first)) {
                    // 新格式：code 为 8 位十六进制；element 为 raw_element。
                    code = hex_value(first);
                    if (all_dec(second)) element = dec_value(second);
                    valid = code != 0 && ((code >> 16) & 0xFFFFu) != 0 &&
                            (code & 0xFFFFu) != 0 && element <= 0xFFFFFFFFull;
                } else if (all_dec(first) && all_dec(second)) {
                    // 旧格式：first=type_index，second=raw_element 高 16 位。
                    const std::uint64_t type_index = dec_value(first);
                    const std::uint64_t high = dec_value(second);
                    code = ((0ull + 1u) << 16) | (type_index + 1u);
                    element = high << 16;
                    valid = type_index <= 0xFFFFull && high <= 0xFFFFull;
                }
                if (valid) {
                    return owner_.make_type_enum_literal(
                        static_cast<std::uint32_t>(code),
                        static_cast<std::uint32_t>(element));
                }
            }
        }
        // `#类型.元素` 先按常量解析；resolve_pending 失败时再尝试支持库
        // 元素型类型枚举（0x23），不能直接退化为 TextCode（s4x2）。
        const RefId enum_ref = owner_.make_constant_ref(name);
        const ExprId enum_expr = owner_.make_ref_expr(enum_ref);
        owner_.mark_type_enum_candidate(enum_ref, enum_expr);
        return enum_expr;
    }
    if (peek().kind == TokenKind::Amp) {
        const std::size_t amp_begin = peek().begin;
        advance();
        if (peek().kind == TokenKind::LBracket) {
            // `&[TAG:04......]`：e2t 对无名方法指针的显式 TAG 形态。
            const std::size_t open = peek().begin;
            std::size_t close = open + 1;
            while (close < source_.size() && source_[close] != ']') ++close;
            const std::string_view inner =
                close < source_.size()
                    ? source_.substr(open + 1, close - open - 1)
                    : source_.substr(open + 1);
            bool is_member = false;
            bool is_dll = false;
            std::uint32_t tag = 0;
            if (parse_explicit_bracket_tag(trim(inner), is_member, is_dll,
                                           tag) &&
                !is_member && !is_dll && (tag >> 24) == 0x04u) {
                advance();
                while (peek().kind != TokenKind::RBracket &&
                       peek().kind != TokenKind::End) {
                    advance();
                }
                (void)accept(TokenKind::RBracket);
                pin(amp_begin);
                return owner_.make_ref_expr(
                    owner_.make_explicit_subptr_ref(tag));
            }
        }
        if (peek().kind != TokenKind::Identifier) {
            failed_ = true;
            return 0;
        }
        const std::string name = peek().text;
        advance();
        pin(amp_begin);
        return owner_.make_ref_expr(owner_.make_subptr_ref(name));
    }
    if (peek().kind == TokenKind::LBracket) {
        const std::size_t open = peek().begin;
        advance();
        std::size_t close = open + 1;
        while (close < source_.size() && source_[close] != ']') ++close;
        const std::string_view inner =
            close < source_.size()
                ? source_.substr(open + 1, close - open - 1)
                : source_.substr(open + 1);
        double value = 0.0;
        pin(open);
        if (parse_date_literal(trim(inner), value)) {
            // 跳过词法上剩余的日期 token。
            while (peek().kind != TokenKind::RBracket &&
                   peek().kind != TokenKind::End) {
                advance();
            }
            (void)accept(TokenKind::RBracket);
            return owner_.make_literal_date(value);
        }
        {
            bool is_member = false;
            bool is_dll = false;
            std::uint32_t tag = 0;
            if (parse_explicit_bracket_tag(trim(inner), is_member, is_dll, tag)) {
                (void)is_dll;  // 空间由 make_explicit_tag_ref 按 TAG 判定。
                while (peek().kind != TokenKind::RBracket &&
                       peek().kind != TokenKind::End) {
                    advance();
                }
                (void)accept(TokenKind::RBracket);
                if (is_member) {
                    // 独立成员值（无链基）：`39 <TAG> <类型码>`，类型码由
                    // bind 按接收者类型补；这里 expr_a=0 表示无接收者。
                    const RefId member = owner_.make_explicit_member_ref(tag);
                    return owner_.make_member_expr(0, member);
                }
                return owner_.make_ref_expr(
                    owner_.make_explicit_tag_ref(tag));
            }
        }
        while (peek().kind != TokenKind::RBracket &&
               peek().kind != TokenKind::End) {
            advance();
        }
        (void)accept(TokenKind::RBracket);
        owner_.warn(std::string(inner), owner_.context(),
                    "无法识别的方括号字面量", false);
        return owner_.make_raw_expr(inner);
    }
    if (peek().kind == TokenKind::LBrace) {
        const std::size_t brace_begin = peek().begin;
        advance();
        std::vector<ExprId> elements;
        if (peek().kind != TokenKind::RBrace) {
            while (true) {
                if (peek().kind == TokenKind::Comma) {
                    elements.push_back(0);
                    advance();
                } else {
                    const ExprId element = parse_expr(0);
                    if (element == 0 || failed_) return 0;
                    elements.push_back(element);
                    if (!accept(TokenKind::Comma)) break;
                }
                if (peek().kind == TokenKind::RBrace) break;
            }
        }
        if (!expect(TokenKind::RBrace)) return 0;
        pin(brace_begin);
        return owner_.make_array_expr(elements);
    }
    failed_ = true;
    return 0;
}

ExprId ExprParser::parse_postfix(ExprId base) {
    ExprId current = base;
    while (true) {
        if (accept(TokenKind::Dot)) {
            if (peek().kind == TokenKind::LBracket) {
                // `接收者.[成员:XXXXXXXX]`：e2t 对被引用成员只有 TAG 没有
                // 名字时使用该形式；直接建 MemberExpr（tag 固定）。
                const std::size_t open = peek().begin;
                std::size_t close = open + 1;
                while (close < source_.size() && source_[close] != ']') ++close;
                const std::string_view inner =
                    close < source_.size()
                        ? source_.substr(open + 1, close - open - 1)
                        : source_.substr(open + 1);
                bool is_member = false;
                bool is_dll = false;
                std::uint32_t tag = 0;
                if (parse_explicit_bracket_tag(trim(inner), is_member,
                                               is_dll, tag)) {
                    advance();
                    while (peek().kind != TokenKind::RBracket &&
                           peek().kind != TokenKind::End) {
                        advance();
                    }
                    (void)accept(TokenKind::RBracket);
                    pin(open);
                    if (is_member) {
                        const RefId member =
                            owner_.make_explicit_member_ref(tag);
                        current = owner_.make_member_expr(current, member);
                        continue;
                    }
                    // `接收者.[DLL:<tag>] (...)` / `接收者.[TAG:04......] (...)`：
                    // e2t 对成员形态的 DLL/方法调用只有 TAG 时使用。必须是调用，
                    // 其它非成员形态不猜。
                    const std::uint32_t space = tag >> 24;
                    if ((is_dll || space == 0x0Au || space == 0x04u) &&
                        peek().kind == TokenKind::LParen) {
                        std::vector<ExprId> args;
                        if (!parse_call_arguments(args)) return 0;
                        const Expr* base_expr =
                            ast::expr_at(owner_.result_program(), current);
                        if (base_expr != nullptr &&
                            base_expr->kind == ExprKind::CallExpr) {
                            current =
                                owner_.rewrite_call_receiver_as_chain(current);
                        }
                        std::vector<ExprId> call_args;
                        call_args.reserve(args.size() + 1);
                        call_args.push_back(current);
                        for (const ExprId arg : args) call_args.push_back(arg);
                        const RefId ref = owner_.make_explicit_tag_ref(tag);
                        current = owner_.make_call_expr(ref, current,
                                                       call_args, true);
                        continue;
                    }
                    failed_ = true;
                    return 0;
                }
            }
            if (peek().kind != TokenKind::Identifier) {
                failed_ = true;
                return 0;
            }
            const std::size_t member_begin = peek().begin;
            const std::string member_name = peek().text;
            advance();
            pin(member_begin);
            if (peek().kind == TokenKind::LParen) {
                std::vector<ExprId> args;
                if (!parse_call_arguments(args)) return 0;
                // `a.b(…).c(…)`：内层调用作为外层接收者时改用隐式链基编码。
                const Expr* base_expr =
                    ast::expr_at(owner_.result_program(), current);
                if (base_expr != nullptr &&
                    base_expr->kind == ExprKind::CallExpr) {
                    current = owner_.rewrite_call_receiver_as_chain(current);
                }
                std::vector<ExprId> call_args;
                call_args.reserve(args.size() + 1);
                call_args.push_back(current);
                for (const ExprId arg : args) call_args.push_back(arg);
                const RefId ref =
                    owner_.make_call_ref(member_name, true, current);
                current = owner_.make_call_expr(ref, current, call_args, true);
            } else {
                const RefId member = owner_.make_member_ref(member_name);
                current = owner_.make_member_expr(current, member);
            }
            continue;
        }
        if (peek().kind == TokenKind::LParen) {
            const std::size_t call_begin = peek().begin;
            std::vector<ExprId> args;
            if (!parse_call_arguments(args)) return 0;
            const Expr* base_expr = ast::expr_at(owner_.result_program(), current);
            if (base_expr == nullptr || base_expr->kind != ExprKind::RefExpr) {
                failed_ = true;
                return 0;
            }
            const Ref* ref = ast::ref_at(owner_.result_program(), base_expr->ref);
            if (ref != nullptr && ref->bound != 0 &&
                (ref->kind == ast::RefKind::Method ||
                 ref->kind == ast::RefKind::Dll)) {
                // `[TAG:04E012B7] (args)` / `[DLL:167837697] (args)`：
                // e2t 对被调方法/DLL 只有 TAG 时使用，直接沿用该 Ref 作为
                // 被调（方法 lib=0xFFFE，DLL lib=0xFFFD，均已设置）。
                pin(call_begin);
                current = owner_.make_call_expr(base_expr->ref, 0, args,
                                                false);
                continue;
            }
            if (ref == nullptr || ref->name == 0) {
                failed_ = true;
                return 0;
            }
            const std::string name(ast::string_at(owner_.result_program(),
                                                  ref->name));
            owner_.cancel_pending(base_expr->ref);
            pin(call_begin);
            const RefId call_ref = owner_.make_call_ref(name, false);
            current = owner_.make_call_expr(call_ref, 0, args, false);
            continue;
        }
        if (peek().kind == TokenKind::LBracket) {
            const std::size_t bracket_begin = peek().begin;
            advance();
            const ExprId index = parse_expr(0);
            if (index == 0 || !expect(TokenKind::RBracket)) return 0;
            pin(bracket_begin);
            current = owner_.make_index_expr(current, index);
            continue;
        }
        break;
    }
    return current;
}

bool ExprParser::parse_call_arguments(std::vector<ExprId>& args) {
    if (!expect(TokenKind::LParen)) return false;
    if (accept(TokenKind::RParen)) return true;
    while (true) {
        if (peek().kind == TokenKind::Comma) {
            // 空实参在 .e 中是单字节 0x16；用 Empty 字面量表达，避免
            // CallExpr 的 21 参数路径把 0 当成非法 ExprId。
            args.push_back(owner_.make_literal_empty());
            advance();
            if (peek().kind == TokenKind::RParen) {
                args.push_back(owner_.make_literal_empty());
                advance();
                return true;
            }
            continue;
        }
        const ExprId item = parse_expr(0);
        if (item == 0 || failed_) return false;
        args.push_back(item);
        if (!accept(TokenKind::Comma)) break;
        if (peek().kind == TokenKind::RParen) {
            args.push_back(owner_.make_literal_empty());
            advance();
            return true;
        }
    }
    return expect(TokenKind::RParen);
}

// ---------- ProjectParser：工厂 ----------

RefId ProjectParser::make_var_ref(std::string_view name) {
    Ref ref;
    ref.kind = RefKind::Variable;
    ref.name = builder_.intern(name);
    ref.bound = 0;
    const RefId id = builder_.add_ref(ref, node_loc_);
    pending_by_ref_[id] = pending_.size();
    pending_.push_back({id, std::string(name), context_.file, context_.line,
                        context_.method, context_.assembly,
                        PendingKind::Variable, false, node_loc_.column,
                        node_loc_.byte_offset});
    return id;
}

void ProjectParser::mark_type_enum_candidate(RefId ref, ExprId expr) {
    const auto found = pending_by_ref_.find(ref);
    if (found != pending_by_ref_.end() && found->second < pending_.size()) {
        PendingRef& pending = pending_[found->second];
        pending.kind = PendingKind::TypeEnum;
        pending.expr = expr;
        return;
    }
    // make_constant_ref 不走 pending_by_ref_ 索引；按 ref 反向查找（通常命中
    // 最后一条）。
    for (std::size_t i = pending_.size(); i > 0; --i) {
        if (pending_[i - 1].ref != ref) continue;
        pending_[i - 1].kind = PendingKind::TypeEnum;
        pending_[i - 1].expr = expr;
        return;
    }
}

void ProjectParser::cancel_pending(RefId ref) {
    const auto found = pending_by_ref_.find(ref);
    if (found != pending_by_ref_.end() &&
        found->second < pending_.size()) {
        pending_[found->second].cancelled = true;
    }
}

RefId ProjectParser::make_call_ref(std::string_view name, bool member_call,
                                   ExprId receiver) {
    Ref ref;
    ref.kind = RefKind::Method;
    ref.name = builder_.intern(name);
    ref.lib = kLibUser;
    ref.bound = 0;
    const RefId id = builder_.add_ref(ref, node_loc_);
    pending_.push_back({id, std::string(name), context_.file, context_.line,
                        context_.method, context_.assembly,
                        member_call ? PendingKind::MemberCall
                                    : PendingKind::Call,
                        false, node_loc_.column, node_loc_.byte_offset});
    pending_.back().receiver = member_call ? receiver : 0;
    return id;
}

RefId ProjectParser::make_constant_ref(std::string_view name) {
    Ref ref;
    ref.kind = RefKind::Constant;
    ref.name = builder_.intern(name);
    ref.bound = 0;
    const RefId id = builder_.add_ref(ref, node_loc_);
    pending_.push_back({id, std::string(name), context_.file, context_.line,
                        context_.method, context_.assembly,
                        PendingKind::Constant, false, node_loc_.column,
                        node_loc_.byte_offset});
    return id;
}

RefId ProjectParser::make_subptr_ref(std::string_view name) {
    Ref ref;
    ref.kind = RefKind::SubPtr;
    ref.name = builder_.intern(name);
    ref.bound = 0;
    const RefId id = builder_.add_ref(ref, node_loc_);
    pending_.push_back({id, std::string(name), context_.file, context_.line,
                        context_.method, context_.assembly,
                        PendingKind::SubPtr, false, node_loc_.column,
                        node_loc_.byte_offset});
    return id;
}

ExprId ProjectParser::make_type_enum_literal(std::uint32_t code,
                                            std::uint32_t raw_element) {
    Ref ref;
    ref.kind = RefKind::TypeEnum;
    // code 低 16 位 = 类型序号+1，高 16 位 = 库序号+1（见 bytecode.md §23）。
    ref.tag = code;
    const std::uint32_t high = (code >> 16) & 0xFFFFu;
    ref.lib = static_cast<std::uint16_t>(high == 0 ? 0 : high - 1u);
    ref.bound = 1;
    const RefId ref_id = builder_.add_ref(ref, node_loc_);
    Expr expr;
    expr.kind = ExprKind::Literal;
    expr.lit_kind = static_cast<std::uint8_t>(LitKind::TypeEnum);
    expr.ref = ref_id;
    expr.u32b = (code & 0xFFFFu) - 1u;  // type_index（0 基）
    // R23-4：u32c 保留 0x23 的原始元素字段（0=缺省，非 0 为 1 基），
    // t2e/e2t 才能无损回环 raw=1（元素 0）。codegen 侧再减 1 取元素下标。
    expr.u32c = raw_element;
    expr.loc = node_loc_;
    return builder_.add_expr(expr);
}

RefId ProjectParser::make_member_ref(std::string_view name) {
    const auto found = member_ids_.find(name);
    std::uint32_t tag = 0;
    if (found == member_ids_.end()) {
        VarDecl decl;
        decl.tag = next_var_tag_++;
        decl.name = builder_.intern(name);
        decl.loc = node_loc_;
        result_.program.vars.push_back(decl);
        tag = decl.tag;
        member_ids_.emplace(std::string(name), tag);
    } else {
        tag = found->second;
    }
    Ref ref;
    ref.kind = RefKind::Member;
    ref.tag = tag;
    ref.name = builder_.intern(name);
    ref.bound = 0;
    return builder_.add_ref(ref, node_loc_);
}

ExprId ProjectParser::make_binary(std::uint32_t op, ExprId left, ExprId right) {
    Expr expr;
    expr.kind = ExprKind::Binary;
    expr.u16a = static_cast<std::uint16_t>(op);
    Ref ref;
    ref.kind = RefKind::Core;
    ref.tag = op;
    ref.name = builder_.intern("core#" + std::to_string(op));
    ref.bound = 0;
    expr.ref = builder_.add_ref(ref, node_loc_);
    const std::array<ExprId, 2> kids = {left, right};
    expr.kids = builder_.add_expr_children(
        std::span<const ExprId>(kids.data(), kids.size()));
    expr.loc = node_loc_;
    return builder_.add_expr(expr);
}

ExprId ProjectParser::make_unary(std::uint32_t op, ExprId operand) {
    // 负号直接折叠到数值字面量：IDE `.e` 里 `返回 (-1)` 是 Double(-1)
    // 单个字面量，不是 `负` 一元调用；不折叠会多出一个 19B 表达式节点。
    // 非 strict 文本沿用 Unary AST（诊断口径依赖它），写出阶段在
    // `emit_e` 按 IDE 口径折叠（B104）。严格模式保持原有解析期折叠。
    if (op == 21 && strict_) {
        Expr* target = ast::expr_at(result_.program, operand);
        if (target != nullptr && target->kind == ExprKind::Literal) {
            if (target->lit_kind == static_cast<std::uint8_t>(LitKind::Int)) {
                target->value =
                    static_cast<std::uint64_t>(
                        -static_cast<std::int64_t>(target->value));
                return operand;
            }
            if (target->lit_kind ==
                static_cast<std::uint8_t>(LitKind::Double)) {
                double value = 0.0;
                std::memcpy(&value, &target->value, sizeof(value));
                target->value = double_bits(-value);
                return operand;
            }
        }
    }
    Expr expr;
    expr.kind = ExprKind::Unary;
    expr.u16a = static_cast<std::uint16_t>(op);
    Ref ref;
    ref.kind = RefKind::Core;
    ref.tag = op;
    ref.name = builder_.intern("core#" + std::to_string(op));
    ref.bound = 0;
    expr.ref = builder_.add_ref(ref, node_loc_);
    const std::array<ExprId, 1> kids = {operand};
    expr.kids = builder_.add_expr_children(
        std::span<const ExprId>(kids.data(), kids.size()));
    expr.loc = node_loc_;
    return builder_.add_expr(expr);
}

ExprId ProjectParser::make_call_expr(RefId ref, ExprId receiver,
                                     const std::vector<ExprId>& args, bool dot) {
    Expr expr;
    expr.kind = ExprKind::CallExpr;
    expr.ref = ref;
    expr.expr_a = receiver;
    expr.kids = builder_.add_expr_children(
        std::span<const ExprId>(args.data(), args.size()));
    ast::NodeExtra extra;
    extra.member_style =
        static_cast<std::uint8_t>(dot ? MemberStyle::Dot : MemberStyle::Flat);
    extra.call_kind = static_cast<std::uint8_t>(
        dot ? ast::CallKind::ReceiverExpr : ast::CallKind::Expr);
    expr.extra = builder_.add_extra(extra);
    expr.loc = node_loc_;
    return builder_.add_expr(expr);
}

ExprId ProjectParser::rewrite_call_receiver_as_chain(ExprId call_expr) {
    if (call_expr == 0 || call_expr > result_.program.arena.exprs.size()) {
        return call_expr;
    }
    ast::Expr& call = result_.program.arena.exprs[call_expr - 1];
    if (call.kind != ExprKind::CallExpr || call.expr_a == 0) return call_expr;
    const ast::NodeExtra* extra =
        call.extra != 0 && call.extra <= result_.program.arena.extras.size()
            ? &result_.program.arena.extras[call.extra - 1]
            : nullptr;
    if (extra != nullptr &&
        static_cast<ast::CallKind>(extra->call_kind) ==
            ast::CallKind::ChainMember) {
        return call_expr;
    }
    // 隐式 self 占位基：TAG 0x0500FFFE，裸 38（不登记段 3）。
    ast::Ref ref;
    ref.kind = RefKind::Variable;
    ref.tag = 0x0500FFFEu;
    ref.bound = 1;
    const RefId ref_id = builder_.add_ref(ref, call.loc);
    ast::Expr placeholder;
    placeholder.kind = ExprKind::RefExpr;
    placeholder.ref = ref_id;
    placeholder.source = 0x38;
    placeholder.loc = call.loc;
    const ExprId placeholder_id = builder_.add_expr(placeholder);
    call.expr_a = placeholder_id;
    // 第一个实参是原接收者（如 `dom`），链形态要求裸 38（无 1D）。
    if (call.kids.count != 0 &&
        call.kids.begin < result_.program.arena.expr_children.size()) {
        const ExprId first =
            result_.program.arena.expr_children[call.kids.begin];
        if (first != 0 && first <= result_.program.arena.exprs.size()) {
            Expr& kid = result_.program.arena.exprs[first - 1];
            if (kid.kind == ExprKind::RefExpr && kid.source == 0) {
                kid.source = 0x38;
            }
        }
    }
    if (call.extra != 0 &&
        call.extra <= result_.program.arena.extras.size()) {
        ast::NodeExtra& node = result_.program.arena.extras[call.extra - 1];
        node.call_kind = static_cast<std::uint8_t>(ast::CallKind::ChainMember);
    }
    return call_expr;
}

ExprId ProjectParser::make_ref_expr(RefId ref) {
    Expr expr;
    expr.kind = ExprKind::RefExpr;
    expr.ref = ref;
    expr.loc = node_loc_;
    return builder_.add_expr(expr);
}

// e2t 未解析出名字时写出 `[TAG:XXXXXXXX]`（方法/变量/窗口对象）、
// `[成员:XXXXXXXX]`（成员）与 `[DLL:<十进制>]`（DLL 命令）。这些显式 TAG
// 是 .e 段的真实数值，必须按数字 TAG 写回，不能当文本字面量（否则 seg5
// 出现 ASCII “TAG:…”/“DLL:…”，ECL IDE 打开时会陷入错误恢复）。
namespace {
std::string explicit_hex_form(const char* kind, std::uint32_t tag) {
    char digits[16];
    std::snprintf(digits, sizeof digits, "%08X", tag);
    std::string form("[");
    form += kind;
    form += ':';
    form += digits;
    form += ']';
    return form;
}
}  // namespace

void ProjectParser::record_explicit_tag(std::string_view form,
                                        std::uint32_t tag) {
    if (!options_.reject_explicit_tags) return;
    (void)tag;
    ParseTxtWarning warning;
    warning.name = std::string(form);
    warning.file = context_.file;
    warning.line = context_.line;
    warning.message = "显式 TAG 引用不允许: " + std::string(form) +
                      "；请使用窗口/控件名称";
    result_.explicit_tag_refs.push_back(std::move(warning));
}

RefId ProjectParser::make_explicit_tag_ref(std::uint32_t tag) {
    record_explicit_tag((tag >> 24) == 0x0Au
                            ? "[DLL:" + std::to_string(tag) + "]"
                            : explicit_hex_form("TAG", tag),
                        tag);
    Ref ref;
    ref.tag = tag;
    ref.bound = 1;
    switch (tag >> 24) {
        case 0x04u:  // 方法
            ref.kind = RefKind::Method;
            ref.lib = kLibUser;
            break;
        case 0x0Au:  // DLL 命令（`[DLL:<十进制>]` / `[TAG:0A......]`）
            ref.kind = RefKind::Dll;
            ref.lib = kLibDll;
            break;
        case 0x18u:
        case 0x28u:  // 常量
            ref.kind = RefKind::Constant;
            break;
        default:  // 变量/窗口/控件/全局等
            ref.kind = RefKind::Variable;
            break;
    }
    return builder_.add_ref(ref, node_loc_);
}

RefId ProjectParser::make_explicit_member_ref(std::uint32_t tag) {
    record_explicit_tag(explicit_hex_form("成员", tag), tag);
    Ref ref;
    ref.kind = RefKind::Member;
    ref.tag = tag;
    ref.bound = 1;
    return builder_.add_ref(ref, node_loc_);
}

// e2t 对无名方法指针输出 `&[TAG:04......]`（C41-1b）：子程序指针 TAG 是
// 方法表真实数值，按 SubPtr 写回（lib=0xFFFE）。
RefId ProjectParser::make_explicit_subptr_ref(std::uint32_t tag) {
    record_explicit_tag("&" + explicit_hex_form("TAG", tag), tag);
    Ref ref;
    ref.kind = RefKind::SubPtr;
    ref.tag = tag;
    ref.lib = kLibUser;
    ref.bound = 1;
    return builder_.add_ref(ref, node_loc_);
}

ExprId ProjectParser::make_member_expr(ExprId base, RefId member) {
    Expr expr;
    expr.kind = ExprKind::Member;
    expr.expr_a = base;
    expr.ref = member;
    expr.loc = node_loc_;
    return builder_.add_expr(expr);
}

ExprId ProjectParser::make_index_expr(ExprId base, ExprId index) {
    Expr expr;
    expr.kind = ExprKind::Index;
    expr.expr_a = base;
    expr.expr_b = index;
    expr.u8a = static_cast<std::uint8_t>(IndexKind::Expr);
    expr.loc = node_loc_;
    return builder_.add_expr(expr);
}

ExprId ProjectParser::make_array_expr(const std::vector<ExprId>& elements) {
    Expr expr;
    expr.kind = ExprKind::Array;
    expr.kids = builder_.add_expr_children(
        std::span<const ExprId>(elements.data(), elements.size()));
    expr.u8a = 0x20;
    expr.u8b = static_cast<std::uint8_t>(ast::ArrayHint::Unknown);
    expr.loc = node_loc_;
    return builder_.add_expr(expr);
}

ExprId ProjectParser::make_literal_int(std::int64_t value) {
    Expr expr;
    expr.kind = ExprKind::Literal;
    expr.lit_kind = static_cast<std::uint8_t>(LitKind::Int);
    expr.value = static_cast<std::uint64_t>(value);
    expr.loc = node_loc_;
    return builder_.add_expr(expr);
}

ExprId ProjectParser::make_literal_double(double value) {
    Expr expr;
    expr.kind = ExprKind::Literal;
    expr.lit_kind = static_cast<std::uint8_t>(LitKind::Double);
    expr.value = double_bits(value);
    expr.loc = node_loc_;
    return builder_.add_expr(expr);
}

ExprId ProjectParser::make_literal_bool(bool value) {
    Expr expr;
    expr.kind = ExprKind::Literal;
    expr.lit_kind = static_cast<std::uint8_t>(LitKind::Bool);
    expr.value = value ? 0xFFFFu : 0;
    expr.loc = node_loc_;
    return builder_.add_expr(expr);
}

ExprId ProjectParser::make_literal_text(std::string_view text) {
    Expr expr;
    expr.kind = ExprKind::Literal;
    expr.lit_kind = static_cast<std::uint8_t>(LitKind::Text);
    expr.text = builder_.intern(text);
    expr.loc = node_loc_;
    return builder_.add_expr(expr);
}

ExprId ProjectParser::make_literal_empty() {
    Expr expr;
    expr.kind = ExprKind::Literal;
    expr.lit_kind = static_cast<std::uint8_t>(LitKind::Empty);
    expr.loc = node_loc_;
    return builder_.add_expr(expr);
}

ExprId ProjectParser::make_literal_date(double value) {
    Expr expr;
    expr.kind = ExprKind::Literal;
    expr.lit_kind = static_cast<std::uint8_t>(LitKind::Date);
    expr.value = double_bits(value);
    expr.loc = node_loc_;
    return builder_.add_expr(expr);
}

ExprId ProjectParser::make_raw_expr(std::string_view text) {
    Expr expr;
    expr.kind = ExprKind::RawExpr;
    const auto bytes = std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
    expr.kids = builder_.add_blob(text.empty()
                                      ? std::span<const std::uint8_t>(
                                            reinterpret_cast<const std::uint8_t*>(
                                                "?"),
                                            1)
                                      : bytes);
    expr.loc = node_loc_;
    return builder_.add_expr(expr);
}

// ---------- 解析辅助 ----------

ParseContext ProjectParser::context_at(const SourceFile& file,
                                       std::size_t line_index) const {
    ParseContext ctx;
    ctx.file = file.relative;
    ctx.line = file.line_base + static_cast<std::uint32_t>(line_index + 1);
    ctx.file_id = file.file_id;
    if (line_index < file.lines.size()) {
        const std::string_view line = file.lines[line_index];
        const std::string_view trimmed = trim_left(line);
        const std::size_t lead = static_cast<std::size_t>(
            trimmed.data() - line.data());
        ctx.column = 1 + utf8_column_count(line.substr(0, lead));
        ctx.byte_offset =
            (line_index < file.line_offsets.size() ? file.line_offsets[line_index]
                                                    : 0) +
            static_cast<std::uint32_t>(lead);
    }
    return ctx;
}

ast::SourceLoc ProjectParser::loc_at(std::size_t offset_in_line) const {
    ast::SourceLoc loc;
    loc.file_id = current_file_id_;
    loc.line = current_line_number_;
    const std::size_t clamped =
        std::min(offset_in_line, current_line_.size());
    loc.column = 1 + utf8_column_count(current_line_.substr(0, clamped));
    loc.byte_offset = current_line_start_ + static_cast<std::uint32_t>(clamped);
    return loc;
}

ast::SourceLoc ProjectParser::context_loc() const {
    ast::SourceLoc loc;
    loc.file_id = context_.file_id;
    loc.line = context_.line;
    loc.column = context_.column;
    loc.byte_offset = context_.byte_offset;
    return loc;
}

void ProjectParser::begin_line(const SourceFile& file,
                               std::size_t line_index) {
    context_ = context_at(file, line_index);
    context_.method = active_method_ + 1;
    context_.assembly = current_assembly_ == kNone ? 0 : current_assembly_ + 1;
    if (line_index < file.lines.size()) {
        current_line_ = file.lines[line_index];
        current_line_number_ =
            file.line_base + static_cast<std::uint32_t>(line_index + 1);
        current_line_start_ =
            line_index < file.line_offsets.size() ? file.line_offsets[line_index]
                                                   : 0;
    } else {
        current_line_ = {};
        current_line_number_ =
            file.line_base + static_cast<std::uint32_t>(line_index + 1);
        current_line_start_ = 0;
    }
    current_file_id_ = file.file_id;
    node_loc_ = context_loc();
}

void ProjectParser::warn(std::string name, const ParseContext& ctx,
                         std::string message, bool unresolved, ast::RefId ref,
                         bool type_resolution) {
    result_.warnings.push_back({std::move(name), ctx.file, ctx.line,
                                std::move(message), unresolved, ref,
                                type_resolution});
    if (unresolved) ++unresolved_;
}

bool ProjectParser::parse_expression_text(std::string_view text, ExprId& out) {
    std::size_t base = 0;
    if (!text.empty() && text.data() >= current_line_.data() &&
        text.data() <= current_line_.data() + current_line_.size()) {
        base = static_cast<std::size_t>(text.data() - current_line_.data());
    }
    ExprParser parser(*this, text, base);
    if (!parser.parse_expression(out)) return false;
    return true;
}

bool ProjectParser::parse_list_text(std::string_view text,
                                    std::vector<ExprId>& out) {
    std::size_t base = 0;
    if (!text.empty() && text.data() >= current_line_.data() &&
        text.data() <= current_line_.data() + current_line_.size()) {
        base = static_cast<std::size_t>(text.data() - current_line_.data());
    }
    ExprParser parser(*this, text, base);
    return parser.parse_expression_list(out);
}

bool ProjectParser::is_block_stop(
    std::string_view trimmed, const std::vector<std::string>& stops) const {
    Directive directive;
    if (!split_directive(trimmed, directive)) return false;
    for (const std::string& stop : stops) {
        if (directive.name == stop) return true;
    }
    return false;
}

StmtId ProjectParser::add_empty_stmt(ast::SourceLoc loc) {
    Stmt stmt;
    stmt.kind = StmtKind::Empty;
    stmt.loc = loc;
    return builder_.add_stmt(stmt);
}

StmtId ProjectParser::add_comment_stmt(std::string_view text,
                                       ast::SourceLoc loc) {
    Stmt stmt;
    stmt.kind = StmtKind::Comment;
    stmt.text = builder_.intern(text);
    stmt.loc = loc;
    return builder_.add_stmt(stmt);
}


}  // namespace ecxx::text
