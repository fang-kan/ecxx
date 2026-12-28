// ecxx — emit_txt 内部声明（批 53 结构拆分）。
//
// 只供 src/text/emit_txt*.cpp 使用：共享的十六进制/数值文本 helper、
// Renderer 类定义与严格 tagmap 渲染入口。原实现均来自 emit_txt.cpp
// 匿名 namespace，语义/顺序未变。
#pragma once

#include "ast/ast.h"
#include "common/json.h"
#include "common/stage_trace.h"
#include "libmeta/view.h"
#include "model/program_segment.h"
#include "model/resource_segment.h"
#include "text/emit_txt.h"
#include "text/stmt_preorder.h"

#include <cstdint>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ecxx::text {

using ast::ExprId;
using ast::MemberStyle;
using ast::Range;
using ast::Ref;
using ast::Stmt;
using ast::StmtId;
using ast::StringId;
using common::json::Value;
using ecxx::libmeta::LibMetadata;
using ecxx::libmeta::LibMetadataSet;

constexpr std::uint32_t kPlaceholderTag = 0x0500FFFEu;
constexpr std::uint16_t kLibUser = 0xFFFEu;
constexpr std::uint16_t kLibEmpty = 0xFFFFu;
constexpr std::uint16_t kLibDll = 0xFFFDu;

std::string hex8_upper(std::uint32_t value);
std::string hex_bytes_upper(std::span<const std::uint8_t> bytes);
std::string tag_hex(std::uint32_t tag);
// 非严格 e2t 的“无名”判定：空串、全 ASCII 空白，或含 U+FFFD（EF BF BD）。
// 严格 e2t 不使用（仍输出 `__E2TMP_<TAG>` 供 tagmap 回环）。
bool is_missing_name(std::string_view name);
// 非严格 e2t 序号名类别（决定写回哪张名称表）。
enum class SyntheticKind {
    kVariable,
    kMethod,
    kType,
    kDll,
    kConstant,
    kAssembly,
};
std::string unsigned_text(std::uint32_t value);
// E2T_实数文本：安全范围内整数值用整数串，否则 %.17g。
std::string real_text(double value);
// OLE 日期 → [Y年M月D日H时M分S秒]。
std::string date_text(double value);

// e2t 方法输出顺序：`Assembly.method_decl_tags`（.e/.ec 程序集方法表声明序）
// 按 TAG 查 `assembly.methods` 区间；未列方法按区间物理序补末尾。文本工程
// 直接以该顺序承载类 vtable 声明序（t2e / txt 直编按文本出现序恢复）。
// 返回 Program.methods 下标。
std::vector<std::uint32_t> ordered_assembly_method_indices(
    const ast::Program& program, const ast::Assembly& assembly);

// 严格 e2t：`工程.tagmap.json`（docs/reference/t2e-strict-roundtrip-plan.md
// §4.2 B）。数组顺序 = 程序表顺序；t2e 按“名字 + 出现序号”回填。
common::json::Value render_tagmap(const ast::Program& program,
                                  const model::ProgramSegment& program_model);

struct Rendered {
    std::string text;
    int precedence = 0;
};

class Renderer {
public:
    Renderer(const ast::Program& program,
             const model::ProgramSegment& program_model,
             const EmitTxtOptions& options, const LibMetadataSet& libmeta)
        : program_(program),
          program_model_(program_model),
          options_(options),
          libmeta_(libmeta) {
        const bool trace = common::stage_trace_enabled();
        auto trace_clock = common::StageClock::now();
        const auto trace_mark = [&](const char* name) {
            if (!trace) return;
            const auto now = common::StageClock::now();
            std::fprintf(stderr, "emit.renderer.%s=%.3fms\n", name,
                         common::stage_ms(trace_clock, now));
            trace_clock = now;
        };
        build_name_tables();
        trace_mark("name_tables");
        if (!options_.strict) {
            build_synthetic_names();
            trace_mark("synthetic_names");
            apply_synthetic_names();
            trace_mark("apply_synthetic");
        }
    }

    std::vector<std::string> render_assembly(const ast::Assembly& assembly);

