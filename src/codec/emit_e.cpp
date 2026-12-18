#include "codec/emit_e.h"

#include "common/encoding.h"

#include <algorithm>
#include <cstring>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ecxx::codec {
namespace {

using ast::ArrayHint;
using ast::CallKind;
using ast::Case;
using ast::Expr;
using ast::ExprId;
using ast::ExprKind;
using ast::IndexKind;
using ast::LitKind;
using ast::MemberStyle;
using ast::Method;
using ast::NodeExtra;
using ast::Origin;
using ast::Program;
using ast::Range;
using ast::Ref;
using ast::RefId;
using ast::Seg1Rec;
using ast::Stmt;
using ast::StmtId;
using ast::StmtKind;
using ast::StringId;

constexpr std::uint32_t kMaxDepth = 512;
constexpr std::uint16_t kLibUser = 0xFFFEu;
constexpr std::uint16_t kLibDll = 0xFFFDu;
constexpr std::uint16_t kLibEmpty = 0xFFFFu;
// ECL 链式调用（3A 21）的隐式 self 占位接收者。模块 .ec 的真实字节形如
// `38 FE FF 00 05 3A 21 ...`（38 后不跟 37，由整个链的 37 收尾）；
// 模块导入为 codegen 把该占位 base 清 0，t2e 发射时按原编码写回。
// 证据：HPSocket .ec 的 GetErrorClear 等方法体，以及
// tmp/r-rebuild/mod_current5.e 中同形态字节（0x0500FFFE ×1）。
constexpr std::uint32_t kSelfPlaceholderTag = 0x0500FFFEu;

constexpr std::uint32_t kFlagHadSep = 1u;  // NodeExtra.reserved bit0

std::string hex8(std::uint32_t value) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string text = "0x";
    for (int shift = 28; shift >= 0; shift -= 4) {
        text.push_back(kHex[(value >> shift) & 0x0F]);
    }
    return text;
}

bool range_in(Range range, std::size_t size) {
    return range.begin <= size && range.count <= size - range.begin;
}

struct Registration {
    std::uint32_t origin = 0;  // AST 原始方法内偏移（FromE 重排键）
    std::uint32_t offset = 0;  // 本次发射的方法内偏移
};

struct Seg1Emission {
    Seg1Rec record;
    std::uint16_t index = 0;  // 1 基；FromE 用 MethodExtra 顺序
};

class MethodEmitter {
public:
    MethodEmitter(const Program& program, const Method& method,
                  EmitMethodReport* report, bool lossy_gbk)
        : program_(program),
          method_(method),
          arena_(program.arena),
          report_(report),
          lossy_gbk_(lossy_gbk),
          from_e_(method.extra.origin ==
                  static_cast<std::uint8_t>(Origin::FromE)) {
        if (report_ != nullptr) *report_ = EmitMethodReport{};
    }

    common::Result<MethodCodeBytes> run() {
        if (method_.extra.origin !=
                static_cast<std::uint8_t>(Origin::FromE) &&
            method_.extra.origin !=
                static_cast<std::uint8_t>(Origin::FromTxt)) {
            return fail_result(0, "方法 origin 非法: " +
                                      std::to_string(method_.extra.origin));
        }
        const Stmt* body = ast::stmt_at(program_, method_.body);
        if (body == nullptr || body->kind != StmtKind::Block) {
            return fail_result(0, "方法 body 必须是 Block");
        }
        if (!range_in(body->kids, arena_.stmt_children.size())) {
            return fail_result(body->offset, "方法 body 语句区间越界");
        }
        code_.reserve(method_.extra.code_len != 0 ? method_.extra.code_len
                                                  : 256);
        if (!emit_stmt_list(body->kids, body->offset, 0)) return status_;
        if (!from_e_ && body->kids.count == 0) {
            // FromTxt 空方法体：IDE 要求每个子程序方法体至少一条 19B 空语句
            // （`子程序1` 原六段 [4,0,0,0,0,19]，seg0=[0]）。FromE 空方法
            // 原本就有 Empty 语句，不注入。
            emit_empty_stmt(body->offset);
        }
        if (failed_) return status_;

        MethodCodeBytes out;
        std::vector<std::uint32_t> seg0;
        std::vector<std::uint32_t> seg2;
        std::vector<std::uint32_t> seg3;
        std::vector<std::uint32_t> seg4;
        if (!finalize_offsets(seg0_, method_.extra.seg0, seg0) ||
            !finalize_offsets(seg2_, method_.extra.seg2, seg2) ||
            !finalize_offsets(seg3_, method_.extra.seg3, seg3) ||
            !finalize_offsets(seg4_, method_.extra.seg4, seg4) ||
            !finalize_seg1(out.seg1)) {
            return status_;
        }
        out.seg0 = serialize_offsets(seg0);
        out.seg2 = serialize_offsets(seg2);
        out.seg3 = serialize_offsets(seg3);
        out.seg4 = serialize_offsets(seg4);
        out.seg5 = std::move(code_);
        fill_report(out);
        return out;
    }

private:
    // ---- 错误 ----

    bool fail(std::uint32_t offset, std::string message) {
        if (!failed_) {
            failed_ = true;
            std::string prefix = "method=" + hex8(method_.tag);
            const std::string_view name =
                ast::string_at(program_, method_.name);
            if (!name.empty()) {
                prefix += " name=\"";
                prefix += name;
                prefix += "\"";
            }
            prefix += " offset=" + std::to_string(offset);
            status_ = common::Status::failure(prefix + ": " + std::move(message),
                                              offset);
        }
        return false;
    }

    common::Result<MethodCodeBytes> fail_result(std::uint32_t offset,
                                                std::string message) {
        fail(offset, std::move(message));
        return status_;
    }

    // ---- 小端写入 ----

    void put_u8(std::uint8_t value) { code_.push_back(value); }

