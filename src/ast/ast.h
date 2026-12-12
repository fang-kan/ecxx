// ecxx — 统一 AST（.e / txt / obj 三态输出的唯一真值）
//
// 设计依据：docs/reference/ast-design.md（R6，2026-11-07）。
// 约定：
//   - 所有节点保存在 AstArena 的平铺数组里，节点间只用 32 位索引；
//     0 表示 null。
//   - 子节点列表用 Range{begin,count} 指向 arena 的平铺 children 数组，
//     不使用每节点 vector/裸指针。
//   - 语义字段进节点；字节布局/保真字段进 NodeExtra，二者都是 AST 的一部分，
//     emit_e 必须读取。
//   - 一棵树同时承载“文本未绑定行”（Ref.bound=false）与 TAG 绑定行
//     （Ref.bound=true），禁止两套语句树。
#pragma once

#include "common/result.h"
#include "common/string_hash.h"

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ecxx::ast {

using StmtId = std::uint32_t;    // 0 = null；下标 + 1
using ExprId = std::uint32_t;    // 0 = null；下标 + 1
using RefId = std::uint32_t;     // 0 = null；下标 + 1
using StringId = std::uint32_t;  // 0 = null；下标 + 1

inline constexpr std::uint32_t kNoOffset = 0xFFFFFFFFu;

// Stmt::u8a 的保留位（仅 Return 使用）：bind 为声明桩合成的默认 `返回`
// （module_import.cpp append_default_return）。用于区分“bind 合成的占位
// 返回值”与“用户显式书写的 `返回 ()`”。只存在于同一进程内的 AST：
// parse_e/emit_e/emit_txt 的 Return 通路不读写 u8a，字节/文本输出不变
//（Loop 的 u8a 只用低位表示尾分隔符）。
inline constexpr std::uint8_t kStmtSyntheticReturn = 0x80;

// 源位置（W9d）。file_id 指向 StringInterner；0=未知。
// line/column 为 1 基（0=未知）；byte_offset 为 txt 文件字节偏移，
// 或 .e 的段/方法内偏移。
struct SourceLoc {
    std::uint32_t file_id = 0;
    std::uint32_t line = 0;
    std::uint32_t column = 0;
    std::uint32_t byte_offset = 0;

    bool known() const noexcept {
        return file_id != 0 || line != 0 || column != 0 || byte_offset != 0;
    }
};

enum class RefKind : std::uint8_t {
    Variable,
    Method,
    Type,
    Constant,
    Window,
    Member,
    Module,
    Lib,
    Dll,
    Core,
    LibConst,
    TypeEnum,
    SubPtr,
};

const char* ref_kind_name(RefKind kind) noexcept;

// 赋值目标 / 接收者需要 LValue；其余按 RValue 处理。
enum class ValueCat : std::uint8_t { RValue, LValue };

// Ref.lib 指向消费者 Program::libraries；模块 `.ec` 私有的、消费者库表
// 未声明的支持库不能直接追加进 consumers 库表（会改变 .e/t2e 输出语义），
// 改由 Program::module_libraries 单独持有，Ref.module_lib 指向该表。
inline constexpr std::uint16_t kNoModuleLibrary = 0xFFFFu;

struct Ref {
    std::uint32_t tag = 0;  // TAG 或库命令序号；文本态为 0
    StringId name = 0;      // 始终保留，用于 txt/诊断
    std::uint16_t lib = 0;  // 0=核心库；1..n=libs[lib]（0 基）；0xFFFE/0xFFFD
    // 模块导入时消费者库表外的库：module_libraries 下标；0xFFFF=无。
    // 非 0xFFFF 时库名解析必须优先使用 module_libraries，ref.lib 仅保留
    // 原有哨兵值（通常是 0xFFFF）。
    std::uint16_t module_lib = kNoModuleLibrary;
    RefKind kind = RefKind::Variable;
    std::uint8_t bound = 0;  // false=文本行；true=TAG 绑定行
    // true = 该 TAG 不在声明表、名字来自 `.e` 0x500 符号名段（parse_e 回填）。
    // 仅用于 exe/check 合并 AST 的“按符号名回绑”预处理；不是序列化字段，
    // writer/emit_e/emit_txt 必须忽略。模块 `.ec` 克隆进消费者时清 0。
    std::uint8_t symbol_named = 0;
};

// 指向 arena 中任一平铺数组的区间；begin 为 0 基下标。
struct Range {
    std::uint32_t begin = 0;
    std::uint32_t count = 0;

    bool empty() const noexcept { return count == 0; }
    std::uint32_t end() const noexcept { return begin + count; }
};

// ---------- 节点种类 ----------

enum class StmtKind : std::uint8_t {
    Block,
    Empty,
    Comment,
    CallStmt,
    Assign,
    AssignChain,
    Return,
    Break,
    Continue,
    If,
    IfTrue,
    Judge,
    Loop,
    RawStmt,
    TextCode,
};

enum class ExprKind : std::uint8_t {
    Literal,
    RefExpr,
    Member,
    Index,
    CallExpr,
    Binary,
    Unary,
    Array,
    RawExpr,
};

enum class LitKind : std::uint8_t {
    Empty,
    Bool,
    Int,
    Double,
    Date,
    Text,
    Const,
    LibConst,
    TypeEnum,
    SubPtr,
    ByteSet,
};

enum class CallKind : std::uint8_t {
    None = 0,
    Stmt,          // 6A 普通语句调用（带 36）
    Expr,          // 21 普通表达式调用（带 36）
    ReceiverStmt,  // 6A 接收者形态（省略 36）
    ReceiverExpr,  // 21 接收者形态（省略 36）
    ChainMember,   // 3A 21 链成员调用
    ChainIndex,    // 3A 21 下标为调用结果
};

enum class MemberStyle : std::uint8_t { Normal = 0, Flat, Dot };

enum class IndexKind : std::uint8_t { Expr = 0, Const, Call };

enum class ArrayHint : std::uint8_t { Unknown = 0, Array, ByteSet };

enum class Origin : std::uint8_t { FromE = 0, FromTxt = 1 };

const char* stmt_kind_name(StmtKind kind) noexcept;
const char* expr_kind_name(ExprKind kind) noexcept;
const char* lit_kind_name(LitKind kind) noexcept;
const char* call_kind_name(CallKind kind) noexcept;
const char* member_style_name(MemberStyle style) noexcept;

// 6A/21 的定长头（17B）或块头（6B/6C/70/6D6E 的 12B）原字节。
// 保留零域/保留字节，emit_e 原样写回。
struct NodeExtra {
    std::uint32_t end_offset = 0;  // 块/元素结束（不含）
    Range seg0_extra;              // 6A.flags=1 的额外段 0 条目（blob 无关，见 arena）
    Range header_raw;              // 固定头原字节（指向 arena.blobs）
    Range note_raw;                // [len 含 NUL][GBK][NUL] 原文
    std::uint16_t flags = 0;       // 6A.flags
    std::uint8_t member_style = 0; // MemberStyle
    std::uint8_t call_kind = 0;    // CallKind
    std::uint16_t block_kind = 0;  // 块 kind（6B=0/6C=1/6D=2/70=3/5/7/9）
    std::uint16_t block_seg1 = 0;  // 段 1 记录序号（1 基）；0=无
    // 块首第二个 u32（kind 之后）；0x200000 = IDE 注释块（整块按注释渲染）。
    std::uint32_t block_flags = 0;
    // 55 71 循环尾 kind（u32 原文）及其后的第二个 u32。
    std::uint32_t tail_kind = 0;
    std::uint32_t tail_flags = 0;
    std::uint32_t reserved = 0;
};

struct Seg1Rec {
    std::uint8_t type = 0;  // 1=如果 2=如果真 3=循环 4=判断
    std::uint32_t start = 0;
    std::uint32_t end_plus1 = 0;
};

struct MethodExtra {
    std::uint32_t code_len = 0;
    Range seg0;
    Range seg1;
    Range seg2;
    Range seg3;
    Range seg4;
    Range seg0_extra;
    std::uint8_t origin = static_cast<std::uint8_t>(Origin::FromE);
    std::uint16_t reserved = 0;
};

// ---------- 语句节点 ----------
// 字段复用约定（定长，避免每节点 union/vector）：
//   Block       : kids = 语句列表
//   Empty       : kids = 参数（通常空）
//   Comment     : text = 注释文本；kids = 参数；extra.note_raw = 原文
//   CallStmt    : ref = 被调；expr_a = receiver(0 可空)；kids = 实参（不含 receiver）
//   Assign      : expr_a = lhs，expr_b = rhs
//   AssignChain : expr_a = value；kids = targets
//   Return      : expr_a = 返回值（0 表示 返回 ()）
//   Break/Continue: ref = 核心命令引用
//   If/IfTrue   : kids = cond_args；kids2 = then 语句；kids3 = else 语句；
//                 aux = else 偏移（kNoOffset=无）；u16a = 头 kind
//   Judge       : kids = 首分支 cond；kids3 = 首分支语句；kids2 = 后续 Case 列表；
//                 u16a = 头 kind
//   Loop        : kids = 头参数；kids2 = body；kids3 = 尾参数；
//                 u16a = 头 kind；u16b = 尾 kind；blob = 尾 12B 零域原文
//   RawStmt     : kids = 原始字节（arena.blobs）
//   TextCode    : kids = 整行原始字节 blob（6A idx0 lib=FFFF flags=0x40 ...）;
//                 text = GBK 解码后的工程文本（不含末尾 NUL）; offset = 行首
struct Stmt {
    StmtKind kind = StmtKind::Empty;
    std::uint8_t u8a = 0;  // Loop：尾参数是否带 36；Return：kStmtSyntheticReturn
    std::uint16_t u16a = 0;  // 块头 kind
    std::uint16_t u16b = 0;  // 循环尾 kind
    std::uint32_t offset = 0;
    std::uint32_t extra = 0;  // NodeExtra 下标 + 1；0=无
    SourceLoc loc;             // 源位置（W9d）
    Range kids;
    Range kids2;
    Range kids3;
    Range blob;  // 原始字节（Loop 尾零域等）
    RefId ref = 0;
    ExprId expr_a = 0;
    ExprId expr_b = 0;
    StmtId stmt_a = 0;
    StmtId stmt_b = 0;
    std::uint32_t aux = 0;  // else_offset 等
    std::uint32_t aux2 = 0;
    StringId text = 0;  // Comment 文本
};

// ---------- 表达式节点 ----------
//   Literal   : lit_kind；value=数值/逻辑位；text=文本；ref=常量/子程序指针；
//               kids=原始字节（文本 GBK 含 NUL）；u32b/u32c=库常量/类型枚举字段
//   RefExpr   : ref；source=0x1D/0x38
//   Member    : expr_a=base；ref=member；u32a=接收者类型码
//   Index     : expr_a=base；u8a=IndexKind；expr_b=下标表达式/调用；
//               u32a=常量下标；u8b=trailing37
//   CallExpr  : ref=callee；expr_a=receiver(0)；kids=实参；
//               extra.call_kind/member_style
//   Binary/Unary: ref=core_ref；kids=实参（2/1）；u16a=op
//   Array     : kids=元素；u8a=close_byte；u8b=ArrayHint
//   RawExpr   : kids=原始字节
struct Expr {
    ExprKind kind = ExprKind::Literal;
    std::uint8_t source = 0;    // 0x1D/0x38（RefExpr）
    std::uint8_t lit_kind = 0;  // LitKind
    std::uint8_t u8a = 0;       // IndexKind / Array close_byte
    std::uint32_t offset = 0;
    std::uint32_t extra = 0;
    SourceLoc loc;              // 源位置（W9d）
    Range kids;
    RefId ref = 0;
    ExprId expr_a = 0;
    ExprId expr_b = 0;
    std::uint32_t u32a = 0;  // const_index / type_code
    std::uint32_t u32b = 0;  // LibConst index / TypeEnum type_index
    // TypeEnum：0x23 的原始元素字段（0=缺省，非 0 为 1 基元素序号；
    // codegen 取下标时非 0 减 1）。保留原始值才能无损回环 raw=1（R23-4）。
    std::uint32_t u32c = 0;
    std::uint64_t value = 0; // double 位模式 / 逻辑 u16 / 整数
    StringId text = 0;
    std::uint8_t u8b = 0;  // trailing37 / ArrayHint
    std::uint8_t u8c = 0;
    std::uint16_t u16a = 0;  // 运算符序号
};

// Judge 的后续分支。首分支在 Judge 节点头（kids/kids3）。
struct Case {
    Range cond;
    Range body;
    Range note_raw;
    Range zeros_raw;  // 8B 零域原文（= 第二个 u32 flags + 4B 零域）
    std::uint32_t offset = 0;
    StringId text = 0;
    std::uint32_t header_kind = 0;  // 53 6E 头 kind u32 原文
    std::uint8_t is_default = 0;
    std::uint8_t had_sep = 0;
    std::uint32_t block_flags = 0;  // 53 6E 第二个 u32；0x200000=IDE 注释块
};

// ---------- 字符串驻留 ----------
class StringInterner {
public:
    StringId intern(std::string_view text);
    std::string_view view(StringId id) const noexcept;
    std::size_t size() const noexcept { return strings_.size(); }
    const std::vector<std::string>& strings() const noexcept { return strings_; }

private:
    std::vector<std::string> strings_;  // id = 下标 + 1
    std::unordered_map<std::string, StringId, common::TransparentStringHash,
                       common::TransparentStringEqual>
        map_;
};

// ---------- arena ----------
struct AstArena {
    std::vector<Stmt> stmts;
    std::vector<Expr> exprs;
    std::vector<Ref> refs;
    // 与 refs 平行的源位置（W9d）：避免给每个 Ref 内联 16B；
    // 由 AstBuilder::add_ref 同步追加，id 与 refs 相同。
    std::vector<SourceLoc> ref_locs;
    std::vector<StmtId> stmt_children;
    std::vector<ExprId> expr_children;
    std::vector<NodeExtra> extras;
    std::vector<Case> cases;
    std::vector<std::uint32_t> dim_lens;  // 变量维长
    // 六段登记（所有方法按顺序平铺；MethodExtra 的 Range 指向这里）
    std::vector<std::uint32_t> seg_offsets;        // seg0/2/3/4 的偏移
    std::vector<Seg1Rec> seg1_records;
    std::vector<std::uint32_t> seg0_extra_offsets;
    std::vector<std::uint8_t> blobs;  // 备注/文本/固定头/原始字节
    StringInterner strings;

    // 由段 5 总长/声明数估算；一次 reserve，避免反复扩容。
    void reserve(std::size_t estimated_nodes, std::size_t estimated_children,
                 std::size_t estimated_refs);
    std::size_t memory_bytes() const noexcept;
};

// ---------- 声明 ----------
struct VarDecl {
    std::uint32_t tag = 0;
    std::uint32_t type = 0;
    std::uint32_t flags = 0;
    std::uint8_t dims = 0;
    Range dim_lens;
    StringId name = 0;
    StringId remark = 0;
    SourceLoc loc;      // 声明源位置（W9d）
    Range extra_bytes;  // 变量记录备注后的尾随字节
};

struct Method {
    StringId name = 0;
    StringId remark = 0;
    std::uint32_t tag = 0;
    std::uint32_t owner = 0;
    std::uint32_t attr = 0;
    std::uint32_t ret_type = 0;
    Range params;
    Range locals;
    StmtId body = 0;  // 必须是 Block
    SourceLoc loc;    // 声明源位置（W9d）
    MethodExtra extra;
};

struct Assembly {
    StringId name = 0;
    StringId remark = 0;
    std::uint32_t tag = 0;
    std::uint32_t attr = 0;
    std::uint32_t base = 0;
    Range members;  // VarDecl（Program.vars）
    Range methods;  // Method（Program.methods）
    // 程序集方法表的 TAG 声明序（.e/.ec 的 method_tags 原始表）。模块
    // .ec 的方法记录物理顺序与声明序不同（ECL 编译时重排），类 vtable
    // 槽序必须按该表恢复。不参与 .e/txt/obj 序列化：writer/emit_e/
    // emit_txt 一律忽略。
    std::vector<std::uint32_t> method_decl_tags;
    SourceLoc loc;  // 声明源位置（W9d）
    // R20/D-9：模块导入合成的“接收者悬空 stub 承载类”标志。只有
    // `bind::import_modules` 生成该程序集时置位；不参与 `.e`/txt/obj
    // 序列化（parse_e/parse_txt 读入的恒为默认 false），writer、
    // emit_e/emit_txt 必须忽略。
    bool internal_stub = false;
};

struct ConstDecl {
    std::uint32_t tag = 0;
    std::uint16_t flags = 0;
    LitKind kind = LitKind::Empty;
    StringId name = 0;
    StringId remark = 0;
    std::uint64_t value = 0;  // double 位模式 / 逻辑值
    StringId text = 0;        // 文本常量
    Range bytes;              // 资源/未知载荷
    Range raw;                // 完整原始块（arena.blobs）
    SourceLoc loc;            // 声明源位置（W9d）
};

struct TypeDecl {
    std::uint32_t tag = 0;
    std::uint32_t flag = 0;
    StringId name = 0;
    StringId remark = 0;
    Range members;  // VarDecl
    SourceLoc loc;  // 声明源位置（W9d）
};

struct DllDecl {
    std::uint32_t tag = 0;
    std::uint32_t flag = 0;
    std::uint32_t ret_type = 0;
    StringId name = 0;
    StringId remark = 0;
    StringId dll_name = 0;
    StringId func_name = 0;
    Range params;  // VarDecl
    SourceLoc loc; // 声明源位置（W9d）
};

// 窗口记录 W5b 以后接；W9 只保留占位。
struct Window {
    std::uint32_t asm_tag = 0;
    std::uint32_t self_tag = 0;
    StringId name = 0;
    StringId remark = 0;
};

struct Diagnostic {
    std::uint8_t segment = 5;  // 0..5；5=段 5
    std::uint32_t offset = 0;  // 段内偏移
    std::uint32_t method = 0;  // Program.methods 下标 + 1；0=非方法
    std::string message;
};

// 六段消费统计（parse_e 填写，供 --stats/验收）。
struct RegistryTotals {
    std::uint32_t entries[5] = {};
    std::uint32_t consumed[5] = {};
};

// `.e` 0x300 库表声明（GUID/版本/声明命令数上限）：只供编译期支持库
// 加载校验使用，**不参与** `.e`/txt/obj 序列化；writer 与 emit_e/emit_txt
// 必须忽略。`index` 对应 Program::libraries 下标（0 基，0=krnln）。
struct SupportLibDeclaration {
    std::uint32_t index = 0;
    StringId short_name = 0;
    StringId guid = 0;
    StringId major = 0;  // 十进制串（如 "2"）
    StringId minor = 0;  // 十进制串（如 "9"）
    std::uint32_t command_count_limit = 0;  // 0 = 无上限
};

// CLASS-MODEL 2b：模块类的 ECL 方法声明序侧表（不序列化）。
// 键 = 合并后的类程序集 TAG；值 = 本类自身方法在模块 `.ec` 中的声明序
// （不含基类）。name 是模块源码名（用于识别 ctor/dtor 与覆盖），tag 是
// 合并后的方法 TAG；0 = 模块方法未导入，仍占一个 vtable 槽位。
struct ClassMethodOrderEntry {
    StringId name = 0;
    std::uint32_t tag = 0;
};

struct Program {
    std::vector<Assembly> assemblies;
    std::vector<Method> methods;
    Range unowned_methods;  // 未归属任何程序集的方法（异常样本兜底）
    std::vector<VarDecl> vars;  // 全局/成员/参数/局部/类型成员平铺
    Range globals;              // VarDecl（Program.vars）
    std::vector<TypeDecl> types;
    std::vector<ConstDecl> consts;
    std::vector<DllDecl> dlls;
    std::vector<Window> windows;
    std::vector<StringId> libraries;  // 支持库短名（0 基，libs[0]=krnln）
    // `.e` 库表的 GUID/版本/声明命令上限（编译期加载校验专用，不序列化）。
    std::vector<SupportLibDeclaration> library_declarations;
    // 模块 `.ec` 引用、但消费者 .e 库表未声明的支持库（内部表，不写回
    // .e/t2e 的消费者库表）。按短名去重；Ref.module_lib 使用其下标。
    // 元数据/静态库解析与消费者库走同一套逻辑，只按需从本机 .fne 读取。
    std::vector<StringId> module_libraries;
    std::vector<Diagnostic> diagnostics;
    RegistryTotals registry;
    AstArena arena;
    // 0x500 符号名类型别名：alias code → 已声明类型 TAG。`.e` 方法体里
    // 可能用符号 TAG（如 0x41C683DC）引用一个实际由另一 TAG（0x41C6397B）
    // 声明的类型；ECL 在名称连接阶段按名绑定。只作为解析辅助表，不参与
    // `.e`/txt/obj 序列化，writer 与 emit_e/emit_txt 必须忽略。
    std::vector<std::pair<std::uint32_t, std::uint32_t>> type_code_aliases;
    // CLASS-MODEL 2b-1：模块类完整方法声明序（见 ClassMethodOrderEntry）。
    // 只作为 codegen 布局辅助，不参与 `.e`/txt/obj 序列化；writer、
    // emit_e/emit_txt 必须忽略。
    std::vector<std::pair<std::uint32_t, std::vector<ClassMethodOrderEntry>>>
        class_method_order;
    // R15-8：模块导入时被 `__ecmod*_m_<旧TAG>` 隐藏名替换的方法，其原始
    // 名称（key = 合并后方法 TAG）。只用于 LinkPlan 识别 `取类方法地址`
    // 等动态取址 helper；不参与 `.e`/txt/obj 序列化，writer、emit_e/
    // emit_txt 必须忽略。
    std::vector<std::pair<std::uint32_t, StringId>>
        hidden_method_original_names;
    // R15-9：`methods[i]` 对应的 `model::ProgramSegment::methods` 下标。
    // parse_e 按程序集分组方法表，顺序可能与模型方法表不同；惰性 body 解析
    // （codec::parse_e_bodies）需要按此映射找回原始模型。只作为解析辅助表，
    // 不参与 `.e`/txt/obj 序列化；writer、emit_e/emit_txt 必须忽略。
    std::vector<std::uint32_t> method_model_indices;
};

// ---------- 构造 ----------
class AstBuilder {
public:
    explicit AstBuilder(AstArena& arena) : arena_(arena) {}

    StringId intern(std::string_view text) { return arena_.strings.intern(text); }
    StmtId add_stmt(Stmt stmt);
    ExprId add_expr(Expr expr);
    RefId add_ref(Ref ref, SourceLoc loc = {});
    std::uint32_t add_extra(NodeExtra extra);
    Range add_stmt_children(std::span<const StmtId> ids);
    Range add_expr_children(std::span<const ExprId> ids);
    Range add_cases(std::span<const Case> items);
    Range add_blob(std::span<const std::uint8_t> bytes);
    Range add_dim_lens(std::span<const std::uint32_t> lengths);

    AstArena& arena() noexcept { return arena_; }
    const AstArena& arena() const noexcept { return arena_; }

private:
    AstArena& arena_;
};

// ---------- 访问辅助 ----------
inline const Stmt* stmt_at(const Program& program, StmtId id) noexcept {
    return (id != 0 && id <= program.arena.stmts.size())
               ? &program.arena.stmts[id - 1]
               : nullptr;
}
inline Stmt* stmt_at(Program& program, StmtId id) noexcept {
    return (id != 0 && id <= program.arena.stmts.size())
               ? &program.arena.stmts[id - 1]
               : nullptr;
}
inline const Expr* expr_at(const Program& program, ExprId id) noexcept {
    return (id != 0 && id <= program.arena.exprs.size())
               ? &program.arena.exprs[id - 1]
               : nullptr;
}
inline Expr* expr_at(Program& program, ExprId id) noexcept {
    return (id != 0 && id <= program.arena.exprs.size())
               ? &program.arena.exprs[id - 1]
               : nullptr;
}
inline const Ref* ref_at(const Program& program, RefId id) noexcept {
    return (id != 0 && id <= program.arena.refs.size())
               ? &program.arena.refs[id - 1]
               : nullptr;
}
inline SourceLoc ref_loc_at(const Program& program, RefId id) noexcept {
    return (id != 0 && id <= program.arena.ref_locs.size())
               ? program.arena.ref_locs[id - 1]
               : SourceLoc{};
}
inline const NodeExtra* extra_at(const Program& program,
                                 std::uint32_t index) noexcept {
    return (index != 0 && index <= program.arena.extras.size())
               ? &program.arena.extras[index - 1]
               : nullptr;
}
// IDE 注释块：6B/6C/6D/70 块首第二个 u32 的 0x200000 位（NodeExtra::
// block_flags）表示整块在源码中被 `'` 注释掉。ECL 不为其生成任何指令，
// 也不为块内语句规划隐藏槽；codegen/e2t 都按注释处理。
inline bool block_is_commented(const Program& program,
                               const Stmt& stmt) noexcept {
    if (stmt.kind != StmtKind::If && stmt.kind != StmtKind::IfTrue &&
        stmt.kind != StmtKind::Judge && stmt.kind != StmtKind::Loop) {
        return false;
    }
    const NodeExtra* extra = extra_at(program, stmt.extra);
    return extra != nullptr && (extra->block_flags & 0x00200000u) != 0;
}
// TextCode 文本行的原始 flags（`6A idx=0 lib=0xFFFF <u16 flags> ...`）。
// 0x40 = 普通文本代码行（ECL 当源码解析）；0x20 = 注释/调试文本行
// （ECL 不编译、不产生指令）。非 TextCode、坏区间或非 6A 头返回 0。
inline std::uint16_t text_code_flags(const Program& program,
                                     const Stmt& stmt) noexcept {
    const auto& blobs = program.arena.blobs;
    if (stmt.kind != StmtKind::TextCode) return 0;
    // parse_e 识别的“无 6A 尾随调用注释”记录直接在 u16a 标记注释语义
    // （原始 blob 无 6A flags 字段）。
    if (stmt.u16a != 0) return stmt.u16a;
    if (stmt.kids.count < 9 || stmt.kids.begin > blobs.size() ||
        stmt.kids.count > blobs.size() - stmt.kids.begin) {
        return 0;
    }
    const std::uint8_t* raw = blobs.data() + stmt.kids.begin;
    if (raw[0] != 0x6A) return 0;
    return static_cast<std::uint16_t>(
        raw[7] | (static_cast<std::uint16_t>(raw[8]) << 8));
}

inline std::string_view string_at(const Program& program, StringId id) noexcept {
    return program.arena.strings.view(id);
}

// Ref → 支持库短名：模块私有库表优先，其次消费者库表。空表示无法解析。
inline std::string_view library_name_for_ref(const Program& program,
                                             const Ref& ref) noexcept {
    if (ref.module_lib != kNoModuleLibrary &&
        ref.module_lib < program.module_libraries.size()) {
        return string_at(program, program.module_libraries[ref.module_lib]);
    }
    if (ref.lib < program.libraries.size()) {
        return string_at(program, program.libraries[ref.lib]);
    }
    return {};
}

// 表达式是否可作为赋值目标/接收者。
ValueCat value_cat(const Program& program, ExprId id) noexcept;

// ---------- 校验 ----------
struct ValidateOptions {
    // true：拒绝未绑定 Ref（emit_e/emit_obj 交货路径）。
    bool require_bound = false;
    // true：段 1 记录必须与块节点一一配对（parse_e 产物）。
    bool require_seg1 = true;
};

// 结构校验；失败返回带说明的 Status（不带文件偏移）。
common::Status validate(const Program& program,
                        const ValidateOptions& options = {});

// ---------- 统计与打印 ----------
struct Stats {
    std::uint32_t assemblies = 0;
    std::uint32_t methods = 0;
    std::uint32_t semantic_methods = 0;  // body 非空的非 0 字节方法
    std::uint32_t nodes = 0;             // stmts + exprs（含方法根 Block）
    std::uint32_t root_blocks = 0;       // 方法根 Block 数
    std::uint32_t member_nodes = 0;      // 链成员 Member 节点（R6 未计入）
    std::uint32_t r6_nodes = 0;          // R6 口径 = nodes - root_blocks - member_nodes
    std::uint32_t stmts = 0;
    std::uint32_t exprs = 0;
    std::uint32_t refs = 0;
    std::uint32_t unbound_refs = 0;
    std::uint32_t blocks = 0;
    std::uint32_t raw_stmts = 0;
    std::uint32_t raw_exprs = 0;
    std::uint32_t unknown = 0;  // raw_stmts + raw_exprs
    std::uint32_t diagnostics = 0;
    std::uint32_t code_bytes = 0;
    std::uint32_t seg_entries[5] = {};
    std::uint32_t seg_consumed[5] = {};
    std::size_t arena_bytes = 0;
};

Stats compute_stats(const Program& program);

void print_tree(const Program& program, std::ostream& out);
void print_method_tree(const Program& program, std::uint32_t method_index,
                       std::ostream& out);
void print_dot(const Program& program, std::ostream& out);
void print_method_dot(const Program& program, std::uint32_t method_index,
                      std::ostream& out);
void print_json(const Program& program, std::ostream& out);
void print_method_json(const Program& program, std::uint32_t method_index,
                       std::ostream& out);

}  // namespace ecxx::ast
