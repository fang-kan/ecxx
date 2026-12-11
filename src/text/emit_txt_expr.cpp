// ecxx — emit_txt 表达式渲染（批 53 从 emit_txt.cpp 拆出）。
#include "text/emit_txt_internal.h"

#include <cstring>
#include <string>

namespace ecxx::text {

using ast::Expr;
using ast::ExprKind;
using ast::IndexKind;
using ast::LitKind;

namespace {

// 0x23 元素索引 → 可读名缓存值。三元组各占 16 位，与 `.e` 的
// code(type+1) / raw_element(元素+1) 编码上限一致。
constexpr std::uint64_t pack_type_enum_tuple(std::uint16_t lib,
                                             std::uint32_t type_index,
                                             std::uint32_t raw_element) {
    return (static_cast<std::uint64_t>(lib) << 32) |
           (static_cast<std::uint64_t>(type_index) << 16) |
           static_cast<std::uint64_t>(raw_element);
}

}  // namespace

int Renderer::operator_precedence(std::uint32_t op) const {
    if (op == 46) return 1;
    if (op == 45) return 2;
    if (op >= 38 && op <= 44) return 3;
    if (op == 19 || op == 20) return 4;
    if (op >= 15 && op <= 18) return 5;
    return 0;
}

std::string Renderer::operator_symbol(std::uint32_t op) const {
    switch (op) {
        case 15: return "×";
        case 16: return "÷";
        case 17: return "＼";
        case 18: return "％";
        case 19: return "＋";
        case 20: return "－";
        case 38: return "＝";
        case 39: return "≠";
        case 40: return "＜";
        case 41: return "＞";
        case 42: return "≤";
        case 43: return "≥";
        case 44: return "≈";
        case 45: return "且";
        case 46: return "或";
        default: return {};
    }
}

std::string Renderer::render_args(ast::Range ids, int parent_precedence) {
    std::string result;
    for (std::uint32_t i = 0; i < ids.count; ++i) {
        if (i != 0) result += ", ";
        const int side = i == 0 ? 1 : 2;
        result += render_expr(program_.arena.expr_children[ids.begin + i],
                              parent_precedence, side)
                      .text;
    }
    return result;
}

std::string Renderer::render_call(std::uint16_t lib, std::uint32_t index,
                                  const Ref* ref, ast::Range kids,
                                  ast::MemberStyle style, bool allow_dot) {
    const bool dot =
        allow_dot && style == ast::MemberStyle::Dot && kids.count >= 1;
    if (dot) {
        const std::string receiver =
            render_expr(program_.arena.expr_children[kids.begin], -1, 1).text;
        std::string rest;
        for (std::uint32_t i = 1; i < kids.count; ++i) {
            if (i != 1) rest += ", ";
            rest += render_expr(program_.arena.expr_children[kids.begin + i], -1,
                                i == 1 ? 1 : 2)
                        .text;
        }
        std::string name = command_name(lib, index, ref);
        return receiver + "." + name + " (" + rest + ")";
    }
    std::string name = command_name(lib, index, ref);
    const std::string args = render_args(kids, -1);
    return name + " (" + args + ")";
}

// 与 parse_txt_resolve.cpp / bind_binder.cpp 的元素常量表同构：按
// `program_model_.support_libs` 顺序遍历已加载元数据，四种 name/eg_name
// 组合 `emplace` first-wins，保证 e2t 输出能被 t2e 反解回同一组
// (lib, type_index, raw_element)。
void Renderer::build_type_enum_names() const {
    type_enum_names_built_ = true;
    for (std::size_t lib = 0; lib < program_model_.support_libs.size();
         ++lib) {
        if (lib > 0xFFFFu) break;
        const LibMetadata* metadata =
            library_for(static_cast<std::uint16_t>(lib));
        if (metadata == nullptr || !metadata->valid()) continue;
        for (const libmeta::DataTypeInfo& type : metadata->info->types) {
            if (type.index > 0xFFFFu) continue;
            for (const libmeta::DataTypeElementInfo& element :
                 type.elements) {
                const std::uint32_t raw_element = element.index + 1u;
                if (raw_element == 0 || raw_element > 0xFFFFu) continue;
                const std::uint64_t tuple = pack_type_enum_tuple(
                    static_cast<std::uint16_t>(lib), type.index,
                    raw_element);
                const auto add_key = [&](std::string_view type_name,
                                         std::string_view element_name) {
                    if (type_name.empty() || element_name.empty()) return;
                    std::string key(type_name);
                    key.push_back('.');
                    key.append(element_name);
                    type_enum_names_.emplace(std::move(key), tuple);
                };
                add_key(type.name, element.name);
                add_key(type.name, element.eg_name);
                add_key(type.eg_name, element.name);
                add_key(type.eg_name, element.eg_name);
            }
        }
    }
}

std::string Renderer::type_enum_readable_name(
    std::uint16_t lib, std::uint32_t type_index,
    std::uint32_t raw_element) const {
    if (!type_enum_names_built_) build_type_enum_names();
    if (raw_element == 0 || raw_element > 0xFFFFu) return {};
    const LibMetadata* metadata = library_for(lib);
    if (metadata == nullptr || !metadata->valid()) return {};
    if (type_index >= metadata->info->types.size()) return {};
    const libmeta::DataTypeInfo& type = metadata->info->types[type_index];
    if (type.index != type_index) return {};
    const std::uint32_t element_index = raw_element - 1u;
    if (element_index >= type.elements.size()) return {};
    const libmeta::DataTypeElementInfo& element =
        type.elements[element_index];
    if (element.index != element_index) return {};
    const std::uint64_t tuple =
        pack_type_enum_tuple(lib, type_index, raw_element);
    const auto try_key = [&](std::string_view type_name,
                             std::string_view element_name) -> std::string {
        if (type_name.empty() || element_name.empty()) return {};
        std::string key(type_name);
        key.push_back('.');
        key.append(element_name);
        const auto found = type_enum_names_.find(key);
        if (found == type_enum_names_.end() || found->second != tuple) {
            return {};
        }
        return key;
    };
    std::string name = try_key(type.name, element.name);
    if (name.empty()) name = try_key(type.name, element.eg_name);
    if (name.empty()) name = try_key(type.eg_name, element.name);
    if (name.empty()) name = try_key(type.eg_name, element.eg_name);
    return name;
}

Rendered Renderer::render_expr(ExprId id, int parent_precedence, int side) {
    const Expr* expr = ast::expr_at(program_, id);
    if (expr == nullptr) return {"", 0};
    Rendered result;
    switch (expr->kind) {
        case ExprKind::Literal: {
            const LitKind kind = static_cast<LitKind>(expr->lit_kind);
            switch (kind) {
                case LitKind::Empty: break;
                case LitKind::Bool:
                    result.text = expr->value != 0 ? "真" : "假";
                    break;
                case LitKind::Int:
                    result.text = std::to_string(
                        static_cast<std::int64_t>(expr->value));
                    break;
                case LitKind::Double: {
                    double value = 0.0;
                    std::uint64_t bits = expr->value;
                    std::memcpy(&value, &bits, sizeof(value));
                    result.text = real_text(value);
                    break;
                }
                case LitKind::Date: {
                    double value = 0.0;
                    std::uint64_t bits = expr->value;
                    std::memcpy(&value, &bits, sizeof(value));
                    std::string text = date_text(value);
                    result.text = text.empty() ? "?" : text;
                    break;
                }
                case LitKind::Text:
                    result.text = "\xE2\x80\x9C" +
                                  std::string(ast::string_at(program_, expr->text)) +
                                  "\xE2\x80\x9D";
                    break;
                case LitKind::Const: {
                    const Ref* ref = ast::ref_at(program_, expr->ref);
                    const std::uint32_t tag = ref != nullptr ? ref->tag : 0;
                    result.text = constant_reference(tag);
                    break;
                }
                case LitKind::LibConst: {
                    const Ref* ref = ast::ref_at(program_, expr->ref);
                    const std::uint16_t lib = ref != nullptr ? ref->lib : 0;
                    const std::uint32_t code = ref != nullptr ? ref->tag : 0;
                    const LibMetadata* metadata = library_for(lib);
                    const std::string* name =
                        metadata != nullptr
                            ? metadata->constant_name(expr->u32b)
                            : nullptr;
                    if (name != nullptr) {
                        result.text = "#" + *name;
                    } else {
                        result.text = "#常量" + unsigned_text(code);
                    }
                    break;
                }
                case LitKind::TypeEnum: {
                    // 优先输出可读名 `#类型名.元素名`（t2e 反向查表同语义）；
                    // 元数据缺失/歧义/越界时回退无损的
                    // `#类型<code:8hex>:<raw_element>`（t2e 精确还原）。
                    const Ref* ref = ast::ref_at(program_, expr->ref);
                    const std::uint32_t raw_element = expr->u32c;
                    std::uint32_t code = ref != nullptr ? ref->tag : 0;
                    const bool from_tag = code != 0;
                    if (code == 0) {
                        code = ((static_cast<std::uint32_t>(
                                     ref != nullptr ? ref->lib : 0) +
                                 1u)
                                << 16) |
                               (expr->u32b + 1u);
                    }
                    std::string readable;
                    if (ref != nullptr && raw_element != 0) {
                        std::uint32_t lib = 0;
                        std::uint32_t type_index = 0;
                        bool resolved = false;
                        if (from_tag) {
                            const std::uint32_t code_lib =
                                (code >> 16) & 0xFFFFu;
                            const std::uint32_t code_type = code & 0xFFFFu;
                            if (code_lib != 0 && code_type != 0) {
                                lib = code_lib - 1u;
                                type_index = code_type - 1u;
                                resolved = type_index == expr->u32b;
                            }
                        } else {
                            lib = ref->lib;
                            type_index = expr->u32b;
                            resolved = true;
                        }
                        if (resolved && lib <= 0xFFFFu) {
                            readable = type_enum_readable_name(
                                static_cast<std::uint16_t>(lib), type_index,
                                raw_element);
                        }
                    }
                    if (!readable.empty()) {
                        result.text = "#" + readable;
                    } else {
                        result.text = "#类型" + hex8_upper(code) + ":" +
                                      std::to_string(raw_element);
                    }
                    break;
                }
                case LitKind::SubPtr: {
                    const Ref* ref = ast::ref_at(program_, expr->ref);
                    const std::uint32_t tag = ref != nullptr ? ref->tag : 0;
                    result.text = "&" + method_name(tag);
                    break;
                }
                case LitKind::ByteSet: {
                    std::string items;
                    for (std::uint32_t i = 0; i < expr->kids.count; ++i) {
                        if (i != 0) items += ", ";
                        items += std::to_string(
                            program_.arena.blobs[expr->kids.begin + i]);
                    }
                    result.text = expr->kids.count == 0 ? "{ }" : "{ " + items + " }";
                    break;
                }
            }
            break;
        }
        case ExprKind::RefExpr: {
            const Ref* ref = ast::ref_at(program_, expr->ref);
            if (ref == nullptr) break;
            // 控件/菜单对象名重名时忽略 RefExpr 自带名与符号名，直接输出
            // 显式 TAG：名字在 t2e 里会按 first-wins 误绑到第一个同名对象。
            const bool ambiguous_object = object_tag_ambiguous(ref->tag);
            if (ref->name != 0 && !ambiguous_object) {
                const std::string_view name = ast::string_at(program_, ref->name);
                // 非严格 e2t：空白/U+FFFD 引用名视为缺失，回落到
                // TAG→序号名（与声明处同名）。
                const bool missing = name_missing(name);
                if (!name.empty() && !missing) {
                    if (ref->kind == ast::RefKind::Constant) {
                        result.text = "#" + std::string(name);
                    } else if (ref->kind == ast::RefKind::SubPtr) {
                        result.text = "&" + std::string(name);
                    } else {
                        result.text = std::string(name);
                    }
                }
            }
            if (result.text.empty()) {
                if (ambiguous_object) {
                    result.text = "[TAG:" + hex8_upper(ref->tag) + "]";
                } else if (ref->kind == ast::RefKind::Method ||
                    ref->kind == ast::RefKind::Module ||
                    ref->kind == ast::RefKind::SubPtr) {
                    result.text = method_name(ref->tag);
                } else if (ref->kind == ast::RefKind::Constant) {
                    result.text = constant_reference(ref->tag);
                } else if (ref->kind == ast::RefKind::Dll) {
                    result.text = dll_name(ref->tag);
                } else {
                    result.text = var_name(ref->tag);
                }
            }
            break;
        }
        case ExprKind::Member: {
            const Ref* ref = ast::ref_at(program_, expr->ref);
            // `窗口名.控件/菜单(TAG 本身就是 0x16/0x26)` 且名字重名时，
            // 丢弃窗口限定、只输出显式对象 TAG；对象 TAG 全工程唯一，
            // t2e 可直接按 TAG 绑定。默认唯一名场景保持原渲染。
            if (ref != nullptr && object_tag_ambiguous(ref->tag)) {
                result.text = "[TAG:" + hex8_upper(ref->tag) + "]";
                break;
            }
            const std::string name =
                ref != nullptr ? member_name(ref->tag, expr->u32a, expr->expr_a)
                               : std::string();
            if (expr->expr_a != 0) {
                result.text =
                    render_expr(expr->expr_a, -1, 1).text + "." + name;
            } else {
                result.text = name;
            }
            break;
        }
        case ExprKind::Index: {
            const Expr* base = ast::expr_at(program_, expr->expr_a);
            const bool placeholder =
                base != nullptr && base->kind == ExprKind::RefExpr &&
                base->ref != 0 &&
                ast::ref_at(program_, base->ref) != nullptr &&
                ast::ref_at(program_, base->ref)->tag == kPlaceholderTag;
            std::string index;
            const IndexKind kind = static_cast<IndexKind>(expr->u8a);
            if (kind == IndexKind::Const) {
                index = unsigned_text(expr->u32a);
            } else {
                index = render_expr(expr->expr_b, -1, 1).text;
            }
            if (placeholder) {
                result.text = index;
            } else {
                result.text = render_expr(expr->expr_a, -1, 1).text + " [" +
                              index + "]";
            }
            break;
        }
        case ExprKind::CallExpr: {
            const Ref* ref = ast::ref_at(program_, expr->ref);
            const std::uint16_t lib = ref != nullptr ? ref->lib : 0;
            const std::uint32_t index = ref != nullptr ? ref->tag : 0;
            const ast::NodeExtra* extra = ast::extra_at(program_, expr->extra);
            const ast::MemberStyle style =
                extra != nullptr
                    ? static_cast<ast::MemberStyle>(extra->member_style)
                    : ast::MemberStyle::Flat;
            const std::uint32_t op = lib == 0 ? index : 0;
            const std::string symbol = operator_symbol(op);
            if (!symbol.empty()) {
                if (expr->kids.count >= 2) {
                    result.precedence = operator_precedence(op);
                    result.text.clear();
                    for (std::uint32_t i = 0; i < expr->kids.count; ++i) {
                        if (i != 0) {
                            result.text.push_back(' ');
                            result.text += symbol;
                            result.text.push_back(' ');
                        }
                        result.text +=
                            render_expr(program_.arena.expr_children[expr->kids.begin + i],
                                        operator_precedence(op), i == 0 ? 1 : 2)
                                .text;
                    }
                    break;
                }
                if (op == 47 && expr->kids.count == 1) {
                    result.text =
                        "取反 (" +
                        render_expr(program_.arena.expr_children[expr->kids.begin],
                                    operator_precedence(op), 1)
                            .text +
                        ")";
                    break;
                }
                if (op == 21 && expr->kids.count == 1) {
                    result.text =
                        "－" + render_expr(
                                    program_.arena.expr_children[expr->kids.begin],
                                    operator_precedence(op), 1)
                                    .text;
                    break;
                }
            }
            result.text = render_call(lib, index, ref, expr->kids, style, true);
            break;
        }
        case ExprKind::Binary:
        case ExprKind::Unary: {
            const Ref* ref = ast::ref_at(program_, expr->ref);
            const std::uint32_t op =
                expr->u16a != 0 ? expr->u16a : (ref != nullptr ? ref->tag : 0);
            const std::string symbol = operator_symbol(op);
            if (expr->kind == ExprKind::Unary) {
                if (op == 47) {
                    result.text = "取反 (" + render_expr(expr->kids.count > 0
                                                              ? program_.arena
                                                                    .expr_children[expr->kids.begin]
                                                              : 0,
                                                          operator_precedence(op), 1)
                                               .text +
                                  ")";
                } else {
                    result.text = "－" + render_expr(expr->kids.count > 0
                                                          ? program_.arena
                                                                .expr_children[expr->kids.begin]
                                                          : 0,
                                                      operator_precedence(op), 1)
                                           .text;
                    result.precedence = operator_precedence(op);
                }
            } else if (expr->kids.count >= 2) {
                result.precedence = operator_precedence(op);
                for (std::uint32_t i = 0; i < expr->kids.count; ++i) {
                    if (i != 0) {
                        result.text.push_back(' ');
                        result.text += symbol;
                        result.text.push_back(' ');
                    }
                    result.text +=
                        render_expr(program_.arena.expr_children[expr->kids.begin + i],
                                    operator_precedence(op), i == 0 ? 1 : 2)
                            .text;
                }
            } else {
                result.text = render_call(
                    0, op, ref, expr->kids, ast::MemberStyle::Flat, false);
            }
            break;
        }
        case ExprKind::Array: {
            std::string items;
            for (std::uint32_t i = 0; i < expr->kids.count; ++i) {
                if (i != 0) items += ", ";
                items += render_expr(program_.arena.expr_children[expr->kids.begin + i],
                                     -1, i == 0 ? 1 : 2)
                             .text;
            }
            result.text = expr->kids.count == 0 ? "{ }" : "{ " + items + " }";
            break;
        }
        case ExprKind::RawExpr: result.text = "?"; break;
    }

    if (result.precedence > 0 &&
        (result.precedence < parent_precedence ||
         (result.precedence == parent_precedence && side == 2))) {
        result.text = "(" + result.text + ")";
        result.precedence = 0;
    }
    return result;
}

}  // namespace ecxx::text