    void put_u16(std::uint16_t value) {
        code_.push_back(static_cast<std::uint8_t>(value & 0xFF));
        code_.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFF));
    }

    void put_u32(std::uint32_t value) {
        for (int shift = 0; shift < 32; shift += 8) {
            code_.push_back(
                static_cast<std::uint8_t>((value >> shift) & 0xFF));
        }
    }

    void put_u64(std::uint64_t value) {
        for (int shift = 0; shift < 64; shift += 8) {
            code_.push_back(
                static_cast<std::uint8_t>((value >> shift) & 0xFF));
        }
    }

    void put_bytes(std::span<const std::uint8_t> bytes) {
        code_.insert(code_.end(), bytes.begin(), bytes.end());
    }

    void put_zeros(std::size_t count) {
        code_.insert(code_.end(), count, static_cast<std::uint8_t>(0));
    }

    // ---- 区间/登记 ----

    bool get_blob(Range range, std::uint32_t offset, const char* what,
                  std::span<const std::uint8_t>& out) {
        if (!range_in(range, arena_.blobs.size())) {
            return fail(offset, std::string(what) + " 区间越界");
        }
        out = std::span<const std::uint8_t>(arena_.blobs.data() + range.begin,
                                            range.count);
        return true;
    }

    const NodeExtra* get_extra(std::uint32_t id, std::uint32_t offset,
                               const char* what) {
        if (id == 0) return nullptr;
        if (id > arena_.extras.size()) {
            fail(offset, std::string(what) + " extra 下标越界");
            return nullptr;
        }
        return &arena_.extras[id - 1];
    }

    const Ref* require_ref(RefId id, std::uint32_t offset, const char* what) {
        if (id == 0) {
            fail(offset, std::string(what) + " 缺少 Ref");
            return nullptr;
        }
        if (id > arena_.refs.size()) {
            fail(offset, std::string(what) + " Ref 下标越界");
            return nullptr;
        }
        const Ref& ref = arena_.refs[id - 1];
        if (ref.bound == 0) {
            fail(offset, std::string(what) + " 的 Ref 未绑定 (tag=" +
                             hex8(ref.tag) + ")");
            return nullptr;
        }
        return &ref;
    }

    bool had_sep(const NodeExtra* extra, bool fallback) const {
        // parse_txt 的 NodeExtra 只保存 call_kind/member_style，不写 reserved；
        // t2e 产物（FromTxt）的参数表统一以 36 开头，接收者形态再关闭。
        if (!from_e_) return true;
        if (extra == nullptr) return fallback;
        return (extra->reserved & kFlagHadSep) != 0;
    }

    void register_seg(std::vector<Registration>& segment, std::uint32_t origin,
                      std::uint32_t offset) {
        segment.push_back(Registration{origin, offset});
    }

    bool check_header_override(const NodeExtra* extra, std::size_t at,
                               std::uint32_t raw_value,
                               std::uint32_t semantic, const char* what) {
        if (extra == nullptr || report_ == nullptr) return true;
        std::span<const std::uint8_t> raw;
        if (!get_blob(extra->header_raw, 0, "header_raw", raw)) return false;
        if (raw.size() < at + 4) return true;
        std::uint32_t value = 0;
        for (int i = 0; i < 4; ++i) {
            value |= static_cast<std::uint32_t>(raw[at + i]) << (8 * i);
        }
        (void)raw_value;
        if (value != semantic) {
            report_->header_semantic_override = true;
            if (report_->detail.empty()) {
                report_->detail = std::string("header ") + what + " raw=" +
                                  hex8(value) + " semantic=" +
                                  hex8(semantic);
            }
        }
        return true;
    }

    bool check_header_override_u16(const NodeExtra* extra, std::size_t at,
                                   std::uint32_t semantic, const char* what) {
        if (extra == nullptr || report_ == nullptr) return true;
        std::span<const std::uint8_t> raw;
        if (!get_blob(extra->header_raw, 0, "header_raw", raw)) return false;
        if (raw.size() < at + 2) return true;
        std::uint32_t value = static_cast<std::uint32_t>(raw[at]) |
                              (static_cast<std::uint32_t>(raw[at + 1]) << 8);
        if (value != semantic) {
            report_->header_semantic_override = true;
            if (report_->detail.empty()) {
                report_->detail = std::string("header ") + what + " raw=" +
                                  hex8(value) + " semantic=" +
                                  hex8(semantic);
            }
        }
        return true;
    }

    // ---- 备注 ----

    bool emit_note_raw(Range raw_range, StringId text, std::uint32_t offset) {
        if (raw_range.count != 0) {
            std::span<const std::uint8_t> raw;
            if (!get_blob(raw_range, offset, "备注原文", raw)) return false;
            put_u32(static_cast<std::uint32_t>(raw.size()));
            put_bytes(raw);
            return true;
        }
        if (text != 0) {
            const std::string_view utf8 = ast::string_at(program_, text);
            if (!utf8.empty()) {
                auto encoded = lossy_gbk_ ? common::utf8_to_gbk_lossy(utf8)
                                          : common::utf8_to_gbk(utf8);
                if (!encoded.ok()) {
                    std::string detail =
                        common::format_gbk_unencodable(utf8);
                    if (detail.empty()) {
                        detail = encoded.status().to_string();
                    }
                    return fail(offset, "备注 UTF-8 → GBK 失败: " + detail);
                }
                const std::string& gbk = encoded.value();
                put_u32(static_cast<std::uint32_t>(gbk.size() + 1));
                put_bytes(std::span<const std::uint8_t>(
                    reinterpret_cast<const std::uint8_t*>(gbk.data()),
                    gbk.size()));
                put_u8(0);
                return true;
            }
        }
        put_u32(0);
        return true;
    }

    bool emit_note(const NodeExtra* extra, StringId text,
                   std::uint32_t offset) {
        return emit_note_raw(extra != nullptr ? extra->note_raw : Range{}, text,
                             offset);
    }

    // ---- 头 ----

    // 6B：12B 头（无 kind），第二个 u32 是块 flags（0x200000=IDE 注释块）。
    bool write_header12(const NodeExtra* extra, std::uint32_t offset) {
        if (extra == nullptr || extra->header_raw.count == 0) {
            put_u32(0);
            put_u32(extra != nullptr ? extra->block_flags : 0u);
            put_zeros(4);
            return true;
        }
        std::span<const std::uint8_t> raw;
        if (!get_blob(extra->header_raw, offset, "块头原文", raw)) return false;
        if (raw.size() != 12) {
            return fail(offset, "块头原文长度不是 12: " +
                                    std::to_string(raw.size()));
        }
        put_bytes(raw);
        return true;
    }

    // 6C/70/6D6E：u32 kind + u32 flags + 4B 保留零域（保留原文；
    // 无原文时用 NodeExtra.block_flags 写回语义 flags）。
    bool write_header_kind(const NodeExtra* extra, std::uint32_t kind,
                           std::uint32_t offset) {
        put_u32(kind);
        if (extra != nullptr && extra->header_raw.count != 0) {
            std::span<const std::uint8_t> raw;
            if (!get_blob(extra->header_raw, offset, "块头原文", raw)) {
                return false;
            }
            if (raw.size() != 12) {
                return fail(offset, "块头原文长度不是 12: " +
                                        std::to_string(raw.size()));
            }
            code_.insert(code_.end(), raw.begin() + 4, raw.end());
        } else {
            put_u32(extra != nullptr ? extra->block_flags : 0u);
            put_zeros(4);
        }
        return true;
    }

    bool write_zeros_raw(Range range, std::size_t expected,
                         std::uint32_t offset, const char* what) {
        if (range.count == 0) {
            put_zeros(expected);
            return true;
        }
        std::span<const std::uint8_t> raw;
        if (!get_blob(range, offset, what, raw)) return false;
        if (raw.size() != expected) {
            return fail(offset, std::string(what) + " 长度不是 " +
                                    std::to_string(expected) + ": " +
                                    std::to_string(raw.size()));
        }
        put_bytes(raw);
        return true;
    }

    // ---- 参数 ----

    bool emit_arg(ExprId id, std::vector<Registration>* extras,
                  std::uint32_t depth) {
        // parse_txt 用 0 表示调用参数表里的空洞（如 `标准输出 (, s)`）；
        // .e 中对应 16（空）。FromE 的 AST 不会出现空实参。
        if (id == 0) {
            if (from_e_) {
                return fail(0, "实参表达式 Id 为空或越界: 0");
            }
            put_u8(0x16);
            return true;
        }
        if (extras != nullptr) {
            const Expr* expr = ast::expr_at(program_, id);
            if (expr == nullptr) {
                return fail(0, "实参表达式 Id 越界");
            }
            extras->push_back(Registration{
                expr->offset, static_cast<std::uint32_t>(code_.size())});
        }
        return emit_value(id, true, depth);
    }

    // 接收者实参：FromTxt 的 parse_txt 把 receiver 放在 expr_a、kids 不含它；
    // .e 的接收者形态使用裸 38（无 1D、带 37）。FromE 的 kids 已含 receiver。
    bool emit_receiver_arg(ExprId id, std::vector<Registration>* extras,
                           std::uint32_t depth) {
        const Expr* expr = ast::expr_at(program_, id);
        if (expr == nullptr) {
            return fail(0, "接收者表达式 Id 为空或越界");
        }
        if (!from_e_ && expr->kind == ExprKind::RefExpr && expr->source == 0) {
            const Ref* ref = require_ref(expr->ref, expr->offset, "接收者");
            if (ref == nullptr) return false;
            if (extras != nullptr) {
                extras->push_back(Registration{
                    expr->offset, static_cast<std::uint32_t>(code_.size())});
            }
            put_u8(0x38);
            put_u32(ref->tag);
            put_u8(0x37);
            return true;
        }
        return emit_arg(id, extras, depth);
    }

    bool call_receiver_in_args(ExprId receiver, Range args) const {
        if (receiver == 0 || args.count == 0) return false;
        if (!range_in(args, arena_.expr_children.size())) return false;
        return arena_.expr_children[args.begin] == receiver;
    }

    // 链内首实参是否为“裸 38 接收者”（`38 <var>`/`arr[i]`/成员链根）：
    // FromTxt 的接收者标记 source=0x38，普通实参是 0x1D/未标记。
    bool is_bare_chain_receiver(ExprId id) const {
        const Expr* expr = ast::expr_at(program_, id);
        if (expr == nullptr) return false;
        if (expr->kind == ExprKind::RefExpr) return expr->source == 0x38;
        if (expr->kind == ExprKind::Member ||
            expr->kind == ExprKind::Index) {
            return is_bare_chain_receiver(expr->expr_a);
        }
        return false;
    }

    bool emit_args_list(std::span<const ExprId> args, bool sep,
                        std::vector<Registration>* extras,
                        std::uint32_t depth) {
        if (sep) put_u8(0x36);
        for (const ExprId id : args) {
            if (!emit_arg(id, extras, depth)) return false;
        }
        put_u8(0x01);
        return true;
    }

    bool emit_args_range(Range range, bool sep,
                         std::vector<Registration>* extras,
                         std::uint32_t offset, std::uint32_t depth) {
        if (!range_in(range, arena_.expr_children.size())) {
            return fail(offset, "实参区间越界");
        }
        if (sep) put_u8(0x36);
        for (std::uint32_t i = 0; i < range.count; ++i) {
            if (!emit_arg(arena_.expr_children[range.begin + i], extras,
                          depth)) {
                return false;
            }
        }
        put_u8(0x01);
        return true;
    }

    // ---- 值 ----

    bool emit_value(ExprId id, bool close_chain, std::uint32_t depth) {
        const Expr* expr = ast::expr_at(program_, id);
        if (expr == nullptr) {
            return fail(0, "表达式 Id 为空或越界: " + std::to_string(id));
        }
        if (depth > kMaxDepth) {
            return fail(expr->offset, "表达式递归深度超过 512");
        }
        const NodeExtra* extra =
            get_extra(expr->extra, expr->offset, "表达式");
        if (failed_) return false;
        switch (expr->kind) {
            case ExprKind::Literal:
                return emit_literal(*expr, extra);
            case ExprKind::RefExpr:
                return emit_ref_expr(*expr, close_chain);
            case ExprKind::Member:
                return emit_member(*expr, close_chain, depth);
            case ExprKind::Index:
                return emit_index(*expr, close_chain, depth);
            case ExprKind::CallExpr:
                return emit_call_expr(*expr, extra, close_chain, depth);
            case ExprKind::Binary: {
                if (!from_e_) return emit_binary_flat(*expr, depth);
                if (!range_in(expr->kids, arena_.expr_children.size())) {
                    return fail(expr->offset, "运算符实参区间越界");
                }
                if (expr->kids.count != 2) {
                    return fail(expr->offset,
                                "运算符实参数不是 2: " +
                                    std::to_string(expr->kids.count));
                }
                return emit_call21(*expr, extra, depth);
            }
            case ExprKind::Unary: {
                if (!range_in(expr->kids, arena_.expr_children.size())) {
                    return fail(expr->offset, "运算符实参区间越界");
                }
                if (expr->kids.count != 1) {
                    return fail(expr->offset,
                                "运算符实参数不是 1: " +
                                    std::to_string(expr->kids.count));
                }
                // B104（代码段）：文本工程默认（非 strict）保留 Unary AST
                // 以维持 `b ＋ (-1)` 等诊断口径，但写出 .e 时按 IDE 口径
                // 折成单个负字面量（IDE `返回 (-1)` 为 `17 + f64`）。
                // FromE 路径必须原样写回，不能折叠。
                if (!from_e_ && expr->u16a == 21) {
                    const Expr* operand = ast::expr_at(
                        program_, arena_.expr_children[expr->kids.begin]);
                    if (operand != nullptr &&
                        operand->kind == ExprKind::Literal) {
                        Expr folded = *operand;
                        if (folded.lit_kind ==
                            static_cast<std::uint8_t>(LitKind::Int)) {
                            folded.value =
                                static_cast<std::uint64_t>(0) - folded.value;
                            return emit_literal(folded, extra);
                        }
                        if (folded.lit_kind ==
                            static_cast<std::uint8_t>(LitKind::Double)) {
                            double value = 0.0;
                            std::memcpy(&value, &folded.value,
                                        sizeof(value));
                            value = -value;
                            std::memcpy(&folded.value, &value,
                                        sizeof(value));
                            return emit_literal(folded, extra);
                        }
                    }
                }
                return emit_call21(*expr, extra, depth);
            }
            case ExprKind::Array:
                return emit_array(*expr, depth);
            case ExprKind::RawExpr: {
                std::span<const std::uint8_t> raw;
                if (!get_blob(expr->kids, expr->offset, "RawExpr", raw)) {
                    return false;
                }
                if (raw.empty()) {
                    return fail(expr->offset, "RawExpr 空区间");
                }
                put_bytes(raw);
                return true;
            }
        }
        return fail(expr->offset, "未知表达式种类: " +
                                      std::to_string(
                                          static_cast<unsigned>(expr->kind)));
    }

    bool emit_literal(const Expr& expr, const NodeExtra* extra) {
        (void)extra;
        const std::uint8_t kind = expr.lit_kind;
        if (kind > static_cast<std::uint8_t>(LitKind::ByteSet)) {
            return fail(expr.offset, "Literal lit_kind 非法: " +
                                         std::to_string(kind));
        }
        switch (static_cast<LitKind>(kind)) {
            case LitKind::Empty:
                put_u8(0x16);
                return true;
            case LitKind::Bool:
                put_u8(0x18);
                put_u16(static_cast<std::uint16_t>(expr.value & 0xFFFFu));
                return true;
            case LitKind::Int: {
                put_u8(0x17);
                const double value =
                    static_cast<double>(static_cast<std::int64_t>(expr.value));
                std::uint64_t bits = 0;
                std::memcpy(&bits, &value, sizeof(bits));
                put_u64(bits);
                return true;
            }
            case LitKind::Double:
                put_u8(0x17);
                put_u64(expr.value);
                return true;
            case LitKind::Date:
                put_u8(0x19);
                put_u64(expr.value);
                return true;
            case LitKind::Text: {
                put_u8(0x1A);
                if (expr.kids.count != 0) {
                    std::span<const std::uint8_t> raw;
                    if (!get_blob(expr.kids, expr.offset, "文本常量", raw)) {
                        return false;
                    }
                    put_u32(static_cast<std::uint32_t>(raw.size()));
                    put_bytes(raw);
                    return true;
                }
                if (expr.text != 0) {
                    const std::string_view utf8 =
                        ast::string_at(program_, expr.text);
                    auto encoded = lossy_gbk_ ? common::utf8_to_gbk_lossy(utf8)
                                              : common::utf8_to_gbk(utf8);
                    if (!encoded.ok()) {
                        std::string detail =
                            common::format_gbk_unencodable(utf8);
                        if (detail.empty()) {
                            detail = encoded.status().to_string();
                        }
                        return fail(expr.offset,
                                    "文本常量 UTF-8 → GBK 失败: " + detail);
                    }
                    const std::string& gbk = encoded.value();
                    put_u32(static_cast<std::uint32_t>(gbk.size() + 1));
                    put_bytes(std::span<const std::uint8_t>(
                        reinterpret_cast<const std::uint8_t*>(gbk.data()),
                        gbk.size()));
                    put_u8(0);
                    return true;
                }
                // 空文本：官方格式长度含末尾 NUL，即 1A 01 00 00 00 00。
                // 只影响 LitKind::Text 且 text==0 的分支，其他 literal 不受影响。
                put_u32(1);
                put_u8(0);
                return true;
            }
            case LitKind::Const: {
                const Ref* ref =
                    require_ref(expr.ref, expr.offset, "用户常量");
                if (ref == nullptr) return false;
                put_u8(0x1B);
                put_u32(ref->tag);
                register_seg(seg4_, expr.offset,
                             static_cast<std::uint32_t>(code_.size() - 5));
                return true;
            }
            case LitKind::LibConst: {
                const Ref* ref =
                    require_ref(expr.ref, expr.offset, "库常量");
                if (ref == nullptr) return false;
                std::uint32_t code = ref->tag;
                if (code == 0) {
                    code = ((expr.u32b + 1) << 16) |
                           static_cast<std::uint32_t>(ref->lib + 1);
                }
                put_u8(0x1C);
                put_u32(code);
                return true;
            }
            case LitKind::TypeEnum: {
                const Ref* ref =
                    require_ref(expr.ref, expr.offset, "类型枚举");
                if (ref == nullptr) return false;
                std::uint32_t code = ref->tag;
                if (code == 0) {
                    code = (static_cast<std::uint32_t>(ref->lib + 1) << 16) |
                           (expr.u32b + 1);
                }
                // R23-4：u32c 已保存 0x23 的原始元素字段（0=缺省，非 0
                // 为 1 基），直接写回；旧的“非 0 才 +1”会吞掉 raw=1。
                const std::uint32_t element = expr.u32c;
                put_u8(0x23);
                put_u32(code);
                put_u16(static_cast<std::uint16_t>(element & 0xFFFF));
                put_u16(static_cast<std::uint16_t>((element >> 16) & 0xFFFF));
                return true;
            }
            case LitKind::SubPtr: {
                const Ref* ref =
                    require_ref(expr.ref, expr.offset, "子程序指针");
                if (ref == nullptr) return false;
                put_u8(0x1E);
                put_u32(ref->tag);
                register_seg(seg2_, expr.offset,
                             static_cast<std::uint32_t>(code_.size() - 5));
                return true;
            }
            case LitKind::ByteSet: {
                // 唯一来源是 module_import 给“声明了字节集返回值但无实现体”
                // 的方法补的零值（append_default_return）：value=0、无数据。
                // `.e` 字节集字面量是 `1F value* 20`，空字节集即 `1F 20`
                // （bytecode.md §1/§2）。带数据的 ByteSet 字面量没有字节级
                // 证据，明确报错而不是静默写成空集。
                if (expr.kids.count != 0 || expr.text != 0) {
                    return fail(expr.offset,
                                "非空 Literal(ByteSet) 无法编码为 .e 字面量");
                }
                put_u8(0x1F);
                put_u8(0x20);
                return true;
            }
        }
        return fail(expr.offset, "未知 Literal 种类");
    }

    bool emit_ref_expr(const Expr& expr, bool close_chain) {
        const Ref* ref = require_ref(expr.ref, expr.offset, "变量");
        if (ref == nullptr) return false;
        std::uint8_t source = expr.source;
        // parse_txt 不区分 1D/38；普通变量引用默认 1D（接收者由调用方走裸 38）。
        if (source == 0 && !from_e_) source = 0x1D;
        if (source == 0x1D) {
            put_u8(0x1D);
            register_seg(seg3_, expr.offset,
                         static_cast<std::uint32_t>(code_.size() - 1));
        } else if (source != 0x38) {
            return fail(expr.offset, "RefExpr source 非法: " +
                                         std::to_string(expr.source));
        }
        put_u8(0x38);
        put_u32(ref->tag);
        if (close_chain) put_u8(0x37);
        return true;
    }

    bool emit_member(const Expr& expr, bool close_chain, std::uint32_t depth) {
        const Ref* ref = require_ref(expr.ref, expr.offset, "成员");
        if (ref == nullptr) return false;
        if (expr.expr_a == 0) {
            // 独立 39 值（无链基）：没有 37 终止符。
            put_u8(0x39);
            put_u32(ref->tag);
            put_u32(expr.u32a);
            return true;
        }
        if (!emit_value(expr.expr_a, false, depth + 1)) return false;
        put_u8(0x39);
        put_u32(ref->tag);
        put_u32(expr.u32a);
        if (close_chain) put_u8(0x37);
        return true;
    }

    // 下标操作数：t2e 对“变量链”（变量、成员链、嵌套下标链）写在 3A 后时
    // 使用裸 38，不登记段 3（见 docs/reference/bytecode.md §2.4、
    // et T2E表达式 T2C_发射下标）。链内的普通表达式（如 a[i+1] 的 i）仍走
    // emit_value，保持 1D+seg3。仅 FromTxt 需要现算；FromE 由 source 字节决定。
    bool emit_index_operand(ExprId id, bool close_chain,
                            std::uint32_t depth) {
        if (from_e_) return emit_value(id, close_chain, depth);
        const Expr* expr = ast::expr_at(program_, id);
        if (expr == nullptr) {
            return fail(0, "下标表达式 Id 为空或越界: " +
                               std::to_string(id));
        }
        if (depth > kMaxDepth) {
            return fail(expr->offset, "表达式递归深度超过 512");
        }
        if (expr->kind == ExprKind::RefExpr) {
            // parse_txt 的变量 source=0；已是 38 也照写，其它交给普通值路径。
            if (expr->source != 0 && expr->source != 0x38) {
                return emit_value(id, close_chain, depth);
            }
            const Ref* ref = require_ref(expr->ref, expr->offset, "下标变量");
            if (ref == nullptr) return false;
            put_u8(0x38);
            put_u32(ref->tag);
            if (close_chain) put_u8(0x37);
            return true;
        }
        if (expr->kind == ExprKind::Member) {
            const Ref* ref =
                require_ref(expr->ref, expr->offset, "下标成员");
            if (ref == nullptr) return false;
            if (expr->expr_a == 0) {
                // 与 emit_member 的独立 39 一致：无链基、无 37。
                put_u8(0x39);
                put_u32(ref->tag);
                put_u32(expr->u32a);
                return true;
            }
            if (!emit_index_operand(expr->expr_a, false, depth + 1)) {
                return false;
            }
            put_u8(0x39);
            put_u32(ref->tag);
            put_u32(expr->u32a);
            if (close_chain) put_u8(0x37);
            return true;
        }
        if (expr->kind == ExprKind::Index) {
            return emit_index_impl(*expr, close_chain, depth, true);
        }
        return emit_value(id, close_chain, depth);
    }

    bool emit_index(const Expr& expr, bool close_chain, std::uint32_t depth) {
        return emit_index_impl(expr, close_chain, depth, false);
    }

    bool emit_index_impl(const Expr& expr, bool close_chain,
                         std::uint32_t depth, bool bare_base) {
        if (expr.expr_a == 0) {
            return fail(expr.offset, "Index 缺少链基");
        }
        std::uint8_t kind = expr.u8a;
        if (kind > static_cast<std::uint8_t>(IndexKind::Call)) {
            return fail(expr.offset, "IndexKind 非法: " +
                                         std::to_string(kind));
        }
        std::uint32_t const_index = expr.u32a;
        // parse_txt 把 `a[1]` 解析成 IndexKind::Expr + 整数字面量；
        // t2e 产物使用 `3A 3B <u32>` 常量下标形态，FromTxt 现算时折叠。
        if (!from_e_ && static_cast<IndexKind>(kind) == IndexKind::Expr &&
            expr.expr_b != 0) {
            const Expr* index_expr = ast::expr_at(program_, expr.expr_b);
            if (index_expr != nullptr && index_expr->kind == ExprKind::Literal &&
                index_expr->lit_kind == static_cast<std::uint8_t>(LitKind::Int)) {
                kind = static_cast<std::uint8_t>(IndexKind::Const);
                const_index = static_cast<std::uint32_t>(index_expr->value);
            }
        }
        if (bare_base) {
            if (!emit_index_operand(expr.expr_a, false, depth + 1)) {
                return false;
            }
        } else if (!emit_value(expr.expr_a, false, depth + 1)) {
            return false;
        }
        put_u8(0x3A);
        switch (static_cast<IndexKind>(kind)) {
            case IndexKind::Const:
                if (expr.expr_b != 0 &&
                    kind == expr.u8a) {
                    return fail(expr.offset, "常量下标不应有下标表达式");
                }
                put_u8(0x3B);
                put_u32(const_index);
                if (expr.u8b != 0 || close_chain) put_u8(0x37);
                return true;
            case IndexKind::Expr:
                if (expr.expr_b == 0) {
                    return fail(expr.offset, "下标表达式为空");
                }
                if (!emit_index_operand(expr.expr_b, true, depth + 1)) {
                    return false;
                }
                if (expr.u8b != 0 || close_chain) put_u8(0x37);
                return true;
            case IndexKind::Call:
                if (expr.expr_b == 0) {
                    return fail(expr.offset, "下标调用表达式为空");
                }
                if (!emit_value(expr.expr_b, false, depth + 1)) return false;
                if (close_chain) put_u8(0x37);
                return true;
        }
        return fail(expr.offset, "未知 IndexKind");
    }

    void collect_binary_operands(ExprId id, std::uint32_t tag,
                                 std::uint16_t lib,
                                 std::vector<ExprId>& out) {
        const Expr* expr = ast::expr_at(program_, id);
        if (expr != nullptr && expr->kind == ExprKind::Binary &&
            expr->kids.count == 2) {
            const Ref* ref = ast::ref_at(program_, expr->ref);
            if (ref != nullptr && ref->tag == tag && ref->lib == lib &&
                range_in(expr->kids, arena_.expr_children.size())) {
                // 只沿**左操作数**展开左结合链（`a+b+c` → [a,b,c]）。
                // 右操作数保持嵌套调用：右嵌套同运算符（`Len － (pos －
                // value)`）是不同语义，官方 .e 发成嵌套 `21 <op>`，不能
                // 折叠成三实参减法（zyJson2.6.e JsonValue_TranslationIn
                // 实测差 19B，见 t2e-free-sub-chain.md 追加 6）。
                collect_binary_operands(
                    arena_.expr_children[expr->kids.begin], tag, lib, out);
                out.push_back(
                    arena_.expr_children[expr->kids.begin + 1]);
                return;
            }
        }
        out.push_back(id);
    }

    // t2e 把同一运算符的左结合链折叠成一次多实参调用（如 a+b+c）。
    bool emit_binary_flat(const Expr& expr, std::uint32_t depth) {
        const Ref* ref = require_ref(expr.ref, expr.offset, "运算符");
        if (ref == nullptr) return false;
        std::vector<ExprId> args;
        args.reserve(4);
        // 根节点自身不参与 collect；只展开左操作数（左结合链），右操作数
        // 原样保留为实参，右嵌套同运算符由 emit_value 递归成嵌套调用。
        if (!range_in(expr.kids, arena_.expr_children.size())) {
            return fail(expr.offset, "运算符实参区间越界");
        }
        collect_binary_operands(arena_.expr_children[expr.kids.begin],
                                ref->tag, ref->lib, args);
        for (std::uint32_t i = 1; i < expr.kids.count; ++i) {
            args.push_back(arena_.expr_children[expr.kids.begin + i]);
        }
        if (args.size() < 2) {
            return fail(expr.offset,
                        "二元运算符实参数少于 2: " +
                            std::to_string(args.size()));
        }
        const std::uint32_t start = static_cast<std::uint32_t>(code_.size());
        put_u8(0x21);
        put_u32(ref->tag);
        put_u16(ref->lib);
        put_zeros(10);
        if (ref->lib == kLibUser || ref->lib == kLibDll) {
            register_seg(seg2_, expr.offset, start);
        }
        put_u8(0x36);
        for (const ExprId id : args) {
            if (!emit_value(id, true, depth + 1)) return false;
        }
        put_u8(0x01);
        return true;
    }

    bool emit_call_expr(const Expr& expr, const NodeExtra* extra,
                        bool close_chain, std::uint32_t depth) {
        const std::uint8_t call_kind = extra != nullptr ? extra->call_kind
                                                        : static_cast<std::uint8_t>(
                                                              CallKind::Expr);
        if (call_kind > static_cast<std::uint8_t>(CallKind::ChainIndex)) {
            return fail(expr.offset, "CallKind 非法: " +
                                         std::to_string(call_kind));
        }
        if (static_cast<CallKind>(call_kind) == CallKind::ChainMember) {
            if (expr.expr_a == 0) {
                // 模块导入为 codegen 把隐式 self 占位 base（0x0500FFFE）
                // 清成 0；t2e 发射按官方编码写回裸接收者 `38 <tag>`，
                // 不加 37（链由后续 3A/37 结构收尾）。
                put_u8(0x38);
                put_u32(kSelfPlaceholderTag);
            } else if (!emit_value(expr.expr_a, false, depth + 1)) {
                return false;
            }
            put_u8(0x3A);
            if (!emit_call21(expr, extra, depth)) return false;
            if (close_chain) put_u8(0x37);
            return true;
        }
        if (!emit_call21(expr, extra, depth)) return false;
        return true;
    }

    // 隐式 self 链基 `38 0500FFFE` 的链调用：接收者已作为第一个实参，
    // 参数表不再写 36（与官方 `.e` 的 `38 FEFF0005 3A 21 …` 一致）。
    bool is_self_placeholder_base(ExprId id) const {
        const Expr* base = ast::expr_at(program_, id);
        if (base == nullptr || base->kind != ExprKind::RefExpr) return false;
        const Ref* ref = ast::ref_at(program_, base->ref);
        return ref != nullptr && ref->tag == kSelfPlaceholderTag;
    }

    // 21 头 + 参数表。ChainMember 的 0x3A 由调用方先写。
    bool emit_call21(const Expr& expr, const NodeExtra* extra,
                     std::uint32_t depth) {
        const Ref* ref = require_ref(expr.ref, expr.offset, "被调");
        if (ref == nullptr) return false;
        const std::uint32_t start = static_cast<std::uint32_t>(code_.size());
        put_u8(0x21);
        put_u32(ref->tag);
        put_u16(ref->lib);
        if (extra != nullptr && extra->header_raw.count != 0) {
            std::span<const std::uint8_t> raw;
            if (!get_blob(extra->header_raw, expr.offset, "21 头原文", raw)) {
                return false;
            }
            if (raw.size() < 17) {
                return fail(expr.offset, "21 头原文长度不足 17: " +
                                             std::to_string(raw.size()));
            }
            code_.insert(code_.end(), raw.begin() + 7, raw.begin() + 17);
        } else {
            put_zeros(10);
        }
        if (!check_header_override(extra, 1, 0, ref->tag, "21.tag") ||
            !check_header_override_u16(extra, 5, ref->lib, "21.lib")) {
            return false;
        }
        if (ref->lib == kLibUser || ref->lib == kLibDll) {
            register_seg(seg2_, expr.offset, start);
        }
        const std::uint8_t style =
            extra != nullptr ? extra->member_style
                             : static_cast<std::uint8_t>(MemberStyle::Flat);
        if (style > static_cast<std::uint8_t>(MemberStyle::Dot)) {
            return fail(expr.offset, "MemberStyle 非法: " +
                                         std::to_string(style));
        }
        if (static_cast<MemberStyle>(style) == MemberStyle::Dot) {
            register_seg(seg3_, expr.offset, start);
        }
        if (!range_in(expr.kids, arena_.expr_children.size())) {
            return fail(expr.offset, "调用实参区间越界");
        }
        const CallKind call_kind =
            extra != nullptr ? static_cast<CallKind>(extra->call_kind)
                             : CallKind::Expr;
        const bool receiver_form = call_kind == CallKind::ReceiverExpr ||
                                   call_kind == CallKind::ReceiverStmt;
        bool sep = had_sep(extra, true);
        if (receiver_form) {
            // ECL/t2e 的接收者形态不带 36；但旧版 ecxx 对模块克隆体写过
            // `36 38 <对象> 3A 21 …`（parse_e 已按接收者形态解释）。FromE
            // 重发射按原登记保真，避免 parse_e → emit_e 丢字节。
            // FromTxt（t2e）仍统一无 36。
            sep = from_e_ && extra != nullptr &&
                  (extra->reserved & kFlagHadSep) != 0;
        } else if (call_kind == CallKind::ChainMember && extra == nullptr) {
            sep = true;
        } else if (!from_e_ && call_kind == CallKind::ChainMember &&
                   is_self_placeholder_base(expr.expr_a)) {
            // ECL 实测：隐式 self 链 `38 0500FFFE 3A 21 … 37` 中，只有
            // 首实参就是接收者（`x.m()` 结果作接收者）时才省略 36；
            // 无接收者的自类方法（`f ()` 结果作接收者）仍是 `36 01`。
            const bool receiver_in_args =
                expr.kids.count != 0 &&
                expr.kids.begin < arena_.expr_children.size() &&
                is_bare_chain_receiver(
                    arena_.expr_children[expr.kids.begin]);
            sep = !receiver_in_args;
        }
        if (sep) put_u8(0x36);
        // FromTxt 的 receiver 在 expr_a，不在 kids；FromE 的 kids 通常已含
        // receiver，但模块导入克隆会把接收者从 kids 移除（官方 t2e 形态）。
        const bool receiver_in_args =
            receiver_form && call_receiver_in_args(expr.expr_a, expr.kids);
        if (receiver_form && expr.expr_a != 0 && !receiver_in_args) {
            if (!emit_receiver_arg(expr.expr_a, nullptr, depth + 1)) {
                return false;
            }
        }
        for (std::uint32_t i = 0; i < expr.kids.count; ++i) {
            if (!emit_value(arena_.expr_children[expr.kids.begin + i], true,
                            depth + 1)) {
                return false;
            }
        }
        put_u8(0x01);
        return true;
    }

    bool emit_array(const Expr& expr, std::uint32_t depth) {
        if (expr.u8a != 0x20 && expr.u8a != 0x01) {
            return fail(expr.offset, "数组 close_byte 非法: " +
                                         std::to_string(expr.u8a));
        }
        if (expr.u8b > static_cast<std::uint8_t>(ArrayHint::ByteSet)) {
            return fail(expr.offset, "ArrayHint 非法");
        }
        if (!range_in(expr.kids, arena_.expr_children.size())) {
            return fail(expr.offset, "数组元素区间越界");
        }
        put_u8(0x1F);
        for (std::uint32_t i = 0; i < expr.kids.count; ++i) {
            if (!emit_value(arena_.expr_children[expr.kids.begin + i], true,
                            depth + 1)) {
                return false;
            }
        }
        put_u8(expr.u8a);
        return true;
    }

    // ---- 语句 ----

    // 写一条 19B 空语句（`6A 00000000 FFFF 0000 00000000 00000000 36 01`）
    // 并把语句起点登记到 seg0：origin 是 AST/方法根偏移，start 是本次发射
    // 的方法内偏移。
    void emit_empty_stmt(std::uint32_t origin) {
        const std::uint32_t start =
            static_cast<std::uint32_t>(code_.size());
        put_u8(0x6A);
        put_u32(0);
        put_u16(kLibEmpty);
        put_u16(0);
        put_zeros(4);
        put_u32(0);  // note_len
        put_u8(0x36);
        put_u8(0x01);
        register_seg(seg0_, origin, start);
    }

    // 块体/方法根末尾补空语句（仅 FromTxt；FromE 字节保真不得改）。
    //
    // 规则只对**条件块**（`.如果/.如果真/.判断`）生效：块体或方法根最后
    // 一条语句是条件块时，IDE 保存形态在该块结束标记与父块结束/方法尾之间
    // 插入一条 19B 空语句，作为外层流程线的收尾锚点（方法根规则 2026-12-18
    // 补齐：用户 `1.e` 的 `__启动窗口_创建完毕` 原六段
    // [16,9,0,4,0,121]，seg0 最后锚点 102 指向方法根 Empty）。
    // `5.e`（IDE 正常形态）与 7 个官方/IDE 样本 426 处全部成立、0 反例；
    // t2e 产物的 24 处缺失正是流程线延伸到底部的根因。
    // 反例：`zyJson2.6.e` 的 `取所有值W`（`.如果真` 体内以 `.计次循环尾`
    // 结尾）不带空语句，因此 **Loop 结尾不补**。
    // 证据：docs/reference/t2e-ide-flowlines-5e.md §3、§6.1、§10。
    bool emit_stmt_list(Range range, std::uint32_t offset,
                        std::uint32_t depth) {
        if (!range_in(range, arena_.stmt_children.size())) {
            return fail(offset, "语句列表区间越界");
        }
        for (std::uint32_t i = 0; i < range.count; ++i) {
            if (!emit_stmt(arena_.stmt_children[range.begin + i], depth + 1)) {
                return false;
            }
        }
        if (!from_e_ && range.count != 0) {
            const Stmt* last = ast::stmt_at(
                program_, arena_.stmt_children[range.begin + range.count - 1]);
            if (last != nullptr &&
                (last->kind == StmtKind::If ||
                 last->kind == StmtKind::IfTrue ||
                 last->kind == StmtKind::Judge)) {
                // FromTxt 的 finalize_offsets 只按登记顺序输出 offset，
                // origin 不参与排序；沿用块语句/方法根偏移即可。
                emit_empty_stmt(offset);
            }
        }
        return true;
    }

    bool emit_stmt(StmtId id, std::uint32_t depth) {
        const Stmt* stmt = ast::stmt_at(program_, id);
        if (stmt == nullptr) {
            return fail(0, "语句 Id 为空或越界: " + std::to_string(id));
        }
        if (depth > kMaxDepth) {
            return fail(stmt->offset, "语句递归深度超过 512");
        }
        const NodeExtra* extra =
            get_extra(stmt->extra, stmt->offset, "语句");
        if (failed_) return false;
        switch (stmt->kind) {
            case StmtKind::Block:
                return fail(stmt->offset, "非法块嵌套: 非方法根 Block");
            case StmtKind::Empty:
                return emit_empty_or_comment(*stmt, extra, false);
            case StmtKind::Comment:
                return emit_empty_or_comment(*stmt, extra, true);
            case StmtKind::CallStmt:
                return emit_call_stmt(*stmt, extra, depth);
            case StmtKind::Assign:
                return emit_assign(*stmt, extra, depth);
            case StmtKind::AssignChain:
                return emit_assign_chain(*stmt, extra, depth);
            case StmtKind::Return:
                return emit_return(*stmt, extra, depth);
            case StmtKind::Break:
            case StmtKind::Continue:
                return emit_break_continue(*stmt, extra, depth);
            case StmtKind::If:
            case StmtKind::IfTrue:
                return emit_if(*stmt, extra, depth);
            case StmtKind::Judge:
                return emit_judge(*stmt, extra, depth);
            case StmtKind::Loop:
                return emit_loop(*stmt, extra, depth);
            case StmtKind::RawStmt: {
                std::span<const std::uint8_t> raw;
                if (!get_blob(stmt->kids, stmt->offset, "RawStmt", raw)) {
                    return false;
                }
                if (raw.empty()) {
                    return fail(stmt->offset, "RawStmt 空区间");
                }
                const std::uint32_t start =
                    static_cast<std::uint32_t>(code_.size());
                put_bytes(raw);
                // FromTxt 的 RawStmt 是完整文本代码行（6A ... 36 01），
                // 与普通语句一样登记段 0 起点。
                if (!from_e_) register_seg(seg0_, stmt->offset, start);
                return true;
            }
            case StmtKind::TextCode: {
                // flags=0x40 文本代码行：整行原字节写回；段 0 始终登记行首
                // （bytecode.md §2.1：段 0 登记行首，段 2/3/4 不登记）。
                std::span<const std::uint8_t> raw;
                if (!get_blob(stmt->kids, stmt->offset, "TextCode", raw)) {
                    return false;
                }
                if (raw.empty()) {
                    return fail(stmt->offset, "TextCode 空区间");
                }
                const std::uint32_t start =
                    static_cast<std::uint32_t>(code_.size());
                put_bytes(raw);
                register_seg(seg0_, stmt->offset, start);
                return true;
            }
        }
        return fail(stmt->offset, "未知语句种类");
    }

    bool emit_6a_header(std::uint32_t offset, std::uint32_t idx,
                        std::uint16_t lib, const NodeExtra* extra,
                        StringId text) {
        put_u8(0x6A);
        put_u32(idx);
        put_u16(lib);
        put_u16(extra != nullptr ? extra->flags : 0);
        if (extra != nullptr && extra->header_raw.count != 0) {
            std::span<const std::uint8_t> raw;
            if (!get_blob(extra->header_raw, offset, "6A 头原文", raw)) {
                return false;
            }
            if (raw.size() < 17) {
                return fail(offset, "6A 头原文长度不足 17: " +
                                        std::to_string(raw.size()));
            }
            code_.insert(code_.end(), raw.begin() + 9, raw.begin() + 13);
        } else {
            put_zeros(4);
        }
        if (!check_header_override(extra, 1, 0, idx, "6A.idx") ||
            !check_header_override_u16(extra, 5, lib, "6A.lib") ||
            !check_header_override_u16(extra, 7,
                                       extra != nullptr ? extra->flags : 0,
                                       "6A.flags")) {
            return false;
        }
        if (!emit_note(extra, text, offset)) return false;
        if (extra != nullptr && report_ != nullptr &&
            extra->header_raw.count >= 17) {
            std::span<const std::uint8_t> raw;
            if (!get_blob(extra->header_raw, offset, "6A 头原文", raw)) {
                return false;
            }
            std::uint32_t note_len = 0;
            for (int i = 0; i < 4; ++i) {
                note_len |= static_cast<std::uint32_t>(raw[13 + i])
                            << (8 * i);
            }
            if (note_len != extra->note_raw.count) {
                report_->header_semantic_override = true;
                if (report_->detail.empty()) {
                    report_->detail =
                        "header 6A.note_len raw=" + hex8(note_len) +
                        " semantic=" + hex8(extra->note_raw.count);
                }
            }
        }
        return true;
    }

    bool emit_empty_or_comment(const Stmt& stmt, const NodeExtra* extra,
                               bool comment) {
        const std::uint32_t offset = stmt.offset;
        const std::uint16_t flags = extra != nullptr ? extra->flags : 0;
        const bool want_extra =
            (extra != nullptr) &&
            ((flags & 1u) != 0 || extra->seg0_extra.count != 0);
        std::vector<Registration>* extras = want_extra ? &seg0_ : nullptr;
        const std::uint32_t start = static_cast<std::uint32_t>(code_.size());
        if (!emit_6a_header(offset, 0, kLibEmpty, extra, stmt.text)) {
            return false;
        }
        register_seg(seg0_, offset, start);
        const bool sep = had_sep(extra, true);
        if (!emit_args_range(stmt.kids, sep, extras, offset, 1)) return false;
        (void)comment;
        return true;
    }

    bool emit_call_stmt(const Stmt& stmt, const NodeExtra* extra,
                        std::uint32_t depth) {
        const Ref* ref = require_ref(stmt.ref, stmt.offset, "语句被调");
        if (ref == nullptr) return false;
        const std::uint8_t call_kind =
            extra != nullptr ? extra->call_kind
                             : static_cast<std::uint8_t>(CallKind::Stmt);
        if (call_kind > static_cast<std::uint8_t>(CallKind::ChainIndex)) {
            return fail(stmt.offset, "CallKind 非法: " +
                                         std::to_string(call_kind));
        }
        const bool receiver =
            static_cast<CallKind>(call_kind) == CallKind::ReceiverStmt ||
            static_cast<CallKind>(call_kind) == CallKind::ReceiverExpr;
        const std::uint32_t start = static_cast<std::uint32_t>(code_.size());
        if (!emit_6a_header(stmt.offset, ref->tag, ref->lib, extra,
                            stmt.text)) {
            return false;
        }
        const std::uint8_t style =
            extra != nullptr ? extra->member_style
                             : static_cast<std::uint8_t>(MemberStyle::Flat);
        if (style > static_cast<std::uint8_t>(MemberStyle::Dot)) {
            return fail(stmt.offset, "MemberStyle 非法: " +
                                         std::to_string(style));
        }
        register_seg(seg0_, stmt.offset, start);
        if (ref->lib == kLibUser || ref->lib == kLibDll) {
            register_seg(seg2_, stmt.offset, start);
        }
        if (static_cast<MemberStyle>(style) == MemberStyle::Dot) {
            register_seg(seg3_, stmt.offset, start);
        }
        const std::uint16_t flags = extra != nullptr ? extra->flags : 0;
        const bool want_extra =
            extra != nullptr &&
            ((flags & 1u) != 0 || extra->seg0_extra.count != 0);
        std::vector<Registration>* extras = want_extra ? &seg0_ : nullptr;
        const bool sep = receiver ? false : had_sep(extra, true);
        if (receiver && stmt.expr_a != 0 &&
            !call_receiver_in_args(stmt.expr_a, stmt.kids)) {
            // receiver 不在实参表：FromTxt/模块导入克隆都按裸 38 写在最前。
            if (sep) put_u8(0x36);
            if (!emit_receiver_arg(stmt.expr_a, extras, depth)) {
                return false;
            }
            return emit_args_range(stmt.kids, false, extras, stmt.offset,
                                   depth);
        }
        return emit_args_range(stmt.kids, sep, extras, stmt.offset, depth);
    }

    bool emit_assign(const Stmt& stmt, const NodeExtra* extra,
                     std::uint32_t depth) {
        if (stmt.expr_a == 0 || stmt.expr_b == 0) {
            return fail(stmt.offset, "赋值缺少 lhs/rhs");
        }
        // 真实模块 .ec 存在“赋值 lhs 是调用表达式”的字节码形态：HPSocket
        // 的匿名类方法 0x040472AB 等方法体以 `6A 52 36 21 <dll>...` 赋值，
        // lhs 是普通表达式调用（21，CallKind::Expr）。这是 parse_e 的原始
        // 产出，emit_e 必须原样写回；调用表达式由 emit_value 负责编码。
        const Expr* lhs = ast::expr_at(program_, stmt.expr_a);
        const NodeExtra* lhs_extra =
            lhs != nullptr ? ast::extra_at(program_, lhs->extra) : nullptr;
        const bool call_lhs =
            lhs != nullptr && lhs->kind == ExprKind::CallExpr &&
            lhs_extra != nullptr &&
            (static_cast<CallKind>(lhs_extra->call_kind) == CallKind::Expr ||
             static_cast<CallKind>(lhs_extra->call_kind) ==
                 CallKind::ChainMember ||
             // `hashMap.取值 (k) = v`：成员调用作赋值目标（mod29 实测
             // IDE `.e` 存在；parse_txt 产 receiver 形态）。
             static_cast<CallKind>(lhs_extra->call_kind) ==
                 CallKind::ReceiverExpr ||
             static_cast<CallKind>(lhs_extra->call_kind) ==
                 CallKind::ReceiverStmt);
        if (!call_lhs &&
            ast::value_cat(program_, stmt.expr_a) != ast::ValueCat::LValue) {
            return fail(stmt.offset,
                        "赋值 lhs 不是 LValue: " +
                            std::string(lhs != nullptr
                                            ? ast::expr_kind_name(lhs->kind)
                                            : "null"));
        }
        const std::uint32_t start = static_cast<std::uint32_t>(code_.size());
        if (!emit_6a_header(stmt.offset, 52, 0, extra, stmt.text)) {
            return false;
        }
        register_seg(seg0_, stmt.offset, start);
        const std::uint16_t flags = extra != nullptr ? extra->flags : 0;
        const bool want_extra =
            extra != nullptr &&
            ((flags & 1u) != 0 || extra->seg0_extra.count != 0);
        std::vector<Registration>* extras = want_extra ? &seg0_ : nullptr;
        const ExprId args[2] = {stmt.expr_a, stmt.expr_b};
        return emit_args_list(std::span<const ExprId>(args, 2),
                              had_sep(extra, true), extras, depth);
    }

    bool emit_assign_chain(const Stmt& stmt, const NodeExtra* extra,
                           std::uint32_t depth) {
        if (stmt.expr_a == 0) {
            return fail(stmt.offset, "连续赋值缺少 value");
        }
        if (!range_in(stmt.kids, arena_.expr_children.size())) {
            return fail(stmt.offset, "连续赋值目标区间越界");
        }
        const std::uint32_t start = static_cast<std::uint32_t>(code_.size());
        if (!emit_6a_header(stmt.offset, 53, 0, extra, stmt.text)) {
            return false;
        }
        register_seg(seg0_, stmt.offset, start);
        const std::uint16_t flags = extra != nullptr ? extra->flags : 0;
        const bool want_extra =
            extra != nullptr &&
            ((flags & 1u) != 0 || extra->seg0_extra.count != 0);
        std::vector<Registration>* extras = want_extra ? &seg0_ : nullptr;
        const bool sep = had_sep(extra, true);
        if (sep) put_u8(0x36);
        if (!emit_arg(stmt.expr_a, extras, depth)) return false;
        for (std::uint32_t i = 0; i < stmt.kids.count; ++i) {
            const ExprId target = arena_.expr_children[stmt.kids.begin + i];
            if (ast::value_cat(program_, target) != ast::ValueCat::LValue) {
                return fail(stmt.offset, "连续赋值目标不是 LValue");
            }
            if (!emit_arg(target, extras, depth)) return false;
        }
        put_u8(0x01);
        return true;
    }

    bool emit_return(const Stmt& stmt, const NodeExtra* extra,
                     std::uint32_t depth) {
        const std::uint32_t start = static_cast<std::uint32_t>(code_.size());
        if (!emit_6a_header(stmt.offset, 13, 0, extra, stmt.text)) {
            return false;
        }
        register_seg(seg0_, stmt.offset, start);
        const std::uint16_t flags = extra != nullptr ? extra->flags : 0;
        const bool want_extra =
            extra != nullptr &&
            ((flags & 1u) != 0 || extra->seg0_extra.count != 0);
        std::vector<Registration>* extras = want_extra ? &seg0_ : nullptr;
        const bool sep = had_sep(extra, true);
        if (stmt.kids.count != 0) {
            return emit_args_range(stmt.kids, sep, extras, stmt.offset, depth);
        }
        if (sep) put_u8(0x36);
        if (stmt.expr_a != 0) {
            if (!emit_arg(stmt.expr_a, extras, depth)) return false;
        }
        put_u8(0x01);
        return true;
    }

    bool emit_break_continue(const Stmt& stmt, const NodeExtra* extra,
                             std::uint32_t depth) {
        const Ref* ref = require_ref(stmt.ref, stmt.offset, "循环控制");
        if (ref == nullptr) return false;
        const std::uint32_t start = static_cast<std::uint32_t>(code_.size());
        if (!emit_6a_header(stmt.offset, ref->tag, ref->lib, extra,
                            stmt.text)) {
            return false;
        }
        register_seg(seg0_, stmt.offset, start);
        if (ref->lib == kLibUser || ref->lib == kLibDll) {
            register_seg(seg2_, stmt.offset, start);
        }
        return emit_args_range(stmt.kids, had_sep(extra, true), nullptr,
                               stmt.offset, depth);
    }

    void add_seg1(std::uint8_t type, std::uint32_t start,
                  std::uint32_t end_plus1, std::uint16_t block_index) {
        Seg1Emission emission;
        emission.record.type = type;
        emission.record.start = start;
        emission.record.end_plus1 = end_plus1;
        emission.index = block_index;
        seg1_.push_back(emission);
    }

    std::uint16_t block_seg1_index(const NodeExtra* extra) {
        return extra != nullptr ? extra->block_seg1 : 0;
    }

    // FromE 用原始记录序号；FromTxt 在块首按先序分配序号，
    // 保证嵌套块在 finalize 时可按“块首出现顺序”排序。
    std::uint16_t allocate_seg1_index(const NodeExtra* extra) {
        if (from_e_) return block_seg1_index(extra);
        ++next_seg1_;
        return next_seg1_;
    }

    bool emit_if(const Stmt& stmt, const NodeExtra* extra,
                 std::uint32_t depth) {
        const std::uint8_t opcode = stmt.kind == StmtKind::If ? 0x6B : 0x6C;
        const std::uint32_t start = static_cast<std::uint32_t>(code_.size());
        const std::uint16_t seg1_index = allocate_seg1_index(extra);
        put_u8(opcode);
        if (opcode == 0x6B) {
            if (!write_header12(extra, stmt.offset)) return false;
        } else {
            std::uint32_t kind = stmt.u16a;
            // parse_txt 不写块 kind；如果真的 .e 语义为 1。
            if (!from_e_ && kind == 0) kind = 1;
            if (!write_header_kind(extra, kind, stmt.offset)) {
                return false;
            }
            if (!check_header_override(extra, 0, 0, kind, "6C.kind")) {
                return false;
            }
        }
        if (!emit_note(extra, stmt.text, stmt.offset)) return false;
        register_seg(seg0_, stmt.offset, start);
        const bool sep = had_sep(extra, true);
        if (!emit_args_range(stmt.kids, sep, nullptr, stmt.offset, depth)) {
            return false;
        }
        if (!emit_stmt_list(stmt.kids2, stmt.offset, depth)) return false;
        // ECL 的 6B 块**始终**带一个 `50`（否则）标记：真实样本 350 个如果块
        // 对应 350 个 `50`（docs/reference/bytecode.md §7）；无 `.否则` 时是
        // “50 + 空 else 体”。t2e 若省略该字节，ECL 静态编译会以
        // `(错误:-9) 易语言进程意外结束！` 崩溃（B103）。6C 如果真没有 `50`。
        if (opcode == 0x6B ? (stmt.aux != ast::kNoOffset || !from_e_)
                           : (stmt.aux != ast::kNoOffset)) {
            put_u8(0x50);
        }
        if (!emit_stmt_list(stmt.kids3, stmt.offset, depth)) return false;
        const std::uint32_t closer = static_cast<std::uint32_t>(code_.size());
        if (opcode == 0x6B) {
            put_u8(0x51);
            put_u8(0x72);
        } else {
            put_u8(0x52);
            put_u8(0x73);
        }
        add_seg1(opcode == 0x6B ? 1 : 2, start, closer + 1, seg1_index);
        return true;
    }

    bool emit_judge(const Stmt& stmt, const NodeExtra* extra,
                    std::uint32_t depth) {
        const std::uint32_t start = static_cast<std::uint32_t>(code_.size());
        const std::uint16_t seg1_index = allocate_seg1_index(extra);
        std::uint32_t header_kind = stmt.u16a;
        // parse_txt 不写块 kind；判断块 .e 语义为 2。
        if (!from_e_ && header_kind == 0) header_kind = 2;
        put_u8(0x6D);
        put_u8(0x6E);
        if (!write_header_kind(extra, header_kind, stmt.offset)) return false;
        if (!check_header_override(extra, 0, 0, header_kind, "6D6E.kind")) {
            return false;
        }
        if (!emit_note(extra, stmt.text, stmt.offset)) return false;
        if (!emit_args_range(stmt.kids, had_sep(extra, true), nullptr,
                             stmt.offset, depth)) {
            return false;
        }
        register_seg(seg0_, stmt.offset + 1, start + 1);
        if (!emit_stmt_list(stmt.kids3, stmt.offset, depth)) return false;
        if (!range_in(stmt.kids2, arena_.cases.size())) {
            return fail(stmt.offset, "判断分支区间越界");
        }
        for (std::uint32_t i = 0; i < stmt.kids2.count; ++i) {
            const Case& item = arena_.cases[stmt.kids2.begin + i];
            if (item.is_default != 0) {
                put_u8(0x53);
                put_u8(0x6F);
                if (!emit_stmt_list(item.body, item.offset, depth)) {
                    return false;
                }
                continue;
            }
            const std::uint32_t case_start =
                static_cast<std::uint32_t>(code_.size());
            std::uint32_t case_kind = item.header_kind;
            if (!from_e_ && case_kind == 0) case_kind = 2;
            put_u8(0x53);
            put_u8(0x6E);
            put_u32(case_kind);
            if (item.zeros_raw.count == 0 && item.block_flags != 0) {
                put_u32(item.block_flags);
                put_zeros(4);
            } else if (!write_zeros_raw(item.zeros_raw, 8, item.offset,
                                        "判断分支零域")) {
                return false;
            }
            if (!emit_note_raw(item.note_raw, item.text, item.offset)) {
                return false;
            }
            // parse_txt 的分支 Case 不写 had_sep；t2e 产物参数表统一以 36 开头
            // （与块首一致）。缺 36 的多分支 .判断 会让 ECL 编译挂起。
            const bool case_sep = from_e_ ? item.had_sep != 0 : true;
            if (!emit_args_range(item.cond, case_sep, nullptr, item.offset,
                                 depth)) {
                return false;
            }
            register_seg(seg0_, item.offset + 1, case_start + 1);
            if (!emit_stmt_list(item.body, item.offset, depth)) return false;
        }
        const std::uint32_t closer = static_cast<std::uint32_t>(code_.size());
        put_u8(0x54);
        put_u8(0x74);
        add_seg1(4, start, closer + 1, seg1_index);
        return true;
    }

    bool emit_loop(const Stmt& stmt, const NodeExtra* extra,
                   std::uint32_t depth) {
        const std::uint32_t start = static_cast<std::uint32_t>(code_.size());
        const std::uint16_t seg1_index = allocate_seg1_index(extra);
        put_u8(0x70);
        if (!write_header_kind(extra, stmt.u16a, stmt.offset)) return false;
        if (!check_header_override(extra, 0, 0, stmt.u16a, "70.kind")) {
            return false;
        }
        if (!emit_note(extra, stmt.text, stmt.offset)) return false;
        if (!emit_args_range(stmt.kids, had_sep(extra, true), nullptr,
                             stmt.offset, depth)) {
            return false;
        }
        register_seg(seg0_, stmt.offset, start);
        if (!emit_stmt_list(stmt.kids2, stmt.offset, depth)) return false;

        const std::uint32_t tail = static_cast<std::uint32_t>(code_.size());
        put_u8(0x55);
        put_u8(0x71);
        std::uint32_t tail_kind =
            (extra != nullptr && extra->tail_kind != 0) ? extra->tail_kind
                                                        : stmt.u16b;
        if (tail_kind == 0) tail_kind = static_cast<std::uint32_t>(stmt.u16a) + 1;
        put_u32(tail_kind);
        if (stmt.blob.count == 0 && extra != nullptr &&
            extra->tail_flags != 0) {
            put_u32(extra->tail_flags);
            put_zeros(8);
        } else if (!write_zeros_raw(stmt.blob, 12, stmt.offset,
                                    "循环尾零域")) {
            return false;
        }
        const bool tail_sep = from_e_ ? (stmt.u8a != 0) : true;
        if (tail_sep) put_u8(0x36);
        if (!range_in(stmt.kids3, arena_.expr_children.size())) {
            return fail(stmt.offset, "循环尾参数区间越界");
        }
        for (std::uint32_t i = 0; i < stmt.kids3.count; ++i) {
            if (!emit_value(arena_.expr_children[stmt.kids3.begin + i], true,
                            depth + 1)) {
                return false;
            }
        }
        put_u8(0x01);
        std::uint32_t tail_origin = stmt.aux2;
        if (tail_origin == 0 && from_e_) tail_origin = tail;
        register_seg(seg0_, tail_origin + 1, tail + 1);
        add_seg1(3, start, tail + 1, seg1_index);
        return true;
    }

    // ---- 六段收尾 ----

    bool range_ok(Range range, std::size_t size, std::uint32_t offset,
                  const char* what) {
        if (!range_in(range, size)) {
            return fail(offset, std::string("MethodExtra ") + what + " 越界");
        }
        return true;
    }

    bool finalize_offsets(const std::vector<Registration>& emitted,
                          Range original, std::vector<std::uint32_t>& out) {
        out.clear();
        out.reserve(emitted.size());
        if (!from_e_) {
            for (const Registration& item : emitted) out.push_back(item.offset);
            return true;
        }
        if (!range_ok(original, arena_.seg_offsets.size(), 0,
                      "offset 登记区间")) {
            return false;
        }
        struct Pending {
            std::vector<std::size_t> indices;
            std::size_t cursor = 0;
        };
        std::unordered_map<std::uint32_t, Pending> by_origin;
        by_origin.reserve(emitted.size() * 2 + 1);
        for (std::size_t i = 0; i < emitted.size(); ++i) {
            by_origin[emitted[i].origin].indices.push_back(i);
        }
        std::vector<std::uint8_t> used(emitted.size(), 0);
        for (std::uint32_t i = 0; i < original.count; ++i) {
            const std::uint32_t value =
                arena_.seg_offsets[original.begin + i];
            auto found = by_origin.find(value);
            if (found != by_origin.end()) {
                Pending& pending = found->second;
                while (pending.cursor < pending.indices.size() &&
                       used[pending.indices[pending.cursor]] != 0) {
                    ++pending.cursor;
                }
                if (pending.cursor < pending.indices.size()) {
                    const std::size_t index = pending.indices[pending.cursor];
                    ++pending.cursor;
                    used[index] = 1;
                    out.push_back(emitted[index].offset);
                    continue;
                }
            }
            // 原始登记无法由 AST 语义重建（修改过的 AST 或未知扩展）。
        }
        for (std::size_t i = 0; i < emitted.size(); ++i) {
            if (used[i] == 0) out.push_back(emitted[i].offset);
        }
        return true;
    }

    bool finalize_seg1(std::vector<std::uint8_t>& out) {
        out.clear();
        std::vector<Seg1Rec> records;
        if (!from_e_) {
            std::vector<const Seg1Emission*> ordered;
            ordered.reserve(seg1_.size());
            for (const Seg1Emission& item : seg1_) ordered.push_back(&item);
            std::stable_sort(ordered.begin(), ordered.end(),
                             [](const Seg1Emission* a,
                                const Seg1Emission* b) {
                                 return a->index < b->index;
                             });
            records.reserve(ordered.size());
            for (const Seg1Emission* item : ordered) {
                records.push_back(item->record);
            }
        } else {
            if (!range_ok(method_.extra.seg1, arena_.seg1_records.size(), 0,
                          "seg1 区间")) {
                return false;
            }
            records.resize(method_.extra.seg1.count);
            std::vector<std::uint8_t> filled(records.size(), 0);
            std::vector<Seg1Rec> leftovers;
            for (const Seg1Emission& item : seg1_) {
                const std::size_t index =
                    item.index == 0 ? records.size()
                                    : static_cast<std::size_t>(item.index - 1);
                if (index < records.size() && filled[index] == 0) {
                    records[index] = item.record;
                    filled[index] = 1;
                } else {
                    leftovers.push_back(item.record);
                }
            }
            records.insert(records.end(), leftovers.begin(), leftovers.end());
        }
        out.reserve(records.size() * 9);
        for (const Seg1Rec& record : records) {
            out.push_back(record.type);
            for (int shift = 0; shift < 32; shift += 8) {
                out.push_back(static_cast<std::uint8_t>(
                    (record.start >> shift) & 0xFF));
            }
            for (int shift = 0; shift < 32; shift += 8) {
                out.push_back(static_cast<std::uint8_t>(
                    (record.end_plus1 >> shift) & 0xFF));
            }
        }
        return true;
    }

    static std::vector<std::uint8_t> serialize_offsets(
        const std::vector<std::uint32_t>& offsets) {
        std::vector<std::uint8_t> out;
        out.reserve(offsets.size() * 4);
        for (const std::uint32_t value : offsets) {
            for (int shift = 0; shift < 32; shift += 8) {
                out.push_back(static_cast<std::uint8_t>(
                    (value >> shift) & 0xFF));
            }
        }
        return out;
    }

    void fill_report(const MethodCodeBytes& out) {
        if (report_ == nullptr) return;
        report_->code_len_matches =
            out.seg5.size() == static_cast<std::size_t>(method_.extra.code_len);
        if (!from_e_) return;
        const auto originals_equal = [&](Range range, std::size_t item_size,
                                         const std::vector<std::uint8_t>& got,
                                         const char* what) {
            std::vector<std::uint8_t> expected;
            expected.reserve(static_cast<std::size_t>(range.count) * item_size);
            if (item_size == 9) {
                if (!range_in(range, arena_.seg1_records.size())) return false;
                for (std::uint32_t i = 0; i < range.count; ++i) {
                    const Seg1Rec& record =
                        arena_.seg1_records[range.begin + i];
                    expected.push_back(record.type);
                    for (int shift = 0; shift < 32; shift += 8) {
                        expected.push_back(static_cast<std::uint8_t>(
                            (record.start >> shift) & 0xFF));
                    }
                    for (int shift = 0; shift < 32; shift += 8) {
                        expected.push_back(static_cast<std::uint8_t>(
                            (record.end_plus1 >> shift) & 0xFF));
                    }
                }
            } else {
                if (!range_in(range, arena_.seg_offsets.size())) return false;
                for (std::uint32_t i = 0; i < range.count; ++i) {
                    const std::uint32_t value =
                        arena_.seg_offsets[range.begin + i];
                    for (int shift = 0; shift < 32; shift += 8) {
                        expected.push_back(static_cast<std::uint8_t>(
                            (value >> shift) & 0xFF));
                    }
                }
            }
            if (expected != got) {
                if (report_->detail.empty()) {
                    report_->detail =
                        std::string(what) + " 与 MethodExtra 不一致";
                }
                return false;
            }
            (void)what;
            return true;
        };
        if (!originals_equal(method_.extra.seg0, 4, out.seg0, "seg0") ||
            !originals_equal(method_.extra.seg1, 9, out.seg1, "seg1") ||
            !originals_equal(method_.extra.seg2, 4, out.seg2, "seg2") ||
            !originals_equal(method_.extra.seg3, 4, out.seg3, "seg3") ||
            !originals_equal(method_.extra.seg4, 4, out.seg4, "seg4")) {
            report_->registry_identical = false;
        }
        if (!report_->code_len_matches && report_->detail.empty()) {
            report_->detail = "seg5 长度与 MethodExtra.code_len 不一致";
        }
    }

    const Program& program_;
    const Method& method_;
    const ast::AstArena& arena_;
    EmitMethodReport* report_ = nullptr;
    bool lossy_gbk_ = false;
    bool from_e_ = true;
    bool failed_ = false;
    common::Status status_;
    std::vector<std::uint8_t> code_;
    std::vector<Registration> seg0_;
    std::vector<Registration> seg2_;
    std::vector<Registration> seg3_;
    std::vector<Registration> seg4_;
    std::vector<Seg1Emission> seg1_;
    std::uint16_t next_seg1_ = 0;
};

}  // namespace

common::Result<MethodCodeBytes> emit_method_code(
    const ast::Program& program, const ast::Method& method,
    EmitMethodReport* report, bool lossy_gbk) {
    MethodEmitter emitter(program, method, report, lossy_gbk);
    return emitter.run();
}

}  // namespace ecxx::codec
