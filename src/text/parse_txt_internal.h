// ecxx — parse_txt 内部解析器声明（批 53 结构拆分）。
//
// 本头文件只供 src/text/parse_txt*.cpp 使用，不属于公开接口。
// 从原 parse_txt.cpp 的匿名 namespace 原样上提；名字/顺序/语义不变。
#pragma once

#include "ast/ast.h"
#include "common/encoding.h"
#include "common/file_io.h"
#include "common/json.h"
#include "common/result.h"
#include "common/string_hash.h"
#include "common/text_util.h"
#include "container/container.h"
#include "libmeta/view.h"
#include "model/program_segment.h"
#include "model/resource_segment.h"
#include "text/form_json.h"
#include "text/parse_txt.h"
#include "text/project_meta.h"
#include "text/stmt_preorder.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ecxx::text {

using ast::Assembly;
using ast::AstBuilder;
using ast::ConstDecl;
using ast::DllDecl;
using ast::Expr;
using ast::ExprId;
using ast::ExprKind;
using ast::IndexKind;
using ast::LitKind;
using ast::MemberStyle;
using ast::Method;
using ast::Range;
using ast::Ref;
using ast::RefId;
using ast::RefKind;
using ast::Stmt;
using ast::StmtId;
using ast::StmtKind;
using ast::StringId;
using ast::TypeDecl;
using ast::VarDecl;
using ecxx::libmeta::LibMetadata;
using ecxx::libmeta::LibMetadataSet;


constexpr std::uint32_t kNone = 0xFFFFFFFFu;
constexpr std::uint16_t kLibUser = 0xFFFEu;
constexpr std::uint16_t kLibDll = 0xFFFDu;
constexpr std::uint16_t kLibEmpty = 0xFFFFu;

// W13c：文本解析阶段的稳定诊断码。t2e/e2t 容错时这些仍只是 warning；
// 编译严格性由 bind（PARSE_DISGUISED_CODE 等）另行升级为 error。
constexpr std::string_view kParseBlockInvalid = "PARSE_BLOCK_INVALID";
constexpr std::string_view kParseLoopTailMissing = "PARSE_LOOP_TAIL_MISSING";
constexpr std::string_view kParseDisguisedCode = "PARSE_DISGUISED_CODE";


// ---------- 基础 helper ----------

inline bool ascii_space(char ch) { return common::is_ascii_space(ch); }

inline std::string_view trim_left(std::string_view text) {
    std::size_t begin = 0;
    while (begin < text.size() && ascii_space(text[begin])) ++begin;
    return text.substr(begin);
}

inline std::string_view trim(std::string_view text) {
    text = trim_left(text);
    std::size_t end = text.size();
    while (end > 0 && ascii_space(text[end - 1])) --end;
    return text.substr(0, end);
}

inline std::string trim_copy(std::string_view text) {
    return std::string(trim(text));
}

inline std::size_t utf8_char_length(unsigned char lead) {
    if (lead < 0x80) return 1;
    if ((lead & 0xE0) == 0xC0) return 2;
    if ((lead & 0xF0) == 0xE0) return 3;
    if ((lead & 0xF8) == 0xF0) return 4;
    return 1;
}

inline bool ends_with(std::string_view text, std::string_view suffix) {
    return text.size() >= suffix.size() &&
           text.substr(text.size() - suffix.size()) == suffix;
}

bool config_flag(const common::json::Value* value);
bool is_block_tail_name(std::string_view name);
bool wide_space_at(std::string_view text, std::size_t pos, std::size_t& width);
std::string path_from_utf8_bytes(const std::filesystem::path& path);
std::filesystem::path path_from_utf8(std::string_view utf8);
common::Result<std::string> read_text_file(const std::filesystem::path& path);
std::vector<std::string> split_lines(const std::string& text);

struct FileEntry {
    std::filesystem::path path;
    std::string relative;  // `/` 分隔
};

common::Status collect_entries(
    const std::filesystem::path& directory, const std::string& prefix,
    bool recursive, const std::function<bool(std::string_view)>& keep,
    std::vector<FileEntry>& out);
bool is_class_source_file(std::string_view relative);

