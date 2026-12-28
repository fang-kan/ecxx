#include "text/emit_txt.h"
#include "text/emit_txt_internal.h"

#include "ast/visit.h"
#include "common/encoding.h"
#include "common/hash.h"
#include "common/json.h"
#include "common/stage_trace.h"
#include "common/text_util.h"
#include "libmeta/view.h"
#include "model/window_model.h"
#include "text/form_render.h"
#include "text/resource_manifest.h"
#include "text/stmt_preorder.h"
#include "text/window_property_probe_client.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ecxx::text {

using ecxx::libmeta::LibMetadata;
using ecxx::libmeta::LibMetadataSet;
namespace {

using ast::Expr;
using ast::ExprId;
using ast::ExprKind;
using ast::IndexKind;
using ast::LitKind;
using ast::Method;
using ast::Ref;
using ast::Stmt;
using ast::StmtId;
using ast::StmtKind;
using ast::StringId;
using common::json::Value;


std::string hex8_lower(std::uint32_t value) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string text(8, '0');
    for (int i = 7; i >= 0; --i) {
        text[static_cast<std::size_t>(i)] = kHex[value & 0x0F];
        value >>= 4;
    }
    return text;
}

bool is_constant_space(std::uint32_t tag) noexcept {
    const std::uint32_t space = tag >> 24;
    return space == 0x18u || space == 0x28u;
}

// 模块声明空间匹配（与 bind::module_range_contains 同口径）：同高 8 位
// 空间；常量空间 0x18/0x28 可跨空间共享 low24 序号；low24 序号落在
// [first, first+count) 内即命中。仅非严格 e2t 生效——模块声明桩不混进
// `代码/` 等工程源码，严格回环仍必须完整导出（tagmap 依赖）。
bool tag_in_module_space(const EmitTxtOptions& options, std::uint32_t tag) {
    if (options.strict || options.module_spaces.empty()) return false;
    for (const ModuleTagSpace& space : options.module_spaces) {
        if (space.count == 0) continue;
        const std::uint32_t first_space = space.first >> 24;
        const std::uint32_t tag_space = tag >> 24;
        if (first_space != tag_space &&
            !(is_constant_space(space.first) && is_constant_space(tag))) {
            continue;
        }
        const std::uint32_t first_seq = space.first & 0x00FFFFFFu;
        const std::uint32_t tag_seq = tag & 0x00FFFFFFu;
        if (tag_seq < first_seq) continue;
        if (static_cast<std::uint64_t>(tag_seq - first_seq) < space.count) {
            return true;
        }
    }
    return false;
}

bool ascii_space(char ch) { return common::is_ascii_space(ch); }

std::string_view trim_ascii(std::string_view text) {
    return common::trim_ascii_view(text, common::TrimAscii::kAsciiWhitespace);
}

// 去首尾空白：ASCII 空白 + 全角空格 U+3000 + NBSP U+00A0（Python strip 的超集）。
std::string_view trim_unicode_space(std::string_view text) {
    return common::trim_unicode_space_view(text);
}

std::string trim_right_ascii(std::string_view text) {
    std::size_t end = text.size();
    while (end > 0 && ascii_space(text[end - 1])) --end;
    return std::string(text.substr(0, end));
}

// E2T_替换控制字符：CR/LF/TAB → 空格。
std::string replace_control(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    for (const char ch : text) {
        if (ch == '\r' || ch == '\n' || ch == '\t') {
            result.push_back(' ');
        } else {
            result.push_back(ch);
        }
    }
    return result;
}

// E2T_规范备注（变量）：CRLF/LF → CR，去掉 “ ,” 中的空格，去首尾空白。
std::string normalize_var_remark(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\r') {
            result.push_back('\r');
            if (i + 1 < text.size() && text[i + 1] == '\n') ++i;
        } else if (text[i] == '\n') {
            result.push_back('\r');
        } else {
            result.push_back(text[i]);
        }
    }
    std::string compact;
    compact.reserve(result.size());
    for (std::size_t i = 0; i < result.size(); ++i) {
        if (result[i] == ' ' && i + 1 < result.size() && result[i + 1] == ',') {
            continue;
        }
        compact.push_back(result[i]);
    }
    const std::string_view trimmed = trim_unicode_space(compact);
    return std::string(trimmed);
}

// E2T_规范备注1（类型/方法/DLL）：仅 CRLF → CR。
std::string normalize_remark1(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\r') {
            result.push_back('\r');
            if (i + 1 < text.size() && text[i + 1] == '\n') ++i;
        } else {
            result.push_back(text[i]);
        }
    }
    return result;
}

std::string unsafe_replaced(std::string_view name) {
    std::string result;
    result.reserve(name.size());
    for (const char ch : name) {
        switch (ch) {
            case '\\':
            case '/':
            case ':':
            case '*':
            case '?':
            case '"':
            case '<':
            case '>':
            case '|':
                result.push_back('_');
                break;
            default:
                result.push_back(ch);
                break;
        }
    }
    return result;
}

std::string safe_name(std::string_view name, std::string_view fallback) {
    const std::string_view trimmed = trim_ascii(name);
    if (trimmed.empty()) return std::string(fallback);
    return unsafe_replaced(trimmed);
}

// 0x0E 组名承载目录路径（`解析\文本\解析`）：按 `\`/`/` 拆成多级目录，
// 逐级安全化后以 '/' 拼成 TextFile 相对路径。无分隔符时与 safe_name 相同
// （现有扁平样本行为不变）。
std::string safe_group_path(std::string_view group) {
    std::string out;
    std::string_view rest = group;
    while (true) {
        const std::size_t separator = rest.find_first_of("\\/");
        const std::string_view part =
            separator == std::string_view::npos ? rest
                                                : rest.substr(0, separator);
        const std::string safe = safe_name(part, "分组");
        if (!out.empty()) out += '/';
        out += safe;
        if (separator == std::string_view::npos) break;
        rest = rest.substr(separator + 1);
    }
    return out;
}

// 严格回环的代码文件路径：`代码/<程序序:5 位>_<安全名>.<kind>.e.txt`。
// 同一 `.e` 可以有多个同名 `__HIDDEN_TEMP_MOD__` 平坦程序集（每个依赖模块
// 一个），只靠名字无法唯一/按序恢复；前缀是程序表顺序的唯一键。
std::string strict_code_path(std::size_t assembly_index,
                             const ast::Assembly& assembly,
                             const ast::Program& program) {
    std::string name =
        assembly.name != 0 ? std::string(ast::string_at(program, assembly.name))
                           : std::string();
    if (name.empty()) name = "程序集";
    std::string kind = "static";
    const std::uint32_t space = assembly.tag >> 24;
    if (space == 0x19) kind = "form";
    else if (space == 0x49) kind = "class";
    char prefix[16];
    std::snprintf(prefix, sizeof(prefix), "%05zu_", assembly_index);
    return "代码/" + std::string(prefix) + safe_name(name, "程序集") + "." +
           kind + ".e.txt";
}

bool is_all_digits(std::string_view text) {
    if (text.empty()) return false;
    for (const char ch : text) {
        if (ch < '0' || ch > '9') return false;
    }
    return true;
}

bool is_numeric_text(std::string_view text) {
    if (text.empty()) return false;
    std::size_t i = 0;
    if (text[0] == '-') i = 1;
    std::size_t digits = 0;
    while (i < text.size() && text[i] >= '0' && text[i] <= '9') {
        ++digits;
        ++i;
    }
    if (digits == 0) return false;
    if (i == text.size()) return true;
    if (text[i] != '.') return false;
    ++i;
    digits = 0;
    while (i < text.size() && text[i] >= '0' && text[i] <= '9') {
        ++digits;
        ++i;
    }
    return digits > 0 && i == text.size();
}

// [Y年M月D日H时M分S秒]，每段数字且长度受限。
bool is_date_text(std::string_view text) {
    if (text.size() < 12 || text.front() != '[' || text.back() != ']') {
        return false;
    }
    const std::string_view inner = text.substr(1, text.size() - 2);
    struct Part {
        const char* unit;
        std::size_t max_length;
    };
    const Part parts[6] = {
        {"年", 4}, {"月", 2}, {"日", 2}, {"时", 2}, {"分", 2}, {"秒", 2},
    };
    std::size_t position = 0;
    for (const Part& part : parts) {
        const std::size_t unit = inner.find(part.unit, position);
        if (unit == std::string_view::npos) return false;
        const std::string_view digits = inner.substr(position, unit - position);
        if (!is_all_digits(digits) || digits.size() > part.max_length) {
            return false;
        }
        position = unit + std::strlen(part.unit);
    }
    return position == inner.size();
}


std::string text_value(std::string_view text) {
    const std::string replaced = replace_control(text);
    if (is_numeric_text(replaced) || replaced == "真" || replaced == "假" ||
        is_date_text(replaced)) {
        return "\xE2\x80\x9C" + replaced + "\xE2\x80\x9D";
    }
    return replaced;
}

std::uint16_t load_u16(const std::uint8_t* p) {
    return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}

std::uint32_t load_u32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

// （窗口作用域, 对象名）计数键：长度前缀避免名字含分隔符时碰撞。
std::string scoped_name_key(std::uint32_t scope, std::string_view name) {
    std::string key = std::to_string(scope);
    key.push_back(':');
    key += std::to_string(name.size());
    key.push_back(':');
    key.append(name);
    return key;
}

std::string join_lines(const std::vector<std::string>& lines,
                       bool trailing_newline) {
    std::string text;
    std::size_t total = 0;
    for (const std::string& line : lines) total += line.size() + 2;
    text.reserve(total + 2);
    for (std::size_t i = 0; i < lines.size(); ++i) {
        text += lines[i];
        if (i + 1 < lines.size() || trailing_newline) text += "\r\n";
    }
    return text;
}