    std::string variable_line_for_export(std::string_view keyword,
                                         const ast::VarDecl& decl,
                                         int kind) const {
        return variable_line(keyword, decl, kind);
    }
    std::string variable_line_model(std::string_view keyword,
                                    const model::Variable& variable,
                                    int kind) const {
        return variable_line_impl(
            keyword, variable.tag, variable.name, variable.type_code,
            variable.flags, variable.dims, variable.dim_lengths,
            variable.remark, kind);
    }
    std::string type_name_for_export(std::uint32_t code) const {
        return type_name(code);
    }
    std::string assembly_name_for_export(std::uint32_t tag) const {
        return assembly_name(tag);
    }
    // 非严格 e2t 序号名（无则空串）；声明文件渲染用。
    std::string synthetic_name_for_export(std::uint32_t tag) const {
        const std::string* name = synthetic_name(tag);
        return name == nullptr ? std::string() : *name;
    }
    bool name_missing(std::string_view name) const {
        return !options_.strict && is_missing_name(name);
    }
    // 事件号 → 支持库 EVENT_INFO2 事件名（form.json 非严格输出用）。
    std::string event_name_for_export(std::uint32_t type_code,
                                      std::uint32_t event_id) const;
    // 类型码 + libmeta 属性表下标 → 属性中文名（form.json `属性` 输出用）。
    std::string property_name_for_export(std::uint32_t type_code,
                                         std::uint32_t libmeta_index) const {
        return property_name(type_code, libmeta_index);
    }
    // 对象 TAG 在本工程内名字不唯一：form.json 必须保留显式 TAG 才能回绑。
    bool object_tag_ambiguous_for_export(std::uint32_t tag) const {
        return object_tag_ambiguous(tag);
    }

private:
    void build_name_tables();
    // 非严格 e2t：按（类别, 作用域）为无名声明分配序号名（子程序1/参数1/
    // 局部变量1/程序集变量1/全局变量1/数据结构1/成员1/常量1/DLL命令1/
    // 程序集1）。严格模式直接返回，`__E2TMP_<TAG>` 与 tagmap 机制不变。
    void build_synthetic_names();
    // 把 synthetic_names_ 写回各名称表，使引用渲染与声明渲染同名。
    void apply_synthetic_names();
    const std::string* synthetic_name(std::uint32_t tag) const;
    std::string var_name(std::uint32_t tag) const;
    // 0x26 菜单对象 TAG → 模型名；无名/重名返回空（重名会让 t2e 的
    // control_refs 按名字 first-wins 误绑，必须回退显式 TAG）。
    std::string menu_object_name(std::uint32_t tag) const;
    // 0x16/0x26 对象的模型名在本工程内出现多次：名字不能用于还原引用
    // （t2e 的 control_refs 是名字 first-wins），必须输出显式 TAG。
    bool object_tag_ambiguous(std::uint32_t tag) const;
    // Member 的接收者是否是可安全命名的菜单对象（0x26）：
    //   a) RefExpr(0x26) 且菜单模型名可还原；
    //   b) Member(0x26) 且基为具名窗口 RefExpr（0x52/0x06）。
    bool menu_property_receiver(ast::ExprId receiver) const;
    std::string member_name(std::uint32_t tag, std::uint32_t type_code,
                            ast::ExprId receiver) const;
    std::string method_name(std::uint32_t tag) const;
    std::string type_name(std::uint32_t code) const;
    // 类型码 → LIB_PROPERTY_INFO 属性名（类型码已去掉 0x20000000 数组位）。
    std::string property_name(std::uint32_t type_code,
                              std::uint32_t libmeta_index) const;
    std::string dll_name(std::uint32_t tag) const;
    // 常量引用文本：有名字用 `#名`；无名常量输出 `[TAG:XXXXXXXX]`
    // （t2e 的显式 TAG 语法），不再输出 `##TAG:` ASCII 文本。
    std::string constant_reference(std::uint32_t tag) const;
    std::string assembly_name(std::uint32_t tag) const;
    std::string symbol_name(std::uint32_t tag) const;
    std::string window_name(std::uint32_t tag) const;
    const LibMetadata* library_for(std::uint16_t lib) const;
    // 类型码 → LibMetadata 类型表条目；非库类型码/库或类型缺失返回 nullptr。
    const libmeta::DataTypeInfo* library_type_info(
        std::uint32_t type_code) const;
    // 窗口单元类型（krnln types[0]，回退 0x00010001）；缺失返回 nullptr。
    const libmeta::DataTypeInfo* window_type_info() const;
    // 窗口属性 TAG（= 属性表下标 + 1）→ 属性名；需 state bit6。
    std::string window_property_name(std::uint32_t tag) const;
    std::string lib_short_name(std::uint16_t lib) const;
    std::string command_name(std::uint16_t lib, std::uint32_t index,
                             const Ref* ref) const;
    // 0x23 类型枚举 → `类型名.元素名`（t2e 的 first-wins 反向查表）。
    // 元数据缺失/越界/名字已被更早库占用（映射到别的 tuple）时返回空。
    std::string type_enum_readable_name(std::uint16_t lib,
                                        std::uint32_t type_index,
                                        std::uint32_t raw_element) const;
    // 惰性构建 `类型名.元素名` → (lib, type_index, raw_element)，与
    // parse_txt_resolve / bind 的元素常量表同构（按支持库表顺序 first-wins）。
    void build_type_enum_names() const;