struct SourceFile {
    std::string relative;
    std::vector<std::string> lines;
    std::vector<std::uint32_t> line_offsets;  // 每行起始字节（LF 规范化后）
    StringId file_id = 0;                     // 驻留的文件路径
    // 混写文件切分后的合成文件：本片段的第 0 行对应原文件第 line_base 行
    // （0 基）。line_offsets 仍复制原文件偏移，因此诊断/位置保持原文。
    std::uint32_t line_base = 0;
    // 片段是否延伸到原始文件末尾（非切片恒为 true）。切片后面还有原文行
    // 时，片段末尾的空行后仍有边界行（分隔空行语义同 end < lines.size()）。
    bool source_tail = true;
};

// 混写文件（一个 .e.txt 里同时出现声明与代码）切分后的一段连续行。

SourceFile slice_source_file(const SourceFile& file, std::size_t begin,
                             std::size_t end);
std::uint32_t utf8_column_count(std::string_view text);
bool quote_open_at(std::string_view text, std::size_t pos);
bool quote_close_at(std::string_view text, std::size_t pos);
std::string strip_outer_quotes(std::string_view text);
std::vector<std::string> split_fields(std::string_view text);
std::string field_join(const std::vector<std::string>& fields,
                       std::size_t from);
bool is_all_digits(std::string_view text);
bool is_quoted_dims(std::string_view field);
std::size_t find_statement_comment(std::string_view line);
std::size_t find_decl_comment(std::string_view line);
std::string take_comment_text(std::string_view line,
                              std::size_t comment_pos);
std::string_view strip_decl_comment(std::string_view line);

struct Directive {
    std::string name;
    std::string_view rest;
};


bool split_directive(std::string_view trimmed, Directive& directive);
std::string_view extract_parens(std::string_view rest);
std::string read_leading_name(std::string_view text);

enum class TokenKind {
    End,
    Identifier,
    Number,
    Text,
    Operator,
    LParen,
    RParen,
    LBracket,
    RBracket,
    LBrace,
    RBrace,
    Comma,
    Dot,
    Hash,
    Amp,
};

struct Token {
    TokenKind kind = TokenKind::End;
    std::string text;
    std::uint32_t op = 0;
    std::size_t begin = 0;
    std::size_t end = 0;
};

struct OperatorEntry {
    std::string_view text;
    std::uint32_t op;
};

// 全角运算符合法写法（R8 §3.4）。
constexpr OperatorEntry kOperators[] = {
    {"＝", 38}, {"≠", 39}, {"＜", 40}, {"＞", 41}, {"≤", 42}, {"≥", 43},
    {"≈", 44}, {"＋", 19}, {"－", 20}, {"×", 15}, {"÷", 16}, {"＼", 17},
    {"％", 18},
};

bool match_operator(std::string_view text, std::size_t pos, std::uint32_t& op,
                    std::size_t& length);
bool ascii_identifier_delimiter(char ch);
std::vector<Token> tokenize(std::string_view source);
std::int64_t days_from_civil(int y, unsigned m, unsigned d);
bool read_date_part(std::string_view inner, std::size_t& pos,
                    std::string_view unit, int& value);
bool parse_date_literal(std::string_view inner, double& out);
std::uint64_t double_bits(double value);

struct ParseContext {
    std::string file;
    std::uint32_t line = 0;
    std::uint32_t method = 0;    // program.methods 下标 + 1；0=非方法
    std::uint32_t assembly = 0;  // program.assemblies 下标 + 1；0=非程序集
    std::uint32_t column = 0;    // 1 基（W9d）
    std::uint32_t byte_offset = 0;
    StringId file_id = 0;
};

inline ast::SourceLoc loc_of_context(const ParseContext& ctx) {
    ast::SourceLoc loc;
    loc.file_id = ctx.file_id;
    loc.line = ctx.line;
    loc.column = ctx.column;
    loc.byte_offset = ctx.byte_offset;
    return loc;
}

std::string loc_label(const ParseContext& ctx);
std::string join_stops(const std::vector<std::string>& stops);

enum class PendingKind {
    Variable,
    Call,
    MemberCall,
    Constant,
    // `#类型.元素`：先按普通常量解析；失败后按支持库元素型类型枚举
    // （0x23）解析（s4x2 `#表格常量.文本型`）。
    TypeEnum,
    SubPtr,
    Base,
};

struct PendingRef {
    RefId ref = 0;
    std::string name;
    std::string file;
    std::uint32_t line = 0;
    std::uint32_t method = 0;
    std::uint32_t assembly = 0;
    PendingKind kind = PendingKind::Variable;
    bool cancelled = false;  // 平坦调用：被调名先当变量解析，后提升为调用
    std::uint32_t column = 0;
    std::uint32_t byte_offset = 0;
    // MemberCall 的接收者表达式 / TypeEnum 对应的 RefExpr 节点。
    ExprId receiver = 0;
    ExprId expr = 0;
};