std::string to_crlf(std::string_view text) {
    std::string out;
    out.reserve(text.size() + text.size() / 8);
    for (const char ch : text) {
        if (ch == '\n') {
            out += "\r\n";
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

std::vector<std::uint8_t> with_bom(std::string_view text) {
    // 按最终大小一次 resize 后按偏移写入：GCC 14 在 32 位 -O3 下对
    // `reserve(动态长度) + push_back` 的 `std::vector::_M_realloc_append`
    // 异常清理死路径会误报 -Wfree-nonheap-object（所有权在本函数内，
    // 无手工释放）。这里不经过 push_back，容量/偏移显式对应。
    std::vector<std::uint8_t> bytes(text.size() + 3);
    bytes[0] = 0xEF;
    bytes[1] = 0xBB;
    bytes[2] = 0xBF;
    if (!text.empty()) {
        std::memcpy(bytes.data() + 3, text.data(), text.size());
    }
    return bytes;
}


}

void Renderer::build_name_tables() {
    for (const ast::VarDecl& var : program_.vars) {
        if (var.tag != 0 && var.name != 0) {
            vars_.emplace(var.tag, std::string(ast::string_at(program_, var.name)));
        }
    }
    for (const ast::Method& method : program_.methods) {
        if (method.tag != 0 && method.name != 0) {
            const std::string name(ast::string_at(program_, method.name));
            methods_.emplace(method.tag, name);
            if (!name.empty()) user_call_names_.insert(name);
        }
    }
    for (const ast::TypeDecl& type : program_.types) {
        if (type.tag != 0 && type.name != 0) {
            types_.emplace(type.tag,
                           std::string(ast::string_at(program_, type.name)));
        }
    }
    for (const ast::DllDecl& dll : program_.dlls) {
        if (dll.tag != 0 && dll.name != 0) {
            const std::string name(ast::string_at(program_, dll.name));
            dlls_.emplace(dll.tag, name);
            if (!name.empty()) user_call_names_.insert(name);
        }
    }
    for (const ast::ConstDecl& constant : program_.consts) {
        if (constant.tag != 0 && constant.name != 0) {
            constants_.emplace(constant.tag,
                               std::string(ast::string_at(program_, constant.name)));
        }
    }
    for (const ast::Assembly& assembly : program_.assemblies) {
        if (assembly.tag != 0 && assembly.name != 0) {
            assemblies_.emplace(
                assembly.tag, std::string(ast::string_at(program_, assembly.name)));
        }
    }
    // 控件/菜单对象名：`窗口1.按钮1` / `窗口1.菜单1` 的成员引用用其对象
    // 名字还原（TAG 空间 0x16/0x26）。名字唯一性按窗口作用域判断：
    // 同一窗口内同名才回退显式 TAG（跨窗口同名由 `窗口名.对象名` 或
    // control_refs 的窗口限定解析）。
    if (options_.windows != nullptr) {
        std::uint32_t next_scope = 0x80000000u;
        for (const model::WindowModel& window : options_.windows->windows) {
            const std::uint32_t scope = next_scope++;
            if (window.self_tag != 0) {
                object_scope_tags_.emplace(window.self_tag, scope);
            }
            if (window.object_tag != 0) {
                object_scope_tags_.emplace(window.object_tag, scope);
            }
            for (const model::Control& control : window.controls) {
                if (control.tag == 0 || control.name.empty()) continue;
                object_names_.emplace(control.tag, control.name);
                object_scope_tags_.emplace(control.tag, scope);
                ++object_scope_name_counts_[scoped_name_key(scope, control.name)];
                ++object_name_counts_[control.name];
            }
            for (const model::Menu& menu : window.menus) {
                if (menu.tag == 0 || menu.name.empty()) continue;
                object_names_.emplace(menu.tag, menu.name);
                menu_names_.emplace(menu.tag, menu.name);
                object_scope_tags_.emplace(menu.tag, scope);
                ++object_scope_name_counts_[scoped_name_key(scope, menu.name)];
                ++object_name_counts_[menu.name];
            }
        }
    }
}

// 非严格 e2t 序号名：每个（类别, 作用域）先收集已有（非空）名，再按
// model 声明顺序给缺失名补 `前缀N`，N 跳过已用名并从 1 递增。
// 作用域：方法=同一程序集；参数+局部=同一方法（共享去重集合）；程序集
// 变量=同一程序集；全局/数据类型/常量/DLL命令/程序集名=工程级（类型
// 命名空间与程序集名共享）；类型成员=同一数据类型；DLL参数=同一 DLL 命令。
void Renderer::build_synthetic_names() {
    if (options_.strict) return;
    std::unordered_map<std::string, std::unordered_set<std::string>> used;
    std::unordered_map<std::string, std::uint32_t> counters;
    const auto add_used = [&used](const std::string& scope,
                                  const std::string& name) {
        if (name.empty() || is_missing_name(name)) return;
        used[scope].insert(name);
    };
    const auto scope_key = [](const char* prefix, std::uint32_t tag) {
        return std::string(prefix) + std::to_string(tag);
    };
    const auto make = [&used, &counters](const std::string& scope,
                                         const char* category,
                                         std::string_view name_prefix) {
        std::unordered_set<std::string>& names = used[scope];
        std::uint32_t& next = counters[scope + "\x01" + category];
        if (next == 0) next = 1;
        for (;;) {
            std::string candidate(name_prefix);
            candidate += std::to_string(next);
            ++next;
            if (names.insert(candidate).second) return candidate;
        }
    };
    const auto add_synth = [this](std::uint32_t tag, std::string name,
                                  SyntheticKind kind) {
        if (tag == 0 || name.empty()) return;
        synthetic_names_.emplace(
            tag, SyntheticName{std::move(name), kind});
    };

    // 收集已有名字（全部作用域）。
    for (const model::Method& method : program_model_.methods) {
        add_used(scope_key("m", method.owner), method.name);
        const std::string vars = scope_key("v", method.tag);
        for (const model::Variable& var : method.params.vars) {
            add_used(vars, var.name);
        }
        for (const model::Variable& var : method.locals.vars) {
            add_used(vars, var.name);
        }
    }
    for (const model::Assembly& assembly : program_model_.assemblies) {
        const std::string members = scope_key("a", assembly.tag);
        for (const model::Variable& var : assembly.members.vars) {
            add_used(members, var.name);
        }
        add_used("tns", assembly.name);
    }
    for (const model::GlobalVar& global : program_model_.globals) {
        add_used("g", global.name);
    }
    for (const model::TypeDecl& type : program_model_.types) {
        add_used("tns", type.name);
        const std::string members = scope_key("e", type.tag);
        for (const model::Variable& var : type.members.vars) {
            add_used(members, var.name);
        }
    }
    for (const ast::ConstDecl& constant : program_.consts) {
        add_used("c", constant.name != 0
                          ? std::string(ast::string_at(program_, constant.name))
                          : std::string());
    }
    for (const model::DllCommand& dll : program_model_.dlls) {
        add_used("d", dll.name);
        const std::string params = scope_key("x", dll.tag);
        for (const model::Variable& var : dll.params.vars) {
            add_used(params, var.name);
        }
    }

    // 按声明顺序补名：方法 → 参数 → 局部 → 程序集变量 → 全局 → 类型
    // （头 + 成员） → 常量 → DLL（命令 + 参数） → 程序集名。
    for (const model::Method& method : program_model_.methods) {
        const std::string method_scope = scope_key("m", method.owner);
        if (is_missing_name(method.name)) {
            add_synth(method.tag,
                      make(method_scope, "子程序", "子程序"),
                      SyntheticKind::kMethod);
        }
        const std::string vars = scope_key("v", method.tag);
        for (const model::Variable& var : method.params.vars) {
            if (!is_missing_name(var.name)) continue;
            add_synth(var.tag, make(vars, "参数", "参数"),
                      SyntheticKind::kVariable);
        }
        for (const model::Variable& var : method.locals.vars) {
            if (!is_missing_name(var.name)) continue;
            add_synth(var.tag, make(vars, "局部变量", "局部变量"),
                      SyntheticKind::kVariable);
        }
    }
    for (const model::Assembly& assembly : program_model_.assemblies) {
        const std::string members = scope_key("a", assembly.tag);
        for (const model::Variable& var : assembly.members.vars) {
            if (!is_missing_name(var.name)) continue;
            add_synth(var.tag, make(members, "程序集变量", "程序集变量"),
                      SyntheticKind::kVariable);
        }
    }
    for (const model::GlobalVar& global : program_model_.globals) {
        if (!is_missing_name(global.name)) continue;
        add_synth(global.tag, make("g", "全局变量", "全局变量"),
                  SyntheticKind::kVariable);
    }
    for (const model::TypeDecl& type : program_model_.types) {
        if (is_missing_name(type.name)) {
            add_synth(type.tag, make("tns", "数据结构", "数据结构"),
                      SyntheticKind::kType);
        }
        const std::string members = scope_key("e", type.tag);
        for (const model::Variable& var : type.members.vars) {
            if (!is_missing_name(var.name)) continue;
            add_synth(var.tag, make(members, "成员", "成员"),
                      SyntheticKind::kVariable);
        }
    }
    for (const ast::ConstDecl& constant : program_.consts) {
        const std::string name =
            constant.name != 0
                ? std::string(ast::string_at(program_, constant.name))
                : std::string();
        if (!is_missing_name(name)) continue;
        add_synth(constant.tag, make("c", "常量", "常量"),
                  SyntheticKind::kConstant);
    }
    for (const model::DllCommand& dll : program_model_.dlls) {
        if (is_missing_name(dll.name)) {
            add_synth(dll.tag, make("d", "DLL命令", "DLL命令"),
                      SyntheticKind::kDll);
        }
        const std::string params = scope_key("x", dll.tag);
        for (const model::Variable& var : dll.params.vars) {
            if (!is_missing_name(var.name)) continue;
            add_synth(var.tag, make(params, "参数", "参数"),
                      SyntheticKind::kVariable);
        }
    }
    for (const model::Assembly& assembly : program_model_.assemblies) {
        if (!is_missing_name(assembly.name)) continue;
        add_synth(assembly.tag, make("tns", "程序集", "程序集"),
                  SyntheticKind::kAssembly);
    }
}

const std::string* Renderer::synthetic_name(std::uint32_t tag) const {
    const auto found = synthetic_names_.find(tag);
    return found == synthetic_names_.end() ? nullptr : &found->second.name;
}

// 写回名称表：声明与引用（var_name/method_name/type_name/dll_name/
// constant_reference/assembly_name）共用同一张 TAG→名映射。
void Renderer::apply_synthetic_names() {
    for (const auto& entry : synthetic_names_) {
        switch (entry.second.kind) {
            case SyntheticKind::kVariable:
                vars_[entry.first] = entry.second.name;
                break;
            case SyntheticKind::kMethod:
                methods_[entry.first] = entry.second.name;
                break;
            case SyntheticKind::kType:
                types_[entry.first] = entry.second.name;
                break;
            case SyntheticKind::kDll:
                dlls_[entry.first] = entry.second.name;
                break;
            case SyntheticKind::kConstant:
                constants_[entry.first] = entry.second.name;
                break;
            case SyntheticKind::kAssembly:
                assemblies_[entry.first] = entry.second.name;
                break;
        }
    }
}

std::string Renderer::symbol_name(std::uint32_t tag) const {
    if (options_.symbol_names == nullptr) return {};
    const auto found = options_.symbol_names->find(tag);
    return found == options_.symbol_names->end() ? std::string() : found->second;
}

std::string Renderer::window_name(std::uint32_t tag) const {
    if (options_.window_names == nullptr) return {};
    const auto found = options_.window_names->find(tag);
    return found == options_.window_names->end() ? std::string() : found->second;
}

std::string Renderer::menu_object_name(std::uint32_t tag) const {
    if (((tag >> 24) & 0xFFu) != 0x26u) return {};
    const auto found = menu_names_.find(tag);
    if (found == menu_names_.end() || found->second.empty()) return {};
    if (object_tag_ambiguous(tag)) return {};
    return found->second;
}

bool Renderer::object_tag_ambiguous(std::uint32_t tag) const {
    const std::uint32_t space = (tag >> 24) & 0xFFu;
    if (space != 0x16u && space != 0x26u) return false;
    const auto object = object_names_.find(tag);
    if (object == object_names_.end() || object->second.empty()) return false;
    const auto scope = object_scope_tags_.find(tag);
    if (scope != object_scope_tags_.end()) {
        const auto count = object_scope_name_counts_.find(
            scoped_name_key(scope->second, object->second));
        return count != object_scope_name_counts_.end() && count->second > 1;
    }
    // 无窗口作用域（非 model 来源对象）：退回工程级计数。
    const auto count = object_name_counts_.find(object->second);
    return count != object_name_counts_.end() && count->second > 1;
}

bool Renderer::menu_property_receiver(ast::ExprId receiver) const {
    if (receiver == 0) return false;
    const ast::Expr* expr = ast::expr_at(program_, receiver);
    if (expr == nullptr) return false;
    if (expr->kind == ast::ExprKind::RefExpr) {
        const ast::Ref* ref = ast::ref_at(program_, expr->ref);
        if (ref == nullptr || ((ref->tag >> 24) & 0xFFu) != 0x26u) {
            return false;
        }
        const std::string name = menu_object_name(ref->tag);
        if (name.empty()) return false;
        // RefExpr 自带名字时必须与模型名一致，否则 t2e 会按 ref 名绑定。
        if (ref->name != 0) {
            const std::string_view ref_name = ast::string_at(program_, ref->name);
            if (!ref_name.empty() && ref_name != name) return false;
        }
        return true;
    }
    if (expr->kind != ast::ExprKind::Member) return false;
    // `窗口名.菜单名.属性`：内层 Member 是菜单对象（0x26），基必须是
    // 可还原名字的窗口 RefExpr（0x52/0x06）。更深的链/显式窗口 TAG 不处理。
    const ast::Ref* ref = ast::ref_at(program_, expr->ref);
    if (ref == nullptr || ((ref->tag >> 24) & 0xFFu) != 0x26u) return false;
    if (menu_object_name(ref->tag).empty()) return false;
    const ast::Expr* base = ast::expr_at(program_, expr->expr_a);
    if (base == nullptr || base->kind != ast::ExprKind::RefExpr) return false;
    const ast::Ref* base_ref = ast::ref_at(program_, base->ref);
    if (base_ref == nullptr) return false;
    const std::uint32_t space = (base_ref->tag >> 24) & 0xFFu;
    if (space != 0x52u && space != 0x06u) return false;
    if (!window_name(base_ref->tag).empty()) return true;
    if (base_ref->name != 0 && !ast::string_at(program_, base_ref->name).empty()) {
        return true;
    }
    return false;
}

std::string Renderer::var_name(std::uint32_t tag) const {
    if (tag == 0) return {};
    const auto found = vars_.find(tag);
    if (found != vars_.end() && !found->second.empty()) return found->second;
    std::string name = symbol_name(tag);
    if (!name.empty()) return name;
    name = window_name(tag);
    if (!name.empty()) return name;
    // 真实 `.e` 的菜单 RefExpr 名字通常为空（name=0），按模型菜单名还原；
    // 无名/重名菜单仍输出显式 TAG。
    name = menu_object_name(tag);
    if (!name.empty()) return name;
    // 控件（0x16）与菜单同口径：窗口作用域内唯一即可用名称。
    const std::uint32_t space = (tag >> 24) & 0xFFu;
    if (space == 0x16u) {
        const auto object = object_names_.find(tag);
        if (object != object_names_.end() && !object->second.empty() &&
            !object_tag_ambiguous(tag)) {
            return object->second;
        }
    }
    return "[TAG:" + hex8_upper(tag) + "]";
}

std::string Renderer::member_name(std::uint32_t tag,
                                  std::uint32_t type_code,
                                  ast::ExprId receiver) const {
    if (tag == 0) return {};
    const auto found = vars_.find(tag);
    if (found != vars_.end() && !found->second.empty()) return found->second;
    std::string name = window_name(tag);
    if (!name.empty()) return name;
    // 控件/菜单对象成员（TAG 空间 0x16/0x26）：对象名表优先。名字在
    // 本工程内重名时不能还原（t2e 按名字 first-wins 会误绑），回退显式
    // TAG；默认唯一名场景保持既有对象名输出。
    const std::uint32_t tag_space = (tag >> 24) & 0xFFu;
    if (tag_space == 0x16u || tag_space == 0x26u) {
        const auto object = object_names_.find(tag);
        if (object != object_names_.end() && !object->second.empty()) {
            if (object_tag_ambiguous(tag)) {
                return "[TAG:" + hex8_upper(tag) + "]";
            }
            return object->second;
        }
    }
    // 窗口对象/自身 TAG 空间（0x52/0x06）：属性 TAG = 属性表下标 + 1。
    // 元数据缺失时保留 0x52 的 1..4 硬编码（既有 e2t 行为兼容）。
    const std::uint32_t code = type_code & ~0x20000000u;
    const std::uint32_t code_space = (code >> 24) & 0xFFu;
    // 菜单接收者属性（A4，R21-R1）：krnln 菜单类型 `state=0x80000004`
    // 没有 bit6 但有 properties 表，是唯一实测反例。只在接收者被证明是
    // 可命名菜单对象（TAG 空间 0x26）时按属性表输出，不全局放宽 bit6，
    // 也不扩大到控件 0x16。属性表未命中则继续走后续分支，不跨表回退。
    const bool menu_receiver = menu_property_receiver(receiver);
    if (menu_receiver) {
        const std::uint32_t lib = (code >> 16) & 0xFFFFu;
        const std::uint32_t type_index = code & 0xFFFFu;
        if (lib > 0 && type_index > 0 &&
            lib - 1 < program_model_.support_libs.size() && tag >= 1) {
            const LibMetadata* metadata =
                library_for(static_cast<std::uint16_t>(lib - 1));
            if (metadata != nullptr) {
                if (const std::string* property =
                        metadata->type_property_name(type_index - 1, tag - 1)) {
                    return *property;
                }
            }
        }
    }
    // 文本编译阻塞 A：结构体成员链里的菜单**值**（`集[i].菜单.[成员:4]`）
    // 没有可命名的菜单对象（接收者不是 0x26 菜单引用），但 ECL 的成员 TAG
    // 仍是 krnln「菜单」类型属性表下标+1。菜单类型 state=0x80000004 无
    // bit6，走不到下面的窗口单元属性分支。这里仅对菜单类型按类型码回退
    // 属性表，不全局放宽 bit6、不扩大 0x16 控件。接收者本身是 0x26 菜单
    // 对象（含无名/重名）时保持既有口径：可命名走上面，不可命名输出
    // `[成员:...]`（t2e 按名字 first-wins 会误绑）。
    if (!menu_receiver) {
        bool menu_object_receiver = false;
        const ast::Expr* receiver_expr = ast::expr_at(program_, receiver);
        if (receiver_expr != nullptr &&
            (receiver_expr->kind == ast::ExprKind::RefExpr ||
             receiver_expr->kind == ast::ExprKind::Member)) {
            const ast::Ref* receiver_ref =
                ast::ref_at(program_, receiver_expr->ref);
            menu_object_receiver =
                receiver_ref != nullptr &&
                ((receiver_ref->tag >> 24) & 0xFFu) == 0x26u;
        }
        if (!menu_object_receiver && tag >= 1) {
            if (const libmeta::DataTypeInfo* type = library_type_info(code);
                type != nullptr && type->name == "菜单") {
                const std::uint32_t lib = (code >> 16) & 0xFFFFu;
                const std::uint32_t type_index = code & 0xFFFFu;
                if (lib > 0 && type_index > 0 &&
                    lib - 1 < program_model_.support_libs.size()) {
                    const LibMetadata* metadata =
                        library_for(static_cast<std::uint16_t>(lib - 1));
                    if (metadata != nullptr) {
                        if (const std::string* property =
                                metadata->type_property_name(type_index - 1,
                                                             tag - 1)) {
                            return *property;
                        }
                    }
                }
            }
        }
    }
    if (code_space == 0x52u || code_space == 0x06u) {
        std::string property = window_property_name(tag);
        if (!property.empty()) return property;
        if ((type_code >> 24) == 0x52u) {
            switch (tag) {
                case 1: return "左边";
                case 2: return "顶边";
                case 3: return "宽度";
                case 4: return "高度";
                default: break;
            }
        }
    } else if (const libmeta::DataTypeInfo* type = library_type_info(code)) {
        // 库类型成员（member TAG = 表下标 + 1）：属性表与元素表按
        // state bit6 (LDT_WIN_UNIT) 互斥，不做同下标跨表回退。
        //   属性表：窗口单元属性（`按钮1.字体`）；
        //   元素表：元素型数据成员（`f.字体大小`，C19-5）。
        const std::uint32_t lib = (code >> 16) & 0xFFFFu;
        const std::uint32_t type_index = code & 0xFFFFu;
        if (lib > 0 && type_index > 0 &&
            lib - 1 < program_model_.support_libs.size() && tag >= 1) {
            const LibMetadata* metadata =
                library_for(static_cast<std::uint16_t>(lib - 1));
            if (metadata != nullptr) {
                if ((type->state & 0x40u) != 0) {
                    if (const std::string* property =
                            metadata->type_property_name(type_index - 1,
                                                         tag - 1)) {
                        return *property;
                    }
                } else if (tag - 1 < type->elements.size()) {
                    if (const std::string* element =
                            metadata->type_element_name(type_index - 1,
                                                        tag - 1)) {
                        return *element;
                    }
                }
            }
        }
    }
    name = symbol_name(tag);
    if (!name.empty()) return name;
    return "[成员:" + hex8_upper(tag) + "]";
}

const libmeta::DataTypeInfo* Renderer::library_type_info(
    std::uint32_t type_code) const {
    const std::uint32_t code = type_code & ~0x20000000u;
    const std::uint32_t lib = (code >> 16) & 0xFFFFu;
    const std::uint32_t type_index = code & 0xFFFFu;
    if (lib == 0 || type_index == 0 ||
        lib - 1 >= program_model_.support_libs.size()) {
        return nullptr;
    }
    const LibMetadata* metadata =
        library_for(static_cast<std::uint16_t>(lib - 1));
    if (metadata == nullptr || metadata->info == nullptr ||
        type_index - 1 >= metadata->info->types.size()) {
        return nullptr;
    }
    return &metadata->info->types[type_index - 1];
}

const libmeta::DataTypeInfo* Renderer::window_type_info() const {
    for (std::size_t i = 0; i < program_model_.support_libs.size(); ++i) {
        if (program_model_.support_libs[i].short_name == "krnln") {
            const LibMetadata* metadata =
                library_for(static_cast<std::uint16_t>(i));
            if (metadata != nullptr && metadata->info != nullptr &&
                !metadata->info->types.empty()) {
                return &metadata->info->types[0];
            }
        }
    }
    return library_type_info(0x00010001u);
}

std::string Renderer::window_property_name(std::uint32_t tag) const {
    if (tag == 0) return {};
    const libmeta::DataTypeInfo* type = window_type_info();
    if (type == nullptr || (type->state & 0x40u) == 0) return {};
    if (tag - 1 >= type->properties.size()) return {};
    // 窗口类型恒为 krnln types[0]（回退 0x00010001 也是类型下标 0）。
    const LibMetadata* metadata = nullptr;
    for (std::size_t i = 0; i < program_model_.support_libs.size(); ++i) {
        if (program_model_.support_libs[i].short_name == "krnln") {
            metadata = library_for(static_cast<std::uint16_t>(i));
            break;
        }
    }
    if (metadata == nullptr) metadata = library_for(0);
    if (metadata == nullptr) return {};
    if (const std::string* name = metadata->type_property_name(0, tag - 1)) {
        return *name;
    }
    return {};
}

std::string Renderer::method_name(std::uint32_t tag) const {
    if (tag == 0) return {};
    const auto found = methods_.find(tag);
    if (found != methods_.end() && !found->second.empty()) return found->second;
    std::string name = symbol_name(tag);
    if (!name.empty()) return name;
    return "[TAG:" + hex8_upper(tag) + "]";
}

std::string Renderer::assembly_name(std::uint32_t tag) const {
    const auto found = assemblies_.find(tag);
    return found == assemblies_.end() ? std::string() : found->second;
}

std::string Renderer::dll_name(std::uint32_t tag) const {
    const auto found = dlls_.find(tag);
    if (found != dlls_.end() && !found->second.empty()) return found->second;
    return "[DLL:" + std::to_string(tag) + "]";
}

std::string Renderer::constant_reference(std::uint32_t tag) const {
    const auto found = constants_.find(tag);
    if (found != constants_.end() && !found->second.empty()) {
        return "#" + found->second;
    }
    // 0x500 旧 TAG 修复表：ref 的 TAG 与 0x400 常量声明 TAG 不同（模块升级
    // 后旧引用仍指向历史 TAG），但 0x500 记录了名字，ECL 名称连接按“名字”
    // 解析到当前常量声明。e2t 必须同样输出 `#名字`；只写 `[TAG:]` 时 t2e
    // 无法按名绑定，ECL 名称连接报错误(10010)（空名称未找到）。
    const std::string named = symbol_name(tag);
    if (!named.empty() && !name_missing(named)) {
        return "#" + named;
    }
    return "[TAG:" + hex8_upper(tag) + "]";
}

std::string Renderer::lib_short_name(std::uint16_t lib) const {
    if (lib < program_model_.support_libs.size()) {
        return program_model_.support_libs[lib].short_name;
    }
    return "lib" + std::to_string(lib);
}

const LibMetadata* Renderer::library_for(std::uint16_t lib) const {
    if (lib < program_model_.support_libs.size()) {
        return libmeta_.find(program_model_.support_libs[lib].short_name);
    }
    const std::string fallback = "lib" + std::to_string(lib);
    return libmeta_.find(fallback);
}

// 类型码 = (库序号+1)<<16 | (类型索引+1)，与 form JSON / `.e` 编码一致；
// event_id 是 EVENT_INFO2 表下标（0 基）。库/类型/事件缺失返回空。
std::string Renderer::event_name_for_export(std::uint32_t type_code,
                                            std::uint32_t event_id) const {
    if (type_code == 0) return {};
    const std::uint32_t lib = (type_code >> 16) & 0xFFFFu;
    const std::uint32_t type = type_code & 0xFFFFu;
    if (lib == 0 || type == 0 || lib > program_model_.support_libs.size()) {
        return {};
    }
    const LibMetadata* metadata =
        library_for(static_cast<std::uint16_t>(lib - 1));
    if (metadata == nullptr) return {};
    if (const std::string* name = metadata->type_event_name(type - 1,
                                                            event_id)) {
        return *name;
    }
    return {};
}

// 类型码 = (库序号+1)<<16 | (类型索引+1)；属性表下标与 libmeta 一致（0 基）。
std::string Renderer::property_name(std::uint32_t type_code,
                                    std::uint32_t libmeta_index) const {
    const std::uint32_t code = type_code & ~0x20000000u;
    const std::uint32_t lib = (code >> 16) & 0xFFFFu;
    const std::uint32_t type = code & 0xFFFFu;
    if (lib == 0 || type == 0 || lib > program_model_.support_libs.size()) {
        return {};
    }
    const LibMetadata* metadata =
        library_for(static_cast<std::uint16_t>(lib - 1));
    if (metadata == nullptr) return {};
    if (const std::string* name =
            metadata->type_property_name(type - 1, libmeta_index)) {
        return *name;
    }
    return {};
}

std::string Renderer::command_name(std::uint16_t lib, std::uint32_t index,
                                   const Ref* ref) const {
    if (lib == kLibUser) {
        if (ref != nullptr && ref->name != 0) {
            const std::string_view name = ast::string_at(program_, ref->name);
            if (!name.empty() && !(!options_.strict && is_missing_name(name))) {
                return std::string(name);
            }
        }
        return method_name(index);
    }
    if (lib == kLibDll) {
        if (ref != nullptr && ref->name != 0) {
            const std::string_view name = ast::string_at(program_, ref->name);
            // parse_e 对 DLL 表外 TAG 合成 `dll#<十进制>`（不是源码名）：
            // 不能原样输出（t2e 无法解析），回退 `[DLL:<十进制>]`（C41-1）。
            // 只把 `dll#` + 全数字视为合成名，避免误伤用户 DLL 名。
            bool synthetic =
                name.size() > 4 && name.substr(0, 4) == "dll#";
            if (synthetic) {
                for (std::size_t i = 4; i < name.size(); ++i) {
                    if (name[i] < '0' || name[i] > '9') {
                        synthetic = false;
                        break;
                    }
                }
            }
            if (!name.empty() && !synthetic &&
                !(!options_.strict && is_missing_name(name))) {
                return std::string(name);
            }
        }
        return dll_name(index);
    }
    bool force_numeric = false;
    const LibMetadata* metadata = library_for(lib);
    if (metadata != nullptr) {
        if (const std::string* name = metadata->command_name(index)) {
            // 严格回环：库命令名被用户方法/DLL 同名遮蔽时，裸名会被 t2e
            // 按作用域解析到用户声明；必须保留 `短名:序号`。
            if (options_.strict && user_call_names_.count(*name) != 0) {
                force_numeric = true;
            } else {
                return *name;
            }
        }
    }
    if (!force_numeric && ref != nullptr && ref->name != 0) {
        const std::string_view name = ast::string_at(program_, ref->name);
        if (!name.empty()) {
            const std::string prefix = "core#";
            if (!(lib == 0 && name.size() > prefix.size() &&
                  name.substr(0, prefix.size()) == prefix)) {
                return std::string(name);
            }
        }
    }
    return lib_short_name(lib) + ":" + std::to_string(index);
}

std::string Renderer::type_name(std::uint32_t code) const {
    if (code == 0) return {};
    if ((code & 0x80000000u) != 0) {
        const std::uint32_t base = code & 0x7FFFFFFFu;
        switch (base) {
            case 0: return "通用型";
            case 2: return "逻辑型";
            case 3: return "日期时间型";
            case 4: return "文本型";
            case 5: return "字节集";
            case 6: return "子程序指针";
            case 8: return "语句型";
            case 257: return "字节型";
            case 513: return "短整数型";
            case 769: return "整数型";
            case 1025: return "长整数型";
            case 1281: return "小数型";
            case 1537: return "双精度小数型";
            default: break;
        }
    }
    if (code == 65584) return "对象";
    if (code == 65585) return "变体型";
    // C23-2：支持库组件型的父类型占位（库类型基址 0x00010000、类型下标 0，
    // state 无 bit6）。它不是具体组件类型的精确比较对象，t2e/e2t 只保留
    // 声明类型本身。数组位不在此打印（由 flags 的“数组”表达）。
    if ((code & ~0x20000000u) == 0x00010000u) return "窗口组件";

    const std::uint32_t lib = ((code >> 16) & 0xFFFFu);
    const std::uint32_t type_index = (code & 0xFFFFu);
    if (lib > 0 && type_index > 0 && lib - 1 < program_model_.support_libs.size()) {
        const std::uint16_t lib_index = static_cast<std::uint16_t>(lib - 1);
        const LibMetadata* metadata = library_for(lib_index);
        if (metadata != nullptr) {
            if (const std::string* name = metadata->type_name(type_index - 1)) {
                return *name;
            }
        }
    }
    const auto type_found = types_.find(code);
    if (type_found != types_.end() && !type_found->second.empty()) {
        return type_found->second;
    }
    const std::string assembly = assembly_name(code);
    if (!assembly.empty()) return assembly;
    const std::string symbol = symbol_name(code);
    if (!symbol.empty()) return symbol;
    return "<TAG:" + hex8_lower(code) + ">";
}

std::string Renderer::flags_text(std::uint32_t flags, int kind) const {
    std::string result;
    const auto append = [&result](std::string_view word) {
        if (!result.empty()) result.push_back(' ');
        result += word;
    };
    switch (kind) {
        case 0:  // 全局变量（ECL：公开=0x100）
            if ((flags & 0x100u) != 0) append("公开");
            if ((flags & 1u) != 0) append("静态");
            break;
        case 1:  // 局部变量
            if ((flags & 1u) != 0) append("静态");
            break;
        case 2:  // 程序集变量 / 类型成员
            if ((flags & 2u) != 0) append("公开");
            break;
        case 3:  // 参数 / DLL 参数
            if ((flags & 2u) != 0) append("参考");
            if ((flags & 4u) != 0) append("可空");
            if ((flags & 8u) != 0) append("数组");
            break;
        default:
            if ((flags & 1u) != 0) append("公开");
            break;
    }
    return result;
}

std::string Renderer::variable_line(std::string_view keyword,
                                    const ast::VarDecl& decl, int kind) const {
    const std::span<const std::uint32_t> lengths(
        decl.dim_lens.count > 0
            ? program_.arena.dim_lens.data() + decl.dim_lens.begin
            : nullptr,
        decl.dim_lens.count);
    const std::string_view name =
        decl.name != 0 ? ast::string_at(program_, decl.name) : std::string_view();
    const std::string_view remark =
        decl.remark != 0 ? ast::string_at(program_, decl.remark)
                         : std::string_view();
    return variable_line_impl(keyword, decl.tag, name, decl.type, decl.flags,
                              decl.dims, lengths, remark, kind);
}

std::string Renderer::variable_line_impl(
    std::string_view keyword, std::uint32_t tag, std::string_view name,
    std::uint32_t type, std::uint32_t flags, std::uint8_t dims,
    std::span<const std::uint32_t> dim_lengths, std::string_view remark,
    int kind) const {
    std::string display_name(name);
    if (!options_.strict && is_missing_name(display_name)) {
        if (const std::string* synthetic = synthetic_name(tag)) {
            display_name = *synthetic;
        }
    }
    if (display_name.empty()) display_name = "__E2TMP_" + hex8_upper(tag);
    const std::string type_text = type_name(type);
    const std::string flags_text_value = flags_text(flags, kind);
    std::string dims_text;
    if (dims > 0) {
        dims_text.push_back('"');
        for (std::uint32_t i = 0; i < dims; ++i) {
            if (i != 0) dims_text.push_back(',');
            dims_text += std::to_string(
                i < dim_lengths.size() ? dim_lengths[i] : 0);
        }
        dims_text.push_back('"');
    }
    const std::string remark_text = normalize_var_remark(remark);
    std::string fields[5] = {display_name, type_text, flags_text_value,
                             dims_text, remark_text};
    std::size_t count = 5;
    while (count > 1 && fields[count - 1].empty()) --count;
    std::string line(keyword);
    line.push_back(' ');
    for (std::size_t i = 0; i < count; ++i) {
        if (i != 0) line += ", ";
        line += fields[i];
    }
    return line;
}

std::string Renderer::method_header(const ast::Method& method) const {
    std::string name;
    if (method.name != 0) name = std::string(ast::string_at(program_, method.name));
    if (!options_.strict && is_missing_name(name)) {
        if (const std::string* synthetic = synthetic_name(method.tag)) {
            name = *synthetic;
        }
    }
    if (name.empty()) name = "__E2TMP_" + hex8_upper(method.tag);
    const std::string ret = type_name(method.ret_type);
    const std::string public_flag = (method.attr & 8u) != 0 ? "公开" : "";
    const std::string remark =
        method.remark != 0
            ? normalize_remark1(ast::string_at(program_, method.remark))
            : std::string();
    std::string fields[4] = {name, ret, public_flag, remark};
    std::size_t count = 4;
    while (count > 1 && fields[count - 1].empty()) --count;
    std::string line = ".子程序 ";
    for (std::size_t i = 0; i < count; ++i) {
        if (i != 0) line += ", ";
        line += fields[i];
    }
    return line;
}

std::string Renderer::note_text(StringId id) const {
    if (id == 0) return {};
    return replace_control(ast::string_at(program_, id));
}

std::string Renderer::append_note(std::string line, StringId note) const {
    const std::string text = note_text(note);
    if (!text.empty()) {
        line += " ' ";
        line += text;
    }
    return line;
}

void Renderer::render_comment(std::string_view text,
                              std::vector<std::string>& lines) {
    if (text.empty()) {
        lines.emplace_back();
        return;
    }
    std::size_t start = 0;
    for (std::size_t i = 0; i <= text.size(); ++i) {
        const bool at_end = i == text.size();
        const bool line_break =
            !at_end && (text[i] == '\r' || text[i] == '\n');
        if (!at_end && !line_break) continue;
        const std::string segment =
            trim_right_ascii(text.substr(start, i - start));
        if (segment.empty()) {
            lines.emplace_back();
        } else {
            lines.push_back("    ' " + segment);
        }
        if (line_break && text[i] == '\r' && i + 1 < text.size() &&
            text[i + 1] == '\n') {
            ++i;
        }
        start = i + 1;
    }
}

void Renderer::render_raw_stmt(const Stmt& stmt, int depth,
                               std::vector<std::string>& lines) {
    // flags=0x40 的“文本代码行”：6A idx=0 lib=0xFFFF flags=0x0040
    //   text_len u32 | GBK 文本[NUL] | u32 0 | 36 01
    // 反编译时这类行没有 TAG，按正常源码行输出（优于旧 e2t 的乱码注释）。
    std::span<const std::uint8_t> blob;
    if (stmt.kids.count > 0 && stmt.kids.begin <= program_.arena.blobs.size() &&
        stmt.kids.count <= program_.arena.blobs.size() - stmt.kids.begin) {
        blob = std::span<const std::uint8_t>(
            program_.arena.blobs.data() + stmt.kids.begin, stmt.kids.count);
    }
    if (blob.size() >= 11 && blob[0] == 0x6A &&
        load_u32(blob.data() + 1) == 0 &&
        load_u16(blob.data() + 5) == 0xFFFFu &&
        load_u16(blob.data() + 7) == 0x0040u) {
        // 实测两种布局：
        //   flags=0x40 文本行（无保留 u32）：len@+9, text@+13；
        //   t2e/旧实现带保留 u32：len@+13, text@+17。
        // 用尾部 `u32 0 + 36 01` 校验选择。
        std::uint32_t length = 0;
        std::size_t text_offset = 0;
        const auto layout_ok = [&blob](std::uint32_t len, std::size_t offset) {
            if (len == 0 || offset > blob.size() ||
                len > blob.size() - offset) {
                return false;
            }
            const std::size_t end = offset + len;
            if (end + 6 > blob.size()) return false;
            return blob[end] == 0 && blob[end + 1] == 0 &&
                   blob[end + 2] == 0 && blob[end + 3] == 0 &&
                   blob[end + 4] == 0x36 && blob[end + 5] == 0x01;
        };
        if (layout_ok(load_u32(blob.data() + 9), 13)) {
            length = load_u32(blob.data() + 9);
            text_offset = 13;
        } else if (blob.size() >= 17 &&
                   layout_ok(load_u32(blob.data() + 13), 17)) {
            length = load_u32(blob.data() + 13);
            text_offset = 17;
        }
        if (length > 0) {
            std::size_t text_length = length;
            if (text_length > 0 &&
                blob[text_offset + text_length - 1] == 0) {
                --text_length;
            }
            const std::string text =
                common::gbk_to_utf8_lossy(blob.subspan(text_offset, text_length));
            push_text_lines(text, depth, lines);
            return;
        }
    }
    lines.push_back("    ' TODO C3b: 方法体");
}

// TextCode：文本已是 UTF-8 工程源码，按行原样输出（保留原有缩进规则）。
// flags=0x20 的注释/调试文本行按注释输出（ECL 不生成代码）；原始字节仍由
// emit_e 原样写回，不影响 .e 回环。
void Renderer::render_text_code(const Stmt& stmt, int depth,
                                std::vector<std::string>& lines) {
    const std::string_view text = ast::string_at(program_, stmt.text);
    if (ast::text_code_flags(program_, stmt) == 0x0020u) {
        push_comment_lines(text, depth, lines);
        return;
    }
    push_text_lines(text, depth, lines);
}

// 注释/调试文本行：逐行加 `' ` 前缀，保持方法体缩进。
void Renderer::push_comment_lines(std::string_view text, int depth,
                                  std::vector<std::string>& lines) {
    std::size_t start = 0;
    for (std::size_t i = 0; i <= text.size(); ++i) {
        const bool at_end = i == text.size();
        if (!at_end && text[i] != '\r' && text[i] != '\n') continue;
        const std::string segment =
            trim_right_ascii(text.substr(start, i - start));
        lines.push_back(indent(depth) + "' " + segment);
        if (!at_end && text[i] == '\r' && i + 1 < text.size() &&
            text[i + 1] == '\n') {
            ++i;
        }
        start = i + 1;
        if (at_end) break;
    }
}

void Renderer::push_text_lines(std::string_view text, int depth,
                               std::vector<std::string>& lines) {
    std::size_t start = 0;
    for (std::size_t i = 0; i <= text.size(); ++i) {
        const bool at_end = i == text.size();
        if (!at_end && text[i] != '\r' && text[i] != '\n') continue;
        lines.push_back(indent(depth) +
                        std::string(text.substr(start, i - start)));
        if (!at_end && text[i] == '\r' && i + 1 < text.size() &&
            text[i + 1] == '\n') {
            ++i;
        }
        start = i + 1;
        if (at_end) break;
    }
}

// 6A 语句的 flags 保真：仅在 flags≠0 时于语句行前输出
// `.语句标志 <十进制>`。lib=0xFFFF 的文本代码行与 `[空块:…]` 有各自编码，
// 注释/块语句的 flags 不在文本里承载，均不输出。
void render_stmt_flags(const ast::Program& program, const Stmt& stmt,
                       const std::string& indent_text,
                       std::vector<std::string>& lines) {
    const ast::NodeExtra* extra = ast::extra_at(program, stmt.extra);
    if (extra == nullptr || extra->flags == 0) return;
    switch (stmt.kind) {
        case StmtKind::Empty:
        case StmtKind::Assign:
        case StmtKind::AssignChain:
        case StmtKind::Return:
            break;
        case StmtKind::CallStmt: {
            const Ref* ref = ast::ref_at(program, stmt.ref);
            if (ref == nullptr || ref->lib == kLibEmpty) return;
            break;
        }
        default:
            return;
    }
    lines.push_back(indent_text + ".语句标志 " +
                    std::to_string(static_cast<std::uint32_t>(extra->flags)));
}

void Renderer::render_stmt_list(std::span<const StmtId> ids, int depth,
                                bool block_body,
                                std::vector<std::string>& lines) {
    (void)block_body;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const Stmt* stmt = ast::stmt_at(program_, ids[i]);
        if (stmt == nullptr) continue;
        if (stmt->kind == StmtKind::Empty) {
            // 严格回环用显式标记行保留 19B 空语句；非严格 e2t 把空语句
            // 写成空行，parse_txt 会把方法体内的空行（含尾部/连续空行）
            // 还原成 Empty（与 IDE 保存口径一致；方法之间的分隔空行由
            // parse_method_body 只跳过 1 个）。
            render_stmt_flags(program_, *stmt, indent(depth), lines);
            lines.push_back(options_.strict ? indent(depth) + ".空语句"
                                            : std::string());
            continue;
        }
        bool block_tail = false;
        render_stmt(ids[i], depth, lines, block_tail);
    }
}

void Renderer::render_stmt(StmtId id, int depth,
                           std::vector<std::string>& lines,
                           bool& out_block_tail) {
    const Stmt* stmt = ast::stmt_at(program_, id);
    out_block_tail = false;
    if (stmt == nullptr) return;
    render_stmt_flags(program_, *stmt, indent(depth), lines);
    switch (stmt->kind) {
        case StmtKind::Block:
            render_stmt_list(stmt_range(stmt->kids), depth, false, lines);
            break;
        case StmtKind::Empty:
            lines.push_back(options_.strict ? indent(depth) + ".空语句"
                                            : std::string());
            break;
        case StmtKind::Comment:
            render_comment(ast::string_at(program_, stmt->text), lines);
            break;
        case StmtKind::CallStmt: {
            const Ref* ref = ast::ref_at(program_, stmt->ref);
            const std::uint16_t lib = ref != nullptr ? ref->lib : 0;
            const std::uint32_t index = ref != nullptr ? ref->tag : 0;
            const ast::NodeExtra* extra = ast::extra_at(program_, stmt->extra);
            // IDE “缩略程序块”：6A lib=0xFFFF（非空 tag）flags=8 + 备注。
            // 文本里保留 tag/flags 才能严格回环，用专用方括号标记；
            // 旧文本的 `empty ()` 仍由 parse_txt 兼容解析。
            if (lib == kLibEmpty && index != 0) {
                const std::string flags = hex8_upper(
                    static_cast<std::uint32_t>(
                        extra != nullptr ? extra->flags : 8u));
                std::string line = "[空块:" + hex8_upper(index) + ":" +
                                   flags.substr(4) + "]";
                line = append_note(line, stmt->text);
                lines.push_back(indent(depth) + line);
                break;
            }
            const ast::MemberStyle style =
                extra != nullptr
                    ? static_cast<ast::MemberStyle>(extra->member_style)
                    : ast::MemberStyle::Flat;
            std::string line = render_call(lib, index, ref, stmt->kids, style,
                                           true);
            line = append_note(line, stmt->text);
            lines.push_back(indent(depth) + line);
            break;
        }
        case StmtKind::Assign: {
            const std::string lhs = render_expr(stmt->expr_a, -1, 1).text;
            const std::string rhs = render_expr(stmt->expr_b, -1, 1).text;
            std::string line = lhs + " ＝ " + rhs;
            line = append_note(line, stmt->text);
            lines.push_back(indent(depth) + line);
            break;
        }
        case StmtKind::AssignChain: {
            std::string line = "连续赋值 (";
            line += render_expr(stmt->expr_a, -1, 1).text;
            for (std::uint32_t i = 0; i < stmt->kids.count; ++i) {
                line += ", ";
                line += render_expr(
                            program_.arena.expr_children[stmt->kids.begin + i],
                            -1, i == 0 ? 1 : 2)
                            .text;
            }
            line += ")";
            line = append_note(line, stmt->text);
            lines.push_back(indent(depth) + line);
            break;
        }
        case StmtKind::Return: {
            std::string line = "返回 (";
            if (stmt->expr_a != 0) {
                line += render_expr(stmt->expr_a, -1, 1).text;
            }
            line += ")";
            line = append_note(line, stmt->text);
            lines.push_back(indent(depth) + line);
            break;
        }
        case StmtKind::Break:
        case StmtKind::Continue: {
            // 核心库指令 11=continue(到循环尾)、12=break(跳出循环)；
            // parse_e 的 StmtKind 命名与之一一对应为 Break=11 / Continue=12，
            // 因此按 Ref.tag 判定实际语义，避免两个名字互换。
            const Ref* ref = ast::ref_at(program_, stmt->ref);
            const std::uint32_t tag = ref != nullptr ? ref->tag : 0;
            const bool is_break =
                tag != 0 ? tag == 12 : stmt->kind == StmtKind::Continue;
            std::string line = is_break ? "跳出循环 (" : "到循环尾 (";
            line += render_args(stmt->kids, -1);
            line += ")";
            line = append_note(line, stmt->text);
            lines.push_back(indent(depth) + line);
            break;
        }
        case StmtKind::If:
            render_if(*stmt, depth, lines, out_block_tail);
            break;
        case StmtKind::IfTrue:
            render_if(*stmt, depth, lines, out_block_tail);
            break;
        case StmtKind::Judge:
            render_judge(*stmt, depth, lines, out_block_tail);
            break;
        case StmtKind::Loop:
            render_loop(*stmt, depth, lines, out_block_tail);
            break;
        case StmtKind::RawStmt:
            render_raw_stmt(*stmt, depth, lines);
            break;
        case StmtKind::TextCode:
            render_text_code(*stmt, depth, lines);
            break;
    }
}

void Renderer::render_if(const Stmt& stmt, int depth,
                         std::vector<std::string>& lines,
                         bool& out_block_tail) {
    const bool is_true = stmt.kind == StmtKind::IfTrue;
    std::string header = is_true ? ".如果真 (" : ".如果 (";
    header += render_args(stmt.kids, -1);
    header += ")";
    header = append_note(header, stmt.text);
    lines.push_back(indent(depth) + header);

    const auto body = [&](ast::Range range) {
        render_stmt_list(stmt_range(range), depth + 1, true, lines);
    };
    body(stmt.kids2);
    if (!is_true && stmt.aux != ast::kNoOffset) {
        lines.push_back(indent(depth) + ".否则");
        body(stmt.kids3);
    }
    lines.push_back(indent(depth) + (is_true ? ".如果真结束" : ".如果结束"));
    out_block_tail = true;
}

void Renderer::render_judge(const Stmt& stmt, int depth,
                            std::vector<std::string>& lines,
                            bool& out_block_tail) {
    std::string header = ".判断开始 (";
    header += render_args(stmt.kids, -1);
    header += ")";
    header = append_note(header, stmt.text);
    lines.push_back(indent(depth) + header);
    const auto body = [&](ast::Range range) {
        render_stmt_list(stmt_range(range), depth + 1, true, lines);
    };
    body(stmt.kids3);

    bool has_default = false;
    for (std::uint32_t i = 0; i < stmt.kids2.count; ++i) {
        const ast::Case& item = program_.arena.cases[stmt.kids2.begin + i];
        if (item.is_default != 0) {
            has_default = true;
            lines.push_back(indent(depth) + ".默认");
        } else {
            std::string branch = ".判断 (";
            branch += render_args(item.cond, -1);
            branch += ")";
            branch = append_note(branch, item.text);
            lines.push_back(indent(depth) + branch);
        }
        body(item.body);
    }
    if (!has_default) lines.push_back(indent(depth) + ".默认");
    lines.push_back(indent(depth) + ".判断结束");
    out_block_tail = true;
}

void Renderer::render_loop(const Stmt& stmt, int depth,
                           std::vector<std::string>& lines,
                           bool& out_block_tail) {
    const std::uint16_t head = stmt.u16a;
    const std::uint16_t tail = stmt.u16b;
    const char* head_keyword = "计次循环首";
    const char* tail_keyword = "计次循环尾";
    switch (head) {
        case 3:
            head_keyword = "判断循环首";
            tail_keyword = "判断循环尾";
            break;
        case 5:
            head_keyword = "循环判断首";
            tail_keyword = "循环判断尾";
            break;
        case 9:
            head_keyword = "变量循环首";
            tail_keyword = "变量循环尾";
            break;
        default: break;
    }
    if (head == 0 && tail == 4) {
        head_keyword = "判断循环首";
        tail_keyword = "判断循环尾";
    }
    std::string header = std::string(".") + head_keyword + " (";
    header += render_args(stmt.kids, -1);
    header += ")";
    header = append_note(header, stmt.text);
    lines.push_back(indent(depth) + header);
    render_stmt_list(stmt_range(stmt.kids2), depth + 1, true, lines);
    std::string footer = std::string(".") + tail_keyword + " (";
    footer += render_args(stmt.kids3, -1);
    footer += ")";
    lines.push_back(indent(depth) + footer);
    out_block_tail = true;
}

std::vector<std::string> Renderer::render_assembly(
    const ast::Assembly& assembly) {
    std::vector<std::string> lines;
    // 文本方法出现顺序 = 程序集声明序（method_decl_tags）；未列方法按
    // 物理序补末尾。t2e / txt 直编按文本顺序恢复类 vtable 槽序。
    for (const std::uint32_t method_index :
         ordered_assembly_method_indices(program_, assembly)) {
        const ast::Method& method = program_.methods[method_index];
        // 非严格 e2t：模块声明方法即使挂在保留的程序集上也按 TAG 跳过，
        // 避免模块桩孤立出现在工程源码里。
        if (tag_in_module_space(options_, method.tag)) continue;
        // 子程序之间空一行（第一个子程序前不留空行）。
        if (!lines.empty()) lines.emplace_back();
        lines.push_back(method_header(method));
        for (std::uint32_t i = 0; i < method.params.count; ++i) {
            lines.push_back(variable_line(
                ".参数", program_.vars[method.params.begin + i], 3));
        }
        for (std::uint32_t i = 0; i < method.locals.count; ++i) {
            lines.push_back(variable_line(
                ".局部变量", program_.vars[method.locals.begin + i], 1));
        }
        const Stmt* body = ast::stmt_at(program_, method.body);
        if (body != nullptr && body->kind == StmtKind::Block) {
            render_stmt_list(stmt_range(body->kids), 0, false, lines);
        }
    }
    return lines;
}

namespace {

std::string collect_support_header(
    const model::ProgramSegment& program_model) {
    std::string text;
    for (const model::SupportLib& library : program_model.support_libs) {
        if (library.short_name.empty()) continue;
        text += ".支持库 ";
        text += library.short_name;
        text += "\r\n";
    }
    return text;
}

std::vector<std::string> collect_support_names(
    const model::ProgramSegment& program_model) {
    std::vector<std::string> names;
    for (const model::SupportLib& library : program_model.support_libs) {
        if (library.short_name.empty()) continue;
        if (std::find(names.begin(), names.end(), library.short_name) ==
            names.end()) {
            names.push_back(library.short_name);
        }
    }
    return names;
}

// emit_txt 的 Renderer → form 渲染名称回调（窗口渲染已抽到 text/）。
class EmitFormRenderNames final : public FormRenderNames {
public:
    EmitFormRenderNames(const Renderer& renderer,
                        const WindowPropertyProbe* probe,
                        const model::ProgramSegment& program_model)
        : renderer_(renderer), probe_(probe) {
        method_names_.reserve(program_model.methods.size() * 2 + 1);
        for (const model::Method& method : program_model.methods) {
            if (!method.name.empty()) {
                method_names_.emplace(method.tag, method.name);
            }
        }
    }

    std::string type_name(std::uint32_t type_code) const override {
        return renderer_.type_name_for_export(type_code);
    }
    std::string assembly_name(std::uint32_t tag) const override {
        return renderer_.assembly_name_for_export(tag);
    }
    std::string event_name(std::uint32_t type_code,
                           std::uint32_t event_id) const override {
        return renderer_.event_name_for_export(type_code, event_id);
    }
    std::string property_name(std::uint32_t type_code,
                              std::uint32_t libmeta_index) const override {
        return renderer_.property_name_for_export(type_code, libmeta_index);
    }
    // 代码里出现显式 `[TAG:xxxxxxxx]` 的对象（名字在工程内不唯一）：
    // 最小 form 必须保留原始 TAG，否则 t2e 无法把接收者绑定到控件/菜单。
    bool needs_explicit_tag(std::uint32_t tag) const override {
        return renderer_.object_tag_ambiguous_for_export(tag);
    }
    const ProbeBlock* probe_block(
        std::uint32_t type_code,
        std::span<const std::uint8_t> block) const override {
        if (probe_ == nullptr) return nullptr;
        return probe_->find(type_code, block);
    }
    const ProbeBlock* probe_default(std::uint32_t type_code) const override {
        if (probe_ == nullptr) return nullptr;
        return probe_->find_default(type_code);
    }
    bool block_equals_default(
        std::uint32_t type_code,
        std::span<const std::uint8_t> block) const override {
        if (probe_ == nullptr) return false;
        const std::vector<std::uint8_t>* defaults =
            probe_->default_block(type_code);
        if (defaults == nullptr || defaults->size() != block.size()) {
            return false;
        }
        return std::equal(defaults->begin(), defaults->end(), block.begin());
    }
    // 图片类属性外置（P0）：登记 `资源/窗口资源/<id><ext>`，由
    // append_window_extra_files 统一加入 project.files。
    bool externalize_property_image(
        std::span<const std::uint8_t> bytes, std::uint32_t ud,
        std::string& reference) const override {
        return images_.externalize(bytes, ud, reference);
    }
    const FormImageExternalizer& images() const { return images_; }
    const std::unordered_map<std::uint32_t, std::string>* method_names_map()
        const override {
        return &method_names_;
    }

private:
    const Renderer& renderer_;
    const WindowPropertyProbe* probe_ = nullptr;
    mutable FormImageExternalizer images_;
    std::unordered_map<std::uint32_t, std::string> method_names_;
};

// ---- e2t 分段 1：工程元数据（配置.config.json） ----
void append_config_file(TextProject& project, const ast::Program& program,
                        const model::ProgramSegment& program_model,
                        const EmitTxtOptions& options) {
    {
        Value config = Value::object();
        config.set("程序类型", Value::integer(options.meta.program_type));
        config.set("名称", Value::string(options.meta.name));
        config.set("作者", Value::string(options.meta.author));
        config.set("描述", Value::string(options.meta.description));
        Value version = Value::object();
        version.set("主版本", Value::integer(options.meta.version_major));
        version.set("次版本", Value::integer(options.meta.version_minor));
        config.set("版本", std::move(version));
        Value libs = Value::array();
        if (options.strict) {
            // 严格回环：对象形式携带 GUID/版本/显示名与三个上限
            // （docs/reference/t2e-strict-roundtrip-plan.md §4.2）。
            std::vector<std::string> written;
            for (const model::SupportLib& library : program_model.support_libs) {
                if (library.short_name.empty()) continue;
                if (std::find(written.begin(), written.end(),
                              library.short_name) != written.end()) {
                    continue;
                }
                written.push_back(library.short_name);
                Value object = Value::object();
                object.set("短名", Value::string(library.short_name));
                if (!library.display_name.empty()) {
                    object.set("名称", Value::string(library.display_name));
                }
                if (!library.guid.empty()) {
                    object.set("唯一标识", Value::string(library.guid));
                }
                Value version = Value::object();
                version.set("主版本", Value::integer(
                                          std::strtol(library.major.c_str(),
                                                      nullptr, 10)));
                version.set("次版本", Value::integer(
                                          std::strtol(library.minor.c_str(),
                                                      nullptr, 10)));
                object.set("版本", std::move(version));
                object.set("命令数",
                           Value::integer(library.command_count_limit));
                object.set("最大对象引用",
                           Value::integer(library.object_ref_limit));
                object.set("最大常量引用",
                           Value::integer(library.constant_ref_limit));
                libs.push(std::move(object));
            }
        } else {
            for (const std::string& name : collect_support_names(program_model)) {
                libs.push(Value::string(name));
            }
        }
        config.set("支持库", std::move(libs));
        Value modules = Value::array();
        for (std::size_t module_index = 0;
             module_index < options.meta.modules.size(); ++module_index) {
            const ModuleSpec& spec = options.meta.modules[module_index];
            if (!options.strict) {
                // 非严格：保持既有输出（字符串项 / `继续公开` 对象），不受
                // model 层新读出的 stat/区间影响；`名称` 仍按旧规则保留
                // （e2t 默认不把 0x0C 记录名写进配置，调用方会清空）。
                if (spec.name.empty() && !spec.continue_public &&
                    spec.flags == 0) {
                    modules.push(Value::string(spec.path));
                    continue;
                }
                Value object = Value::object();
                if (!spec.path.empty()) {
                    object.set("路径", Value::string(spec.path));
                }
                if (!spec.name.empty()) {
                    object.set("名称", Value::string(spec.name));
                }
                if (spec.continue_public) {
                    object.set("继续公开", Value::boolean(true));
                }
                // N4-4：完整 flags 透传（bit0 之外不可从文本推导）。
                if (spec.flags != 0) {
                    object.set("标志", Value::integer(spec.flags));
                }
                modules.push(std::move(object));
                continue;
            }
            // 严格回环：0x0C 记录字段全部携带（§4.2 A / §5.7）。
            Value object = Value::object();
            if (!spec.path.empty()) {
                object.set("路径", Value::string(spec.path));
            }
            if (!spec.name.empty()) {
                object.set("名称", Value::string(spec.name));
            }
            object.set("大小", Value::integer(spec.file_size));
            object.set("时间", Value::integer(
                                  static_cast<std::int64_t>(spec.file_time)));
            object.set("标志", Value::integer(spec.flags));
            if (spec.continue_public) {
                object.set("继续公开", Value::boolean(true));
            }
            if (spec.has_ranges) {
                Value ranges = Value::array();
                for (const ModuleRange& range : spec.ranges) {
                    Value item = Value::object();
                    item.set("首TAG", Value::string(tag_hex(range.tag)));
                    item.set("个数", Value::integer(range.count));
                    ranges.push(std::move(item));
                }
                object.set("区间", std::move(ranges));
            }
            if (module_index < options.module_sha256.size() &&
                !options.module_sha256[module_index].empty()) {
                object.set("SHA256",
                           Value::string(options.module_sha256[module_index]));
            }
            modules.push(std::move(object));
        }
        config.set("模块", std::move(modules));
        if (options.strict) {
            config.set("_e2t模式", Value::string("0xE"));
        } else if (options.meta.has_module_records) {
            config.set("_e2t模式", Value::string("0xC"));
        }
        if (options.strict) {
            // 0x300 支持库区头（小端 4 字节的十六进制文本）。
            const std::uint8_t head[4] = {
                static_cast<std::uint8_t>(program_model.head0 & 0xFFu),
                static_cast<std::uint8_t>((program_model.head0 >> 8) & 0xFFu),
                static_cast<std::uint8_t>((program_model.head0 >> 16) & 0xFFu),
                static_cast<std::uint8_t>((program_model.head0 >> 24) & 0xFFu),
            };
            config.set("程序段头", Value::string(hex_bytes_upper(head)));
            if (!options.user_tail.empty()) {
                config.set("用户段尾",
                           Value::string(hex_bytes_upper(options.user_tail)));
            }
            if (!options.system_rest.empty()) {
                config.set("系统段尾",
                           Value::string(hex_bytes_upper(options.system_rest)));
            }
            Value faithful = Value::object();
            if (!options.symbol_segment.empty()) {
                faithful.set("符号名段",
                             Value::string(hex_bytes_upper(
                                 options.symbol_segment)));
            }
            if (!options.edit_segment.empty()) {
                faithful.set("编辑信息段",
                             Value::string(hex_bytes_upper(
                                 options.edit_segment)));
            }
            if (!options.public_actions_segment.empty()) {
                faithful.set("公开动作段",
                             Value::string(hex_bytes_upper(
                                 options.public_actions_segment)));
            }
            if (!options.group_segment.empty()) {
                faithful.set("分组段", Value::string(hex_bytes_upper(
                                           options.group_segment)));
            }
            if (options.has_group_header) {
                // 0x0E 段头：原文 32B 名称字段 + header_check。IDE 可能
                // 写历史段名（“编辑过滤器信息段”），不能按规范名重算。
                faithful.set(
                    "分组段名",
                    Value::string(hex_bytes_upper(std::span<const std::uint8_t>(
                        options.group_name.data(), options.group_name.size()))));
                const std::uint8_t check[4] = {
                    static_cast<std::uint8_t>(options.group_header_check & 0xFFu),
                    static_cast<std::uint8_t>(
                        (options.group_header_check >> 8) & 0xFFu),
                    static_cast<std::uint8_t>(
                        (options.group_header_check >> 16) & 0xFFu),
                    static_cast<std::uint8_t>(
                        (options.group_header_check >> 24) & 0xFFu),
                };
                faithful.set("分组段头校验",
                             Value::string(hex_bytes_upper(check)));
            }
            if (!options.epkg_segment.empty()) {
                faithful.set("易包信息段", Value::string(hex_bytes_upper(
                                               options.epkg_segment)));
            }
            if (!options.program_tail.empty()) {
                faithful.set("程序段尾", Value::string(hex_bytes_upper(
                                             options.program_tail)));
            }
            if (!options.event_segment.empty()) {
                faithful.set("事件段", Value::string(hex_bytes_upper(
                                           options.event_segment)));
            }
            {
                // 支持库名串后的 2×u32（小端）；样本恒 0，仍按原始字节携带。
                const std::uint8_t tail[8] = {
                    static_cast<std::uint8_t>(options.library_tail[0] & 0xFFu),
                    static_cast<std::uint8_t>(
                        (options.library_tail[0] >> 8) & 0xFFu),
                    static_cast<std::uint8_t>(
                        (options.library_tail[0] >> 16) & 0xFFu),
                    static_cast<std::uint8_t>(
                        (options.library_tail[0] >> 24) & 0xFFu),
                    static_cast<std::uint8_t>(options.library_tail[1] & 0xFFu),
                    static_cast<std::uint8_t>(
                        (options.library_tail[1] >> 8) & 0xFFu),
                    static_cast<std::uint8_t>(
                        (options.library_tail[1] >> 16) & 0xFFu),
                    static_cast<std::uint8_t>(
                        (options.library_tail[1] >> 24) & 0xFFu),
                };
                faithful.set("支持库尾",
                             Value::string(hex_bytes_upper(tail)));
            }
            if (!options.extension.empty()) {
                faithful.set("扩展区", Value::string(hex_bytes_upper(
                                           options.extension)));
            }
            {
                // 程序表记录顺序/第二列/记录长度（0x300 offset 列原样回环）。
                Value tables = Value::object();
                const auto write_table = [&tables](
                                             const char* key,
                                             const EmitTxtTableFidelity& t) {
                    if (t.empty()) return;
                    Value object = Value::object();
                    Value tags = Value::array();
                    Value offsets = Value::array();
                    Value lengths = Value::array();
                    for (const std::uint32_t tag : t.tags) {
                        tags.push(Value::string(tag_hex(tag)));
                    }
                    for (const std::uint32_t value : t.offsets) {
                        offsets.push(Value::integer(value));
                    }
                    for (const std::uint32_t value : t.lengths) {
                        lengths.push(Value::integer(value));
                    }
                    object.set("TAG", std::move(tags));
                    object.set("偏移列", std::move(offsets));
                    object.set("记录长度", std::move(lengths));
                    if (!t.child_tags.empty()) {
                        Value children = Value::array();
                        for (const auto& list : t.child_tags) {
                            Value row = Value::array();
                            for (const std::uint32_t tag : list) {
                                row.push(Value::string(tag_hex(tag)));
                            }
                            children.push(std::move(row));
                        }
                        object.set("方法TAG", std::move(children));
                    }
                    tables.set(key, std::move(object));
                };
                write_table("程序集", options.program_tables.assemblies);
                write_table("方法", options.program_tables.methods);
                write_table("类型", options.program_tables.types);
                write_table("DLL", options.program_tables.dlls);
                if (!tables.members().empty()) {
                    faithful.set("程序表", std::move(tables));
                }
            }
            Value assembly_order = Value::array();
            Value assembly_files = Value::array();
            for (std::size_t assembly_index = 0;
                 assembly_index < program.assemblies.size();
                 ++assembly_index) {
                const ast::Assembly& assembly =
                    program.assemblies[assembly_index];
                if (assembly.name != 0) {
                    assembly_order.push(Value::string(
                        std::string(ast::string_at(program, assembly.name))));
                }
                // 严格 mode 的代码文件带程序序前缀（同名模块平坦程序集
                // `__HIDDEN_TEMP_MOD__` 有多个，必须靠路径唯一确定顺序）。
                assembly_files.push(Value::string(
                    strict_code_path(assembly_index, assembly, program)));
            }
            faithful.set("程序集顺序", std::move(assembly_order));
            faithful.set("程序集文件", std::move(assembly_files));
            config.set("保真", std::move(faithful));
        }
        // 多窗口且记录顺序与“安全名.form.json”排序不同时，写 窗口顺序。
        if (options.windows != nullptr && options.windows->windows.size() > 1) {
            std::vector<std::string> order;
            order.reserve(options.windows->windows.size());
            for (const model::WindowModel& window : options.windows->windows) {
                order.push_back(window.name);
            }
            std::vector<std::string> sorted = order;
            const auto file_name = [](const std::string& name) {
                return safe_name(name, "窗口") + ".form.json";
            };
            std::sort(sorted.begin(), sorted.end(),
                      [&file_name](const std::string& a,
                                   const std::string& b) {
                          return file_name(a) < file_name(b);
                      });
            if (order != sorted) {
                Value window_order = Value::array();
                for (const std::string& name : order) {
                    window_order.push(Value::string(name));
                }
                config.set("窗口顺序", std::move(window_order));
            }
        }
        TextFile file;
        file.path = "配置.config.json";
        file.bytes = with_bom(to_crlf(common::json::serialize(config, 4)));
        project.files.push_back(std::move(file));
    }
}

// ---- e2t 分段 2：常量文本 + 资源收集 ----
    struct ResourceEntry {
        std::string name;
        std::string extension;   // 含点；文本固定 `.txt`
        std::vector<std::uint8_t> data;
        std::string comment;
        bool is_public = false;
        bool is_text = false;
        std::string type;        // 建议 MIME（清单索引）
        std::string encoding;    // 文本资源：e2t 当前写 GBK
    };

void append_constants_file(TextProject& project, const ast::Program& program,
                           const EmitTxtOptions& options,
                           std::vector<ResourceEntry>& resources,
                           std::unordered_map<std::string, std::size_t>&
                               resource_index,
                           const Renderer& renderer) {
    {
        std::vector<std::string> lines;
        lines.emplace_back(".版本 2");
        lines.emplace_back();
        for (const ast::ConstDecl& constant : program.consts) {
            // 非严格 e2t：模块声明常量（含 0x18/0x28 跨空间）不导出。
            if (tag_in_module_space(options, constant.tag)) continue;
            std::string constant_name =
                constant.name != 0
                    ? std::string(ast::string_at(program, constant.name))
                    : std::string();
            if (renderer.name_missing(constant_name)) {
                const std::string synthetic =
                    renderer.synthetic_name_for_export(constant.tag);
                if (!synthetic.empty()) constant_name = synthetic;
            }
            if (constant_name.empty()) {
                lines.push_back("@SENTINEL:" + hex8_upper(constant.tag));
                continue;
            }
            const std::string& name = constant_name;
            const std::string remark =
                constant.remark != 0
                    ? std::string(trim_unicode_space(replace_control(
                          ast::string_at(program, constant.remark))))
                    : std::string();
            const bool is_public = (constant.flags & 2u) != 0;
            const std::uint32_t space = constant.tag >> 24;

            std::string value;
            std::string extension;
            std::vector<std::uint8_t> data;
            bool is_resource = false;
            bool is_text_resource = false;
            std::string text_encoding = "gbk";
            if (space == 40) {
                if (constant.bytes.count > 0) {
                    data.assign(
                        program.arena.blobs.begin() + constant.bytes.begin,
                        program.arena.blobs.begin() + constant.bytes.end());
                }
                // 未识别值编码（kind 非 Const/Text）的常量，AST bytes 是
                // 完整值 `[u32 载荷长][载荷]`；资源文件只写载荷，t2e 由
                // writer 重新加长度前缀（否则会双前缀 +4 字节）。
                if (constant.kind != ast::LitKind::Const &&
                    constant.kind != ast::LitKind::Text && data.size() >= 4) {
                    const std::uint32_t declared =
                        static_cast<std::uint32_t>(data[0]) |
                        (static_cast<std::uint32_t>(data[1]) << 8) |
                        (static_cast<std::uint32_t>(data[2]) << 16) |
                        (static_cast<std::uint32_t>(data[3]) << 24);
                    if (declared == data.size() - 4) {
                        data.erase(data.begin(), data.begin() + 4);
                    }
                }
                extension = binary_extension_for(data);
                value = "<资源>";
                is_resource = true;
            } else if (space == 24 && (constant.flags & 16u) != 0) {
                const std::string text(ast::string_at(program, constant.text));
                auto gbk = common::utf8_to_gbk(text);
                if (gbk.ok()) {
                    data.assign(gbk.value().begin(), gbk.value().end());
                } else {
                    // GBK 无法表示的文本沿用 UTF-8 原文；清单如实标注。
                    data.assign(text.begin(), text.end());
                    text_encoding = "utf-8";
                }
                extension = ".txt";
                value = "<文本长度: " + std::to_string(data.size()) + ">";
                is_resource = true;
                is_text_resource = true;
            } else {
                const LitKind kind = constant.kind;
                switch (kind) {
                    case LitKind::Double: {
                        double number = 0.0;
                        std::uint64_t bits = constant.value;
                        std::memcpy(&number, &bits, sizeof(number));
                        value = real_text(number);
                        break;
                    }
                    case LitKind::Int:
                        value = std::to_string(
                            static_cast<std::int64_t>(constant.value));
                        break;
                    case LitKind::Bool:
                        value = constant.value != 0 ? "真" : "假";
                        break;
                    case LitKind::Date: {
                        double number = 0.0;
                        std::uint64_t bits = constant.value;
                        std::memcpy(&number, &bits, sizeof(number));
                        value = date_text(number);
                        break;
                    }
                    case LitKind::Text:
                        value = text_value(ast::string_at(program, constant.text));
                        break;
                    default: break;
                }
            }

            std::string line = ".常量 " + name + ", \"" + value + "\"";
            if (is_public || !remark.empty()) {
                line += ", ";
                if (is_public) line += "公开";
                if (!remark.empty()) line += ", " + remark;
            }
            line += " ' @TAG:" + hex8_upper(constant.tag);
            lines.push_back(std::move(line));

            if (is_resource && options.emit_resources) {
                ResourceEntry entry;
                entry.name = name;
                entry.extension = extension;
                entry.data = std::move(data);
                entry.comment = remark;
                entry.is_public = is_public;
                entry.is_text = is_text_resource;
                entry.type = is_text_resource
                                 ? "text/plain"
                                 : binary_mime_for(extension);
                entry.encoding =
                    is_text_resource ? text_encoding : std::string();
                const auto found = resource_index.find(name);
                if (found == resource_index.end()) {
                    resource_index.emplace(name, resources.size());
                    resources.push_back(std::move(entry));
                } else {
                    resources[found->second] = std::move(entry);
                }
            }
        }
        TextFile file;
        file.path = "常量.e.txt";
        file.bytes = with_bom(join_lines(lines, true));
        project.files.push_back(std::move(file));
    }
}

// ---- e2t 分段 3：资源文件 + 资源.desc.json（清单） ----
void append_resource_files(TextProject& project,
                           const std::vector<ResourceEntry>& resources) {
    {
        const auto ascii_lower = [](std::string_view text) {
            std::string result(text);
            for (char& ch : result) {
                if (ch >= 'A' && ch <= 'Z') {
                    ch = static_cast<char>(ch - 'A' + 'a');
                }
            }
            return result;
        };
        std::vector<std::string> relative_files(resources.size());
        std::unordered_set<std::string> used;  // 小写，规避大小写不敏感冲突
        for (std::size_t i = 0; i < resources.size(); ++i) {
            const ResourceEntry& entry = resources[i];
            const std::string base =
                resource_file_name(entry.name, entry.extension);
            const std::size_t dot = base.find_last_of('.');
            const std::string stem =
                dot == std::string::npos ? base : base.substr(0, dot);
            const std::string extension =
                dot == std::string::npos ? std::string() : base.substr(dot);
            std::string candidate = base;
            int suffix = 2;
            while (!used.insert(ascii_lower(candidate)).second) {
                candidate =
                    stem + "~" + std::to_string(suffix++) + extension;
            }
            relative_files[i] = "资源/" + candidate;

            TextFile file;
            file.path = relative_files[i];
            file.bytes = entry.data;
            project.files.push_back(std::move(file));
        }

        Value description = Value::object();
        description.set("schema", Value::string(std::string(kResourceManifestSchema)));
        Value items = Value::object();
        // 清单按资源名 UTF-8 码点排序，保证 e2t 输出稳定。
        std::vector<std::size_t> order(resources.size());
        for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::sort(order.begin(), order.end(),
                  [&resources](std::size_t a, std::size_t b) {
                      return resources[a].name < resources[b].name;
                  });
        for (const std::size_t index : order) {
            const ResourceEntry& entry = resources[index];
            Value item = Value::object();
            item.set("file", Value::string(relative_files[index]));
            item.set("kind", Value::string(entry.is_text ? "text" : "binary"));
            item.set("type", Value::string(entry.type));
            item.set(
                "size",
                Value::integer(static_cast<std::int64_t>(entry.data.size())));
            item.set("sha256",
                     Value::string(lowercase_hex(common::sha256_upper_hex(
                         entry.data))));
            if (entry.is_text) {
                item.set("encoding", Value::string(entry.encoding));
            }
            item.set("public", Value::boolean(entry.is_public));
            item.set("remark", Value::string(entry.comment));
            items.set(entry.name, std::move(item));
        }
        description.set("resources", std::move(items));

        TextFile file;
        file.path = std::string(kResourceManifestRelativePath);
        file.bytes =
            with_bom(to_crlf(common::json::serialize(description, 4)));
        project.files.push_back(std::move(file));
    }
}

// ---- e2t 分段 4：声明文件（全局变量/自定义类型/DLL 命令） ----
void append_declaration_files(TextProject& project,
                              const ast::Program& program,
                              const model::ProgramSegment& program_model,
                              const EmitTxtOptions& options,
                              Renderer& renderer) {
    {
        std::vector<std::string> lines;
        lines.emplace_back(".版本 2");
        lines.emplace_back();
        for (std::uint32_t i = 0; i < program.globals.count; ++i) {
            const ast::VarDecl& global = program.vars[program.globals.begin + i];
            // 非严格 e2t：模块声明全局变量不导出。
            if (tag_in_module_space(options, global.tag)) continue;
            lines.push_back(
                renderer.variable_line_for_export(".全局变量", global, 0));
        }
        TextFile file;
        file.path = "全局变量.e.txt";
        file.bytes = with_bom(join_lines(lines, true));
        project.files.push_back(std::move(file));
    }

    // ---- 自定义类型 ----
    {
        std::vector<std::string> lines;
        lines.emplace_back(".版本 2");
        lines.emplace_back();
        for (std::size_t type_index = 0; type_index < program.types.size();
             ++type_index) {
            const ast::TypeDecl& type = program.types[type_index];
            // 非严格 e2t：模块声明自定义类型不导出。
            if (tag_in_module_space(options, type.tag)) continue;
            const model::TypeDecl* model_type =
                type_index < program_model.types.size()
                    ? &program_model.types[type_index]
                    : nullptr;
            std::string name(ast::string_at(program, type.name));
            if (renderer.name_missing(name)) {
                const std::string synthetic =
                    renderer.synthetic_name_for_export(type.tag);
                if (!synthetic.empty()) name = synthetic;
            }
            if (name.empty()) name = "__E2TMP_" + hex8_upper(type.tag);
            std::string header = ".数据类型 " + name;
            const bool is_public = (type.flag & 1u) != 0;
            const std::string remark =
                type.remark != 0
                    ? replace_control(ast::string_at(program, type.remark))
                    : std::string();
            if (is_public || !remark.empty()) {
                header += ", ";
                if (is_public) header += "公开";
                if (!remark.empty()) header += ", " + remark;
            }
            lines.push_back(std::move(header));
            if (model_type != nullptr) {
                for (const model::Variable& member : model_type->members.vars) {
                    lines.push_back(renderer.variable_line_model(
                        ".成员", member, 2));
                }
            }
            lines.emplace_back();
        }
        TextFile file;
        file.path = "自定义类型.e.txt";
        file.bytes = with_bom(join_lines(lines, true));
        project.files.push_back(std::move(file));
    }

    // ---- DLL 命令 ----
    {
        std::vector<std::string> lines;
        lines.emplace_back(".版本 2");
        lines.emplace_back();
        for (const ast::DllDecl& dll : program.dlls) {
            // 非严格 e2t：模块声明 DLL 命令不导出。
            if (tag_in_module_space(options, dll.tag)) continue;
            std::string name(ast::string_at(program, dll.name));
            if (renderer.name_missing(name)) {
                const std::string synthetic =
                    renderer.synthetic_name_for_export(dll.tag);
                if (!synthetic.empty()) name = synthetic;
            }
            if (name.empty()) name = "__E2TMP_" + hex8_upper(dll.tag);
            const std::string ret = renderer.type_name_for_export(dll.ret_type);
            const std::string public_flag =
                (dll.flag & 2u) != 0 ? "公开" : "";
            const std::string library(ast::string_at(program, dll.dll_name));
            const std::string function(ast::string_at(program, dll.func_name));
            const std::string remark =
                dll.remark != 0
                    ? replace_control(ast::string_at(program, dll.remark))
                    : std::string();
            std::vector<std::string> fields;
            fields.push_back(name);
            fields.push_back(ret);
            if (!public_flag.empty()) fields.push_back(public_flag);
            fields.push_back(library.empty() ? std::string()
                                             : "\"" + library + "\"");
            fields.push_back(function.empty() ? std::string()
                                              : "\"" + function + "\"");
            if (!remark.empty()) {
                fields.emplace_back();
                fields.push_back(remark);
            }
            std::size_t count = fields.size();
            while (count > 1 && fields[count - 1].empty()) --count;
            std::string line = ".DLL命令 ";
            for (std::size_t i = 0; i < count; ++i) {
                if (i != 0) line += ", ";
                line += fields[i];
            }
            lines.push_back(std::move(line));
            for (std::uint32_t i = 0; i < dll.params.count; ++i) {
                lines.push_back(renderer.variable_line_for_export(
                    ".参数", program.vars[dll.params.begin + i], 3));
            }
            lines.emplace_back();
        }
        TextFile file;
        file.path = "DLL.e.txt";
        file.bytes = with_bom(join_lines(lines, true));
        project.files.push_back(std::move(file));
    }
}

// ---- e2t 分段 5：代码文件（程序集 → 代码/*.e.txt） ----
void append_code_files(TextProject& project, const ast::Program& program,
                       const model::ProgramSegment& program_model,
                       const EmitTxtOptions& options, Renderer& renderer) {
    const std::string support_header = collect_support_header(program_model);
    for (std::size_t assembly_index = 0;
         assembly_index < program.assemblies.size(); ++assembly_index) {
        const ast::Assembly& assembly = program.assemblies[assembly_index];
        // 非严格 e2t：模块声明程序集（含其方法）不生成代码文件，只提取
        // 工程自身源码。严格回环必须导出全部（tagmap 顺序依赖）。
        if (tag_in_module_space(options, assembly.tag)) continue;
        const model::Assembly* model_assembly =
            assembly_index < program_model.assemblies.size()
                ? &program_model.assemblies[assembly_index]
                : nullptr;
        if (assembly.name != 0) {
            const std::string_view name = ast::string_at(program, assembly.name);
            // 模块消费者（IDE 0x0C）的平坦模块方法放在
            // `__HIDDEN_TEMP_MOD__` 程序集；非严格 e2t 历史行为不导出该
            // 程序集。严格回环必须导出，否则 t2e 无法还原 0x0C 区间内的
            // 模块命令桩（docs/reference/t2e-strict-roundtrip-plan.md §3.7）。
            if (!options.strict && name.substr(0, 19) == "__HIDDEN_TEMP_MOD__") {
                continue;
            }
        }
        std::string name(ast::string_at(program, assembly.name));
        if (renderer.name_missing(name)) {
            const std::string synthetic =
                renderer.synthetic_name_for_export(assembly.tag);
            if (!synthetic.empty()) name = synthetic;
        }
        if (name.empty()) name = "程序集";
        std::string kind = "static";
        const std::uint32_t space = assembly.tag >> 24;
        if (space == 0x19) kind = "form";
        else if (space == 0x49) kind = "class";

        std::vector<std::string> lines;
        lines.emplace_back(".版本 2");
        {
            std::string header = ".程序集 " + name;
            const bool is_public =
                options.public_tags != nullptr &&
                options.public_tags->count(assembly.tag) != 0;
            const std::string remark =
                assembly.remark != 0
                    ? replace_control(ast::string_at(program, assembly.remark))
                    : std::string();
            const bool has_remark = !remark.empty() && remark.substr(0, 3) != "_-@";
            if (is_public) header += ", 公开";
            if (has_remark) {
                header += is_public ? ", " : ", , ";
                header += remark;
            }
            lines.push_back(std::move(header));
        }
        if (assembly.base != 0 && assembly.base != 0xFFFFFFFFu) {
            const std::string base = renderer.assembly_name_for_export(assembly.base);
            if (!base.empty()) lines.push_back(".继承 " + base);
        }
        // 注意：parse_e 当前丢弃程序集成员（W9 遗留），声明改从 model 读取。
        if (model_assembly != nullptr) {
            for (const model::Variable& member : model_assembly->members.vars) {
                lines.push_back(renderer.variable_line_model(
                    ".程序集变量", member, 2));
            }
        }
        std::vector<std::string> body = renderer.render_assembly(assembly);
        // 非严格 e2t：方法体 Empty 渲染为空行（含方法尾部/连续空行），
        // 不再裁剪程序集末尾方法的尾部空行；方法间分隔空行由
        // render_assembly 固定输出 1 个（严格 `.空语句` 标记不受影响）。
        // 程序集头（.程序集/.继承/程序集变量）与第一个 .子程序 之间空一行。
        if (!body.empty()) lines.emplace_back();
        lines.insert(lines.end(), body.begin(), body.end());

        std::string group;
        if (options.group_names != nullptr) {
            const auto found = options.group_names->find(assembly.tag);
            if (found != options.group_names->end()) group = found->second;
        }
        std::string relative;
        if (options.strict) {
            // 严格回环：程序序前缀解决同名平坦程序集；不使用分组目录
            // （分组段本身由 `保真.分组段` 原样写回）。
            relative = strict_code_path(assembly_index, assembly, program);
        } else {
            relative = "代码/";
            if (!group.empty()) relative += safe_group_path(group) + "/";
            relative += safe_name(name, "程序集") + "." + kind + ".e.txt";
        }
        TextFile file;
        file.path = std::move(relative);
        std::string content;
        if (options.strict) {
            // 严格回环：保持原字节布局（`.空语句` 行等）。
            content = lines.front() + "\r\n" + support_header;
            // `.支持库` 头与 `.程序集` 之间空一行。
            if (!support_header.empty()) content += "\r\n";
            for (std::size_t i = 1; i < lines.size(); ++i) {
                content += lines[i];
                content += "\r\n";
            }
        } else {
            // 非严格 e2t：空语句已渲染为空行，不得折叠连续空行或删除文件尾
            // 空行——每个空行对应方法体内一条 19B 空语句；方法间分隔空行由
            // t2e 按“边界前恰跳过 1 个尾部空行”规则区分。严格回环不经过
            // 此分支。
            std::vector<std::string> output;
            output.reserve(lines.size() + 4);
            output.push_back(lines.front());
            if (!support_header.empty()) {
                std::size_t begin = 0;
                while (begin < support_header.size()) {
                    const std::size_t end = support_header.find("\r\n", begin);
                    const std::size_t stop =
                        end == std::string::npos ? support_header.size() : end;
                    if (stop > begin) {
                        output.push_back(
                            support_header.substr(begin, stop - begin));
                    }
                    if (end == std::string::npos) break;
                    begin = end + 2;
                }
                output.emplace_back();  // `.支持库` 与 `.程序集` 之间空一行
            }
            for (std::size_t i = 1; i < lines.size(); ++i) {
                output.push_back(lines[i]);
            }
            content = join_lines(output, true);
        }
        file.bytes = with_bom(content);
        project.files.push_back(std::move(file));
    }
}

// 收集窗口/控件条目的非空扩展区（库短名来自支持库表，type_code 已含库
// 序号），去重同一 (type_code, 块字节)。是否真是属性块交由支持库探测判定：
// 非属性/缺库/未知类型只会在子进程里失败并按条目回退 `扩展数据`。
std::vector<ProbeItem> collect_window_probe_items(
    const model::WindowSet& set,
    const model::ProgramSegment& program_model) {
    std::vector<ProbeItem> items;
    std::unordered_set<std::string> seen;
    const auto lib_for = [&](std::uint32_t code) -> std::string {
        const std::uint32_t lib = (code >> 16) & 0xFFFFu;
        const std::uint32_t type = code & 0xFFFFu;
        if (lib == 0 || type == 0 || lib > program_model.support_libs.size()) {
            return {};
        }
        return program_model.support_libs[lib - 1].short_name;
    };
    const auto add = [&](std::uint32_t raw_code,
                         std::vector<std::uint8_t> block,
                         bool is_window_self) {
        if (block.empty()) return;
        std::uint32_t code = raw_code & ~0x20000000u;
        if (code == 0) {
            if (!is_window_self) return;
            code = model::kWindowTypeCode;  // 窗口自身默认 krnln types[0]
        }
        std::string lib = lib_for(code);
        if (lib.empty()) return;
        std::string key = std::to_string(code);
        key.push_back(':');
        key += hex_bytes_upper(block);
        if (!seen.insert(key).second) return;
        ProbeItem item;
        item.lib = std::move(lib);
        item.type_code = code;
        item.block = std::move(block);
        items.push_back(std::move(item));
    };
    for (const model::WindowModel& window : set.windows) {
        const model::Control& self = window.self_entry;
        add(self.type_code, self.extension_raw, true);
        for (const model::Control& control : window.controls) {
            add(control.type_code, form_entry_extension(window, control),
                false);
        }
    }
    return items;
}

// ---- e2t 分段 6：窗口/图标/严格 tagmap ----
void append_window_extra_files(TextProject& project,
                               const ast::Program& program,
                               const model::ProgramSegment& program_model,
                               const EmitTxtOptions& options,
                               Renderer& renderer) {
    const bool stage_trace = common::stage_trace_enabled();
    // ---- 窗口/*.form.json（W26a） ----
    if (options.windows != nullptr) {
        // 非严格 e2t：一次性（批量）子进程探测属性值。严格回环仍只写
        // `扩展数据`，不启动探测。
        std::unique_ptr<WindowPropertyProbe> probe;
        if (!options.strict) {
            auto trace_clock = common::StageClock::now();
            std::vector<ProbeItem> probe_items =
                collect_window_probe_items(*options.windows, program_model);
            if (stage_trace) {
                const auto now = common::StageClock::now();
                std::fprintf(stderr,
                             "emit.window.collect_items=%.3fms items=%zu\n",
                             common::stage_ms(trace_clock, now),
                             probe_items.size());
                trace_clock = now;
            }
            if (!probe_items.empty()) {
                probe = std::make_unique<WindowPropertyProbe>();
                std::string probe_error;
                if (!probe->probe(probe_items, probe_error)) {
                    probe.reset();
                    if (!project.warning.empty()) project.warning += "; ";
                    project.warning +=
                        "窗口属性运行时探测失败，已全部回退扩展数据: " +
                        probe_error;
                } else if (!probe_error.empty()) {
                    // 成功但有提示：ECXX_PROBE_VERBOSE 的“跳过探测库”或
                    // 部分项超时摘要；默认路径 probe_error 为空，不产生噪音。
                    if (!project.warning.empty()) project.warning += "; ";
                    project.warning += probe_error;
                }
                if (stage_trace) {
                    const auto now = common::StageClock::now();
                    std::fprintf(stderr, "emit.window.probe=%.3fms ok=%d\n",
                                 common::stage_ms(trace_clock, now),
                                 probe != nullptr ? 1 : 0);
                    trace_clock = now;
                }
            }
        }
        EmitFormRenderNames form_names(renderer, probe.get(), program_model);
        const model::WindowSet& window_set = *options.windows;
        double render_total_ms = 0.0;
        double json_total_ms = 0.0;
        for (std::size_t wi = 0; wi < window_set.windows.size(); ++wi) {
            const model::WindowModel& window = window_set.windows[wi];
            const auto render_start = common::StageClock::now();
            const Value form = render_window_form(
                window, window_set, wi, program_model, form_names,
                options.source_size, options.events, !options.strict);
            const auto render_end = common::StageClock::now();
            const std::string serialized = common::json::serialize(form, 4);
            const std::string crlf = to_crlf(serialized);
            const auto json_end = common::StageClock::now();
            TextFile file;
            file.path = "窗口/" + safe_name(window.name, "窗口") + ".form.json";
            file.bytes = with_bom(crlf);
            if (stage_trace) {
                const double render_ms =
                    common::stage_ms(render_start, render_end);
                const double json_ms =
                    common::stage_ms(render_end, json_end);
                render_total_ms += render_ms;
                json_total_ms += json_ms;
                std::fprintf(
                    stderr,
                    "emit.window.form wi=%zu render=%.3fms json=%.3fms "
                    "bytes=%zu\n",
                    wi, render_ms, json_ms, file.bytes.size());
            }
            project.files.push_back(std::move(file));
        }
        if (stage_trace) {
            std::fprintf(stderr,
                         "emit.window.forms.total render=%.3fms json=%.3fms\n",
                         render_total_ms, json_total_ms);
        }
        // 窗口声明资源文件：`资源/窗口资源/<id><ext>`，平铺；不写
        // 资源.desc.json、不生成 `.常量`。父目录由 CLI 写出逻辑创建。
        for (const FormImageExternalizer::Image& image :
             form_names.images().images()) {
            TextFile file;
            file.path = "资源/窗口资源/" + image.id + image.extension;
            file.bytes = image.bytes;
            project.files.push_back(std::move(file));
        }
        if (!form_names.images().error().empty()) {
            if (!project.warning.empty()) project.warning += "; ";
            project.warning += form_names.images().error();
        }
    }

    // ---- 工程图标（E5）：程序段 icon 非空时写根目录 图标.ico ----
    if (!program_model.icon.empty()) {
        TextFile file;
        file.path = "图标.ico";
        file.bytes = program_model.icon;
        project.files.push_back(std::move(file));
    }

    // ---- 严格模式：工程.tagmap.json（TAG 身份 L0） ----
    if (options.strict) {
        TextFile file;
        file.path = "工程.tagmap.json";
        file.bytes =
            with_bom(to_crlf(common::json::serialize(
                render_tagmap(program, program_model), 4)));
        project.files.push_back(std::move(file));
    }
}

}  // namespace

std::size_t TextProject::total_bytes() const noexcept {
    std::size_t total = 0;
    for (const TextFile& file : files) total += file.bytes.size();
    return total;
}

common::Result<TextProject> emit_txt(
    const ast::Program& program, const model::ProgramSegment& program_model,
    const model::ResourceSegment& resource_model,
    const EmitTxtOptions& options) {
    const bool stage_trace = common::stage_trace_enabled();
    auto trace_clock = common::StageClock::now();
    const auto trace_mark = [&](const char* name) {
        if (!stage_trace) return;
        const auto now = common::StageClock::now();
        std::fprintf(stderr, "emit.%s=%.3fms\n", name,
                     common::stage_ms(trace_clock, now));
        trace_clock = now;
    };
    TextProject project;
    LibMetadataSet libmeta;
    {
        auto lib_clock = common::StageClock::now();
        (void)libmeta.load("krnln", options.project_dir);
        if (stage_trace) {
            const auto now = common::StageClock::now();
            std::fprintf(stderr, "emit.libmeta name=krnln ms=%.3f\n",
                         common::stage_ms(lib_clock, now));
            lib_clock = now;
        }
        for (const model::SupportLib& library : program_model.support_libs) {
            if (library.short_name.empty()) continue;
            (void)libmeta.load(library.short_name, options.project_dir);
            if (stage_trace) {
                const auto now = common::StageClock::now();
                std::fprintf(stderr, "emit.libmeta name=%s ms=%.3f\n",
                             library.short_name.c_str(),
                             common::stage_ms(lib_clock, now));
                lib_clock = now;
            }
        }
    }
    if (!libmeta.warning.empty()) project.warning = libmeta.warning;
    trace_mark("libmeta");

    Renderer renderer(program, program_model, options, libmeta);
    trace_mark("renderer_ctor");

    append_config_file(project, program, program_model, options);
    trace_mark("config");

    std::vector<ResourceEntry> resources;
    std::unordered_map<std::string, std::size_t> resource_index;
    append_constants_file(project, program, options, resources,
                          resource_index, renderer);
    trace_mark("constants");
    append_resource_files(project, resources);
    trace_mark("resources");
    append_declaration_files(project, program, program_model, options,
                             renderer);
    trace_mark("declarations");
    append_code_files(project, program, program_model, options, renderer);
    trace_mark("code");
    append_window_extra_files(project, program, program_model, options,
                              renderer);
    trace_mark("window_extra");
    return project;
}

}  // namespace ecxx::text