    std::string flags_text(std::uint32_t flags, int kind) const;
    std::string variable_line(std::string_view keyword,
                              const ast::VarDecl& decl, int kind) const;
    std::string variable_line_impl(std::string_view keyword, std::uint32_t tag,
                                   std::string_view name, std::uint32_t type,
                                   std::uint32_t flags, std::uint8_t dims,
                                   std::span<const std::uint32_t> dim_lengths,
                                   std::string_view remark, int kind) const;
    std::string method_header(const ast::Method& method) const;

    void render_stmt_list(std::span<const StmtId> ids, int depth,
                          bool block_body, std::vector<std::string>& lines);
    void render_stmt(StmtId id, int depth, std::vector<std::string>& lines,
                     bool& out_block_tail);
    void render_if(const Stmt& stmt, int depth,
                   std::vector<std::string>& lines, bool& out_block_tail);
    void render_judge(const Stmt& stmt, int depth,
                      std::vector<std::string>& lines, bool& out_block_tail);
    void render_loop(const Stmt& stmt, int depth,
                     std::vector<std::string>& lines, bool& out_block_tail);
    void render_raw_stmt(const Stmt& stmt, int depth,
                         std::vector<std::string>& lines);
    void render_text_code(const Stmt& stmt, int depth,
                          std::vector<std::string>& lines);
    void push_text_lines(std::string_view text, int depth,
                         std::vector<std::string>& lines);
    void push_comment_lines(std::string_view text, int depth,
                            std::vector<std::string>& lines);
    void render_comment(std::string_view text,
                        std::vector<std::string>& lines);

    Rendered render_expr(ExprId id, int parent_precedence = -1, int side = 1);
    std::string render_args(ast::Range ids, int parent_precedence);
    std::string render_call(std::uint16_t lib, std::uint32_t index,
                            const Ref* ref, ast::Range kids,
                            ast::MemberStyle style, bool allow_dot);
    std::string append_note(std::string line, StringId note) const;
    std::string note_text(StringId id) const;
    int operator_precedence(std::uint32_t op) const;
    std::string operator_symbol(std::uint32_t op) const;

    std::string indent(int depth) const {
        return std::string(static_cast<std::size_t>(depth + 1) * 4, ' ');
    }

    std::span<const StmtId> stmt_range(ast::Range range) const {
        if (range.count == 0) return {};
        return std::span<const StmtId>(
            program_.arena.stmt_children.data() + range.begin, range.count);
    }

    const ast::Program& program_;
    const model::ProgramSegment& program_model_;
    const EmitTxtOptions& options_;
    const LibMetadataSet& libmeta_;

    std::unordered_map<std::uint32_t, std::string> vars_;
    std::unordered_map<std::uint32_t, std::string> methods_;
    // `类型名.元素名` → 打包 tuple(lib, type_index, raw_element)；
    // 仅首次渲染 0x23 时构建（e2t 大工程一次性遍历元素表）。
    mutable bool type_enum_names_built_ = false;
    mutable std::unordered_map<std::string, std::uint64_t> type_enum_names_;
    // 用户方法/DLL 命令名集合：严格模式下若支持库命令名与之重名，
    // 裸名会被用户声明遮蔽，e2t 必须回退 `短名:序号` 保真。
    std::unordered_set<std::string> user_call_names_;
    std::unordered_map<std::uint32_t, std::string> types_;
    std::unordered_map<std::uint32_t, std::string> dlls_;
    std::unordered_map<std::uint32_t, std::string> constants_;
    std::unordered_map<std::uint32_t, std::string> assemblies_;
    struct SyntheticName {
        std::string name;
        SyntheticKind kind = SyntheticKind::kVariable;
    };
    // 非严格 e2t 的 TAG → 序号名（严格模式恒空）。
    std::unordered_map<std::uint32_t, SyntheticName> synthetic_names_;
    // 0x16 控件 / 0x26 菜单对象 TAG → 名字（来自 options_.windows）。
    std::unordered_map<std::uint32_t, std::string> object_names_;
    // 仅菜单（0x26）TAG → 模型名；属性名输出用。
    std::unordered_map<std::uint32_t, std::string> menu_names_;
    // 对象 TAG → 所属窗口作用域。t2e/check/exe 的 `窗口1.控件1` 按窗口
    // 解析（window_control_refs），同名判断只需在同一窗口内唯一；旧实现
    // 用全工程计数会把跨窗口同名过度判为歧义。
    std::unordered_map<std::uint32_t, std::uint32_t> object_scope_tags_;
    // （窗口作用域, 对象名）→ 出现次数。仅用于判断窗口内重名。
    std::unordered_map<std::string, std::uint32_t> object_scope_name_counts_;
    // 全工程对象名出现次数：仅在对象 TAG 没有窗口作用域时兜底。
    std::unordered_map<std::string, std::uint32_t> object_name_counts_;
};

}  // namespace ecxx::text