class ProjectParser;

bool parse_explicit_bracket_tag(std::string_view inner, bool& is_member,
                                bool& is_dll, std::uint32_t& tag);

class ExprParser {
public:
    ExprParser(ProjectParser& owner, std::string_view source,
               std::size_t base_offset = 0);

    bool parse_expression(ExprId& out);
    bool parse_expression_list(std::vector<ExprId>& out);

private:
    ExprId parse_expr(int minimum_precedence);
    ExprId parse_unary();
    ExprId parse_primary();
    ExprId parse_postfix(ExprId base);
    bool parse_call_arguments(std::vector<ExprId>& args);
    bool accept(TokenKind kind);
    bool expect(TokenKind kind);
    const Token& peek() const { return tokens_[position_]; }
    const Token& previous() const { return tokens_[position_ - 1]; }
    void advance() {
        if (position_ + 1 < tokens_.size()) ++position_;
    }

    void pin(std::size_t token_begin);

    ProjectParser& owner_;
    std::string_view source_;
    std::vector<Token> tokens_;
    std::size_t base_offset_ = 0;  // source_ 在当前行内的字节偏移
    std::size_t position_ = 0;
    // W8：递归下降深度。超限时置 failed_ 并返回 0，由行解析器生成
    // RawStmt + 带文件/行号的诊断；防止深层括号/一元链把栈打爆。
    int depth_ = 0;
    bool failed_ = false;
};

class ProjectParser {
public:
    ProjectParser(std::string project_dir, ParseTxtOptions options)
        : project_dir_(std::move(project_dir)),
          options_(std::move(options)),
          builder_(result_.program.arena) {}

    common::Result<ParseTxtProject> run();

    // B101：把一行 UTF-8 文本当源码语句解析进本解析器私有的临时
    // Program（节点由调用方 transplant 到目标 arena）。成功返回 true；
    // 解析结果是 RawStmt/TextCode（语法失败）时返回 false。
    bool parse_text_line(std::string_view line, ast::StmtId& out);

    // ExprParser 使用的工厂与上下文。
    StringId intern(std::string_view text) { return builder_.intern(text); }
    AstBuilder& builder() { return builder_; }
    const ast::Program& result_program() const { return result_.program; }
    const ParseContext& context() const { return context_; }

    // 源位置（W9d）：offset_in_line 为当前行内字节偏移。
    ast::SourceLoc loc_at(std::size_t offset_in_line) const;
    void set_node_loc(std::size_t offset_in_line) {
        node_loc_ = loc_at(offset_in_line);
    }
    ast::SourceLoc node_loc() const { return node_loc_; }
    ast::SourceLoc context_loc() const;

    RefId make_var_ref(std::string_view name);
    void cancel_pending(RefId ref);
    void warn(std::string name, const ParseContext& ctx, std::string message,
              bool unresolved, ast::RefId ref = 0,
              bool type_resolution = false);
    RefId make_call_ref(std::string_view name, bool member_call,
                        ExprId receiver = 0);
    // `#类型.元素` 候选：resolved 失败时由 resolve_pending 改写成 0x23
    // TypeEnum 字面量（expr 指向引用该 ref 的 RefExpr 节点）。
    void mark_type_enum_candidate(RefId ref, ExprId expr);
    RefId make_constant_ref(std::string_view name);
    RefId make_subptr_ref(std::string_view name);
    RefId make_member_ref(std::string_view name);
    // 类型枚举常量：`#类型<code>:<raw_element>`（e2t 新格式）与旧格式
    // `#类型<type_index>:<hi>`。code = (库序号+1)<<16 | (类型序号+1)。
    ExprId make_type_enum_literal(std::uint32_t code,
                                  std::uint32_t raw_element);
    // e2t 显式 TAG 引用：`[TAG:XXXXXXXX]` / `[成员:XXXXXXXX]`。
    // Tag 直接写入 Ref 并置 bound=1，交由调用方（t2e 的窗口 TAG 重排 /
    // 模块 0x0C 区间）保持原值，不再按名字解析。
    RefId make_explicit_tag_ref(std::uint32_t tag);
    RefId make_explicit_member_ref(std::uint32_t tag);
    RefId make_explicit_subptr_ref(std::uint32_t tag);
    // `reject_explicit_tags` 打开时记录一条显式 TAG 引用诊断（文件/行号）。
    void record_explicit_tag(std::string_view form, std::uint32_t tag);
    ExprId make_ref_expr(RefId ref);
    ExprId make_binary(std::uint32_t op, ExprId left, ExprId right);
    ExprId make_unary(std::uint32_t op, ExprId operand);
    ExprId make_call_expr(RefId ref, ExprId receiver,
                          const std::vector<ExprId>& args, bool dot);
    // `a.b(…).c(…)`：ECL 把内层接收者调用编码为
    // `38 FEFF0005 3A 21 <b> … 37`（隐式 self 链基），不是裸嵌套 21。
    // 返回（可能的）改写后的调用表达式 Id。
    ExprId rewrite_call_receiver_as_chain(ExprId call_expr);
    ExprId make_member_expr(ExprId base, RefId member);
    ExprId make_index_expr(ExprId base, ExprId index);
    ExprId make_array_expr(const std::vector<ExprId>& elements);
    ExprId make_literal_int(std::int64_t value);
    ExprId make_literal_double(double value);
    ExprId make_literal_bool(bool value);
    ExprId make_literal_text(std::string_view text);
    ExprId make_literal_date(double value);
    ExprId make_literal_empty();
    ExprId make_raw_expr(std::string_view text);

private:
    struct MethodState {
        std::uint32_t method_index = 0;
        std::vector<VarDecl> params;
        std::vector<VarDecl> locals;
        // 声明区（`.子程序` 之后、最后一条 `.参数/.局部变量` 之前）出现的
        // 注释行号。这些行通常落在最终 body_begin 之前，若直接跳过就会
        // 永久丢失（todesk `解密` 的 2 条声明区注释）。parse_method_body
        // 把其中 < begin 的行作为方法体前导 Comment 语句补回。
        std::vector<std::size_t> leading_comments;
    };

    // R10-5：一个模块根的文本声明（与 `配置.模块` 项一一对应）。
    struct ModuleText {
        std::string relative_root;
        std::filesystem::path directory;
        std::string config_path;
        std::string source_literal;
        std::string record_name;
        bool continue_public = false;
        bool has_desc = false;
        bool text_declared = false;
        bool ec_fallback = false;
        bool matched = false;
        SourceFile globals_file;
        SourceFile consts_file;
        SourceFile types_file;
        SourceFile dlls_file;
        std::vector<SourceFile> code_files;
        std::vector<FileEntry> resource_entries;
        std::uint32_t const_declarations = 0;
        // 零常量模块从 `资源/` 合成的常量（flags=4），按模块插到分区前部。
        std::vector<ConstDecl> resource_consts;
    };

    // run 分步
    common::Status load_config();
    common::Status load_root_files();
    common::Status load_code_files();
    common::Status load_windows_and_resources();
    // 资源进入规则（2026-12-10）：无清单时把 `资源/` 下文件自动合成为常量；
    // 有清单时只合成登记条目。须在 record_new_module_nodes(0) 之前调用。
    void finalize_project_resources();
    // 有清单时未登记文件汇总 warning；无清单时已自动合成，不再报孤立。
    void report_resource_orphans();
    // R10-5：发现/装载 `模块/**` 的声明文本（只在 module_declarations 打开时）。
    common::Status load_module_declarations();
    void parse_module_declarations();
    void finalize_module_constants();
    void record_new_module_nodes(std::size_t module_one_based);
    void parse_window_forms();
    void prescan_types();
    // R12：模块预载前的 program 表边界；预载后只把新增公开符号按名登记
    // 进名称表（项目声明先入表，模块只补缺）。
    struct ImportedBoundaries {
        std::size_t methods = 0;
        std::size_t types = 0;
        std::size_t consts = 0;
        std::size_t dlls = 0;
        std::size_t assemblies = 0;
        std::uint32_t globals_begin = 0;
        std::uint32_t globals_count = 0;
    };
    void seed_imported_names(const ImportedBoundaries& before);
    void parse_declaration_files();
    void parse_code_files();
    void apply_assembly_file_fidelity();
    void resolve_pending();
    // 批 53：resolve_pending 按类别拆分的成员函数。顺序/匹配规则与拆分前
    // 逐条一致；共享状态仍经由 ProjectParser 成员传递。
    void build_library_command_catalog();
    void collect_window_implicit_receivers(
        std::unordered_set<std::uint32_t>& window_assemblies_1based,
        std::unordered_set<std::string>& window_property_names);
    std::optional<std::pair<std::uint16_t, std::uint32_t>> receiver_library(
        ExprId id, std::uint32_t assembly_1based,
        const std::unordered_map<std::uint32_t, std::uint32_t>&
            var_type_by_tag);
    void resolve_pending_ref(
        const PendingRef& pending,
        const std::unordered_map<std::uint32_t, std::uint32_t>&
            var_type_by_tag,
        const std::unordered_set<std::uint32_t>& window_assemblies_1based,
        const std::unordered_set<std::string>& window_property_names);
    void resolve_variable_pending(const PendingRef& pending, Ref* ref,
                                  bool& resolved);
    void resolve_call_pending(
        const PendingRef& pending, Ref* ref, bool& resolved,
        const std::unordered_map<std::uint32_t, std::uint32_t>&
            var_type_by_tag);
    void resolve_type_enum_pending(const PendingRef& pending, Ref* ref,
                                   bool& resolved);
    void resolve_constant_pending(const PendingRef& pending, Ref* ref,
                                  bool& resolved);
    void resolve_subptr_pending(const PendingRef& pending, Ref* ref,
                                bool& resolved);
    void resolve_base_pending(const PendingRef& pending, Ref* ref,
                              bool& resolved);
    void warn_unresolved_pending(const PendingRef& pending);
    void resolve_base_pending_list();
    void finish_program();
    // W11：按上下文（赋值目标/返回类型/形参类型/命令形参类型）给 `{...}`
    // 字面量数组打 ArrayHint（ByteSet/Array），减少 codegen 的目标类型兜底。
    void apply_array_hints();
    // 严格模式（`_e2t模式:"0xE"`）：按 `工程.tagmap.json` 回填声明 TAG。
    void apply_tagmap();
    // CLASS-MODEL 2b：文本工程以“方法出现顺序”承载类方法声明序。解析完
    // （TAG 最终确定）后把每个程序集区间的方法 TAG 按文本顺序写入
    // `Assembly.method_decl_tags`；已由 parse_e/模块导入填充的程序集不覆盖。
    void record_text_method_decl_order();
    // 严格模式：按 tagmap 方法条目的 `块头` 回填语句 12B 头（If/IfTrue/
    // Judge/Loop）、Judge 分支零域与 Loop 尾；序号/类型失配直接报错。
    void apply_block_headers(ast::Method& method,
                             const common::json::Value& entry);
    // R14-6：把 tagmap 方法条目的 `引用` 存入侧表（不改 AST），供 bind
    // 在按名解析产生歧义时按源 `.e` 的真实引用 TAG 裁决。
    void apply_method_ref_tags(ast::Method& method,
                               const common::json::Value& entry);
    // 非成员点式调用：文本 `X.命令(...)` 在 parse_txt 里先折叠成接收者
    // 形态（expr_a=receiver、kids[0]=receiver）；绑定目标不是成员命令
    // （DLL / 非成员库命令 / 非类用户子程序）时还原为普通首实参形态，
    // 使 e2t→t2e 与 ECL `.e` 字节一致（`36 + 1D`，而非省略 36 + 裸 38）。
    void demote_non_member_dot_calls();
    // T12：按声明参数个数补空实参（16）；显式空实参保持不变。
    void pad_declared_arguments();

    // 文件级
    void parse_global_file(const SourceFile& file);
    void parse_const_file(const SourceFile& file);
    void parse_type_file(const SourceFile& file);
    void parse_dll_file(const SourceFile& file);
    void parse_code_file(const SourceFile& file);
    // 混写文件：按顶层指令/上下文切段，再按段复用上面的 parse_*_file。
    void parse_mixed_file(const SourceFile& file);
    // 代码文件是否需要走混写切分（含声明，或只有 .子程序 没有 .程序集）。
    bool needs_mixed_parse(const SourceFile& file) const;
    // 混写文件只有 .子程序 没有 .程序集：归入默认程序集（已有同名则合并）。
    void ensure_default_assembly(std::string_view name,
                                 const ParseContext& ctx);

    // 声明
    VarDecl make_var_decl(std::string_view name, std::uint32_t type,
                          std::uint32_t flags, std::uint8_t dims,
                          const std::vector<std::uint32_t>& dim_lengths,
                          std::string_view remark, bool count);
    void push_var(VarDecl decl);
    std::uint32_t type_code_for(std::string_view name, const ParseContext& ctx);
    // 已声明支持库的类型名 → 类型码（按规范化库顺序 + 按需 libmeta 表）。
    std::uint32_t library_type_code(std::string_view name);
    std::uint32_t parse_flags(std::string_view field, int kind);
    std::uint8_t parse_dims(std::string_view field,
                            std::vector<std::uint32_t>& lengths);
    void add_global_variable(std::string_view rest, const ParseContext& ctx);
    void add_constant(std::string_view rest, const ParseContext& ctx,
                      std::uint32_t explicit_tag = 0);
    void add_type(const SourceFile& file, std::size_t& index,
                  std::string_view rest, const ParseContext& ctx);
    void add_dll(const SourceFile& file, std::size_t& index,
                 std::string_view rest, const ParseContext& ctx);
    void normalize_libraries();

    // 方法体
    void parse_method_body(MethodState& state, const SourceFile& file,
                           std::size_t begin, std::size_t end);
    std::vector<StmtId> parse_block(const SourceFile& file, std::size_t& index,
                                    std::size_t end,
                                    const std::vector<std::string>& stops);
    StmtId parse_if(const SourceFile& file, std::size_t& index, std::size_t end,
                    bool if_true);
    StmtId parse_judge(const SourceFile& file, std::size_t& index,
                       std::size_t end);
    StmtId parse_loop(const SourceFile& file, std::size_t& index,
                      std::size_t end, std::string_view head_name);
    StmtId parse_statement(const SourceFile& file, std::size_t line_index);
    StmtId add_raw_stmt(std::string_view line, const ParseContext& ctx,
                        std::string message);
    StmtId add_empty_stmt(ast::SourceLoc loc);
    StmtId add_comment_stmt(std::string_view text, ast::SourceLoc loc);
    bool is_block_stop(std::string_view trimmed,
                       const std::vector<std::string>& stops) const;

    // 文本
    bool parse_expression_text(std::string_view text, ExprId& out);
    bool parse_list_text(std::string_view text, std::vector<ExprId>& out);

    // 上下文/警告
    ParseContext context_at(const SourceFile& file, std::size_t line_index) const;
    // 设置当前行上下文（位置 + 方法/程序集）并记录行首信息。
    void begin_line(const SourceFile& file, std::size_t line_index);

    // 文件读取
    common::Result<SourceFile> read_source_file(const FileEntry& entry);

    std::string project_dir_;
    ParseTxtOptions options_;
    ParseTxtProject result_;
    AstBuilder builder_;

    SourceFile globals_file_;
    SourceFile consts_file_;
    SourceFile types_file_;
    SourceFile dlls_file_;
    // 工程根目录额外发现的 *.e.txt（排除 4 个标准声明文件），允许混写。
    std::vector<SourceFile> mixed_root_files_;
    std::vector<SourceFile> code_files_;
    std::vector<FileEntry> window_entries_;
    std::vector<FileEntry> resource_entries_;
    // 已被 `.常量` 引用的 `资源/` 文件（相对路径，`/` 分隔）。
    std::unordered_set<std::string> used_resource_files_;
    // 清单/文件缺失等资源硬错误；run() 末尾统一返回 rc=3。
    std::vector<std::string> resource_errors_;
    bool resource_orphan_reported_ = false;
    // 窗口图片引用硬错误（非法 id/缺文件/歧义）；parse_window_forms 后
    // run() 统一返回 rc=3（t2e/check/exe 一致）。
    std::vector<std::string> image_errors_;

    std::vector<PendingRef> pending_;
    std::unordered_map<RefId, std::size_t> pending_by_ref_;
    std::unordered_map<std::string, std::uint32_t> type_ids_;
    // `*.class.e.txt` 的类程序集：类名 → 0x49 空间 TAG（类名可作类型码）。
    std::unordered_map<std::string, std::uint32_t> class_type_ids_;
    std::vector<std::uint32_t> class_assembly_tags_;
    std::unordered_map<std::string, std::uint32_t> method_name_ids_;
    std::unordered_map<std::string, std::uint32_t> dll_name_ids_;
    std::unordered_map<std::string, std::uint32_t> const_name_ids_;
    std::unordered_map<std::string, std::uint32_t, common::TransparentStringHash,
                       common::TransparentStringEqual>
        member_ids_;
    std::unordered_map<std::string, std::uint32_t> assembly_name_ids_;
    std::unordered_map<std::string, std::uint32_t> global_ids_;
    std::unordered_set<std::string> window_names_;
    std::vector<std::unordered_map<std::string, std::uint32_t>> assembly_scopes_;
    std::vector<std::unordered_map<std::string, std::uint32_t>> method_scopes_;
    std::vector<VarDecl> pending_globals_;
    std::vector<std::uint16_t> pending_global_modules_;

    // R10-5 模块声明：0=工程自身，k+1=module_texts_[k]。
    std::vector<ModuleText> module_texts_;
    std::vector<std::unordered_map<std::string, std::uint32_t>> module_type_ids_;
    std::uint32_t current_module_ = 0;

    // 库/命令解析
    std::vector<std::string> library_names_;
    std::unordered_map<std::string, std::pair<std::uint16_t, std::uint32_t>>
        command_lookup_;
    // 同名成员命令（如 krnln 的 `创建` 同时有数据库命令 339 与对象成员
    // 命令 583）：`对象.创建(...)` 必须选 is_member 的那条，按名映射的
    // command_lookup_ 首项是数据库命令，会产生语义不同的 TAG。
    std::unordered_map<std::string, std::pair<std::uint16_t, std::uint32_t>>
        member_command_lookup_;
    // 每库命令名 → 命令序号（按 library_names_ 下标），用于按接收者类型
    // 精确解析成员命令（`记录集变量.关闭()` 选 eDB#16，而不是 krnln#540）。
    std::vector<std::unordered_map<std::string, std::uint32_t>>
        library_commands_;
    std::vector<std::unordered_map<std::string, std::uint32_t>>
        library_member_commands_;
    // `#类型.元素` → (库下标, 类型下标, 0x23 raw_element=元素下标+1)。
    struct TypeEnumLookup {
        std::uint16_t library = 0;
        std::uint32_t type_index = 0;
        std::uint32_t raw_element = 0;
    };
    std::unordered_map<std::string, TypeEnumLookup> library_element_lookup_;
    std::unordered_set<std::string> lib_constant_names_;
    // 支持库类型名 → 类型码（1 基库序 <<16 | 1 基类型序）。
    std::unordered_map<std::string, std::uint32_t, common::TransparentStringHash,
                       common::TransparentStringEqual>
        library_type_ids_;
    std::unordered_set<std::size_t> library_types_loaded_;
    bool libmeta_ok_ = false;
    // resolve_pending 加载的元数据保留到 apply_array_hints（命令形参类型）。
    LibMetadataSet libmeta_set_;

    // 程序集/方法与待解析继承
    struct BasePending {
        std::uint32_t assembly_index = 0;
        std::string name;
        std::string file;
        std::uint32_t line = 0;
    };
    std::vector<BasePending> base_pending_;

    std::uint32_t next_type_tag_ = 1;
    std::uint32_t next_class_ordinal_ = 0x010001u;
    std::uint32_t next_var_tag_ = 1;
    std::uint32_t next_method_tag_ = 1;
    std::uint32_t next_dll_tag_ = 1;
    std::uint32_t next_const_tag_ = 1;
    std::uint32_t declared_vars_ = 0;
    std::uint32_t raw_lines_ = 0;
    std::uint32_t unresolved_ = 0;
    std::uint32_t current_assembly_ = kNone;  // 0 基；kNone=无
    std::uint32_t active_method_ = 0;          // 0 基；仅方法体解析期间有效
    // W8：块（如果/判断/循环）递归下降深度，防止深层嵌套把栈打爆。
    int block_depth_ = 0;
    ParseContext context_;

    // 严格回环：`_e2t模式:"0xE"` 与 `保真.程序集顺序`。
    bool strict_ = false;
    // `保真.程序集文件`：严格 e2t 写出的代码文件相对路径（程序表顺序）。
    std::vector<std::string> assembly_file_order_;
    std::vector<std::string> assembly_order_;

    // 当前行位置（W9d）。
    std::string_view current_line_;
    std::uint32_t current_line_number_ = 0;
    std::uint32_t current_line_start_ = 0;
    StringId current_file_id_ = 0;
    ast::SourceLoc node_loc_;
};

}  // namespace ecxx::text
