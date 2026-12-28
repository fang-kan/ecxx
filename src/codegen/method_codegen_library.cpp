#include "codegen/method_codegen_internal.h"

#include "codegen/linkimage_diag.h"

namespace ecxx::codegen {
namespace detail {
namespace {
CommandReturn map_command_return(std::uint32_t code);
std::string static_symbol_for(const libmeta::CommandInfo& command);
std::vector<std::string> member_symbol_prefixes(std::string_view type_eg);
common::Result<std::string> member_static_symbol(
    const libmeta::LibraryInfo& info, const libmeta::CommandInfo& command);
const DynamicCallLibrary* find_dynamic_library_by_name(
    const Context& ctx, const std::string& name);
const DynamicCallLibrary* find_dynamic_library(const Context& ctx,
                                               const ast::Ref& ref);
common::Result<const libmeta::LibraryInfo*> dynamic_library_metadata(
    Context& ctx, const DynamicCallLibrary& library);
bool is_krnln_reference(const Context& ctx, const ast::Ref& ref);
std::uint64_t command_cache_key(const ast::Ref& ref);
std::string type_code_library_short_name(const Context& ctx,
                                         std::uint32_t type_code);
void collect_member_type_codes_expr(
    Context& ctx, ast::ExprId id,
    std::unordered_map<std::uint32_t, std::uint32_t>& out,
    std::uint32_t depth);
void collect_member_type_codes_stmt(
    Context& ctx, ast::StmtId id,
    std::unordered_map<std::uint32_t, std::uint32_t>& out,
    std::uint32_t depth);
bool type_code_belongs_to(const ResolvedCommand& resolved,
                          std::uint32_t type_code) noexcept;
bool receiver_expression_like(Context& ctx, const ResolvedCommand& resolved,
                              ast::ExprId id);
common::Result<std::uint32_t> command_receiver_type_code(
    Context& ctx, const ResolvedCommand& resolved, std::uint32_t unit_tag,
    const ast::Expr* receiver_expr);
common::Result<MemberReceiver> resolve_member_receiver_expr(
    Context& ctx, const ResolvedCommand& resolved, ast::ExprId id);
common::Status prepare_member_call(Context& ctx,
                                   const ResolvedCommand& resolved,
                                   const ast::Range& raw_args,
                                   ast::ExprId receiver,
                                   std::uint32_t extra_index,
                                   ast::Range& call_args,
                                   MemberReceiver& out);
common::Status emit_bin_concat_chain(Context& ctx, const ast::Range& kids);
common::Result<std::string_view> inline_text_constant_argument(
    Context& ctx, const ast::Range& args, const char* command);
common::Result<std::uint32_t> inline_int_constant_argument(
    Context& ctx, const ast::Range& args, const char* command);
common::Result<std::uint32_t> parse_inline_numeric_text(
    std::string_view digits, std::uint32_t base, std::size_t max_digits,
    const char* command);
common::Status machine_code_bytes(Context& ctx, ast::ExprId id,
                                  std::vector<std::uint8_t>& out);
CommandReturn map_command_return(std::uint32_t code) {
    CommandReturn result;
    switch (code) {
        case kDtVoid:
            result.has_value = false;
            result.supported = true;
            result.dt = kDtVoid;
            break;
        case kDtInt:
            result.type = ValueType::Int;
            result.has_value = true;
            result.supported = true;
            result.dt = kDtInt;
            break;
        case kDtBool:
            result.type = ValueType::Bool;
            result.has_value = true;
            result.supported = true;
            result.dt = kDtBool;
            break;
        case kDtDouble:
            result.type = ValueType::Double;
            result.has_value = true;
            result.supported = true;
            result.dt = kDtDouble;
            break;
        case kDtDate:
            // 取现行时间/到时间 等库命令的返回类型。日期内部是 8B OLE
            // 双精度（data_layout.cpp 的 value_type_from_code 同样映射），
            // 表达式/赋值按 Double 处理；MDATA.dt 保持日期类型码。
            result.type = ValueType::Double;
            result.has_value = true;
            result.supported = true;
            result.dt = kDtDate;
            break;
        case kDtFloat:
            // 小数型返回（到小数/指针到小数）：返回槽低 4B 是 float 位，
            // 表达式类型保持 Float（ECL 实测）。
            result.type = ValueType::Float;
            result.has_value = true;
            result.supported = true;
            result.dt = kDtFloat;
            break;
        case kDtInt64:
            // 批 3d：到长整数 返回 INT64。ECL OBJ 实测：静态库调用后
            // eax=lo、edx=hi（tmp/b3d/probe-i64b.dis），表达式按 EDX:EAX。
            result.type = ValueType::Long;
            result.has_value = true;
            result.supported = true;
            result.dt = kDtInt64;
            break;
        case kDtVariant:
            // 批 3d：读属性 返回 LIBTYPE:Variant。krnln_static.lib com.obj
            // `RunCom` 对 0x10031 分配 16B（VariantInit 语义）并把块指针写入
            // pRet.lo；表达式按 4B 不透明指针求值，所有权/释放留待后续确认。
            result.type = ValueType::Variant;
            result.has_value = true;
            result.supported = true;
            result.dt = kDtVariant;
            break;
        case 0x32u:
            // 取类型(610) 的元数据返回类型是 0x32（VariantType 枚举，
            // 非标准编码；docs/reference/krnln-abi.md §3）。
            // 运行期写回 lo dword，表达式按 4B 整数读取。
            result.type = ValueType::Int;
            result.has_value = true;
            result.supported = true;
            result.dt = 0x32u;
            break;
        case kDtText:
            result.type = ValueType::Text;
            result.has_value = true;
            result.supported = true;
            result.dt = kDtText;
            break;
        case kDtBin:
            // W20c4：字节集返回值是 8+size 块指针；所有权归调用方。
            result.type = ValueType::Binary;
            result.has_value = true;
            result.supported = true;
            result.dt = kDtBin;
            break;
        case kDtByte:
            // `到字节`(629) 返回 BYTE：Libfn.obj `_krnln_fnToByte` 只写返回槽
            // 低 1 字节（mov BYTE PTR [pRet], al），而调用前 pRet 12B 已清零，
            // 因此按 4B 有符号读回即 0..255 的正确值。表达式类型按整数处理。
            result.type = ValueType::Int;
            result.has_value = true;
            result.supported = true;
            result.dt = kDtByte;
            break;
        case kDtShort:
            // `到短整数`(630) 返回 SHORT：Libfn.obj `_krnln_fnToShort` 只写
            // 返回槽低 2 字节（mov WORD PTR [pRet], ax），调用前 pRet 12B
            // 已清零，故按 4B 读回是 0..65535。值域 -32768..32767，表达式
            // 按 Int 建模；返回值物化处 `movsx eax,ax` 符号扩展
            // （docs/reference/narrow-int-expr-evidence.md §2/§6.1）。
            result.type = ValueType::Int;
            result.has_value = true;
            result.supported = true;
            result.dt = kDtShort;
            break;
        case kDtComObject:
            // `读对象型属性`/`对象型方法`(592/601) 返回 ComObject。
            // ECL OBJ（backlog-ecl-repro4 §1.2）：RunCom/FillDataInf 把
            // MMalloc(8)+{IUnknown*,0} 的**块指针**写入 pRet.lo 并 AddRef；
            // 因此表达式结果是 8B 对象块（不是 4B 句柄），所有权归调用方。
            result.type = ValueType::Object;
            result.has_value = true;
            result.supported = true;
            result.dt = kDtComObject;
            break;
        case kDtAll:
            // C9-5：通用型返回。布局仍按 4B Int（不新增 ValueType::All）；
            // 调用点按 ECL ABI 读三值 {lo=EAX, hi=EDX, dt=ECX}（LinkImage）
            // 或 pRet 12B {lo@0,hi@4,dt@8}（COFF），并置
            // Context::expr_all_valid/expr_all_owned。pRet 预填 dt 保持 0，
            // 由库回填（generic-runtime-type-plan.md §2.2/§7.4）。
            result.type = ValueType::Int;
            result.has_value = true;
            result.supported = true;
            result.dt = 0;
            result.is_all = true;
            break;
        case 0x4u:
            // 第三方库元数据的裸 dt 写法（e2ee `创建键值表` 等）：
            // ECL 的 LinkImage 调用只在 eax 取 4B 不透明结果，按 Int 同宽
            // 处理；具体所有权语义未确证（记 backlog），不参与文本释放。
            result.type = ValueType::Int;
            result.has_value = true;
            result.supported = true;
            result.dt = 0x4u;
            break;
        default:
            result.has_value = true;
            result.supported = false;
            result.dt = code;
            break;
    }
    return result;
}

std::string static_symbol_for(const libmeta::CommandInfo& command) {
    const std::string& eg = command.eg_name;
    static constexpr const char* kLowerExact[] = {
        "fputs", "fgets", "pstr", "pbin", "p2int", "p2float", "p2double",
    };
    for (const char* name : kLowerExact) {
        if (eg == name) return "_krnln_fn" + eg;
    }
    static constexpr struct {
        const char* eg;
        const char* symbol;
    } kSpecial[] = {
        {"bnot", "BNot"}, {"band", "BAnd"}, {"bor", "BOr"},
        {"bxor", "BXor"}, {"feof", "FEof"}, {"ruse", "RUse"},
        {"shl", "SHL"},   {"shr", "SHR"},   {"MakeLong", "MAKELONG"},
        {"MakeWord", "MAKEWORD"},
        // 数据库“读/写”命令的 egName 是单字母 r/w，静态库导出为 Rd/Wrt
        // （krnln_static.lib：`_krnln_fnRd` / `_krnln_fnWrt`）。
        {"r", "Rd"}, {"w", "Wrt"},
        // W20c4：krnln 元数据 egName=ToBin，静态库实际符号是 CnvToBin。
        {"ToBin", "CnvToBin"},
        // 字节集数据读取：元数据 GetBinElement，静态库 GetBinData。
        {"GetBinElement", "GetBinData"},
        // docs/reference/krnln-abi.md §5.3 的其余历史改名（egName →
        // 静态库真实符号）。真实 EPK 的 help+0x0c 按命令 index 派发，
        // 缺这些别名会让运行期命令表出现 0 项（如 sa_crypt 启动的
        // TimeChg/增减时间）。
        {"GetHexText", "Hex"}, {"GetOctText", "Oct"},
        {"TimeChg", "TimeAdd"}, {"GetSpecTime", "TimeSerial"},
        {"IsFocus", "IsHaveFocus"}, {"GetName", "GetTabName"},
        {"SetName", "SetTabName"}, {"cls", "Clear"},
        {"StartDoc", "PrintStart"}, {"EndDoc", "PrintEnd"},
        {"AbortDoc", "PrintAbort"}, {"PlayMID", "PlayMidi"},
        {"Activate", "ActivateWnd"}, {"like", "TextLikeEqu"},
        {"CompPYCode", "CompQuickCode"},
        {"GetBackColor", "GetSysBackColor"}, {"InputDBPwd", "IptDBPwd"},
        {"GetElementCount", "VariantGetCount"},
        {"GetDateTime", "VariantGetDate"},
        {"PauseMP3Play", "PausePlayMP3"},
        {"UnPauseMP3Play", "UnPausePlayMP3"},
        {"ReleaseFounddHandle", "ReleaseFoundHandle"},
        {"GetPrinterDeviceName", "PrinterGetDeviceName"},
        {"csort", "CalcSort"},
    };
    for (const auto& entry : kSpecial) {
        if (eg == entry.eg) return std::string("_krnln_fn") + entry.symbol;
    }
    // 同 egName 但符号随命令下标不同的特例（krnln-abi.md §5.3 后半）。
    static constexpr struct {
        std::uint32_t index;
        const char* symbol;
    } kIndexSpecial[] = {
        {230, "GetTabCount"}, {233, "OpenDlg"}, {298, "WriteData"},
        {325, "PrtWriteData"}, {429, "GotoInternet"},
        {539, "ODBCOpenDB"}, {540, "ODBCCloseDB"}, {554, "ODBCRead"},
        {624, "DrawPanelCnvUnit"}, {627, "SetVariantType"},
        {636, "PrtGetCustomPaperTypeSize"},
        {637, "PrtGetCustomPaperTypes"}, {649, "PrinterUnitCnv"},
    };
    for (const auto& entry : kIndexSpecial) {
        if (command.index == entry.index) {
            return std::string("_krnln_fn") + entry.symbol;
        }
    }
    std::string symbol = "_krnln_fn";
    symbol += eg;
    if (!eg.empty() && eg.front() >= 'a' && eg.front() <= 'z') {
        symbol[9] = static_cast<char>(eg.front() - 'a' + 'A');
    }
    return symbol;
}

// 成员命令的静态符号带接收者类型前缀（docs/reference/krnln-abi.md §5.2）：
// ComObject→Obj、ComboBox→CB、ListBox→LB、ChkListBox→CLB（公共命令退回
// LB）、Grid→GD、DataSrc→DS、ODBCDB→ODBC、printer→Prt、Variant/UDP/
// Server/SerialPort/Client 保留类型名；其余类型用裸名。
std::vector<std::string> member_symbol_prefixes(std::string_view type_eg) {
    if (type_eg == "ComObject") return {"Obj"};
    if (type_eg == "ComboBox") return {"CB"};
    if (type_eg == "ListBox") return {"LB"};
    if (type_eg == "ChkListBox") return {"CLB", "LB"};
    if (type_eg == "Grid") return {"GD"};
    if (type_eg == "DataSrc") return {"DS"};
    if (type_eg == "ODBCDB") return {"ODBC"};
    if (type_eg == "printer") return {"Prt"};
    if (type_eg == "Variant" || type_eg == "UDP" || type_eg == "UDP2" ||
        type_eg == "Server" || type_eg == "SerialPort" ||
        type_eg == "Client") {
        return {std::string(type_eg)};
    }
    return {};
}

// krnln 成员命令：按接收者类型前缀生成候选，再用静态库真实符号表确认
// （ChkListBox 同一命令可能只有 LB 变体，不能盲猜 CLB）。不按库名写
// 命令特判，全部由类型表 m_pnCmdsIndex + 符号表驱动。
common::Result<std::string> member_static_symbol(
    const libmeta::LibraryInfo& info, const libmeta::CommandInfo& command) {
    const std::string base = static_symbol_for(command);
    constexpr std::string_view kPrefix = "_krnln_fn";
    if (base.compare(0, kPrefix.size(), kPrefix) != 0) {
        return base;
    }
    const std::string tail = base.substr(kPrefix.size());
    if (tail.empty()) {
        return common::Status::failure(
            "codegen: member command " + command_label(command) +
            " has empty static symbol");
    }
    std::vector<std::string> candidates;
    for (const libmeta::DataTypeInfo& type : info.types) {
        if (std::find(type.cmd_indices.begin(), type.cmd_indices.end(),
                      command.index) == type.cmd_indices.end()) {
            continue;
        }
        for (const std::string& prefix :
             member_symbol_prefixes(type.eg_name)) {
            candidates.push_back(prefix + tail);
        }
    }
    candidates.push_back(tail);  // 裸名兜底
    std::string last_error;
    std::vector<std::string> tried;
    for (const std::string& candidate : candidates) {
        if (std::find(tried.begin(), tried.end(), candidate) != tried.end()) {
            continue;
        }
        tried.push_back(candidate);
        auto resolved =
            resolve_static_command_symbol("krnln", candidate,
                                          command_label(command));
        if (resolved.ok()) return resolved.value().symbol;
        last_error = resolved.status().to_string();
    }
    return common::Status::failure(
        "codegen: 成员命令 " + command_label(command) +
        " 找不到静态入口符号（候选：" +
        [&tried] {
            std::string text;
            for (const std::string& item : tried) {
                if (!text.empty()) text += ", ";
                text += "_krnln_fn" + item;
            }
            return text;
        }() +
        "）；" + last_error);
}

// G3（EPK 消费端）：把 krnln 命令下标解析为静态入口符号。与
// emit_library_call 的 krnln 分支同口径，但额外用静态库符号表确认
// （表项会无条件进入链接，不能保留可能不存在的符号）。
const DynamicCallLibrary* find_dynamic_library_by_name(
    const Context& ctx, const std::string& name) {
    if (ctx.options.dynamic_libraries == nullptr ||
        ctx.options.dynamic_libraries->empty()) {
        return nullptr;
    }
    for (const DynamicCallLibrary& candidate :
         *ctx.options.dynamic_libraries) {
        if (candidate.short_name.size() != name.size()) continue;
        bool same = true;
        for (std::size_t i = 0; i < name.size(); ++i) {
            char left = candidate.short_name[i];
            char right = name[i];
            if (left >= 'A' && left <= 'Z') {
                left = static_cast<char>(left - 'A' + 'a');
            }
            if (right >= 'A' && right <= 'Z') {
                right = static_cast<char>(right - 'A' + 'a');
            }
            if (left != right) {
                same = false;
                break;
            }
        }
        if (same) return &candidate;
    }
    return nullptr;
}

const DynamicCallLibrary* find_dynamic_library(const Context& ctx,
                                               const ast::Ref& ref) {
    return find_dynamic_library_by_name(ctx, library_short_name(ctx, ref));
}

common::Result<const libmeta::LibraryInfo*> dynamic_library_metadata(
    Context& ctx, const DynamicCallLibrary& library) {
    const auto cached = ctx.shared->dynamic_meta.find(library.short_name);
    if (cached != ctx.shared->dynamic_meta.end()) return cached->second;
    auto loaded = libmeta::load_library(
        library.path.empty() ? library.short_name : library.path);
    if (!loaded.ok()) {
        return common::Status::failure(
            "codegen: cannot load dynamic library metadata for " +
            library.short_name + ": " + loaded.status().to_string());
    }
    const libmeta::LibraryInfo* info = loaded.value().get();
    ctx.shared->dynamic_meta.emplace(library.short_name, info);
    return info;
}

// W22b：非 krnln 的静态支持库元数据（按短名按需读取，进程内缓存）。
// 与发布期裁剪共用 Context::static_meta；失败时给出明确缺库诊断。
bool is_krnln_reference(const Context& ctx, const ast::Ref& ref) {
    if (ref.kind == ast::RefKind::Core) return true;
    return ref.kind == ast::RefKind::Lib &&
           library_short_name(ctx, ref) == "krnln";
}

// krnln 窗口单元返回值命令判定（Core 或 Lib(krnln)）。
std::uint64_t command_cache_key(const ast::Ref& ref) {
    std::uint32_t library_id = ref.lib;
    if (ref.module_lib != ast::kNoModuleLibrary) {
        library_id = 0x10000u + ref.module_lib;
    }
    return (static_cast<std::uint64_t>(library_id) << 32) | ref.tag;
}

std::string type_code_library_short_name(const Context& ctx,
                                         std::uint32_t type_code) {
    const std::uint32_t high =
        ((type_code & ~0x20000000u) >> 16) & 0xFFFFu;
    if (high >= 0x4000u && high < 0x8000u) {
        const std::size_t at = high - 0x4000u;
        if (at < ctx.program.module_libraries.size()) {
            return std::string(ast::string_at(
                ctx.program, ctx.program.module_libraries[at]));
        }
        return {};
    }
    if (high == 0) return {};
    return library_short_name(ctx, static_cast<std::uint16_t>(high - 1u));
}

// 支持库对象分类：元素型（element_count>0、无 LDT_WIN_UNIT）、组件型
// （LDT_WIN_UNIT bit6）、枚举（LDT_ENUM bit22）。结果按类型码缓存；
// 加载失败返回 None（调用点仍按原有路径给出明确诊断）。
void collect_member_type_codes_expr(
    Context& ctx, ast::ExprId id,
    std::unordered_map<std::uint32_t, std::uint32_t>& out,
    std::uint32_t depth) {
    if (id == 0 || depth > kMaxDepth) return;
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr) return;
    // Member.u32a 对 `.e` 的 `窗口.控件` 是所属窗口对象 TAG（0x52xxxxxx），
    // 不是控件类型码；高 16 位可能落入模块库区间，必须先排除窗口 TAG，
    // 否则接收者类型缓存会把窗口对象 TAG 当成控件 dt 交给库命令。
    if (expr->kind == ast::ExprKind::Member && expr->expr_a != 0 &&
        !window_object_tag(expr->u32a) &&
        !window_unit_tag(expr->u32a) &&
        plausible_library_type_code(expr->u32a)) {
        const ast::Expr* base = ast::expr_at(ctx.program, expr->expr_a);
        if (base != nullptr && base->kind == ast::ExprKind::RefExpr) {
            const ast::Ref* ref = ast::ref_at(ctx.program, base->ref);
            if (ref != nullptr && window_unit_tag(ref->tag)) {
                out.emplace(ref->tag, expr->u32a);
            }
        } else if (base != nullptr &&
                   base->kind == ast::ExprKind::Member) {
            // W24：`窗口.控件.属性` —— 控件类型码在外层属性 Member.u32a，
            // 内层 Member 的 ref.tag 是控件/菜单 TAG。
            const ast::Ref* inner = ast::ref_at(ctx.program, base->ref);
            if (inner != nullptr && window_unit_tag(inner->tag)) {
                out.emplace(inner->tag, expr->u32a);
            }
        }
    }
    ast::for_each_expr_operand(*expr, [&](ast::ExprId child) {
        collect_member_type_codes_expr(ctx, child, out, depth + 1);
    });
    ast::for_each_expr_child_list(*expr, [&](const ast::Range& range,
                                             ast::ChildList kind) {
        if (kind != ast::ChildList::Expr) return;
        if (range.begin + range.count >
            ctx.program.arena.expr_children.size()) {
            return;
        }
        for (std::uint32_t i = 0; i < range.count; ++i) {
            collect_member_type_codes_expr(
                ctx, ctx.program.arena.expr_children[range.begin + i], out,
                depth + 1);
        }
    });
}

void collect_member_type_codes_stmt(
    Context& ctx, ast::StmtId id,
    std::unordered_map<std::uint32_t, std::uint32_t>& out,
    std::uint32_t depth) {
    if (id == 0 || depth > kMaxDepth) return;
    const ast::Stmt* stmt = ast::stmt_at(ctx.program, id);
    if (stmt == nullptr) return;
    ast::for_each_stmt_expr_child(*stmt, [&](ast::ExprId child) {
        collect_member_type_codes_expr(ctx, child, out, depth + 1);
    });
    ast::for_each_stmt_child_list(*stmt, [&](const ast::Range& range,
                                             ast::ChildList kind) {
        switch (kind) {
            case ast::ChildList::Stmt:
                if (range.begin + range.count >
                    ctx.program.arena.stmt_children.size()) {
                    return;
                }
                for (std::uint32_t i = 0; i < range.count; ++i) {
                    collect_member_type_codes_stmt(
                        ctx,
                        ctx.program.arena.stmt_children[range.begin + i], out,
                        depth + 1);
                }
                break;
            case ast::ChildList::Expr:
                if (range.begin + range.count >
                    ctx.program.arena.expr_children.size()) {
                    return;
                }
                for (std::uint32_t i = 0; i < range.count; ++i) {
                    collect_member_type_codes_expr(
                        ctx, ctx.program.arena.expr_children[range.begin + i],
                        out, depth + 1);
                }
                break;
            case ast::ChildList::Case:
                if (range.begin + range.count >
                    ctx.program.arena.cases.size()) {
                    return;
                }
                for (std::uint32_t i = 0; i < range.count; ++i) {
                    const ast::Case& item =
                        ctx.program.arena.cases[range.begin + i];
                    for (std::uint32_t j = 0; j < item.cond.count; ++j) {
                        collect_member_type_codes_expr(
                            ctx,
                            ctx.program.arena.expr_children
                                [item.cond.begin + j],
                            out, depth + 1);
                    }
                    for (std::uint32_t j = 0; j < item.body.count; ++j) {
                        collect_member_type_codes_stmt(
                            ctx,
                            ctx.program.arena.stmt_children
                                [item.body.begin + j],
                            out, depth + 1);
                    }
                }
                break;
            case ast::ChildList::Blob:
                break;
        }
    });
}

bool type_code_belongs_to(const ResolvedCommand& resolved,
                          std::uint32_t type_code) noexcept {
    if (!plausible_library_type_code(type_code)) return false;
    const std::uint32_t high = (type_code >> 16) & 0xFFFFu;
    const std::uint32_t low = type_code & 0xFFFFu;
    return high == resolved.lib_index + 1u && resolved.library != nullptr &&
           low <= resolved.library->types.size();
}

// 第一个实参是否本身就是接收者（`.e` 的 `窗口.控件.命令(...)` 链，或
// 支持库对象变量的成员命令）。
bool receiver_expression_like(Context& ctx, const ResolvedCommand& resolved,
                              ast::ExprId id) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr) return false;
    if (expr->kind == ast::ExprKind::RefExpr) {
        const ast::Ref* ref = ast::ref_at(ctx.program, expr->ref);
        if (ref == nullptr) return false;
        if (ref->kind == ast::RefKind::Window ||
            window_object_tag(ref->tag) || window_unit_tag(ref->tag)) {
            return true;
        }
        auto type_code = expression_type_code(ctx, id, 0);
        return type_code.ok() &&
               type_code_belongs_to(resolved, type_code.value());
    }
    if (expr->kind == ast::ExprKind::Member) {
        const ast::Ref* member = ast::ref_at(ctx.program, expr->ref);
        if (member != nullptr &&
            (window_object_tag(member->tag) ||
             window_unit_tag(member->tag))) {
            return true;
        }
        if (type_code_belongs_to(resolved, expr->u32a)) return true;
        auto type_code = expression_type_code(ctx, id, 0);
        return type_code.ok() &&
               type_code_belongs_to(resolved, type_code.value());
    }
    if (expr->kind == ast::ExprKind::Index ||
        expr->kind == ast::ExprKind::CallExpr) {
        // 组件型对象数组元素 / 链式调用结果作为成员命令接收者：类型码
        // 由声明或被调命令的返回类型给出（如 `读属性(...).取文本(...)`）。
        auto type_code = expression_type_code(ctx, id, 0);
        return type_code.ok() &&
               type_code_belongs_to(resolved, type_code.value());
    }
    return false;
}

// 由命令所属类型表反查接收者类型码。krnln 的成员命令在 LIB_DATA_TYPE_INFO
// 的 m_pnCmdsIndex 中登记；唯一命中即该类型。多命中（如 UDP/UDP2 的
// 发送数据）必须由接收者表达式本身提供类型码。
common::Result<std::uint32_t> command_receiver_type_code(
    Context& ctx, const ResolvedCommand& resolved, std::uint32_t unit_tag,
    const ast::Expr* receiver_expr) {
    // 1) 接收者表达式自带类型码（Member.u32a / 变量声明）。
    if (receiver_expr != nullptr) {
        if (receiver_expr->kind == ast::ExprKind::Member) {
            // R21-R3 Fix B：结构/类字段的 Member.u32a 是基类型码，
            // 命中组件字段时以字段声明类型码为准。
            auto member_info = resolve_member_info(ctx, *receiver_expr, 0);
            if (member_info.ok() && member_info.value().field != nullptr &&
                member_info.value().field->is_component) {
                return member_info.value().field->type_code;
            }
            // `.e` 的 `窗口.控件.命令()` 里 Member.u32a 是所属窗口对象 TAG
            // （0x52xxxxxx），不是类型码。其高 16 位（如 0x5208）恰好落在
            // plausible_library_type_code 认可的模块库区间，若直接返回会把
            // 接收者 MDATA.dt 写成窗口对象 TAG（ECL 为控件库类型码，例如
            // 高级选择夹 0x00090002），库命令按错误 dt 分派后挂起。
            if (!window_object_tag(receiver_expr->u32a) &&
                !window_unit_tag(receiver_expr->u32a) &&
                plausible_library_type_code(receiver_expr->u32a)) {
                return receiver_expr->u32a;
            }
        }
        if (receiver_expr->kind == ast::ExprKind::RefExpr) {
            const ast::Ref* ref =
                ast::ref_at(ctx.program, receiver_expr->ref);
            if (ref != nullptr) {
                if (const VariableSlot* slot = find_slot(ctx, ref->tag);
                    slot != nullptr &&
                    !window_object_tag(slot->type_code) &&
                    !window_unit_tag(slot->type_code) &&
                    plausible_library_type_code(slot->type_code)) {
                    return slot->type_code;
                }
                if (const DataVariable* data = find_data(ctx, ref->tag);
                    data != nullptr &&
                    !window_object_tag(data->type_code) &&
                    !window_unit_tag(data->type_code) &&
                    plausible_library_type_code(data->type_code)) {
                    return data->type_code;
                }
            }
        }
    }
    // 1.5) 裸控件/菜单名（RefExpr 直接绑到控件 TAG）：窗口变量表随控件
    // 登记了 model::Control/Menu 的支持库类型码。此前这里只查变量/数据
    // 槽，裸控件 TAG 落到第 3 步按命令所属类型反查；命令在多个同名类型
    // 登记时（如 取网页URL/设置Cookie）会误报歧义。与
    // resolve_object_ref_expr 的裸控件分支同口径：**只按 TAG 查表**，
    // 不按名字回退，避免把无关同名控件当成接收者。
    if (receiver_expr != nullptr &&
        receiver_expr->kind == ast::ExprKind::RefExpr &&
        ctx.options.windows != nullptr) {
        const ast::Ref* ref = ast::ref_at(ctx.program, receiver_expr->ref);
        if (ref != nullptr && ref->tag != 0) {
            for (const WindowVariableRef& window : *ctx.options.windows) {
                if (ref->tag != window.tag &&
                    ref->tag != window.object_tag &&
                    ref->tag != window.self_tag) {
                    continue;
                }
                if (plausible_library_type_code(window.type_code)) {
                    return window.type_code;
                }
                break;
            }
        }
    }
    // 2) 同程序集其他属性访问缓存。
    ensure_receiver_type_cache(ctx);
    if (const auto found = ctx.receiver_type_by_tag.find(unit_tag);
        found != ctx.receiver_type_by_tag.end() &&
        !window_object_tag(found->second) &&
        !window_unit_tag(found->second)) {
        return found->second;
    }
    // 3) 命令所属类型（m_pnCmdsIndex 唯一命中）。
    const libmeta::LibraryInfo* library = resolved.library;
    const libmeta::CommandInfo* command = resolved.info;
    if (library == nullptr || command == nullptr) {
        return common::Status::failure(
            "codegen: member command " +
            (command != nullptr ? command_label(*command) : std::string("?")) +
            " receiver type metadata is missing");
    }
    const std::uint32_t high = resolved.lib_index + 1u;
    std::vector<std::uint32_t> matches;
    for (std::size_t i = 0; i < library->types.size(); ++i) {
        const libmeta::DataTypeInfo& type = library->types[i];
        if (std::find(type.cmd_indices.begin(), type.cmd_indices.end(),
                      command->index) != type.cmd_indices.end()) {
            matches.push_back(static_cast<std::uint32_t>(i));
        }
    }
    if (matches.size() == 1) {
        return (high << 16) | (matches.front() + 1u);
    }
    if (matches.size() > 1) {
        // 窗口/自身 TAG 优先取窗口类型，避免共享命令多命中歧义。
        if (window_object_tag(unit_tag)) {
            for (const std::uint32_t index : matches) {
                if (ascii_iequal(library->types[index].eg_name, "window")) {
                    return (high << 16) | (index + 1u);
                }
            }
        }
        std::string names;
        for (const std::uint32_t index : matches) {
            if (!names.empty()) names += '/';
            names += library->types[index].name;
        }
        return common::Status::failure(
            "codegen: member command " + command_label(*command) +
            " has ambiguous receiver types (" + names +
            "); receiver 0x" + std::to_string(unit_tag) +
            " carries no type code");
    }
    return common::Status::failure(
        "codegen: member command " + command_label(*command) +
        " 的接收者类型元数据缺失（支持库 \"" + library->short_name +
        "\" 类型表没有命令下标 " + std::to_string(command->index) +
        "）；无法生成成员调用");
}

// 解析显式接收者表达式。窗口/自身 TAG 直接用；控件/菜单 TAG 需要同
// 窗口对象 TAG（formID）和类型码。
common::Result<MemberReceiver> resolve_member_receiver_expr(
    Context& ctx, const ResolvedCommand& resolved, ast::ExprId id) {
    MemberReceiver out;
    out.expr = id;
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr) {
        return common::Status::failure(
            "codegen: member command " + command_label(*resolved.info) +
            " receiver expression is missing");
    }
    std::uint32_t tag = 0;
    std::uint32_t base_form_tag = 0;
    if (expr->kind == ast::ExprKind::RefExpr) {
        const ast::Ref* ref = ast::ref_at(ctx.program, expr->ref);
        if (ref == nullptr) {
            return common::Status::failure(
                "codegen: member command " + command_label(*resolved.info) +
                " receiver reference is missing");
        }
        if (ref->kind == ast::RefKind::Window) {
            if (const WindowVariableRef* window = find_window_ref(ctx, *ref);
                window != nullptr) {
                out.form_tag =
                    window->object_tag != 0 ? window->object_tag : window->tag;
                out.unit_tag = window->self_tag;
                out.type_code = kWindowTypeCode;
                if (out.form_tag == 0 || out.unit_tag == 0) {
                    return common::Status::failure(
                        "codegen: member command " +
                        command_label(*resolved.info) +
                        " receiver window \"" + window->name +
                        "\" has no object/self TAG");
                }
                return out;
            }
        }
        tag = ref->tag;
        if (!window_object_tag(tag) && !window_unit_tag(tag)) {
            // 支持库对象变量（如 eDB 记录集）：接收者是 4B 盒指针，
            // 类型码来自变量声明；运行期求值后作为 MDATA lo。
            auto type_code = expression_type_code(ctx, id, 0);
            if (type_code.ok() &&
                plausible_library_type_code(type_code.value())) {
                out.value_receiver = true;
                out.value_expr = id;
                out.type_code = type_code.value();
                if (support_object_kind(ctx, out.type_code) ==
                    SupportObjectKind::Component) {
                    // 组件型对象：接收者 MDATA hi 必须是运行期 unit。
                    out.component_receiver = true;
                    if (const VariableSlot* slot = find_slot(ctx, tag);
                        slot != nullptr && slot->is_component) {
                        if (slot->is_reference) {
                            // comp_ref：参考形参槽内是调用方 8B 槽地址，
                            // 发射期由 emit_storage_address 解引用一次。
                            out.component_addr_expr = id;
                        } else {
                            out.component_is_local = true;
                            out.component_disp = slot->disp;
                        }
                    } else if (const DataVariable* data =
                                   find_data(ctx, tag);
                               data != nullptr && data->is_component) {
                        out.component_data = data;
                    } else if (const StructField* field =
                                   find_self_field(ctx, tag);
                               field != nullptr && field->is_component) {
                        // 类方法内未限定组件成员：self 块 + 字段偏移。
                        out.component_addr_expr = id;
                    } else {
                        return common::Status::failure(
                            "codegen: 组件型支持库对象接收者 0x" +
                            std::to_string(tag) +
                            " 不是 8B 槽变量/字段（成员命令暂未支持）");
                    }
                }
                return out;
            }
            // 0x500 符号名变量（parse_e 回填 Ref::symbol_named）在声明
            // 表中无 TAG：容器字节码与源码不一致（声明被删除/模块缺失），
            // ECL 把该引用当外部占位符号放行。接收者没有可寻址槽，按零
            // 初始化占位对象编组；类型码由成员命令所在类型表唯一反查。
            // 无 0x500 名字或类型表多命中时仍保留"无法识别"硬错误。
            if (ref->symbol_named != 0 && ref->name != 0) {
                auto inferred =
                    command_receiver_type_code(ctx, resolved, tag, expr);
                if (inferred.ok() &&
                    plausible_library_type_code(inferred.value())) {
                    out.value_receiver = true;
                    out.value_expr = 0;
                    out.type_code = inferred.value();
                    out.zero_receiver = true;
                    return out;
                }
            }
            return common::Status::failure(
                "codegen: member command " + command_label(*resolved.info) +
                " 的接收者 TAG 无法识别: 0x" + std::to_string(tag) +
                "（变量不是窗口/控件，也没有支持库对象类型码）");
        }
    } else if (expr->kind == ast::ExprKind::Member) {
        const ast::Ref* member = ast::ref_at(ctx.program, expr->ref);
        if (member == nullptr) {
            return common::Status::failure(
                "codegen: member command " + command_label(*resolved.info) +
                " receiver member reference is missing");
        }
        // `窗口.控件.命令()`：Member 的基址是窗口对象，formID 应取它。
        const ast::Expr* base = ast::expr_at(ctx.program, expr->expr_a);
        if (base != nullptr && base->kind == ast::ExprKind::RefExpr) {
            const ast::Ref* base_ref =
                ast::ref_at(ctx.program, base->ref);
            if (base_ref != nullptr) {
                if ((base_ref->tag >> 24) == 0x52u) {
                    base_form_tag = base_ref->tag;
                } else if ((base_ref->tag >> 24) == 0x06u) {
                    base_form_tag =
                        window_object_tag_for_self(ctx, base_ref->tag);
                }
            }
        }
        if (window_unit_tag(member->tag)) {
            tag = member->tag;
        } else if (window_object_tag(member->tag)) {
            tag = member->tag;
        } else {
            // 支持库对象字段/表达式：按表达式自身的库类型码编组。
            const auto setup_value_receiver = [&](std::uint32_t code) {
                out.value_receiver = true;
                out.value_expr = id;
                out.type_code = code;
                if (support_object_kind(ctx, code) ==
                    SupportObjectKind::Component) {
                    // 组件型字段：MDATA {obj,unit,dt} 取自 8B 槽。
                    out.component_receiver = true;
                    out.component_addr_expr = id;
                }
            };
            // R21-R3 Fix B：Member.u32a 对结构/类字段是**基类型码**
            //（如结构 TAG 0x41010001），不是库接收者类型码。先按
            // 结构/类字段解析，命中组件字段时用字段声明类型码
            //（ECL OBJ：p.记录成员.关闭() 的 dt=0x00020002）。
            // 只覆盖组件字段；窗口/控件 Member 仍走下面的 u32a 语义。
            auto member_info = resolve_member_info(ctx, *expr, 0);
            if (member_info.ok() && member_info.value().field != nullptr &&
                member_info.value().field->is_component) {
                setup_value_receiver(member_info.value().field->type_code);
                return out;
            }
            if (plausible_library_type_code(expr->u32a)) {
                setup_value_receiver(expr->u32a);
                return out;
            }
            auto type_code = expression_type_code(ctx, id, 0);
            if (type_code.ok() &&
                plausible_library_type_code(type_code.value())) {
                setup_value_receiver(type_code.value());
                return out;
            }
            return common::Status::failure(
                "codegen: member command " + command_label(*resolved.info) +
                " 的接收者不是窗口/控件/支持库对象（tag 0x" +
                std::to_string(member->tag) + "）");
        }
    } else if (expr->kind == ast::ExprKind::Index ||
               expr->kind == ast::ExprKind::CallExpr) {
        // 组件型对象数组元素 `arr[i].成员命令(...)`：MDATA {lo=obj,
        // hi=unit, dt=元素库类型码}，obj/unit 由元素 8B 槽运行期读取
        //（ECL 实测，docs/reference/support-object-array-layout.md §1.4）。
        // 链式调用结果 `f(...).成员命令(...)` 同理：接收者是运行期盒
        // 指针，类型码取被调命令的返回类型（模块 .ec 的 COM 链）。
        auto type_code = expression_type_code(ctx, id, 0);
        if (expr->kind == ast::ExprKind::CallExpr && type_code.ok() &&
            type_is_support_component(ctx, type_code.value())) {
            // ECL 1.2.5.7 对用户方法组件返回的链式接收者 `f().命令()`：
            // high>=2 编译挂起（无 OBJ），krnln high=1（窗口/控件）报
            // 错误(10040)（docs/reference/krnln-window-return-abi.md §7.1）。
            // 两种都没有可用 ABI 证据，保持明确诊断。
            return common::Status::failure(
                "codegen: member command " + command_label(*resolved.info) +
                " 的接收者是用户方法返回的组件对象（f().命令() 链式接收者"
                "缺少 ECL ABI 证据，ECL 报 10040 或挂起，暂未实现）");
        }
        if (type_code.ok() &&
            plausible_library_type_code(type_code.value())) {
            out.value_receiver = true;
            out.value_expr = id;
            out.type_code = type_code.value();
            if (support_object_kind(ctx, out.type_code) ==
                SupportObjectKind::Component) {
                out.component_receiver = true;
                out.component_addr_expr = id;
            }
            return out;
        }
        return common::Status::failure(
            "codegen: member command " + command_label(*resolved.info) +
            " 的接收者不是窗口/控件/支持库对象（数组元素/链式调用）");
    } else {
        return common::Status::failure(
            "codegen: member command " + command_label(*resolved.info) +
            " 的接收者必须是窗口/控件对象");
    }

    const std::uint32_t space = tag >> 24;
    if (space == 0x52u) {
        out.form_tag = tag;
        out.unit_tag = window_self_tag_for_object(ctx, tag);
        out.type_code = kWindowTypeCode;
    } else if (space == 0x06u) {
        out.unit_tag = tag;
        out.form_tag = window_object_tag_for_self(ctx, tag);
        out.type_code = kWindowTypeCode;
    } else if (space == 0x16u || space == 0x26u) {
        out.unit_tag = tag;
        if (base_form_tag != 0) {
            out.form_tag = base_form_tag;  // 显式 `窗口.控件` 限定
        } else {
            // B130：优先按控件 TAG 反查静态所属窗口（含平铺程序集方法），
            // 找不到才回退到方法级（窗口程序集）反查。
            out.form_tag = window_object_tag_for_unit_tag(ctx, tag);
            if (out.form_tag == 0) {
                out.form_tag = window_object_tag_for_method(ctx);
            }
        }
        auto type = command_receiver_type_code(ctx, resolved, tag, expr);
        if (!type.ok()) return type.status();
        out.type_code = type.value();
    } else {
        return common::Status::failure(
            "codegen: member command " + command_label(*resolved.info) +
            " 的接收者 TAG 无法识别: 0x" + std::to_string(tag));
    }
    if (out.form_tag == 0) {
        return common::Status::failure(
            "codegen: member command " + command_label(*resolved.info) +
            " 的接收者 0x" + std::to_string(out.unit_tag) +
            " 找不到所属窗口对象 TAG（方法不在窗口程序集？）");
    }
    if (out.unit_tag == 0) {
        // 窗口自身 TAG 缺失时仍按对象 TAG 退化，库会明确报错；这里保留
        // 诊断便于定位。
        if (ctx.warnings != nullptr) {
            ctx.warnings->push_back(
                "codegen: member command " + command_label(*resolved.info) +
                " receiver 0x" + std::to_string(out.form_tag) +
                " has no self TAG; using 0");
        }
    }
    return out;
}

// 成员命令统一入口：确定接收者、从实参中剔除接收者、补 receiver MDATA。
common::Status prepare_member_call(Context& ctx,
                                   const ResolvedCommand& resolved,
                                   const ast::Range& raw_args,
                                   ast::ExprId receiver,
                                   std::uint32_t extra_index,
                                   ast::Range& call_args,
                                   MemberReceiver& out) {
    // 模块 .ec 的链式成员命令在导入期把占位 base 提升为 kids[0]；直接
    // `.e` 消费者路径未归一化时，占位 base 表示隐式 self，不能当接收者
    // 求值（否则报 unknown variable tag 0x0500FFFE）。
    if (receiver != 0 && is_placeholder_receiver_expr(ctx, receiver)) {
        receiver = 0;
    }
    call_args = call_argument_range(ctx, raw_args, receiver, extra_index);
    if (receiver == 0 && call_args.count > 0 &&
        call_args.begin < ctx.program.arena.expr_children.size()) {
        const ast::ExprId first =
            ctx.program.arena.expr_children[call_args.begin];
        if (receiver_expression_like(ctx, resolved, first)) {
            receiver = first;
            ++call_args.begin;
            --call_args.count;
        }
    }
    if (receiver != 0) {
        auto resolved_receiver =
            resolve_member_receiver_expr(ctx, resolved, receiver);
        if (!resolved_receiver.ok()) return resolved_receiver.status();
        out = resolved_receiver.value();
        return {};
    }
    // 隐式 self：窗口程序集方法里的 `销毁()` / `获取焦点()`。
    out.implicit_self = true;
    out.form_tag = window_object_tag_for_method(ctx);
    if (out.form_tag == 0) {
        return common::Status::failure(
            "codegen: member command " + command_label(*resolved.info) +
            " requires a receiver, but the method is not attached to a window");
    }
    out.unit_tag = window_self_tag_for_object(ctx, out.form_tag);
    out.type_code = kWindowTypeCode;
    return {};
}

// 发出一次 krnln 静态命令调用：
//   push args_ptr; push argc; push ret_ptr; call _krnln_fn<egName>
//   add esp,12
// 参数数组按源码顺序位于栈上，每个 MDATA_INF = {lo,hi,dt}（12B）。
common::Status emit_bin_concat_chain(Context& ctx, const ast::Range& kids) {
    ensure_bin_concat_helper(ctx);
    auto child_at = [&](std::uint32_t index) {
        return ctx.program.arena.expr_children[kids.begin + index];
    };
    if (auto status = emit_binary_operand(ctx, child_at(0)); !status.ok()) {
        return status;
    }
    bool acc_owned = ctx.expr_bin_owner == BinOwner::Owned;
    ctx.emitter.push_r32(Reg::eax);            // acc 指针
    ctx.emitter.push_imm32(acc_owned ? 1 : 0); // acc owned
    for (std::uint32_t i = 1; i < kids.count; ++i) {
        if (auto status = emit_binary_operand(ctx, child_at(i));
            !status.ok()) {
            return status;
        }
        const bool cur_owned = ctx.expr_bin_owner == BinOwner::Owned;
        // 栈：[acc_owned][acc]；保存 cur 后调用 concat(acc, cur)。
        ctx.emitter.mov_r32_r32(Reg::ecx, Reg::eax);          // cur
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, 4));  // acc
        ctx.emitter.sub_r32_imm32(Reg::esp, 16);
        ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::ecx);      // cur
        ctx.emitter.mov_mem_r32(mem(Reg::esp, 4), Reg::edx);   // acc
        ctx.emitter.push_r32(Reg::ecx);
        ctx.emitter.push_r32(Reg::edx);
        ctx.emitter.call_label(ctx.bin_concat_helper);
        ctx.emitter.add_r32_imm32(Reg::esp, 8);
        ctx.emitter.mov_mem_r32(mem(Reg::esp, 8), Reg::eax);   // result
        if (cur_owned) {
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
            emit_bin_free_eax(ctx);
        }
        if (acc_owned) {
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
            emit_bin_free_eax(ctx);
        }
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 8));
        ctx.emitter.add_r32_imm32(Reg::esp, 16);
        ctx.emitter.add_r32_imm32(Reg::esp, 8);  // 丢弃旧 acc/owned
        ctx.emitter.push_r32(Reg::eax);
        ctx.emitter.push_imm32(1);
        acc_owned = true;
    }
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
    ctx.emitter.add_r32_imm32(Reg::esp, 8);
    ctx.expr_bin_owner = BinOwner::Owned;
    ctx.expr_owner = TextOwner::None;
    return {};
}

// n 元内联运算符（`.e` 在实参数 != 2 时保留为 CallExpr）：
// 按左结合折叠，语义与 txt 解析出的 Binary 树一致。
common::Result<std::string_view> inline_text_constant_argument(
    Context& ctx, const ast::Range& args, const char* command) {
    if (args.count != 1 ||
        args.begin + args.count > ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            std::string("codegen: ") + command + " requires one argument");
    }
    const ast::Expr* arg =
        ast::expr_at(ctx.program, ctx.program.arena.expr_children[args.begin]);
    if (arg == nullptr || arg->kind != ast::ExprKind::Literal) {
        return common::Status::failure(
            std::string("codegen: ") + command +
            " 只接受文本常量参数（ECL 10151）");
    }
    const auto kind = static_cast<ast::LitKind>(arg->lit_kind);
    if (kind == ast::LitKind::Text) {
        return ast::string_at(ctx.program, arg->text);
    }
    if (kind == ast::LitKind::Const) {
        const ast::Ref* ref = ast::ref_at(ctx.program, arg->ref);
        const ast::ConstDecl* decl =
            ref != nullptr ? find_const_decl(ctx.program, ref->tag) : nullptr;
        if (decl != nullptr && decl->kind == ast::LitKind::Text) {
            return ast::string_at(ctx.program, decl->text);
        }
        if (decl != nullptr &&
            (decl->kind == ast::LitKind::Const ||
             decl->kind == ast::LitKind::ByteSet)) {
            return common::Status::failure(
                std::string("codegen: ") + command + " 的参数 \"" +
                std::string(ast::string_at(ctx.program, decl->name)) +
                "\" 是字节集常量，不能用于文本常量上下文（ECL 10151）");
        }
    }
    return common::Status::failure(
        std::string("codegen: ") + command +
        " 只接受文本常量参数（ECL 10151）");
}

// 取整数常量实参（取程序名称只接受整数常量，ECL 10155）。
common::Result<std::uint32_t> inline_int_constant_argument(
    Context& ctx, const ast::Range& args, const char* command) {
    if (args.count != 1 ||
        args.begin + args.count > ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            std::string("codegen: ") + command + " requires one argument");
    }
    const ast::Expr* arg =
        ast::expr_at(ctx.program, ctx.program.arena.expr_children[args.begin]);
    if (arg == nullptr || arg->kind != ast::ExprKind::Literal) {
        return common::Status::failure(
            std::string("codegen: ") + command +
            " 只接受整数常量参数（ECL 10155）");
    }
    // `.e` 段 5 的数值字面量统一是 double（含 1.0 这种整数常量）；
    // txt 路径可能是 Int。两者都接受，但 double 必须是整数值。
    const auto integral_value = [&command](
                                    ast::LitKind kind,
                                    std::uint64_t bits) -> common::Result<
        std::uint32_t> {
        if (kind == ast::LitKind::Int) {
            return static_cast<std::uint32_t>(bits & 0xFFFFFFFFu);
        }
        if (kind == ast::LitKind::Double) {
            double number = 0.0;
            std::memcpy(&number, &bits, sizeof(number));
            const double truncated = static_cast<double>(
                static_cast<std::int64_t>(number));
            if (number != truncated ||
                number < -2147483648.0 || number > 2147483647.0) {
                return common::Status::failure(
                    std::string("codegen: ") + command +
                    " 只接受整数常量参数（ECL 10155）");
            }
            return static_cast<std::uint32_t>(
                static_cast<std::int32_t>(number));
        }
        return common::Status::failure(
            std::string("codegen: ") + command +
            " 只接受整数常量参数（ECL 10155）");
    };
    const auto kind = static_cast<ast::LitKind>(arg->lit_kind);
    if (kind == ast::LitKind::Int || kind == ast::LitKind::Double) {
        return integral_value(kind, arg->value);
    }
    if (kind == ast::LitKind::Const) {
        const ast::Ref* ref = ast::ref_at(ctx.program, arg->ref);
        const ast::ConstDecl* decl =
            ref != nullptr ? find_const_decl(ctx.program, ref->tag) : nullptr;
        if (decl != nullptr &&
            (decl->kind == ast::LitKind::Int ||
             decl->kind == ast::LitKind::Double)) {
            return integral_value(decl->kind, decl->value);
        }
        if (decl != nullptr &&
            (decl->kind == ast::LitKind::Const ||
             decl->kind == ast::LitKind::ByteSet)) {
            return common::Status::failure(
                std::string("codegen: ") + command + " 的参数 \"" +
                std::string(ast::string_at(ctx.program, decl->name)) +
                "\" 是字节集常量，不能用于整数常量上下文（ECL 10155）");
        }
    }
    return common::Status::failure(
        std::string("codegen: ") + command +
        " 只接受整数常量参数（ECL 10155）");
}

// 十六进制/二进制文本常量 → 32 位整数（ECL 实测：按无符号累计、溢出即
// 无效；`ffffffff`=-1、32 个 1=-1）。
common::Result<std::uint32_t> parse_inline_numeric_text(
    std::string_view digits, std::uint32_t base, std::size_t max_digits,
    const char* command) {
    if (digits.empty() || digits.size() > max_digits) {
        return common::Status::failure(
            std::string("codegen: 为\"") + command +
            "\"命令所提供的文本常量参数无效（ECL 10152）");
    }
    std::uint32_t value = 0;
    for (char c : digits) {
        std::uint32_t digit = 0;
        if (c >= '0' && c <= '9') {
            digit = static_cast<std::uint32_t>(c - '0');
        } else if (base == 16 && c >= 'a' && c <= 'f') {
            digit = static_cast<std::uint32_t>(c - 'a' + 10);
        } else if (base == 16 && c >= 'A' && c <= 'F') {
            digit = static_cast<std::uint32_t>(c - 'A' + 10);
        } else {
            return common::Status::failure(
                std::string("codegen: 为\"") + command +
                "\"命令所提供的文本常量参数无效（ECL 10152）");
        }
        if (digit >= base) {
            return common::Status::failure(
                std::string("codegen: 为\"") + command +
                "\"命令所提供的文本常量参数无效（ECL 10152）");
        }
        value = value * base + digit;
    }
    return value;
}

common::Status machine_code_bytes(Context& ctx, ast::ExprId id,
                                  std::vector<std::uint8_t>& out) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr) {
        return common::Status::failure(
            "codegen: 置入代码 缺少机器码参数（ECL 10040）");
    }
    const auto push_literal_byte = [&out](const ast::Expr& element,
                                          const char* name) {
        const auto kind = static_cast<ast::LitKind>(element.lit_kind);
        if (kind == ast::LitKind::Int) {
            out.push_back(static_cast<std::uint8_t>(element.value & 0xFFu));
            return true;
        }
        if (kind == ast::LitKind::Bool) {
            out.push_back(static_cast<std::uint8_t>(
                element.value != 0 ? 1u : 0u));
            return true;
        }
        if (kind == ast::LitKind::Double) {
            double number = 0.0;
            std::memcpy(&number, &element.value, sizeof(number));
            out.push_back(static_cast<std::uint8_t>(
                static_cast<std::int64_t>(number)));
            return true;
        }
        (void)name;
        return false;
    };
    if (expr->kind == ast::ExprKind::Array) {
        if (expr->kids.begin + expr->kids.count >
            ctx.program.arena.expr_children.size()) {
            return common::Status::failure(
                "codegen: 置入代码 字节序列下标越界");
        }
        out.reserve(out.size() + expr->kids.count);
        for (std::uint32_t i = 0; i < expr->kids.count; ++i) {
            const ast::Expr* element = ast::expr_at(
                ctx.program,
                ctx.program.arena.expr_children[expr->kids.begin + i]);
            if (element == nullptr ||
                element->kind != ast::ExprKind::Literal ||
                !push_literal_byte(*element, "置入代码")) {
                return common::Status::failure(
                    "codegen: 置入代码 只接受数值字节集常量参数（ECL 10040）");
            }
        }
        return {};
    }
    if (expr->kind == ast::ExprKind::Literal) {
        const auto kind = static_cast<ast::LitKind>(expr->lit_kind);
        if (kind == ast::LitKind::ByteSet) {
            const ast::Ref* ref = ast::ref_at(ctx.program, expr->ref);
            const ast::ConstDecl* decl =
                ref != nullptr ? find_const_decl(ctx.program, ref->tag)
                               : nullptr;
            if (decl != nullptr && decl->bytes.count != 0) {
                if (decl->bytes.begin + decl->bytes.count >
                    ctx.program.arena.blobs.size()) {
                    return common::Status::failure(
                        "codegen: 置入代码 常量字节越界");
                }
                out.insert(out.end(),
                           ctx.program.arena.blobs.begin() +
                               decl->bytes.begin,
                           ctx.program.arena.blobs.begin() +
                               decl->bytes.begin + decl->bytes.count);
                return {};
            }
        }
    }
    // ECL 1.2.5.7 实测（P6/P6B）：非字节集实参（数值/文本/逻辑/日期
    // 字面量、变量引用、任意非数组表达式）编译成功且**完全不发射、不
    // 求值**——整条 `置入代码` 是 no-op（反汇编无 push/mov，无副作用）。
    // 数组字面量仍保持上方“数值常量元素”约束（ECL 对 `{x}` 未实测）。
    out.clear();
    return {};
}

}  // namespace
std::string library_short_name(const Context& ctx, std::uint16_t lib) {
    if (lib < ctx.program.libraries.size()) {
        const std::string name =
            std::string(ast::string_at(ctx.program, ctx.program.libraries[lib]));
        if (!name.empty()) return name;
    }
    return "krnln";
}

// Ref → 库短名：模块私有库（消费者库表未声明）优先使用内部模块库表。
// 返回空表示既不在消费者库表也不在模块库表，调用方必须给出明确错误，
// 不得回退 "krnln"。
std::string library_short_name(const Context& ctx, const ast::Ref& ref) {
    if (ref.module_lib != ast::kNoModuleLibrary &&
        ref.module_lib < ctx.program.module_libraries.size()) {
        const std::string name(ast::string_at(
            ctx.program, ctx.program.module_libraries[ref.module_lib]));
        if (!name.empty()) return name;
    }
    if (ref.lib >= ctx.program.libraries.size() &&
        ref.module_lib != ast::kNoModuleLibrary) {
        return {};
    }
    return library_short_name(ctx, ref.lib);
}

common::Status ensure_krnln(Context& ctx, std::uint16_t lib) {
    const std::string short_name = library_short_name(ctx, lib);
    if (short_name != "krnln") {
        return common::Status::failure(
            "codegen not implemented for library command from " + short_name);
    }
    if (ctx.krnln_loaded) {
        return ctx.krnln != nullptr
                   ? common::Status{}
                   : common::Status::failure(
                         "codegen: krnln metadata is unavailable");
    }
    ctx.krnln_loaded = true;
    // P1.2：跨方法共享 krnln 元数据指针，避免每方法 locate_library/
    // load_library（libmeta 全局缓存命中仍需文件探测与加锁）。
    if (const auto found = ctx.shared->static_meta.find("krnln");
        found != ctx.shared->static_meta.end() && found->second != nullptr) {
        ctx.krnln = found->second;
        return {};
    }
    auto loaded = libmeta::load_library(short_name);
    if (!loaded.ok()) {
        // 不缓存失败，保持原有逐方法诊断文本（并重试文件探测）。
        return common::Status::failure(
            "codegen: cannot load krnln metadata: " +
            loaded.status().to_string());
    }
    ctx.krnln = loaded.value().get();
    ctx.shared->static_meta.emplace("krnln", ctx.krnln);
    return {};
}

std::string command_label(const libmeta::CommandInfo& command) {
    return command.name.empty() ? ("#" + std::to_string(command.index))
                                : command.name;
}

common::Result<std::string> krnln_static_command_symbol_impl(
    const libmeta::LibraryInfo& info, std::uint32_t command_index) {
    if (command_index >= info.commands.size()) {
        return common::Status::failure(
            "codegen: krnln command index out of range: " +
            std::to_string(command_index));
    }
    const libmeta::CommandInfo& command = info.commands[command_index];
    const bool callable = command.reserved == 0 ||
                          (command.reserved >= 0x83E8u &&
                           command.reserved <= 0x83EEu);
    if (!callable || !command.has_impl) {
        return common::Status::failure(
            "codegen: krnln command " + command_label(command) +
            " 不可调用（reserved=" + std::to_string(command.reserved) + "）");
    }
    if (command.eg_name.empty()) {
        return common::Status::failure(
            "codegen: krnln command " + command_label(command) +
            " 缺少 egName");
    }
    if (command.is_member()) {
        return member_static_symbol(info, command);
    }
    const std::string candidate = static_symbol_for(command);
    constexpr std::string_view kPrefix = "_krnln_fn";
    if (candidate.compare(0, kPrefix.size(), kPrefix) != 0) {
        return candidate;
    }
    auto resolved = resolve_static_command_symbol(
        "krnln", candidate.substr(kPrefix.size()), command_label(command));
    if (!resolved.ok()) return resolved.status();
    return resolved.value().symbol;
}

// W22a2：AST ref.lib → 动态库描述（按短名匹配；大小写不敏感）。
common::Result<const libmeta::LibraryInfo*> static_library_metadata(
    Context& ctx, const std::string& short_name) {
    if (const auto cached = ctx.shared->static_meta.find(short_name);
        cached != ctx.shared->static_meta.end() && cached->second != nullptr) {
        return cached->second;
    }
    auto loaded = libmeta::load_library(short_name);
    if (!loaded.ok()) {
        return common::Status::failure(
            "codegen: 无法读取支持库 \"" + short_name + "\" 的元数据: " +
            loaded.status().to_string() +
            "（静态命令需要 .fne 提供命令名/参数/返回类型；请检查 "
            "ET_LIB_DIR、工程目录或 D:\\e\\lib）");
    }
    const libmeta::LibraryInfo* info = loaded.value().get();
    ctx.shared->static_meta[short_name] = info;
    return info;
}

// 当前引用是否属于核心库（Core 或显式 Lib(krnln)）。只有 krnln 命令
// 进入 lib0_cmdfuncs / _krnl_MCallKrnlLibCmd 的索引 ABI。
bool is_unit_result_command(const Context& ctx, const ast::Ref& ref) {
    if (!is_krnln_reference(ctx, ref)) return false;
    return ref.tag == kCommandGetSpecTagUnit ||
           ref.tag == kCommandGetEventUnit ||
           ref.tag == kCommandGetFoundUnit;
}

// W37：发布期调试裁剪分类（docs/reference/debug-commands.md §0/§4）。
// 本轮只做发布期规则；调试模式（W37 后续）在此返回 None 即可。
const libmeta::LibraryInfo* library_metadata_for_ref(Context& ctx,
                                                     const ast::Ref& ref) {
    if (ref.kind == ast::RefKind::Core) {
        if (is_inline_operator(ref.tag)) return nullptr;
        if (!ensure_krnln(ctx, ref.lib).ok()) return nullptr;
        return ctx.krnln;
    }
    if (ref.kind != ast::RefKind::Lib) return nullptr;
    // 动态库（.fne 运行期加载）走已有的按需元数据通道。
    if (const DynamicCallLibrary* dynamic = find_dynamic_library(ctx, ref);
        dynamic != nullptr) {
        auto metadata = dynamic_library_metadata(ctx, *dynamic);
        return metadata.ok() ? metadata.value() : nullptr;
    }
    const std::string name = library_short_name(ctx, ref);
    if (name == "krnln") {
        if (!ensure_krnln(ctx, ref.lib).ok()) return nullptr;
        return ctx.krnln;
    }
    // 非 krnln 静态库（如 spec）：按需读取本机 .fne/.fnr，进程内缓存。
    if (const auto cached = ctx.shared->static_meta.find(name);
        cached != ctx.shared->static_meta.end()) {
        return cached->second;
    }
    auto loaded = libmeta::load_library(name);
    const libmeta::LibraryInfo* info =
        loaded.ok() ? loaded.value().get() : nullptr;
    ctx.shared->static_meta.emplace(name, info);
    return info;
}

ReleaseTrim classify_release_trim(Context& ctx, const ast::Ref& ref) {
    const libmeta::LibraryInfo* info = library_metadata_for_ref(ctx, ref);
    if (info == nullptr || ref.tag >= info->commands.size()) {
        return ReleaseTrim::None;
    }
    const libmeta::CommandInfo& command = info->commands[ref.tag];
    // reserved 是 krnln 内建语义表；只对 krnln 生效，且必须无库实现。
    const bool krnln = ref.kind == ast::RefKind::Core ||
                       library_short_name(ctx, ref) == "krnln";
    return classify_command_release_trim(command, krnln,
                                          ctx.options.debug_build);
}

// W37-P1：调试版 krnln 调试命令 → ecxx 运行期桩符号（docs/reference/
// debug-mode-research.md §6.2/§7.2）。只有库短名 + egName 精确匹配且命令带
// state bit4（发布期禁用）才改道；其余命令保持原库调用路径。
// W37-P3：`调试输出`（spec Trace）不自建格式化，走普通支持库命令解析，
// 由 spec 自身实现输出（静态 `_spec_fn_Global_Trace`）；因此不在此映射。
// 失败/不匹配返回 nullptr，由 resolve_library_command 给出原诊断。
const char* debug_runtime_symbol(Context& ctx, const ast::Ref& ref,
                                 const libmeta::CommandInfo** out_command,
                                 const libmeta::LibraryInfo** out_library) {
    if (!ctx.options.debug_build) return nullptr;
    // 批 81（C81-1b）：LinkImage（独立 exe/DLL）没有链接 `_ecxx_debug_*`
    // COFF 运行期桩；调试命令保持在 LinkImage 库调用路径（help 向量）。
    if (ctx.options.call_abi == CallAbi::kLinkImage) return nullptr;
    if (ref.kind != ast::RefKind::Core && ref.kind != ast::RefKind::Lib) {
        return nullptr;
    }
    const libmeta::LibraryInfo* info = library_metadata_for_ref(ctx, ref);
    if (info == nullptr || ref.tag >= info->commands.size()) return nullptr;
    const libmeta::CommandInfo& command = info->commands[ref.tag];
    if (!command.disabled_in_release()) return nullptr;
    if (library_short_name(ctx, ref) != "krnln") return nullptr;
    const char* symbol = nullptr;
    if (command.eg_name == "OutputDebugText") {
        symbol = "_ecxx_debug_output_text";
    } else if (command.eg_name == "stop") {
        symbol = "_ecxx_debug_pause";
    } else if (command.eg_name == "assert") {
        symbol = "_ecxx_debug_assert";
    } else if (command.eg_name == "ViewObjInf") {
        // 成员命令：调试版不弹对话框，只输出一行提示。
        symbol = "_ecxx_debug_view";
    }
    if (symbol == nullptr) return nullptr;
    if (out_command != nullptr) *out_command = &command;
    if (out_library != nullptr) *out_library = info;
    return symbol;
}

// C91-0(a)：LinkImage + `--debug-build` 下 `暂停`(198)/`检查`(199) 的真实
// krnln 实现会先 OutputDebugString 再执行 `int3`；无调试器时断点异常会
// 终止进程（b86-debug-linkimage §6.3/§7）。这里改发一条 197
// `输出调试文本` 后继续，保持“调试命令不裁剪、不回退 COFF `_ecxx_debug_*`
// 桩”。静态调试自 2026-12-04 起被 CLI 拒绝（`--static` 与 `--debug-build`
// 互斥）；COFF 路径仅保留给内部 codegen 测试，不再由 exe 命令进入。
// 443 的 eg_name 也是 "stop"，必须按命令下标区分。
bool link_image_debug_command(Context& ctx, const ast::Ref& ref,
                              const libmeta::CommandInfo** out_command) {
    if (!ctx.options.debug_build) return false;
    if (ctx.options.call_abi != CallAbi::kLinkImage) return false;
    if (ref.kind != ast::RefKind::Core && ref.kind != ast::RefKind::Lib) {
        return false;
    }
    const libmeta::LibraryInfo* info = library_metadata_for_ref(ctx, ref);
    if (info == nullptr || ref.tag >= info->commands.size()) return false;
    if (library_short_name(ctx, ref) != "krnln") return false;
    const libmeta::CommandInfo& command = info->commands[ref.tag];
    if (command.index != 198u && command.index != 199u) return false;
    if (out_command != nullptr) *out_command = &command;
    return true;
}

// LinkImage ABI 的 `输出调试文本`(197)：
//   sub esp,12; MDATA{lo=GBK char*, hi=0, dt=0x80000004}; push 1;
//   mov ebx,197*4; call help+0x0C; add esp,16
// 197 自身在文本前加 `* `、末尾加 CRLF（与 krnln 198/199 的 ODS 输出同型）。
common::Status emit_link_image_debug_output_text(Context& ctx,
                                                 std::string_view message) {
    if (auto status = emit_gbk_text_constant(ctx, message); !status.ok()) {
        return status;
    }
    X86Emitter& emitter = ctx.emitter;
    emitter.sub_r32_imm32(Reg::esp, 12);
    emitter.mov_mem_r32(mem(Reg::esp, 0), Reg::eax);
    emitter.mov_mem_imm32(mem(Reg::esp, 4), 0);
    emitter.mov_mem_imm32(mem(Reg::esp, 8), 0x80000004u);
    emitter.push_imm8(1);
    emitter.mov_r32_imm32(Reg::ebx, 197 * 4);
    emit_extern_call(ctx, "_krnl_MCallKrnlLibCmd");
    emitter.add_r32_imm32(Reg::esp, 16);
    return {};
}

// C91-0(a)：`暂停` 直接输出一行并继续；`检查` 先求值条件，真→无动作，
// 假→输出一行并继续。消息文本不带 197 自动添加的前导 `* `，但保留
// krnln 字面量里的尾随 ` *`，使最终 ODS 行与 198/199 一致。
common::Status emit_link_image_debug_command(
    Context& ctx, const libmeta::CommandInfo& command,
    const ast::Range& raw_args, bool need_value, ValueType* result_type) {
    const CommandReturn returns = map_command_return(command.ret_type);
    if (need_value && (!returns.has_value || !returns.supported)) {
        return common::Status::failure(
            "codegen not implemented for library command " +
            command_label(command) + " as expression (return type 0x" +
            std::to_string(returns.dt) + ")");
    }
    if (raw_args.count > static_cast<std::uint32_t>(command.arg_count)) {
        return common::Status::failure(
            "codegen: too many arguments for library command " +
            command_label(command) + " (expected " +
            std::to_string(command.arg_count) + ", got " +
            std::to_string(raw_args.count) + ")");
    }
    if (command.index == 198u) {  // 暂停
        return emit_link_image_debug_output_text(
            ctx, "程序执行被“暂停”命令所中断 *");
    }
    // 检查：与 emit_condition 同口径求值（double/float 归一为布尔）。
    ast::ExprId condition = 0;
    if (raw_args.count != 0) {
        if (raw_args.begin >= ctx.program.arena.expr_children.size()) {
            return common::Status::failure(
                "codegen: library call argument index out of range");
        }
        condition = ctx.program.arena.expr_children[raw_args.begin];
    }
    if (condition == 0) {
        ctx.emitter.mov_r32_imm32(Reg::eax, 0);
    } else if (auto status = emit_expr(ctx, condition, 0); !status.ok()) {
        return status;
    }
    const ValueType type =
        condition == 0 ? ValueType::Int : type_of(ctx, condition);
    if (type == ValueType::Statement) {
        return common::Status::failure(
            "codegen: 语句型（条件语句型）不能作为条件表达式"
            "（不复刻 ECL 1.2.5.7 只测 EAX 的缺陷）");
    }
    if (type == ValueType::Double || type == ValueType::Float) {
        emit_normalize_bool(ctx, type);
    }
    const LabelId done = ctx.emitter.create_label();
    ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
    ctx.emitter.jcc_label(Condition::ne, done);
    if (auto status = emit_link_image_debug_output_text(
            ctx, "执行“检查”命令时不能满足检查条件 *");
        !status.ok()) {
        return status;
    }
    ctx.emitter.bind_label(done);
    return {};
}

// W20c1 阶段 0：spec 的 `取变量地址`(1) / `取变量数据地址`(3) 后端内联。
// ECL 中这两条是 spec 库命令；ecxx 不调用 spec_static.lib 符号，而是按
// 统一地址抽象直接算出地址。识别需要同时覆盖两条 AST 来源：
//   txt 工程：Ref.name 就是命令名（"取变量地址"…），ref.lib 指向 spec；
//   .e 工程：Ref.name 是**库短名**（"spec"），命令名只能查 libmeta。
// 只接受 spec 库，避免同名第三方/核心命令被误内联。
VariableAddressKind variable_address_command(Context& ctx,
                                             const ast::Ref& ref) {
    if (ref.kind != ast::RefKind::Lib) return VariableAddressKind::None;
    if (library_short_name(ctx, ref) != "spec") {
        return VariableAddressKind::None;
    }
    if (ref.name != 0) {
        const std::string_view name =
            ast::string_at(ctx.program, ref.name);
        if (name == "取变量地址") return VariableAddressKind::Variable;
        if (name == "取变量数据地址") return VariableAddressKind::Data;
    }
    // .e 来源：Ref.name 为库短名，命令名来自 spec 元数据（进程内缓存）。
    const libmeta::LibraryInfo* info = library_metadata_for_ref(ctx, ref);
    if (info == nullptr || ref.tag >= info->commands.size()) {
        return VariableAddressKind::None;
    }
    const std::string& name = info->commands[ref.tag].name;
    if (name == "取变量地址") return VariableAddressKind::Variable;
    if (name == "取变量数据地址") return VariableAddressKind::Data;
    return VariableAddressKind::None;
}

// 引用所属库的运行期类型码高 16 位（`(lib_high<<16)|type_index+1`）。
// 与 method_codegen_member.cpp 的 expression_type_code 打包规则一致。
std::uint32_t ref_library_type_high(const ast::Ref& ref) {
    if (ref.kind == ast::RefKind::Core) return 1;
    if (ref.module_lib != ast::kNoModuleLibrary) {
        return kModuleLibTypeBase + ref.module_lib;
    }
    return static_cast<std::uint32_t>(ref.lib) + 1u;
}

// 库命令返回「元素型支持库对象」（例如 eGrid `取单元格矩形` ret=8 →
// EGridRect）：库在调用内用 notify 2024 分配 sizeof(type) 块并写入
// pRet.lo，所有权归调用方（docs/reference/remaining-ui-return-abi.md §1）。
// map_command_return 只看到裸类型码，无法判断是否为元素类型，必须在此按
// 命令所属库的类型表确认。只放行第三方/模块库（high >= 2）：krnln 的系统
// 类型（Variant/对象/字体等）已有各自语义。
void apply_element_struct_return(CommandReturn& returns,
                                 const libmeta::LibraryInfo& library,
                                 std::uint32_t high) {
    if (returns.supported || high < 2u) return;
    const std::uint32_t code = returns.dt;
    if (code == 0 || code > library.types.size()) return;
    const libmeta::DataTypeInfo& type = library.types[code - 1u];
    if ((type.state & (1u << 22)) != 0 || (type.state & 0x40u) != 0) {
        return;  // 枚举/组件型对象不是块返回
    }
    if (type.element_count <= 0 && type.elements.empty()) return;
    returns.type = ValueType::Struct;
    returns.has_value = true;
    returns.supported = true;
    // ECL：pRet.hi/dt 保持 0，只有 lo 是新块指针（MCallLibCmd 预清零）。
    returns.dt = 0;
    returns.type_code = (high << 16) | code;
}

// 库命令返回「组件型支持库对象」（LDT_WIN_UNIT，state bit6，例如 eDB
// `记录集.取连接` ret=1）。ECL OBJ 实测（component-return-remaining.md §4）：
// `_krnl_MCallLibCmd` 的 12B pRet = {lo=obj@0, hi=unit@4, dt=0@8}；库只写
// lo/hi，dt 保持 0；库不分配 8B 块，调用方赋值/丢弃都不释放（借用句柄）。
// 只放行第三方/模块库（high >= 2）：krnln high=1（窗口/控件）已有独立语义。
void apply_component_return(CommandReturn& returns,
                            const libmeta::LibraryInfo& library,
                            std::uint32_t high) {
    if (returns.supported || high < 2u) return;
    const std::uint32_t code = returns.dt;
    if (code == 0 || code > library.types.size()) return;
    const libmeta::DataTypeInfo& type = library.types[code - 1u];
    if ((type.state & (1u << 22)) != 0) return;  // 枚举
    if ((type.state & 0x40u) == 0) return;       // 不是 LDT_WIN_UNIT
    returns.type = ValueType::Int;  // 8B 组件值，不是 4B 标量
    returns.has_value = true;
    returns.supported = true;
    returns.returns_component = true;
    // ECL 实测：组件返回的 pRet.dt 保持 0（不得写库类型码）；类型由
    // 编译期元数据/expression_type_code 决定。
    returns.dt = 0;
    returns.type_code = (high << 16) | code;
}

// 第三方/模块库「盒式对象」返回（元素/组件/枚举之外的库类型，例如 e2ee
// `存取列表`/`存取键值表`/`网站服务器`）：元数据的裸 ret_type 是类型表
// 下标 +1。ECL LinkImage 调用只在 eax 取 4B 不透明对象块指针，与
// `data_layout.cpp` 的 is_library_box 变量同型；因此按 Int 同宽建模，
// 与 map_command_return 的 case 0x4 一致，dt 保留裸类型码。具体所有权/
// 释放语义未确证（记 backlog），不参与文本释放。
// 只放行第三方/模块库（high >= 2）；krnln（high==1）系统类型保持既有语义。
void apply_boxed_object_return(CommandReturn& returns,
                               const libmeta::LibraryInfo& library,
                               std::uint32_t high) {
    if (returns.supported || high < 2u) return;
    const std::uint32_t code = returns.dt;
    if (code == 0 || code > library.types.size()) return;
    const libmeta::DataTypeInfo& type = library.types[code - 1u];
    if ((type.state & (1u << 22)) != 0) return;  // 枚举
    if ((type.state & 0x40u) != 0) return;       // 组件型（LDT_WIN_UNIT）
    if (type.element_count > 0 || !type.elements.empty()) return;  // 元素型
    returns.type = ValueType::Int;
    returns.has_value = true;
    returns.supported = true;
    returns.dt = code;
}

// W22a2 动态库命令实参白名单：只放行与静态路径共用同一 12B MDATA 编组
// 的标量/文本/字节集/通用型/语句型/长整数/本库类型。B26 日期时间型
// （0x80000003）由下方 `declared == kDtDate && type == Double` 写成
// 8B double 槽并回填 dt；长整数型（0x80000401）复用同一 Long 8B 槽
// （ECL 动态 rocket_support `原子计数.创建/加上并取` 实测与 ecxx 输出
// `真|10000000000` 一致）。动态路径只需在此放行；数组/引用/结构/函数
// 指针等未验证类型仍明确报未实现，不猜测 ABI。
bool dynamic_argument_type_supported(std::uint32_t declared_type) {
    const bool own_library_type =
        declared_type != 0 && (declared_type >> 16) == 0;
    return declared_type == 0 || declared_type == kDtInt ||
           declared_type == kDtBool || declared_type == kDtDouble ||
           declared_type == kDtFloat || declared_type == kDtText ||
           declared_type == kDtBin || declared_type == kDtAll ||
           declared_type == kDtStatement || declared_type == kDtDate ||
           declared_type == kDtInt64 || own_library_type;
}

// 静态命令符号缓存键：模块私有库的 ref.lib 都是 0xFFFF 哨兵，必须把
// module_lib 混入键，否则 dp1/commobj 等同下标命令会互相命中。
common::Result<ResolvedCommand> resolve_library_command(
    Context& ctx, const ast::Ref& ref) {
    if (ref.kind != ast::RefKind::Core && ref.kind != ast::RefKind::Lib) {
        return common::Status::failure(
            std::string("codegen not implemented for call reference ") +
            ast::ref_kind_name(ref.kind));
    }
    if (ref.kind == ast::RefKind::Core && is_inline_operator(ref.tag)) {
        return common::Status::failure(
            "codegen: inline operator is not a library command");
    }
    // W22a2：非 krnln 的动态库命令：不生成静态符号，走 ecxx_dyn_call。
    // RefKind::Lib 才可能是动态库；Core 始终是 krnln。
    if (ref.kind == ast::RefKind::Lib) {
        // 模块导入对“消费者库表外、且无法登记到内部模块库表”的库保留
        // 0xFFFF 哨兵。library_short_name 对越界下标回退 "krnln"，必须
        // 在这里拦截，否则命令下标会被错误解释成 krnln 同名表项——client
        // 的 `dp1#4 解密` 曾被误报为 `判断循环尾 (reserved=5)`。
        // module_lib 有效时（消费者未声明但本机已安装）走内部模块库表。
        if (ref.module_lib == ast::kNoModuleLibrary &&
            ref.lib >= ctx.program.libraries.size()) {
            const std::string name(ast::string_at(ctx.program, ref.name));
            return common::Status::failure(
                "codegen: 支持库索引 " + std::to_string(ref.lib) +
                " 不在工程库表内（模块声明库 \"" + name + "\" 命令 " +
                std::to_string(ref.tag) + "），无法解析");
        }
        if (const DynamicCallLibrary* dynamic = find_dynamic_library(ctx, ref);
            dynamic != nullptr) {
            auto metadata = dynamic_library_metadata(ctx, *dynamic);
            if (!metadata.ok()) return metadata.status();
            const libmeta::LibraryInfo* info = metadata.value();
            if (ref.tag >= info->commands.size()) {
                return common::Status::failure(
                    "codegen: dynamic command index out of range: " +
                    std::to_string(ref.tag));
            }
            const libmeta::CommandInfo& command = info->commands[ref.tag];
            // 成员命令（category=-1）同样走库调用；接收者 MDATA 由
            // emit_library_call 统一编组（argc=声明数+1）。
            if (command.reserved != 0 || !command.has_impl) {
                return common::Status::failure(
                    "codegen not implemented for dynamic library command " +
                    command_label(command) + " (reserved=" +
                    std::to_string(command.reserved) + ")");
            }
            ResolvedCommand result;
            result.info = &command;
            result.library = info;
            result.lib_index = ref.lib;
            result.dynamic = true;
            result.dynamic_lib_id = dynamic->lib_id;
            result.returns = map_command_return(command.ret_type);
            apply_element_struct_return(result.returns, *info,
                                        ref_library_type_high(ref));
            apply_component_return(result.returns, *info,
                                   ref_library_type_high(ref));
            apply_boxed_object_return(result.returns, *info,
                                      ref_library_type_high(ref));
            return result;
        }
        // W22b：非 krnln 静态支持库。命令名/参数/返回类型全部来自本机
        // `.fne/.fnr` 元数据，静态入口符号从对应 `<短名>_static.lib` 的
        // ar 符号表按通用命名规则解析；不做库名特判。
        const std::string short_name = library_short_name(ctx, ref);
        if (short_name.empty()) {
            const std::string name(ast::string_at(ctx.program, ref.name));
            return common::Status::failure(
                "codegen: 模块声明库 \"" + name + "\" 命令 " +
                std::to_string(ref.tag) +
                " 无法解析（内部模块库表下标无效）");
        }
        if (short_name != "krnln") {
            auto metadata = static_library_metadata(ctx, short_name);
            if (!metadata.ok()) return metadata.status();
            const libmeta::LibraryInfo* info = metadata.value();
            if (ref.tag >= info->commands.size()) {
                return common::Status::failure(
                    "codegen: 支持库 \"" + short_name +
                    "\" 命令下标越界: " + std::to_string(ref.tag) +
                    "（命令数 " + std::to_string(info->commands.size()) +
                    "）");
            }
            const libmeta::CommandInfo& command = info->commands[ref.tag];
            if (!command.has_impl) {
                return common::Status::failure(
                    "codegen: 支持库 \"" + short_name + "\" 命令 \"" +
                    command_label(command) +
                    "\" 未提供实现（m_pCmdsFunc 为空），不能生成调用");
            }
            ResolvedCommand result;
            result.info = &command;
            result.library = info;
            result.lib_index = ref.lib;
            // LinkImage/EPK 走 `_krnl_MCallLibCmd`（运行期按库描述表加
            // 载 .fne），不需要静态入口符号；此时不得要求
            // `<短名>_static.lib` 存在（ECL 的 EPK 同样只依赖 .fne）。
            // 元数据读取与 has_impl 校验已在上面完成。
            if (ctx.options.call_abi != CallAbi::kLinkImage) {
                const std::uint64_t key = command_cache_key(ref);
                if (const auto cached =
                        ctx.shared->command_symbol_cache.find(key);
                    cached != ctx.shared->command_symbol_cache.end()) {
                    result.symbol = cached->second;
                } else {
                    // 官方静态编译规则：优先使用动态库 notify 14 返回的
                    // 命令函数名；旧库未实现通知 14 时才按 egName 推导。
                    std::string preferred_name;
                    if (info->static_notify_ok &&
                        command.index <
                            info->static_command_function_names.size()) {
                        preferred_name =
                            info->static_command_function_names[command.index];
                    }
                    auto resolved_symbol = resolve_static_command_symbol(
                        short_name, command.eg_name, command_label(command),
                        preferred_name);
                    if (!resolved_symbol.ok()) {
                        return common::Status::failure(
                            "codegen: " +
                            resolved_symbol.status().to_string());
                    }
                    const auto inserted =
                        ctx.shared->command_symbol_cache.emplace(
                            key, std::move(resolved_symbol.value().symbol));
                    result.symbol = inserted.first->second;
                }
            }
            result.returns = map_command_return(command.ret_type);
            apply_element_struct_return(result.returns, *info,
                                        ref_library_type_high(ref));
            apply_component_return(result.returns, *info,
                                   ref_library_type_high(ref));
            apply_boxed_object_return(result.returns, *info,
                                      ref_library_type_high(ref));
            return result;
        }
    }
    if (auto status = ensure_krnln(ctx, ref.lib); !status.ok()) {
        return status;
    }
    if (ctx.krnln == nullptr || ref.tag >= ctx.krnln->commands.size()) {
        return common::Status::failure(
            "codegen: krnln command index out of range: " +
            std::to_string(ref.tag));
    }
    const libmeta::CommandInfo& command = ctx.krnln->commands[ref.tag];
    const bool callable = command.reserved == 0 ||
                          (command.reserved >= 0x83E8u &&
                           command.reserved <= 0x83EEu);
    if (!callable || !command.has_impl) {
        return common::Status::failure(
            "codegen not implemented for library command " +
            command_label(command) + " (reserved=" +
            std::to_string(command.reserved) + ")");
    }
    if (command.eg_name.empty()) {
        return common::Status::failure(
            "codegen not implemented for library command " +
            command_label(command) + " (empty egName)");
    }
    ResolvedCommand result;
    result.info = &command;
    result.library = ctx.krnln;
    result.lib_index = ref.kind == ast::RefKind::Core ? 0u : ref.lib;
    const std::uint64_t key = command_cache_key(ref);
    if (const auto cached = ctx.shared->command_symbol_cache.find(key);
        cached != ctx.shared->command_symbol_cache.end()) {
        result.symbol = cached->second;
    } else if (command.is_member()) {
        auto symbol = member_static_symbol(*ctx.krnln, command);
        if (!symbol.ok()) return symbol.status();
        const auto inserted = ctx.shared->command_symbol_cache.emplace(
            key, std::move(symbol.value()));
        result.symbol = inserted.first->second;
    } else {
        const auto inserted = ctx.shared->command_symbol_cache.emplace(
            key, static_symbol_for(command));
        result.symbol = inserted.first->second;
    }
    result.returns = map_command_return(command.ret_type);
    apply_element_struct_return(result.returns, *ctx.krnln,
                                ref_library_type_high(ref));
    apply_component_return(result.returns, *ctx.krnln,
                           ref_library_type_high(ref));
    apply_boxed_object_return(result.returns, *ctx.krnln,
                              ref_library_type_high(ref));
    return result;
}

SupportObjectKind support_object_kind(Context& ctx, std::uint32_t type_code) {
    type_code &= ~0x20000000u;
    const auto cached = ctx.support_kind_cache.find(type_code);
    if (cached != ctx.support_kind_cache.end()) return cached->second;
    SupportObjectKind kind = SupportObjectKind::None;
    // krnln「菜单」= 0x00010003（类型下标 2）：元数据 state 没有 LDT_WIN_UNIT
    // bit6，但 ECL OBJ 实测其值语义与窗口/控件一致——8B {obj,unit}、
    // 整体赋值按 8B 浅拷贝。与 data_layout.cpp `is_component_support_field`
    // 的特判保持一致；否则 `结构.菜单字段 ＝ 菜单参数` 会退化成 4B→8B
    // 整数符号扩展赋值，unit 半部被清零（真实样本切页 MWriteProperty
    // unit=0 → krnln 0x10066155 AV）。
    if ((((type_code >> 16) & 0xFFFFu) == 1u) &&
        ((type_code & 0xFFFFu) == 3u)) {
        kind = SupportObjectKind::Component;
        ctx.support_kind_cache.emplace(type_code, kind);
        return kind;
    }
    if (plausible_library_type_code(type_code)) {
        const std::uint32_t low = type_code & 0xFFFFu;
        const std::string short_name =
            type_code_library_short_name(ctx, type_code);
        // P1.2：复用会话级 static_meta（按短名缓存 LibraryInfo 指针）。
        auto loaded = static_library_metadata(ctx, short_name);
        if (loaded.ok()) {
            const libmeta::LibraryInfo& library = *loaded.value();
            const std::uint32_t type_index = low - 1u;
            if (type_index < library.types.size()) {
                const libmeta::DataTypeInfo& type =
                    library.types[type_index];
                if ((type.state & (1u << 22)) != 0) {
                    kind = SupportObjectKind::Enum;
                } else if ((type.state & 0x40u) != 0) {
                    kind = SupportObjectKind::Component;
                } else if (type.element_count > 0 ||
                           !type.elements.empty()) {
                    kind = SupportObjectKind::Element;
                }
            }
        }
    }
    ctx.support_kind_cache.emplace(type_code, kind);
    return kind;
}

// 第三方/模块库「盒式对象」（LDT_NONE，无元素/非枚举/非组件；如 e2ee
// `存取键值表`/`存取列表`、rocket_support JSON 对象）：脚本侧 4B 不透明
// 指针槽。ECL 把它传给 `通用型`/`取对象类型`/`取运行时数据类型` 时按
// 实际库类型码编组 MDATA（dt=(lib+1)<<16|type_index+1，hi=0），不能按
// 普通整数 0x80000301 传（否则取对象类型为空、取运行时数据类型错为 -2147482879）。
bool is_boxed_support_object(Context& ctx, std::uint32_t type_code) {
    const std::uint32_t code = type_code & ~0x20000000u;
    if (!plausible_library_type_code(code)) return false;
    const std::uint32_t high = (code >> 16) & 0xFFFFu;
    const bool third_party = (high >= 2u && high <= 0x100u) ||
                             (high >= kModuleLibTypeBase && high < 0x8000u);
    if (!third_party) return false;
    const std::uint32_t low = code & 0xFFFFu;
    if (low == 0) return false;
    const std::string short_name = type_code_library_short_name(ctx, code);
    if (short_name.empty()) return false;
    auto loaded = static_library_metadata(ctx, short_name);
    if (!loaded.ok()) return false;
    const libmeta::LibraryInfo& library = *loaded.value();
    const std::uint32_t type_index = low - 1u;
    if (type_index >= library.types.size()) return false;
    const libmeta::DataTypeInfo& type = library.types[type_index];
    if ((type.state & (1u << 22)) != 0) return false;  // 枚举
    if ((type.state & 0x40u) != 0) return false;       // 组件
    if (type.element_count > 0 || !type.elements.empty()) return false;
    return true;
}

// 组件型支持库对象（LDT_WIN_UNIT，state bit6）的 8B {obj,unit} 值语义判定。
// krnln `high=1`（窗口/控件）与第三方库/模块私有库同协议：ECL OBJ 实测
// EDX:EAX = {obj, unit}、无隐藏返回槽、普通 `ret`（docs/reference/
// krnln-window-return-abi.md §0.1、§2.1）。krnln 菜单（0x00010003）虽然没有
// bit6，但按 8B {obj,unit} 值语义处理（support_object_kind 特判）。
bool type_is_support_component(Context& ctx, std::uint32_t type_code) {
    const std::uint32_t code = type_code & ~0x20000000u;
    if (code == 0) return false;
    if (ctx.data_layout.find_struct(code) != nullptr ||
        ctx.data_layout.find_class(code) != nullptr) {
        return false;
    }
    return support_object_kind(ctx, code) == SupportObjectKind::Component;
}

bool method_returns_support_component(Context& ctx) {
    return type_is_support_component(ctx, ctx.method.ret_type);
}

// LDT_ENUM 成员（tag 1 基）：ECL 把 `枚举类型.成员` 当作编译期整数常量
// （LIB_DATA_TYPE_ELEMENT.m_nDefault）。不是对象，不能赋值/取地址。
const libmeta::DataTypeElementInfo* support_enum_element(
    Context& ctx, std::uint32_t type_code, std::uint32_t tag) {
    if (tag == 0 ||
        support_object_kind(ctx, type_code) != SupportObjectKind::Enum) {
        return nullptr;
    }
    const std::uint32_t low = type_code & 0xFFFFu;
    auto loaded = static_library_metadata(
        ctx, type_code_library_short_name(ctx, type_code));
    if (!loaded.ok()) return nullptr;
    const libmeta::LibraryInfo& library = *loaded.value();
    const std::uint32_t type_index = low - 1u;
    if (type_index >= library.types.size()) return nullptr;
    const libmeta::DataTypeInfo& type = library.types[type_index];
    if (tag - 1u >= type.elements.size()) return nullptr;
    return &type.elements[tag - 1u];
}

void ensure_receiver_type_cache(Context& ctx) {
    if (ctx.receiver_type_cache_ready) return;
    ctx.receiver_type_cache_ready = true;
    collect_member_type_codes_stmt(ctx, ctx.method.body,
                                   ctx.receiver_type_by_tag, 0);
}

// ---------- B98 方案 B：语句型实参惰性闭包 ----------
//
// ECL 1.2.5.7（b98 §4.3/§9.2）对语句型形参的**复合表达式**实参生成内联
// 匿名函数：`{lo=code, hi=env, dt=0x80000008}`，由 krnln 求值器在记录
// 循环内每条记录 `call code`（EAX=env），闭包返回 EAX=lo/EDX=hi/ECX=dt。
// 叶子（字面量/变量/数组元素/结构成员）仍按实际 dt 急切编组 12B。

// 实参是否为需要生成闭包的复合表达式（b98 §4.3/§4.4）：
//   比较/算术/且/或/选择/库调用/用户调用/文本连接 = Binary/Unary/CallExpr。
// 字面量/变量/数组元素/结构成员（Literal/RefExpr/Index/Member）是叶子；
// 用户调用若返回语句型则直接 8B 透传（b98 §9.2：ECL 也包闭包，但条件
// 求值器随后报错，ecxx 选择更正确的透传）。
bool statement_arg_needs_closure(Context& ctx, ast::ExprId id,
                                 const ast::Expr& expr) {
    switch (expr.kind) {
        case ast::ExprKind::Binary:
        case ast::ExprKind::Unary:
            return true;
        case ast::ExprKind::CallExpr: {
            if (type_of(ctx, id) == ValueType::Statement) return false;
            // 真通用型（库/用户方法返回 ALL）没有静态结果类型，闭包无法
            // 决定返回 dt；保留急切三值 {lo,hi,dt} 路径（方案 A 行为）。
            if (!expr_is_all_type(ctx, id)) return true;
            // `选择`/`多项选择` 的纯具体分支在元数据上仍是 ALL（表达式
            // 类型码 kDtAll），但静态结果类型已确定；ECL 对它们生成闭包
            // （b98 §4.4 exprs/err_cond）。全 ALL/混合分支保留急切三值。
            const ast::Ref* ref = ast::ref_at(ctx.program, expr.ref);
            if (ref == nullptr || ref->kind != ast::RefKind::Core) return false;
            const bool choose = ref->tag == kCommandChoose;
            if (ref->tag != kCommandSelect && !choose) return false;
            auto inferred = infer_select_choose(ctx, expr, 0, choose);
            return inferred.ok() && !inferred.value().all_layout &&
                   !inferred.value().has_all_branch;
        }
        default:
            return false;
    }
}

// 闭包返回的 dt（b98 §3.2/§4.4）：按表达式实际类型；`选择` 纯具体分支
// 用其静态结果类型码（例如纯 Date 分支 → 0x80000003）。
std::uint32_t statement_closure_result_dt(Context& ctx, ast::ExprId id,
                                          const ast::Expr& expr,
                                          ValueType type) {
    std::uint32_t dt = actual_dt(type);
    if (expr.kind == ast::ExprKind::CallExpr) {
        const ast::Ref* ref = ast::ref_at(ctx.program, expr.ref);
        if (ref != nullptr && ref->kind == ast::RefKind::Core &&
            (ref->tag == kCommandSelect || ref->tag == kCommandChoose)) {
            const bool choose = ref->tag == kCommandChoose;
            auto inferred = infer_select_choose(ctx, expr, 0, choose);
            if (inferred.ok() && !inferred.value().all_layout &&
                !inferred.value().has_all_branch) {
                const std::uint32_t code = inferred.value().result_type_code;
                if (code != 0 && code != kDtAll) return code;
            }
            return dt;
        }
    }
    auto code = expression_type_code(ctx, id, 0);
    if (code.ok()) {
        const std::uint32_t base = code.value() & ~0x20000000u;
        if (type == ValueType::Double && base == kDtDate) {
            dt = kDtDate;
        }
        // 字节/短整数共用 ValueType::Int；闭包按表达式真实类型码返回。
        if (type == ValueType::Int && (base == kDtByte || base == kDtShort)) {
            dt = base;
        }
    }
    return dt;
}

// 实参编组处：登记闭包体（主 ret 之后发射），并写 12B
// {lo=code, hi=env, dt=0x80000008}。
// code 地址运行期计算：`call $+5; pop eax; add eax,<body-pop>`。
// body/pop 在同一方法缓冲内，相对差在 COFF/LinkImage/EPK 下都成立，
// 不依赖 HIGHLOW 重定位（b98 §9.2 推荐方案）。
common::Status emit_statement_closure_argument(
    Context& ctx, ast::ExprId id, std::uint32_t slot,
    std::uint32_t arg_index, const libmeta::CommandInfo& command) {
    X86Emitter& e = ctx.emitter;
    PendingStatementClosure pending;
    pending.expr = id;
    pending.body_label = e.create_label();
    pending.command_label = command_label(command);
    pending.arg_index = arg_index;
    e.call_rel32(0);  // call $+5：压入下一条指令地址
    pending.pop_offset = e.size();
    e.pop_r32(Reg::eax);  // EAX = call 之后（pop 自身）的地址
    const std::size_t add_start = e.size();
    // 占位大立即数保证 81 /0 id（imm32）编码，闭包体发射后 patch_u32。
    e.add_r32_imm32(Reg::eax, 0x7F000000u);
    // 防御：编码必须恰为 `81 C0 imm32`（6B）；否则回填偏移会写错指令。
    const std::vector<std::uint8_t>& emitted = e.bytes();
    if (emitted.size() != add_start + 6 || emitted[add_start] != 0x81 ||
        emitted[add_start + 1] != 0xC0) {
        return common::Status::failure(
            "codegen: 语句型闭包 code 地址编码异常（add eax,imm32）");
    }
    pending.add_imm_offset = add_start + 2;
    ctx.pending_statement_closures.push_back(std::move(pending));
    e.mov_mem_r32(mem(Reg::esp, slot), Reg::eax);  // lo = code
    e.mov_mem_r32(mem(Reg::esp, slot + 4), Reg::ebp);  // hi = 调用方 EBP
    e.mov_mem_imm32(mem(Reg::esp, slot + 8), kDtStatement);
    return {};
}

common::Status emit_statement_closure_body(Context& ctx,
                                           PendingStatementClosure& pending) {
    // 闭包体内可能再登记嵌套闭包（push_back 会使 pending 引用失效），
    // 先复制所需字段。
    const ast::ExprId expr_id = pending.expr;
    const LabelId body_label = pending.body_label;
    const std::size_t add_imm_offset = pending.add_imm_offset;
    const std::size_t pop_offset = pending.pop_offset;
    const std::string command = pending.command_label;
    const std::uint32_t arg_index = pending.arg_index;
    X86Emitter& e = ctx.emitter;
    e.bind_label(body_label);
    const std::size_t body_offset = e.size();
    // 闭包 ABI：入口 EAX=env（调用方 EBP）；保存调用方可能依赖的寄存器
    // （ebx/esi/edi 及 ebp）；返回 EAX=lo / EDX=hi / ECX=dt；`ret` 平返回。
    e.push_r32(Reg::ebp);
    e.push_r32(Reg::ebx);
    e.push_r32(Reg::esi);
    e.push_r32(Reg::edi);
    e.mov_r32_r32(Reg::ebp, Reg::eax);
    // 闭包体是独立求值单元：保存/恢复 emit_expr 会改写的所有权与临时根
    // 状态，避免污染父实参表达式。
    const TextOwner outer_text = ctx.expr_owner;
    const BinOwner outer_bin = ctx.expr_bin_owner;
    const StructOwner outer_struct = ctx.expr_struct_owner;
    const ClassOwner outer_class = ctx.expr_class_owner;
    const bool outer_variant = ctx.expr_variant_owned;
    const ObjectOwner outer_object = ctx.expr_object_owner;
    const bool outer_all_valid = ctx.expr_all_valid;
    const bool outer_all_owned = ctx.expr_all_owned;
    const std::size_t outer_temp_roots = ctx.temp_struct_roots.size();
    auto status = emit_expr(ctx, expr_id, 0);
    const TextOwner result_text = ctx.expr_owner;
    const BinOwner result_bin = ctx.expr_bin_owner;
    ctx.expr_owner = outer_text;
    ctx.expr_bin_owner = outer_bin;
    ctx.expr_struct_owner = outer_struct;
    ctx.expr_class_owner = outer_class;
    ctx.expr_variant_owned = outer_variant;
    ctx.expr_object_owner = outer_object;
    ctx.expr_all_valid = outer_all_valid;
    ctx.expr_all_owned = outer_all_owned;
    if (ctx.temp_struct_roots.size() > outer_temp_roots) {
        ctx.temp_struct_roots.resize(outer_temp_roots);
    }
    if (!status.ok()) {
        return common::Status::failure(
            "codegen: 库命令 " + command + " 的参数 " +
            std::to_string(arg_index) + " 的语句型闭包求值失败：" +
            status.message());
    }
    const ast::Expr* expr = ast::expr_at(ctx.program, expr_id);
    const ValueType type = type_of(ctx, expr_id);
    std::uint32_t dt = expr != nullptr
                           ? statement_closure_result_dt(ctx, expr_id, *expr,
                                                         type)
                           : actual_dt(type);
    switch (type) {
        case ValueType::Double: {
            e.sub_r32_imm32(Reg::esp, 8);
            e.fstp_mem64(mem(Reg::esp));
            e.mov_r32_mem(Reg::eax, mem(Reg::esp));
            e.mov_r32_mem(Reg::edx, mem(Reg::esp, 4));
            e.add_r32_imm32(Reg::esp, 8);
            break;
        }
        case ValueType::Float:
            // 小数型表达式结果在 EAX 是 IEEE-754 4B 位模式（不是 x87
            // st0；见 emit_operand_as_double 的 `Float 在 eax` 约定）。
            e.xor_r32_r32(Reg::edx, Reg::edx);
            break;
        case ValueType::Text:
            // 求值器会 `_krnl_MFree` 返回块：拥有型临时直接移交所有权，
            // 借用/常量指针先深拷贝为 krnln 堆块（b98 §5.2/§9.2）。
            if (result_text != TextOwner::Owned) {
                emit_text_deep_copy_eax(ctx);
            }
            e.xor_r32_r32(Reg::edx, Reg::edx);
            break;
        case ValueType::Binary:
            if (result_bin != BinOwner::Owned) {
                emit_bin_deep_copy_eax(ctx);
            }
            e.xor_r32_r32(Reg::edx, Reg::edx);
            break;
        case ValueType::Bool:
        case ValueType::Int:
            // 32 位结果在 EAX；hi 恒 0。
            e.xor_r32_r32(Reg::edx, Reg::edx);
            break;
        case ValueType::Long:
        case ValueType::Statement:
            // EAX/EDX 已是 8B 值（Long/已有语句型值不在此路径生成闭包，
            // Statement 仅为防御性兜底）。
            break;
        default:
            return common::Status::failure(
                "codegen: 库命令 " + command + " 的参数 " +
                std::to_string(arg_index) + " 的语句型闭包结果类型 " +
                value_type_label(type) + " 无法编组为 12B MDATA");
    }
    e.mov_r32_imm32(Reg::ecx, dt);
    e.pop_r32(Reg::edi);
    e.pop_r32(Reg::esi);
    e.pop_r32(Reg::ebx);
    e.pop_r32(Reg::ebp);
    e.ret();
    // 回填 `add eax,<body-pop>`：body 与 pop 同属方法缓冲，相对差恒定。
    const std::uint32_t delta = static_cast<std::uint32_t>(
        static_cast<std::int64_t>(body_offset) -
        static_cast<std::int64_t>(pop_offset));
    e.patch_u32(add_imm_offset, delta);
    return {};
}

common::Status emit_library_call(Context& ctx, const ast::Ref& ref, const ast::Range& raw_args, bool need_value, ValueType* result_type, ast::ExprId receiver, std::uint32_t extra_index, bool capture_unit_result) {
    // C91-0(a)：LinkImage 调试版的 `暂停`/`检查` 不得调用 198/199（int3 会
    // 在无调试器时终止进程）；改为 197 输出后继续。必须在正常实参编组/
    // 库调用发射之前短路，避免把条件按 199 的形参帧压栈后仍调用库。
    if (ctx.options.debug_build &&
        ctx.options.call_abi == CallAbi::kLinkImage) {
        const libmeta::CommandInfo* link_image_debug = nullptr;
        if (link_image_debug_command(ctx, ref, &link_image_debug)) {
            return emit_link_image_debug_command(ctx, *link_image_debug,
                                                 raw_args, need_value,
                                                 result_type);
        }
    }
    // W37-P1：调试版命令改道到自带的运行期桩。必须在
    // resolve_library_command 之前判定：`--static` 下 spec Trace 的静态
    // 符号可能不存在，但运行期桩不需要它。实参编组保持与静态库命令完全
    // 一致（argc/MDATA/缺省参数/varargs）。
    const libmeta::CommandInfo* debug_command = nullptr;
    const libmeta::LibraryInfo* debug_library = nullptr;
    const char* debug_symbol = debug_runtime_symbol(
        ctx, ref, &debug_command, &debug_library);
    const bool debug_redirected = debug_symbol != nullptr;
    auto resolved =
        debug_redirected
            ? common::Result<ResolvedCommand>([&] {
                  ResolvedCommand redirected;
                  redirected.info = debug_command;
                  redirected.library = debug_library;
                  redirected.lib_index = ref.lib;
                  redirected.symbol = debug_symbol;
                  redirected.returns =
                      map_command_return(debug_command->ret_type);
                  return redirected;
              }())
            : resolve_library_command(ctx, ref);
    if (!resolved.ok()) return resolved.status();
    const libmeta::CommandInfo& command = *resolved.value().info;
    const CommandReturn& returns = resolved.value().returns;
    // C28-2：库命令返回的库类型（如变体型/对象临时值）也进入 typeinfos。
    if (returns.has_value && returns.supported) {
        if (returns.dt != 0 && returns.dt != kDtVoid) {
            ctx.shared->note_used_type(returns.dt);
        }
        if (returns.type_code != 0) {
            ctx.shared->note_used_type(returns.type_code);
        }
    }
    const bool dynamic_call = resolved.value().dynamic && !debug_redirected;
    // 成员命令（category=-1）：接收者是隐含 args[0]，实参区间需剔除它。
    const bool member_command = command.is_member();
    const std::uint32_t member_offset = member_command ? 1u : 0u;
    MemberReceiver member_receiver;
    ast::Range args = raw_args;
    if (member_command) {
        if (auto status = prepare_member_call(ctx, resolved.value(), raw_args,
                                              receiver, extra_index, args,
                                              member_receiver);
            !status.ok()) {
            return status;
        }
    }
    // W23a：lib0_cmdfuncs = ecode 首次调用顺序、按符号去重。
    // W22a2：动态命令没有静态符号，绝不写入 lib0_cmdfuncs。
    // W22b：第三方静态库符号属于各自 libinfos 的 cmdfuncs 数组，不能混入
    // krnln 的 lib0 命令表；这里只收集 krnln 命令。
    // W37-P1：调试改道符号不登记进 krnln lib0_cmdfuncs（它不是库命令）。
    const bool krnln_call = is_krnln_reference(ctx, ref);
    if (!debug_redirected && !dynamic_call && krnln_call) {
        const std::string_view command_symbol = resolved.value().symbol;
        // 先查再插：insert(const string&) 在重复键时也会复制一份节点，
        // 而库命令调用点数量极大（client 数十万次）。
        if (ctx.command_symbol_set.find(command_symbol) ==
            ctx.command_symbol_set.end()) {
            ctx.command_symbol_set.emplace(command_symbol);
            ctx.command_symbols.emplace_back(command_symbol);
        }
    }
    if (need_value && (!returns.has_value || !returns.supported)) {
        return common::Status::failure(
            "codegen not implemented for library command " +
            command_label(command) + " as expression (return type 0x" +
            std::to_string(returns.dt) + ")");
    }

    if (args.begin + args.count > ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: library call argument index out of range");
    }
    const std::uint32_t declared_count =
        static_cast<std::uint32_t>(command.arg_count);
    if (!command.varargs() && args.count > declared_count) {
        return common::Status::failure(
            "codegen: too many arguments for library command " +
            command_label(command) + " (expected " +
            std::to_string(command.arg_count) + ", got " +
            std::to_string(args.count) + ")");
    }
    // 缺省尾参数按 Empty 传递；成员命令额外加隐含 receiver（args[0]）。
    const std::uint32_t argc = member_offset + static_cast<std::uint32_t>(
        command.varargs()
            ? args.count
            : (args.count < declared_count ? declared_count : args.count));
    const std::uint32_t arg_bytes = argc * kMdataSize;
    // B100-T9：bit16 RECEIVE_VAR_OR_ARRAY 的数值算术临时表达式实参。
    // ECL 实测（tmp/t9：krnln 54 参考 / 171 读入数据）把表达式求值到帧内
    // 8B 双精度槽，MDATA = {lo=&tmp8, hi=0, dt=0x80000601}，写回丢弃。
    // 这里在实参 MDATA 区**下方**预留本次调用专用临时区（静态大小，调用
    // 返回即回收，不随运行期调用次数增长）。0xFFFFFFFF = 无临时槽。
    std::vector<std::uint32_t> temp_lvalue_offsets(
        argc, 0xFFFFFFFFu);
    std::uint32_t temp_lvalue_bytes = 0;
    if (member_offset < argc) {
        for (std::uint32_t i = member_offset; i < argc; ++i) {
            const std::uint32_t arg_index = i - member_offset;
            if (arg_index >= command.args.size()) continue;
            const std::uint32_t arg_state = command.args[arg_index].state;
            // 仅 state bit16；bit3 的整个数组目标仍走严格数组路径。
            if ((arg_state & 0x10u) == 0) continue;
            const ast::ExprId id =
                arg_index < args.count
                    ? ctx.program.arena.expr_children[args.begin + arg_index]
                    : 0;
            const ast::Expr* expr = ast::expr_at(ctx.program, id);
            if (expr == nullptr ||
                (expr->kind == ast::ExprKind::Literal &&
                 static_cast<ast::LitKind>(expr->lit_kind) ==
                     ast::LitKind::Empty)) {
                continue;
            }
            // 整个变量数组 → bit3 数组槽路径，不是临时值。
            if (resolve_array_ref(ctx, *expr).ok()) continue;
            if (!is_temp_lvalue_numeric_expr(ctx, id, nullptr)) continue;
            temp_lvalue_offsets[i] = temp_lvalue_bytes;
            temp_lvalue_bytes += 8;
        }
    }
    // W20c2：AS_RECEIVE_VAR_ARRAY 的旧数组块。库命令经 notify 2024 分配
    // 新块并直接覆盖变量槽；旧块（含文本/字节集元素）不会由库释放
    // （动态库实测 notify 2025 调用数为 0），必须由调用方在调用后释放。
    // 在参数区下方先压入旧块指针（不占用 MDATA 偏移），调用后按“旧块 !=
    // 新块”释放。核心数组命令由库内部管理块，排除在外。
    std::vector<ArrayRef> received_old_arrays;
    const bool free_old_received =
        !(ref.kind == ast::RefKind::Core &&
          core_array_command_manages_block(ref.tag));
    if (free_old_received) {
        for (std::uint32_t j = 0; j < argc; ++j) {
            if (j < member_offset) continue;
            const std::uint32_t arg_index = j - member_offset;
            if (arg_index >= command.args.size()) continue;
            // bit3 = 只能整个变量数组；bit4 = 变量或整个数组。bit4 的标量
            // 实参 resolve_array_ref 会失败，随后自然跳过（不参与旧块释放）。
            const std::uint32_t arg_state = command.args[arg_index].state;
            if ((arg_state & 0x08u) == 0 && (arg_state & 0x10u) == 0) {
                continue;
            }
            const ast::ExprId id =
                arg_index < args.count
                    ? ctx.program.arena.expr_children[args.begin + arg_index]
                    : 0;
            const ast::Expr* expr = ast::expr_at(ctx.program, id);
            if (expr == nullptr ||
                (expr->kind == ast::ExprKind::Literal &&
                 static_cast<ast::LitKind>(expr->lit_kind) ==
                     ast::LitKind::Empty)) {
                continue;
            }
            auto array = resolve_array_ref(ctx, *expr);
            // 数组参数由调用方持有旧块，不能在此释放（保守，记 backlog）。
            if (!array.ok() || array.value().is_param) continue;
            emit_array_block(ctx, array.value(), Reg::eax);
            ctx.emitter.push_r32(Reg::eax);
            received_old_arrays.push_back(array.value());
        }
    }
    if (temp_lvalue_bytes != 0) {
        ctx.emitter.sub_r32_imm32(Reg::esp, temp_lvalue_bytes);
    }
    if (arg_bytes != 0) {
        ctx.emitter.sub_r32_imm32(Reg::esp, arg_bytes);
    }
    // W35a：本次调用中以 owned 临时文本作为实参的 MDATA 槽偏移；调用后
    // 由调用方释放（支持库入参只读）。ECL 实测动态库调用同样在返回后立刻
    // 释放临时实参（ecl-memory-sequence.md §5.2），静态/动态一致。
    std::vector<std::uint32_t> owned_text_slots;
    // W20c4：同上，owned 字节集临时实参槽。
    std::vector<std::uint32_t> owned_bin_slots;
    // 批 3i：owned Variant 临时实参/接收者槽（库返回的 16B 块）。
    // 调用返回后按 ECL 协议 VariantClear(609) + _krnl_MFree 释放。
    std::vector<std::uint32_t> owned_variant_slots;
    // 本批（§1）：owned 对象临时实参/接收者槽（库返回的 8B 对象块）。
    // 调用返回后按 ECL 协议 ObjClear + _krnl_MFree 释放。
    std::vector<std::uint32_t> owned_object_slots;
    // AS_RECEIVE_VAR_ARRAY（state bit3）：库命令向整个变量数组写入。
    // ECL ABI 传“变量槽地址”（MDATA.m_ppAryData），库分配新块后把块指针
    // 写回槽；调用返回后该数组归调用方所有（数组参数除外，仍属调用方）。
    for (std::uint32_t i = 0; i < argc; ++i) {
        const std::uint32_t slot = i * kMdataSize;
        if (i < member_offset) {
            // 隐含接收者 args[0]。
            if (member_receiver.value_receiver) {
                if (member_receiver.zero_receiver) {
                    // 0x500 符号名占位对象：无槽可读，零初始化。
                    ctx.emitter.mov_mem_imm32(mem(Reg::esp, slot), 0);
                    ctx.emitter.mov_mem_imm32(mem(Reg::esp, slot + 4), 0);
                } else if (member_receiver.component_receiver) {
                    // 组件型对象：{lo=obj, hi=unit, dt}（ECL 实测）。
                    if (member_receiver.component_data != nullptr) {
                        emit_load_data_dword(
                            ctx, *member_receiver.component_data, 0,
                            Reg::eax);
                        ctx.emitter.mov_mem_r32(mem(Reg::esp, slot),
                                                Reg::eax);
                        emit_load_data_dword(
                            ctx, *member_receiver.component_data, 4,
                            Reg::eax);
                        ctx.emitter.mov_mem_r32(mem(Reg::esp, slot + 4),
                                                Reg::eax);
                    } else if (member_receiver.component_addr_expr != 0) {
                        // 组件型字段接收者：obj/unit 从 8B 槽运行期读取。
                        if (auto status = emit_storage_address(
                                ctx, member_receiver.component_addr_expr,
                                Reg::edx, 0);
                            !status.ok()) {
                            return status;
                        }
                        ctx.emitter.mov_r32_mem(Reg::eax,
                                                mem(Reg::edx));
                        ctx.emitter.mov_mem_r32(mem(Reg::esp, slot),
                                                Reg::eax);
                        ctx.emitter.mov_r32_mem(Reg::eax,
                                                mem(Reg::edx, 4));
                        ctx.emitter.mov_mem_r32(mem(Reg::esp, slot + 4),
                                                Reg::eax);
                    } else {
                        ctx.emitter.mov_r32_mem(
                            Reg::eax,
                            mem(Reg::ebp,
                                member_receiver.component_disp));
                        ctx.emitter.mov_mem_r32(mem(Reg::esp, slot),
                                                Reg::eax);
                        ctx.emitter.mov_r32_mem(
                            Reg::eax,
                            mem(Reg::ebp,
                                member_receiver.component_disp + 4));
                        ctx.emitter.mov_mem_r32(mem(Reg::esp, slot + 4),
                                                Reg::eax);
                    }
                } else {
                    // 元素型对象：{lo=块指针, hi=0, dt=库类型码}。
                    if (auto status =
                            emit_expr(ctx, member_receiver.value_expr, 0);
                        !status.ok()) {
                        return status;
                    }
                    ctx.emitter.mov_mem_r32(mem(Reg::esp, slot), Reg::eax);
                    ctx.emitter.mov_mem_imm32(mem(Reg::esp, slot + 4), 0);
                    // 批 3i：链式接收者若是 `读属性(...)` 的 Variant 临时块，
                    // 外层命令返回后释放（ECL LinkImage 0x35c4b）。
                    if (ctx.expr_variant_owned &&
                        type_of(ctx, member_receiver.value_expr) ==
                            ValueType::Variant) {
                        owned_variant_slots.push_back(slot);
                    }
                    // 本批（§1）：链式接收者若是库返回的对象临时块，外层
                    // 命令返回后 ObjClear + MFree。
                    if (ctx.expr_object_owner == ObjectOwner::Owned &&
                        type_of(ctx, member_receiver.value_expr) ==
                            ValueType::Object) {
                        owned_object_slots.push_back(slot);
                    }
                }
            } else {
                // 窗口/控件：{formID, unitID, 0x0001xxxx}。
                ctx.emitter.mov_mem_imm32(mem(Reg::esp, slot),
                                          member_receiver.form_tag);
                ctx.emitter.mov_mem_imm32(mem(Reg::esp, slot + 4),
                                          member_receiver.unit_tag);
            }
            ctx.emitter.mov_mem_imm32(
                mem(Reg::esp, slot + 8),
                runtime_type_code(ctx, member_receiver.type_code));
            continue;
        }
        const std::uint32_t arg_index = i - member_offset;
        // W22a2 首版动态命令只支持 int/bool/double/text/byteset 实参；
        // 数组、引用、结构、函数指针等明确报未实现，不做错误猜测。
        // B98：语句型形参（0x80000008）加入白名单——动态与静态路径共用
        // 同一 12B MDATA 编组，`ecxx_dyn_call` 原样转发 args 数组。
        // B134：支持库形参类型也可用“本库类型表 1 基下标”编码（高 16 位
        // 为 0）。例：rocket_support `取属性`(json_child) 的 `子对象` 形参
        // type=1（类型表下标 0）。ECL 探针 tmp/b134/probe 实测按实参对象的
        // 运行期类型码编组（0x00020001），后续支持对象分支已按低 16 位
        // 匹配 declared；这里只放行，不做猜测。
        if (dynamic_call && arg_index < command.args.size()) {
            const std::uint32_t declared_type =
                command.args[arg_index].type;
            if (!dynamic_argument_type_supported(declared_type)) {
                return common::Status::failure(
                    "codegen not implemented for dynamic argument type 0x" +
                    std::to_string(declared_type) + " at " +
                    std::to_string(arg_index) + " of " +
                    command_label(command));
            }
        }
        const ast::ExprId id =
            arg_index < args.count
                ? ctx.program.arena.expr_children[args.begin + arg_index]
                : 0;
        const ast::Expr* expr = ast::expr_at(ctx.program, id);
        const bool is_empty =
            expr == nullptr ||
            (expr->kind == ast::ExprKind::Literal &&
             static_cast<ast::LitKind>(expr->lit_kind) == ast::LitKind::Empty);
        if (is_empty) {
            ctx.emitter.mov_mem_imm32(mem(Reg::esp, slot), 0);
            ctx.emitter.mov_mem_imm32(mem(Reg::esp, slot + 4), 0);
            ctx.emitter.mov_mem_imm32(mem(Reg::esp, slot + 8), 0);
            continue;
        }
        // B134：形参声明为本库类型表 1 基下标（高 16 位为 0，如
        // rocket_support `取属性` 子对象=1）时，ECL 要求实参是同一支持库
        // 的该类型对象；类型不符 ECL 报 10052。这里必须显式拒绝，不能
        // 把整数/文本当成支持库对象静默编组。
        const std::uint32_t own_declared =
            arg_index < command.args.size() ? command.args[arg_index].type
                                            : kDtAll;
        if (own_declared != 0 && (own_declared >> 16) == 0) {
            auto actual_code = expression_type_code(ctx, id, 0);
            // 裸控件/组件引用（RefExpr 直接绑到 0x16/0x26 TAG，如窗口上的
            // `数据库连接_登录`）不在 AST 变量表里，expression_type_code
            // 只查变量/数据/字段槽会返回“未知”。控件类型码由窗口模型登记
            // 在窗口变量表（WindowVariableRef.type_code），与 library 实参
            // 发射（resolve_object_ref_expr）同源；这里补全后再做同库同
            // 下标校验，避免把合法的 eDB `置连接(数据库连接)` 误判为类型
            // 不匹配。整数/文本等可解析但不匹配的实参仍按原逻辑拒绝。
            if (!actual_code.ok() && expr->kind == ast::ExprKind::RefExpr) {
                const ast::Ref* arg_ref =
                    ast::ref_at(ctx.program, expr->ref);
                if (arg_ref != nullptr && window_unit_tag(arg_ref->tag)) {
                    if (auto object_code = object_ref_type_code(ctx, *expr);
                        object_code.ok()) {
                        actual_code = object_code;
                    }
                }
            }
            const std::uint32_t actual_clean =
                actual_code.ok() ? (actual_code.value() & ~0x20000000u) : 0;
            const bool same_type =
                actual_clean != 0 && (actual_clean >> 16) != 0 &&
                (actual_clean & 0xFFFFu) == (own_declared & 0xFFFFu) &&
                type_code_library_short_name(ctx, actual_clean) ==
                    library_short_name(ctx, ref);
            if (!same_type) {
                return common::Status::failure(
                    "codegen: 库命令 " + command_label(command) + " 的第 " +
                    std::to_string(arg_index + 1) +
                    " 个参数类型不匹配（声明 " +
                    std::to_string(own_declared) + "，实参 " +
                    (actual_code.ok() ? std::to_string(actual_code.value())
                                      : std::string("未知")) +
                    "）");
            }
        }
        // AS_RECEIVE_VAR（state bit2 = 0x04）：ECL 1.2.5.7 实测
        // （tmp/r-rest/asrv_scalar、asrv_component）传**接收变量槽地址**，
        // 不是实参的值：MDATA = {lo=&slot, hi=0, dt}。
        //   标量（文本/整数/逻辑）：dt=声明类型；调用前把槽清 0（ECL OBJ
        //       在调用前 `mov DWORD PTR [slot],0`，库把结果写回）。
        //   组件型：lo=8B 组件槽地址（局部/参数/成员/数组元素），
        //       dt=实际组件类型码；库把新 {obj,unit} 写回该 8B 槽。
        //
        // 批 3：state bit4 = AS_RECEIVE_VAR_OR_ARRAY（SDK lib2.h，1<<4）。
        // 按**实际表达式**分派：整个变量数组 → bit3 数组槽路径；非数组
        // 变量/参数/成员/元素 → bit2 标量/组件接收槽路径。bit2 与 bit4
        // 可能同时置位（TaskDialog_Ex#5 arg11 state=0x16），此时仍以实际
        // 表达式为准，避免把整个数组当标量传。
        std::uint32_t arg_state = 0;
        if (arg_index < command.args.size()) {
            arg_state = command.args[arg_index].state;
        }
        const bool declared_var = (arg_state & 0x04u) != 0;
        const bool declared_array = (arg_state & 0x08u) != 0;
        const bool var_or_array = (arg_state & 0x10u) != 0;
        bool var_or_array_is_array = false;
        if (var_or_array) {
            var_or_array_is_array = resolve_array_ref(ctx, *expr).ok();
        }
        bool receive_scalar = declared_var || (var_or_array &&
                                               !var_or_array_is_array);
        const bool receive_array = declared_array ||
                                   (var_or_array && var_or_array_is_array);
        if (var_or_array && var_or_array_is_array) receive_scalar = false;
        if (receive_scalar) {
            const std::uint32_t receive_declared =
                command.args[arg_index].type;
            auto receive_component = component_ref_type_code(ctx, id);
            if (receive_component.ok()) {
                if (auto status = emit_storage_address(ctx, id, Reg::eax, 0);
                    !status.ok()) {
                    return status;
                }
                ctx.emitter.mov_mem_r32(mem(Reg::esp, slot), Reg::eax);
                ctx.emitter.mov_mem_imm32(mem(Reg::esp, slot + 4), 0);
                ctx.emitter.mov_mem_imm32(
                    mem(Reg::esp, slot + 8),
                    runtime_type_code(ctx, receive_component.value()));
                continue;
            }
            if (auto status = emit_storage_address(ctx, id, Reg::eax, 0);
                !status.ok()) {
                // B100-T9：bit16 数值算术临时表达式。ECL 求值到 8B 双精度
                // 临时槽并把槽地址作为接收变量传入（写回随槽丢弃）。
                const std::uint32_t temp_off =
                    i < temp_lvalue_offsets.size()
                        ? temp_lvalue_offsets[i]
                        : 0xFFFFFFFFu;
                if (var_or_array && temp_off != 0xFFFFFFFFu) {
                    if (auto eval = emit_expr(ctx, id, 0); !eval.ok()) {
                        return eval;
                    }
                    emit_value_to_double(ctx, type_of(ctx, id));
                    const std::int32_t temp_disp =
                        static_cast<std::int32_t>(arg_bytes + temp_off);
                    ctx.emitter.fstp_mem64(mem(Reg::esp, temp_disp));
                    ctx.emitter.lea_r32_mem(Reg::eax,
                                            mem(Reg::esp, temp_disp));
                    ctx.emitter.mov_mem_r32(mem(Reg::esp, slot), Reg::eax);
                    ctx.emitter.mov_mem_imm32(mem(Reg::esp, slot + 4), 0);
                    ctx.emitter.mov_mem_imm32(mem(Reg::esp, slot + 8),
                                              kDtDouble);
                    continue;
                }
                if (var_or_array) {
                    return common::Status::failure(
                        "codegen: library command " + command_label(command) +
                        " argument " + std::to_string(arg_index) +
                        " (AS_RECEIVE_VAR_OR_ARRAY) 既不是整个变量数组，"
                        "也不是可求址的变量/成员/元素: " +
                        status.message());
                }
                return status;
            }
            // ECL OBJ：文本/整数/逻辑接收槽在调用前清 0。double/long 等
            // 未见 ECL 证据，保持槽原值（库按声明类型写回）。
            if (receive_declared == kDtText ||
                receive_declared == kDtInt ||
                receive_declared == kDtBool) {
                ctx.emitter.mov_mem_imm32(mem(Reg::eax), 0);
            }
            ctx.emitter.mov_mem_r32(mem(Reg::esp, slot), Reg::eax);
            ctx.emitter.mov_mem_imm32(mem(Reg::esp, slot + 4), 0);
            // ECL 对声明为通用型（或未声明）的接收槽写**实际变量类型**：
            // spec `调用子程序` 的返回值槽声明 0x80000000，ECL 实测收到
            // 整数变量时写 0x80000301；ecxx 旧实现直接写 0x80000000，
            // 导致返回值写不回（RET=0）。
            std::uint32_t receive_dt = receive_declared;
            if (receive_dt == kDtAll || receive_dt == 0) {
                auto actual_code = expression_type_code(ctx, id, 0);
                if (actual_code.ok() && actual_code.value() != 0 &&
                    (actual_code.value() & ~0x20000000u) != kDtAll) {
                    receive_dt = actual_code.value();
                } else {
                    receive_dt = actual_dt(type_of(ctx, id));
                }
            } else if ((receive_dt >> 16) == 0) {
                // B134：形参声明为本库类型表 1 基下标（如 rocket_support
                // `取属性` 子对象=1）。ECL 探针 tmp/b134/probe 实测接收槽
                // 传 `{lo=&slot, hi=0, dt=实参变量的运行期类型码}`，例如
                // 0x00020001，而不是下标 1。
                auto actual_code = expression_type_code(ctx, id, 0);
                if (actual_code.ok() && actual_code.value() != 0) {
                    receive_dt = runtime_type_code(ctx, actual_code.value());
                }
            }
            ctx.emitter.mov_mem_imm32(mem(Reg::esp, slot + 8), receive_dt);
            continue;
        }
        // AS_RECEIVE_VAR_ARRAY：参数必须是整个变量数组。ECL 运行时把
        // MDATA.m_ppAryData 设为“变量槽地址”，库命令把新数组块指针写回
        // 该槽（krnln 取命令行实测：`mov ecx,[arg]; mov [ecx],eax`）。
        // dt 用元素类型码（DT_IS_ARY 仅用于 VAR_OR_ARRAY/ALL_TYPE_DATA）。
        if (receive_array) {
            auto array = resolve_array_ref(ctx, *expr);
            if (!array.ok()) {
                return common::Status::failure(
                    "codegen: library command " + command_label(command) +
                    " argument " + std::to_string(arg_index) +
                    " requires an array variable: " +
                    array.status().message());
            }
            emit_array_slot_address(ctx, array.value(), Reg::eax);
            ctx.emitter.mov_mem_r32(mem(Reg::esp, slot), Reg::eax);
            ctx.emitter.mov_mem_imm32(mem(Reg::esp, slot + 4), 0);
            ctx.emitter.mov_mem_imm32(
                mem(Reg::esp, slot + 8),
                arg_index < command.args.size()
                    ? command.args[arg_index].type
                    : kDtAll);
            continue;
        }
        std::uint32_t declared =
            arg_index < command.args.size()
                ? command.args[arg_index].type
                : kDtAll;
        // W37-P1：`输出调试文本` 是 varargs（声明类型 ALL），txt 解析器
        // 无法从形参给 `{1,2,3}` 打字节集提示，默认会当成数组块指针
        // （Int）传给运行期桩。这里按字节集编组（仅调试改道通道）。
        // W37-P3：spec `调试输出` 不再改道，其格式化由库自身负责。
        if (debug_redirected && (declared == kDtAll || declared == 0) &&
            expr->kind == ast::ExprKind::Array &&
            expr->u8b !=
                static_cast<std::uint8_t>(ast::ArrayHint::Array)) {
            declared = kDtBin;
        }
        // W23a/W24：窗口/控件/菜单对象参数按 ECL 的 MDATA
        // {lo=窗口对象 TAG, hi=自身/控件/菜单 TAG, dt=类型码} 传递
        // （ECL OBJ 实测 IsCreated/LoadWin；test5 ecode 0x15..0x24）。
        if (auto object = resolve_object_ref_expr(ctx, *expr, declared);
            object.ok()) {
            const ObjectRefInfo& info = object.value();
            if (info.window_tag != 0 && info.unit_tag != 0) {
                ctx.emitter.mov_mem_imm32(mem(Reg::esp, slot),
                                          info.window_tag);
                ctx.emitter.mov_mem_imm32(mem(Reg::esp, slot + 4),
                                          info.unit_tag);
                ctx.emitter.mov_mem_imm32(
                    mem(Reg::esp, slot + 8),
                    info.type_code != 0 ? info.type_code : declared);
                continue;
            }
        }
        // 组件表达式实参（`复制窗口组件 (取标记组件 (1), dst)`）：取标记
        // 组件/取事件组件/取所找到组件 在任意表达式位置返回运行期
        // {obj=eax, unit=edx, dt=ecx}。ECL 直接用该三值填源 MDATA
        // {lo=obj, hi=unit, dt=实际组件码}（tmp/r-unblocked/
        // asrv_component_expr/ecl.dis 0x88-0xd6）；不能走
        // emit_storage_address（会把 obj 当整数、丢失 unit 并退化成整数 dt）。
        if (expr->kind == ast::ExprKind::CallExpr) {
            const ast::Ref* call_ref = ast::ref_at(ctx.program, expr->ref);
            if (call_ref != nullptr &&
                is_unit_result_command(ctx, *call_ref)) {
                if (auto status = emit_call_expr(ctx, *expr);
                    !status.ok()) {
                    return status;
                }
                // 先落槽（报错检查会改写寄存器），再按声明类型做运行期
                // 类型检查（ECL 同款错误码 5）。声明为通用型时无静态期望。
                ctx.emitter.mov_mem_r32(mem(Reg::esp, slot), Reg::eax);
                ctx.emitter.mov_mem_r32(mem(Reg::esp, slot + 4), Reg::edx);
                ctx.emitter.mov_mem_r32(mem(Reg::esp, slot + 8), Reg::ecx);
                const std::uint32_t expected = declared & ~0x20000000u;
                if (expected != 0 && expected != kDtAll) {
                    const LabelId ok = ctx.emitter.create_label();
                    ctx.emitter.mov_r32_mem(Reg::ecx,
                                            mem(Reg::esp, slot + 8));
                    ctx.emitter.cmp_r32_imm32(Reg::ecx, expected);
                    ctx.emitter.jcc_label(Condition::e, ok);
                    ctx.emitter.push_imm32(
                        static_cast<std::uint32_t>(ctx.emitter.size()));
                    ctx.emitter.push_imm32(ctx.method.tag);
                    ctx.emitter.push_imm32(kErrorUnitTypeMismatch);
                    emit_extern_call(ctx, "_krnl_MReportError");
                    ctx.emitter.add_r32_imm32(Reg::esp, 12);
                    ctx.emitter.bind_label(ok);
                }
                continue;
            }
        }
        // 支持库对象实参（阶段 2）：ECL 按**实参对象的实际类型码**编码，
        // 不能退化成通用型/整数：
        //   元素型 → {lo=块指针, hi=0, dt=实际类型码}；
        //   组件型 → {lo=obj, hi=unit, dt=实际类型码}。
        if (auto actual = expression_type_code(ctx, id, 0); actual.ok()) {
            const SupportObjectKind object_kind =
                support_object_kind(ctx, actual.value());
            const bool boxed_object =
                object_kind == SupportObjectKind::None &&
                is_boxed_support_object(ctx, actual.value());
            if (object_kind == SupportObjectKind::Element ||
                object_kind == SupportObjectKind::Component ||
                boxed_object) {
                const std::uint32_t actual_code = actual.value();
                const bool declared_ok =
                    declared == 0 || declared == kDtAll ||
                    declared == actual_code ||
                    ((declared >> 16) == 0 &&
                     (declared & 0xFFFFu) == (actual_code & 0xFFFFu));
                if (!declared_ok) {
                    return common::Status::failure(
                        "codegen: 库命令 " + command_label(command) +
                        " 的第 " + std::to_string(arg_index + 1) +
                        " 个参数类型不匹配（声明 " +
                        std::to_string(declared) + "，实参 " +
                        std::to_string(actual_code) + "）");
                }
                // 取对象类型（Notify 1002）靠 typeinfos 查类型名；结构/类
                // 成员或库返回的库类型不一定在顶层变量类型里登记过，这里
                // 按实际库类型码补登记（ECL 静态产物含该名字）。
                if (command.eg_name == "GetObjectType") {
                    ctx.shared->note_used_type(actual_code);
                }
                if (boxed_object) {
                    // 盒式对象：{lo=4B 对象块指针, hi=0, dt=实际库类型码}。
                    if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                        return status;
                    }
                    ctx.emitter.mov_mem_r32(mem(Reg::esp, slot), Reg::eax);
                    ctx.emitter.mov_mem_imm32(mem(Reg::esp, slot + 4), 0);
                    ctx.emitter.mov_mem_imm32(
                        mem(Reg::esp, slot + 8),
                        runtime_type_code(ctx, actual_code));
                    continue;
                }
                if (object_kind == SupportObjectKind::Element) {
                    if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                        return status;
                    }
                    ctx.emitter.mov_mem_r32(mem(Reg::esp, slot), Reg::eax);
                    ctx.emitter.mov_mem_imm32(mem(Reg::esp, slot + 4), 0);
                    // 批 3i：Variant 0x10031 若走元素型分支，同样跟踪
                    // owned 临时块（库返回的 16B VARIANT）。
                    if ((actual_code & ~0x20000000u) == kDtVariant &&
                        ctx.expr_variant_owned) {
                        owned_variant_slots.push_back(slot);
                    }
                    // 本批（§1）：内建 `对象` 的 owned 临时块同样跟踪。
                    if ((actual_code & ~0x20000000u) == kDtComObject &&
                        ctx.expr_object_owner == ObjectOwner::Owned) {
                        owned_object_slots.push_back(slot);
                    }
                } else if (expr->kind == ast::ExprKind::CallExpr &&
                           type_is_support_component(ctx, actual_code)) {
                    // 用户方法返回组件（ECL OBJ 实测 vK/out-K）：调用结果
                    // EDX:EAX = {obj,unit}，直接填 MDATA {lo=obj, hi=unit}。
                    if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                        return status;
                    }
                    ctx.emitter.mov_mem_r32(mem(Reg::esp, slot), Reg::eax);
                    ctx.emitter.mov_mem_r32(mem(Reg::esp, slot + 4),
                                            Reg::edx);
                } else {
                    const VariableSlot* component_slot = nullptr;
                    const DataVariable* component_data = nullptr;
                    if (expr->kind == ast::ExprKind::RefExpr) {
                        const ast::Ref* ref =
                            ast::ref_at(ctx.program, expr->ref);
                        if (ref != nullptr) {
                            // comp_ref：组件型参考形参（is_reference）不进
                            // component_slot，交由下方 emit_storage_address
                            // 求调用方 8B 槽地址后再读 obj/unit。
                            if (const VariableSlot* slot =
                                    find_slot(ctx, ref->tag);
                                slot != nullptr && slot->is_component &&
                                !slot->is_reference) {
                                component_slot = slot;
                            } else if (const DataVariable* data =
                                           find_data(ctx, ref->tag);
                                       data != nullptr && data->is_component) {
                                component_data = data;
                            }
                        }
                    }
                    if (component_data != nullptr) {
                        emit_load_data_dword(ctx, *component_data, 0,
                                             Reg::eax);
                        ctx.emitter.mov_mem_r32(mem(Reg::esp, slot),
                                                Reg::eax);
                        emit_load_data_dword(ctx, *component_data, 4,
                                             Reg::eax);
                        ctx.emitter.mov_mem_r32(mem(Reg::esp, slot + 4),
                                                Reg::eax);
                    } else if (component_slot != nullptr) {
                        ctx.emitter.mov_r32_mem(
                            Reg::eax, mem(Reg::ebp, component_slot->disp));
                        ctx.emitter.mov_mem_r32(mem(Reg::esp, slot),
                                                Reg::eax);
                        ctx.emitter.mov_r32_mem(
                            Reg::eax,
                            mem(Reg::ebp, component_slot->disp + 4));
                        ctx.emitter.mov_mem_r32(mem(Reg::esp, slot + 4),
                                                Reg::eax);
                    } else {
                        // 结构/类组件字段、组件元素成员数组元素：按 8B 槽
                        // 的运行期地址读取 obj/unit。
                        if (auto status = emit_storage_address(
                                ctx, id, Reg::ecx, 0);
                            !status.ok()) {
                            return status;
                        }
                        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::ecx));
                        ctx.emitter.mov_mem_r32(mem(Reg::esp, slot),
                                                Reg::eax);
                        ctx.emitter.mov_r32_mem(Reg::eax,
                                                mem(Reg::ecx, 4));
                        ctx.emitter.mov_mem_r32(mem(Reg::esp, slot + 4),
                                                Reg::eax);
                    }
                }
                ctx.emitter.mov_mem_imm32(
                    mem(Reg::esp, slot + 8),
                    runtime_type_code(ctx, actual_code));
                continue;
            }
        }
        if (declared == kDtBin) {
            // W20c4：字节集实参。字面量先构静态块，再按 4B 块指针传槽。
            if (expr->kind == ast::ExprKind::Array) {
                if (auto status =
                        emit_byteset_literal(ctx, *expr);
                    !status.ok()) {
                    return status;
                }
            } else {
                auto inferred = infer_expr(ctx, id, 0);
                if (!inferred.ok()) return inferred.status();
                // C10-3：通用型实参可进入字节集消费点（ECL 源码级接受，
                // 运行期校验 ECX==0x80000005；p29 OBJ 错误码 5）。
                if (inferred.value() != ValueType::Binary &&
                    !expr_is_all_type(ctx, id)) {
                    return common::Status::failure(
                        "codegen: byteset argument " +
                        std::to_string(arg_index) +
                        " of library command " +
                        command_label(command) + " requires a byteset");
                }
                if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                    return status;
                }
                if (ctx.expr_all_valid) emit_all_as_byteset(ctx);
                // ECL 实测（structvar3/classvar3 ecl.dis）：文本→字节集等
                // 转换对空输入返回 NULL，ECL 用 econst 空字节集块替代；
                // 库实参直接读块头 size，NULL 会访问违例。
                const bool may_be_null =
                    expr->kind == ast::ExprKind::RefExpr ||
                    expr->kind == ast::ExprKind::Member ||
                    expr->kind == ast::ExprKind::Index ||
                    expr->kind == ast::ExprKind::CallExpr;
                if (may_be_null) {
                    const LabelId bin_ready = ctx.emitter.create_label();
                    ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
                    ctx.emitter.jcc_label(Condition::ne, bin_ready);
                    if (auto status = emit_empty_bin_pointer(ctx);
                        !status.ok()) {
                        return status;
                    }
                    ctx.emitter.bind_label(bin_ready);
                }
            }
            ctx.emitter.mov_mem_r32(mem(Reg::esp, slot), Reg::eax);
            ctx.emitter.mov_mem_imm32(mem(Reg::esp, slot + 4), 0);
            ctx.emitter.mov_mem_imm32(mem(Reg::esp, slot + 8), kDtBin);
            // W20c4：owned 临时字节集实参调用后由调用方释放（支持库只读
            // 借用；ECL 静态/动态路径一致，动态库也不保留入参）。
            if (ctx.expr_bin_owner == BinOwner::Owned) {
                owned_bin_slots.push_back(slot);
            }
            continue;
        }
        auto inferred = infer_expr(ctx, id, 0);
        if (!inferred.ok()) return inferred.status();
        ValueType type = inferred.value();
        // B101 项 5：数值字面量数组进入通用型/省略形参时，ECL 把它编组为
        // 字节集（dt=0x80000005）常量：元素按自然宽度拼接、无数组计数头。
        // 见 docs/reference/b101-literal-array-probes.md §8
        // （`到字节集({300})` 长度 4、`取运行时数据类型({1,2})` = -2147483643）。
        // 只影响“字面量数组 → 通用型实参”这一条路径：声明为字节集的形参
        // 仍走上方的截断路径，真实数组变量/非数值字面量数组保持原行为。
        if ((declared == kDtAll || declared == 0) &&
            is_generic_numeric_array_literal(ctx, id)) {
            if (auto status = emit_generic_numeric_array_block(ctx, *expr);
                !status.ok()) {
                return status;
            }
            ctx.emitter.mov_mem_r32(mem(Reg::esp, slot), Reg::eax);
            ctx.emitter.mov_mem_imm32(mem(Reg::esp, slot + 4), 0);
            ctx.emitter.mov_mem_imm32(mem(Reg::esp, slot + 8), kDtBin);
            continue;
        }
        // B98 方案 A 守卫：语句型形参（16 条 krnln 数据库命令的条件参数）
        // 只接受两类可正确编组为 12B MDATA 的实参：
        //   * 语句型值（8B {code, env} → dt=0x80000008，b98 §4.1）；
        //   * 标量/文本/字节集等叶子，按实际 dt 急切编组（b98 §4.2）。
        // 通用型实参按运行期三值 {lo,hi,dt} 原样透传（与 kDtAll 消费点
        // 同规则，运行期 dt 由库校验）。结构/对象/变体型/整个数组没有
        // 可验证的编组规则（b98 §8.3），明确报错而不是按 4B 指针猜测。
        if (declared == kDtStatement && !expr_is_all_type(ctx, id)) {
            const bool scalar_shape =
                type == ValueType::Statement || type == ValueType::Bool ||
                type == ValueType::Int || type == ValueType::Double ||
                type == ValueType::Float || type == ValueType::Text ||
                type == ValueType::Binary || type == ValueType::Long;
            if (!scalar_shape) {
                return common::Status::failure(
                    "codegen: 库命令 " + command_label(command) + " 的参数 " +
                    std::to_string(arg_index) +
                    " 为语句型实参，不支持结构/对象/变体型数据");
            }
            // B99：数值字面量数组 `{1,2}` / `{}` 不是“整个数组变量”。
            // ECL 在语句型实参位置把它编组为字节集常量（OBJ 实测
            // push dt=0x80000005, hi=0, lo=econst），见
            // docs/reference/b99-diag-probes.md §4.4。文本/逻辑元素数组
            // ECL 仍报 10024，已由 bind 拦截。
            const bool numeric_array_literal = [&]() {
                if (expr->kind != ast::ExprKind::Array) return false;
                if (expr->kids.begin + expr->kids.count >
                    ctx.program.arena.expr_children.size()) {
                    return false;
                }
                for (std::uint32_t i = 0; i < expr->kids.count; ++i) {
                    const ast::Expr* element = ast::expr_at(
                        ctx.program,
                        ctx.program.arena.expr_children[expr->kids.begin + i]);
                    if (element == nullptr ||
                        element->kind != ast::ExprKind::Literal) {
                        return false;
                    }
                    const auto kind =
                        static_cast<ast::LitKind>(element->lit_kind);
                    if (kind != ast::LitKind::Int &&
                        kind != ast::LitKind::Double &&
                        kind != ast::LitKind::Empty) {
                        return false;
                    }
                }
                return true;
            }();
            if (numeric_array_literal) {
                if (auto status = emit_byteset_literal(ctx, *expr);
                    !status.ok()) {
                    return status;
                }
                ctx.emitter.mov_mem_r32(mem(Reg::esp, slot), Reg::eax);
                ctx.emitter.mov_mem_imm32(mem(Reg::esp, slot + 4), 0);
                ctx.emitter.mov_mem_imm32(mem(Reg::esp, slot + 8), kDtBin);
                continue;
            }
            const bool whole_array =
                resolve_array_ref(ctx, *expr).ok() ||
                (expr->kind == ast::ExprKind::Array &&
                 expr->u8b != static_cast<std::uint8_t>(
                                  ast::ArrayHint::ByteSet));
            if (whole_array) {
                return common::Status::failure(
                    "codegen: 库命令 " + command_label(command) + " 的参数 " +
                    std::to_string(arg_index) +
                    " 为语句型实参，不能传入整个数组");
            }
        }
        // C94：语句型实参按 12B MDATA {lo=code, hi=env, dt=0x80000008}
        // 原样透传（ECL b93 §3/p5）。仅允许进入语句型/通用型/省略形参；
        // 进入具名数值/文本形参语义不明，仍显式拒绝（C90-1a 的旧限制）。
        if (type == ValueType::Statement && declared != kDtStatement &&
            declared != kDtAll && declared != 0) {
            return common::Status::failure(
                "codegen: 库命令 " + command_label(command) + " 的参数 " +
                std::to_string(arg_index) +
                " 为语句型，但形参声明为 0x" + std::to_string(declared) +
                "：语句型值只能进入语句型/通用型形参");
        }
        // B98 方案 B（b98 §9.2）：语句型形参的复合表达式实参生成 ECL 式
        // 内联惰性闭包（每记录求值一次）。字面量/变量/数组元素/结构成员
        // 以及已有语句型值仍走下面的急切 12B 编组（方案 A 行为不变）。
        const bool statement_closure_arg =
            declared == kDtStatement &&
            statement_arg_needs_closure(ctx, id, *expr);
        if (declared == kDtStatement && !statement_closure_arg &&
            expr->kind == ast::ExprKind::CallExpr &&
            type != ValueType::Statement && expr_is_all_type(ctx, id)) {
            // 真通用型调用/全 ALL 或混合分支的 `选择`：没有静态结果类型，
            // 无法决定闭包返回 dt，保留急切三值路径并明确告知差异。
            if (ctx.warnings != nullptr) {
                ctx.warnings->push_back(
                    "codegen: 库命令 " + command_label(command) + " 的参数 " +
                    std::to_string(arg_index) +
                    " 为通用型/混合分支调用实参，未生成每记录闭包"
                    "（保持急切求值）");
            }
        }
        if (statement_closure_arg) {
            if (auto status = emit_statement_closure_argument(
                    ctx, id, slot, arg_index, command);
                !status.ok()) {
                return status;
            }
            continue;
        }
        if ((declared == kDtDouble || declared == kDtFloat) &&
            type == ValueType::Text) {
            return common::Status::failure(
                "codegen not implemented for text argument " +
                std::to_string(arg_index) + " of numeric library command " +
                command_label(command));
        }
        if (declared == kDtDouble && type != ValueType::Double) {
            // 形参声明 DOUBLE、实参是小数型/整数：先拓宽成 double（ECL
            // `四舍五入(f,1)` 即此路径）。
            if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                return status;
            }
            // C9-5：通用型实参按运行期 dt 分派到双精度（未知 dt → 错误 2）。
            if (ctx.expr_all_valid) {
                emit_all_to_scalar(ctx, ValueType::Double);
            } else {
                emit_value_to_double(ctx, type);
            }
            type = ValueType::Double;
        } else if (declared == kDtFloat && type != ValueType::Float) {
            // 第三方库声明 FLOAT：Double/整数实参先转成 4B float 位。
            if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                return status;
            }
            if (ctx.expr_all_valid) {
                emit_all_to_scalar(ctx, ValueType::Float);
            } else {
                emit_value_to_float(ctx, type);
            }
            type = ValueType::Float;
        } else if (declared == kDtText && type != ValueType::Text) {
            // 通用型（0x80000000）实参可进入文本消费点：ECL 运行期校验
            // `ECX==0x80000004` 后按文本指针编组 MDATA（probe-wild5 OBJ：
            // `push dt=0x80000004; push 0; push eax`）。第一阶段只做编译期
            // 兼容，不发射运行期类型检查。
            if (!value_type_accepts(ValueType::Text, type,
                                    expr_is_all_type(ctx, id))) {
                return common::Status::failure(
                    "codegen not implemented for non-text argument " +
                    std::to_string(arg_index) + " of library command " +
                    command_label(command));
            }
            if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                return status;
            }
            // C9-5：通用型实参在文本消费点校验 ECX==0x80000004；非法 dt
            // 报错误码 5 后以空文本继续（不把整数当指针）。
            if (ctx.expr_all_valid) {
                const bool owned = ctx.expr_all_owned;
                emit_all_check_text(ctx);
                type = ValueType::Text;
                // 库返回的 owned 文本临时块由调用方在返回后释放（ECL p11
                // 0x258..0x27c）；常量/NULL 由 _krnl_MFree 内部跳过。
                ctx.expr_owner = owned ? TextOwner::Owned : TextOwner::Borrowed;
            } else {
                type = ValueType::Text;
                ctx.expr_owner = TextOwner::Borrowed;
            }
        } else if (is_integer_parameter(declared) &&
                   (type == ValueType::Double ||
                    type == ValueType::Float)) {
            // 整数消费点（如 `字符` 的字节参数）：`.e` 的 double/小数
            // 字面量先向零截断成整数，再按 4B 整数槽传入。
            if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                return status;
            }
            emit_value_to_int(ctx, type);
            type = ValueType::Int;
        } else {
            if (auto status = emit_expr(ctx, id, 0); !status.ok()) {
                return status;
            }
            // C9-5：通用型实参进入数值/逻辑消费点：按 dt 分派（ECL p12）。
            // 注意：声明为通用型（或省略）的形参是**通配消费点**，必须
            // 原样传递 {lo,hi,dt}（ECL p9/p10 的 `取运行时数据类型`），
            // 不能按数值目标分派。
            // B98：语句型形参的通用型实参不能按目标标量分派——语句型
            // 消费点需要完整的运行期 {lo,hi,dt} 三值（语句值 hi=env），
            // 转成 Int 会丢掉 env 并把 dt 固定成整数。
            if (ctx.expr_all_valid && declared != kDtAll && declared != 0 &&
                declared != kDtStatement) {
                ValueType target = ValueType::Int;
                if (declared == kDtInt64) target = ValueType::Long;
                else if (declared == kDtDouble) target = ValueType::Double;
                else if (declared == kDtFloat) target = ValueType::Float;
                // B26：日期时间型形参（取年份/取小时 等）保持 8B OLE
                // 双精度值；662 内联的日期实参按运行期 dt 分派到 double，
                // 不能按 Int 截断（否则 OLE 值被当成整数，取年份=1899）。
                else if (declared == kDtDate) target = ValueType::Double;
                emit_all_to_scalar(ctx, target);
                type = target;
            }
        }

        if (type == ValueType::Double) {
            ctx.emitter.fstp_mem64(mem(Reg::esp, slot));
        } else if (type == ValueType::Long ||
                   type == ValueType::Statement) {
            // 长整数实参：12B MDATA = {lo, hi, dt=0x80000401}（ECL OBJ
            // `到文本(长整数变量)` 实测：push dt、hi、lo）。
            // C94 语句型实参：同宽 8B，{lo=code, hi=env}，dt 由下方按
            // actual_dt(Statement)=0x80000008 写入（ECL b93 §3）。
            ctx.emitter.mov_mem_r32(mem(Reg::esp, slot), Reg::eax);
            ctx.emitter.mov_mem_r32(mem(Reg::esp, slot + 4), Reg::edx);
        } else {
            // 易语言文本语义：NULL 等价空文本。库命令的文本形参在运行期
            // 可能收到 NULL（例如空文本返回/未初始化槽）；ECL 的文本命令
            // 直接做 strlen，故这里统一替换为空 econst 指针，避免 NULL
            // 传入 `_krnln_fnRight/_krnln_fnLeft` 等导致崩溃。
            const bool may_be_null =
                expr->kind == ast::ExprKind::RefExpr ||
                expr->kind == ast::ExprKind::Member ||
                expr->kind == ast::ExprKind::Index ||
                expr->kind == ast::ExprKind::CallExpr;
            if (type == ValueType::Text && may_be_null) {
                const LabelId text_ready = ctx.emitter.create_label();
                ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
                ctx.emitter.jcc_label(Condition::ne, text_ready);
                if (auto status = emit_empty_text_pointer(ctx);
                    !status.ok()) {
                    return status;
                }
                ctx.emitter.bind_label(text_ready);
            }
            if (type == ValueType::Binary && may_be_null) {
                // 同 kDtBin 专用分支：NULL 字节集实参归一化为空 econst 块。
                const LabelId bin_ready = ctx.emitter.create_label();
                ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
                ctx.emitter.jcc_label(Condition::ne, bin_ready);
                if (auto status = emit_empty_bin_pointer(ctx);
                    !status.ok()) {
                    return status;
                }
                ctx.emitter.bind_label(bin_ready);
            }
            ctx.emitter.mov_mem_r32(mem(Reg::esp, slot), Reg::eax);
            ctx.emitter.mov_mem_imm32(mem(Reg::esp, slot + 4), 0);
            if (type == ValueType::Text &&
                ctx.expr_owner == TextOwner::Owned) {
                owned_text_slots.push_back(slot);
            }
            // 批 3i：owned Variant 临时实参由调用方在返回后释放。
            if (type == ValueType::Variant && ctx.expr_variant_owned) {
                owned_variant_slots.push_back(slot);
            }
            // 本批（§1）：owned 对象临时实参（库返回的 8B 块）由调用方释放。
            if (type == ValueType::Object &&
                ctx.expr_object_owner == ObjectOwner::Owned) {
                owned_object_slots.push_back(slot);
            }
        }
        std::uint32_t dt = actual_dt(type);
        // R14-1：ValueType::Double 同时代表 Date(kDtDate) 与 Double(kDtDouble)，
        // 通用型/省略声明的形参静态 dt 必须按表达式类型码区分，否则
        // `取运行时数据类型(选择(...))` 会把 Date 混合结果归一成 Double。
        if (type == ValueType::Double) {
            auto code = expression_type_code(ctx, id, 0);
            if (code.ok() && (code.value() & ~0x20000000u) == kDtDate) {
                dt = kDtDate;
            }
        }
        // R14-2：Byte/Short 在 ecxx 内部共用 ValueType::Int，通配/省略形参
        // 的静态 dt 必须按表达式类型码写回真实值，否则
        // `取运行时数据类型(到字节/到短整数(...))` 与字节/短整数变量实参
        // 会被归一成 Int 的 0x80000301（docs/reference/
        // narrow-int-expr-evidence.md §2/§6.2）。只覆盖两个无歧义窄码，
        // 不影响文本/结构/对象/通用型路径。
        if (declared == kDtAll || declared == 0) {
            auto code = expression_type_code(ctx, id, 0);
            if (code.ok()) {
                const std::uint32_t actual =
                    runtime_type_code(ctx, code.value());
                if (actual == kDtByte || actual == kDtShort) {
                    dt = actual;
                }
            }
        }
        if (declared == kDtBool && type != ValueType::Text) {
            dt = kDtBool;
        }
        // B26：日期时间型形参的 MDATA.dt 必须是 0x80000003。662 内联的
        // 实参静态类型码是 ALL（元数据 ret=通用型），无法由表达式类型码
        // 还原日期，只能按形参声明写回。
        if (declared == kDtDate && type == ValueType::Double) {
            dt = kDtDate;
        }
        // 子程序指针实参：MDATA dt 必须按实际类型 0x80000006 传，不能
        // 退化成整数。ECL 实测（spec `调用子程序`）：字面量 `&方法` 与
        // `子程序指针` 变量在声明为通用型时同样写 0x80000006。
        if (expr->kind == ast::ExprKind::Literal &&
            static_cast<ast::LitKind>(expr->lit_kind) ==
                ast::LitKind::SubPtr) {
            dt = kDtSubPtr;
        } else if (declared == kDtAll || declared == 0 ||
                   declared == kDtSubPtr) {
            auto actual_code = expression_type_code(ctx, id, 0);
            if (actual_code.ok() &&
                (actual_code.value() & ~0x20000000u) == kDtSubPtr) {
                dt = kDtSubPtr;
            }
        }
        // 形参声明为本库类型表 1 基下标（高 16 位为 0 的小值；如 e2ee
        // `创建` 的 `服务器对象`=1 → 网站服务器、`对象映射中心`=7）：
        // ECL 把实参变量的真实库类型码写进 MDATA.dt（`全局_服务器` →
        // 0x00070001），而不是默认的整数型 0x80000301。B134 只覆盖了
        // AS_RECEIVE_VAR 接收形参，普通库对象实参同样按实际类型码传。
        if ((declared >> 16) == 0 && declared != 0) {
            auto actual_code = expression_type_code(ctx, id, 0);
            if (actual_code.ok()) {
                const std::uint32_t actual =
                    actual_code.value() & ~0x20000000u;
                if (actual != 0 && (actual >> 16) != 0 &&
                    (actual & 0x80000000u) == 0) {
                    dt = runtime_type_code(ctx, actual);
                }
            }
        }
        ctx.emitter.mov_mem_imm32(mem(Reg::esp, slot + 8), dt);
        ctx.emitter.mov_mem_imm32(mem(Reg::esp, slot + 8), dt);
        // C9-5：库命令的通用型实参（declared==ALL）按实际三值传 12B
        // MDATA {lo,hi,dt}（ECL p9/p10：取运行时数据类型 等拿到真实 dt）。
        // B98：语句型形参的通用型实参同理——保留运行期 dt 与 hi（语句值
        // 的 env），不按静态声明改写。此时 EAX/EDX/ECX 仍是 emit_expr 的
        // 结果（上面的写入只用 mov）。
        if ((declared == kDtAll || declared == kDtStatement) &&
            ctx.expr_all_valid) {
            // T41：按 ECL 原样转发三寄存器 {lo,hi,dt}，不做 sanitize。
            ctx.emitter.mov_mem_r32(mem(Reg::esp, slot + 4), Reg::edx);
            ctx.emitter.mov_mem_r32(mem(Reg::esp, slot + 8), Reg::ecx);
        }
    }

    // W35：LinkImage ABI 不走 pRet 结构，而是把实参直接留在栈上：
    //   push argc; mov ebx,<命令表字节偏移>; call [help+0x0c]
    //   add esp, argc*12+4
    // 返回 eax=lo / edx=hi / ecx=dt（_krnl_MCallKrnlLibCmd 的 ABI）。
    // W37-P1：调试改道必须走静态 3 参 cdecl，不参与 LinkImage/动态路径。
    const bool link_image_call =
        ctx.options.call_abi == CallAbi::kLinkImage && !debug_redirected;
    if (link_image_call) {
        // ECL LinkImage ABI：
        //   krnln      → push argc; mov ebx,index*4; call help+0x0c
        //   非 krnln   → push argc; mov ebx,index*4; mov eax,lib_index;
        //                call help+0x08
        // 动态库命令在 EPK 里同样走 MCallLibCmd（运行期按库描述表加载
        // `.fne`），不能用 ecxx_dyn_call（COFF ABI）。
        std::uint32_t library_index = 0;
        std::string library_name = "krnln";
        if (!krnln_call) {
            const std::string short_name = library_short_name(ctx, ref);
            library_name = short_name;
            bool found = false;
            if (ctx.options.link_image_libraries != nullptr) {
                const std::vector<std::string>& libraries =
                    *ctx.options.link_image_libraries;
                for (std::size_t i = 0; i < libraries.size(); ++i) {
                    if (libraries[i] != short_name) continue;
                    library_index = static_cast<std::uint32_t>(i);
                    found = true;
                    break;
                }
            }
            if (!found) {
                return common::Status::failure(
                    "codegen: EPK 库描述表缺少支持库 \"" + short_name +
                    "\"（命令 " + command_label(command) +
                    "）；不能生成 MCallLibCmd");
            }
        }
        if (detail::linkimage_diag_enabled()) {
            detail::linkimage_diag(
                "libcmd method=%s lib=%s libidx=%u cmd=%u name=%s argc=%u "
                "code=+%u via=%s",
                std::string(ast::string_at(ctx.program, ctx.method.name))
                    .c_str(),
                library_name.c_str(), library_index, command.index,
                command_label(command).c_str(), argc,
                static_cast<unsigned>(ctx.emitter.size()),
                krnln_call ? "krnln" : "lib");
        }
        // ECL 对 argc<128 用 6A ib（2B）；其余用 68 id。
        if (argc <= 0x7Fu) {
            ctx.emitter.push_imm8(static_cast<std::uint8_t>(argc));
        } else {
            ctx.emitter.push_imm32(argc);
        }
        ctx.emitter.mov_r32_imm32(Reg::ebx, command.index * 4);
        if (!krnln_call) {
            // ECL `@reloc1` 第 3 表：`mov eax,<库下标>` 的立即数位置。
            // EPK 载入时运行期库下标与编译期不同，loader 按该表改写；
            // 偏移必须指向立即数（opcode+1）。
            const std::size_t lib_index_operand =
                ctx.emitter.size() + 1;  // B8 id
            ctx.emitter.mov_r32_imm32(Reg::eax, library_index);
            if (ctx.options.call_abi == CallAbi::kLinkImage) {
                ctx.fixups.push_back(ctx.fixup(
                    static_cast<std::uint32_t>(lib_index_operand),
                    kLinkImageReloc1LibIndexSymbol, kRelDir32));
            }
            emit_extern_call(ctx, "_krnl_MCallLibCmd");
        } else {
            emit_extern_call(ctx, "_krnl_MCallKrnlLibCmd");
        }
    } else {
        // 返回临时槽（12B，清零并按声明返回类型预填 dt）。
        ctx.emitter.sub_r32_imm32(Reg::esp, kMdataSize);
        ctx.emitter.mov_mem_imm32(mem(Reg::esp, 0), 0);
        ctx.emitter.mov_mem_imm32(mem(Reg::esp, 4), 0);
        ctx.emitter.mov_mem_imm32(mem(Reg::esp, 8),
                                  returns.supported ? returns.dt : 0);

        // cdecl 实参：静态 fn(pRet, argc, args)；动态
        // ecxx_dyn_call(lib_id, cmd_index, pRet, argc, args)。
        ctx.emitter.lea_r32_mem(Reg::eax, mem(Reg::esp, kMdataSize));
        ctx.emitter.push_r32(Reg::eax);  // args
        ctx.emitter.push_imm32(argc);
        ctx.emitter.lea_r32_mem(Reg::eax, mem(Reg::esp, 8));
        ctx.emitter.push_r32(Reg::eax);  // pRet
        if (dynamic_call) {
            // 继续压 cmd_index、lib_id；调用 ecxx_dyn_call（cdecl，5 参）。
            ctx.emitter.push_imm32(command.index);
            ctx.emitter.push_imm32(resolved.value().dynamic_lib_id);
            const std::size_t call_start = ctx.emitter.size();
            ctx.emitter.call_rel32(0);
            ctx.fixups.push_back(ctx.fixup(
                static_cast<std::uint32_t>(call_start + 1), "_ecxx_dyn_call",
                kRelRel32));
            ctx.emitter.add_r32_imm32(Reg::esp, 5 * 4);  // 清 5 参
        } else {
            const std::size_t call_start = ctx.emitter.size();
            ctx.emitter.call_rel32(0);
            ctx.fixups.push_back(ctx.fixup(
                static_cast<std::uint32_t>(call_start + 1),
                resolved.value().symbol, kRelRel32));
            ctx.emitter.add_r32_imm32(Reg::esp, kMdataSize);  // 清 3 参
        }
    }

    const bool returns_text = returns.has_value && returns.supported &&
                              returns.type == ValueType::Text;
    const bool returns_double = returns.has_value && returns.supported &&
                                returns.type == ValueType::Double;
    const bool returns_bin = returns.has_value && returns.supported &&
                             returns.type == ValueType::Binary;
    const bool returns_long = returns.has_value && returns.supported &&
                              returns.type == ValueType::Long;
    const bool returns_variant = returns.has_value && returns.supported &&
                                 returns.type == ValueType::Variant;
    const bool returns_object = returns.has_value && returns.supported &&
                                returns.type == ValueType::Object;
    // 元素型支持库对象返回：pRet.lo = 库新分配的 sizeof(type) 块，
    // 所有权归调用方（赋左值=转移，丢弃/析构=析构字段后 MFree）。
    const bool returns_struct = returns.has_value && returns.supported &&
                                returns.type == ValueType::Struct;
    // 组件型支持库对象返回：pRet = {lo=obj@0, hi=unit@4, dt=0@8}。
    // 表达式结果 EDX:EAX = {obj,unit}；库不分配块，赋值/丢弃都不释放。
    const bool returns_component =
        returns.has_value && returns.supported && returns.returns_component;
    // C9-5：通用型返回（capture_unit_result 的窗口单元命令已有独立三值
    // 约定，不在此列）。
    const bool returns_all = returns.has_value && returns.supported &&
                             returns.is_all && !capture_unit_result;

    // W35a：作为语句丢弃的库文本返回由调用方释放。静态库返回指针归调用方；
    // 动态库返回已由 ecxx_take_text_result 复制进 krnl_MMalloc 块，可安全
    // 交给 _krnl_MFree（动态桩的副本分配必须与释放路径匹配）。若返回指针与
    // 某个 owned 临时实参相同（库借用输入），跳过这里，由后面的实参释放
    // 逻辑释放一次。
    // W20c4：字节集返回（静态库；动态库已由 ecxx_take_bin_result 复制进
    // _krnl_MMalloc 块）同样由调用方释放。
    if (!need_value && (returns_text || returns_bin || returns_variant ||
                        returns_object || returns_struct)) {
        const LabelId skip_free = ctx.emitter.create_label();
        if (link_image_call) {
            // LinkImage：返回值已在 eax；实参区起点在 [esp+4]。
            for (const std::uint32_t slot : owned_text_slots) {
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, 4 + slot));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, skip_free);
            }
            for (const std::uint32_t slot : owned_bin_slots) {
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, 4 + slot));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, skip_free);
            }
            for (const std::uint32_t slot : owned_variant_slots) {
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, 4 + slot));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, skip_free);
            }
            for (const std::uint32_t slot : owned_object_slots) {
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, 4 + slot));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, skip_free);
            }
        } else {
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
            for (const std::uint32_t slot : owned_text_slots) {
                ctx.emitter.mov_r32_mem(
                    Reg::ecx, mem(Reg::esp, kMdataSize + slot));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, skip_free);
            }
            for (const std::uint32_t slot : owned_bin_slots) {
                ctx.emitter.mov_r32_mem(
                    Reg::ecx, mem(Reg::esp, kMdataSize + slot));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, skip_free);
            }
            for (const std::uint32_t slot : owned_variant_slots) {
                ctx.emitter.mov_r32_mem(
                    Reg::ecx, mem(Reg::esp, kMdataSize + slot));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, skip_free);
            }
            for (const std::uint32_t slot : owned_object_slots) {
                ctx.emitter.mov_r32_mem(
                    Reg::ecx, mem(Reg::esp, kMdataSize + slot));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, skip_free);
            }
        }
        if (returns_variant) {
            // Variant：VariantClear(命令 609) 后 _krnl_MFree（ECL 0x35c80）。
            emit_variant_clear_free(ctx, Reg::eax);
        } else if (returns_object) {
            // 本批（§1）：丢弃的对象临时块 ObjClear + MFree（ECL
            // comobj_real 0x187）。
            emit_object_clear_free(ctx, Reg::eax);
        } else if (returns_struct) {
            // 丢弃元素型结构返回：先析构拥有型字段，再 MFree 块
            // （POD 结构等价于直接 MFree；ECL egrid_discard 实测）。
            const StructLayout* layout =
                returns.type_code != 0
                    ? ctx.data_layout.find_struct(returns.type_code)
                    : nullptr;
            if (layout != nullptr) {
                if (auto status = emit_destroy_struct_element_block(
                        ctx, *layout, Reg::eax);
                    !status.ok()) {
                    return status;
                }
            } else {
                emit_bin_free_eax(ctx);
            }
        } else {
            emit_bin_free_eax(ctx);
        }
        ctx.emitter.bind_label(skip_free);
    }

    // 读取返回值。
    if (link_image_call) {
        // MCallKrnlLibCmd 返回 eax=lo / edx=hi / ecx=dt，无需返回槽。
        // capture_unit_result：eax/edx/ecx 即 {obj,unit,typeCode}，直接保留。
        if (returns.has_value && returns.supported) {
            if (returns_double && !capture_unit_result) {
                ctx.emitter.sub_r32_imm32(Reg::esp, 8);
                ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::eax);
                ctx.emitter.mov_mem_r32(mem(Reg::esp, 4), Reg::edx);
                ctx.emitter.fld_mem64(mem(Reg::esp));
                ctx.emitter.add_r32_imm32(Reg::esp, 8);
                // 作为语句丢弃 double 返回值时弹出，保持 x87 栈平衡。
                if (!need_value) ctx.emitter.fstp_st(0);
            } else if (returns_all) {
                // C9-5：MCallKrnlLibCmd 返回 EAX=lo / EDX=hi / ECX=dt。
                // 语句丢弃按 ECL p3 释放文本/字节集临时块。
                if (!need_value) emit_all_release_if_owned(ctx);
            }
            // int/bool/text/binary：eax 已是结果。
            // R14-2：窄整数返回（Byte/Short）只在 EAX 低 8/16 位有效，
            // 按 Int 消费点归一化（Byte 零扩展 / Short 符号扩展）；
            // 对已扩展值幂等（_krnl_MCallKrnlLibCmd 返回 pRet.lo）。
            const std::uint32_t narrow_code = returns.dt & ~0x20000000u;
            if (returns.type == ValueType::Int && narrow_code == kDtShort) {
                ctx.emitter.movsx_r32_r16(Reg::eax, Reg16::ax);
            } else if (returns.type == ValueType::Int &&
                       narrow_code == kDtByte) {
                ctx.emitter.and_r32_imm32(Reg::eax, 0xFFu);
            }
        } else if (need_value) {
            return common::Status::failure(
                "codegen not implemented for library command " +
                command_label(command) + " return value");
        }
    } else {
        if (capture_unit_result) {
            // 窗口单元返回值命令：pRet = {obj, unit, typeCode}，三值同时
            // 交给调用点（ECL 的 eax/edx/ecx 语义）。
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 0));
            ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, 4));
            ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, 8));
        } else if (returns.has_value && returns.supported) {
            if (returns_double) {
                ctx.emitter.fld_mem64(mem(Reg::esp));
                // 作为语句丢弃 double 返回值时立即弹出，保持 x87 栈平衡；
                // 否则 st0 残留会逐次耗尽 8 个 x87 寄存器（7 次后库调用出错）。
                if (!need_value) ctx.emitter.fstp_st(0);
            } else if (returns_long || returns_component) {
                // 长整数/组件返回槽：表达式结果 EDX:EAX（ECL OBJ）。
                // 组件 = {obj=lo, unit=hi}，不释放、不 clone。
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
                ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, 4));
            } else if (returns_all) {
                // C9-5：COFF 静态调用 pRet 12B = {lo@0, hi@4, dt@8}。
                // 在 `add esp,12` 前读三值；语句丢弃按 dt 释放临时块。
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
                ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, 4));
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, 8));
                if (!need_value) emit_all_release_if_owned(ctx);
            } else {
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
            }
            // R14-2：窄整数返回（Byte/Short）只写返回槽低 8/16 位。
            // 消费点按 Int 归一化：Byte 零扩展（防御性，pRet 已清零）、
            // Short 符号扩展（-1 存 0x0000FFFF → -1），与 ECL 调用点一致
            // （docs/reference/narrow-int-expr-evidence.md §3.1/§6.1）。
            const std::uint32_t narrow_code = returns.dt & ~0x20000000u;
            if (returns.type == ValueType::Int && narrow_code == kDtShort) {
                ctx.emitter.movsx_r32_r16(Reg::eax, Reg16::ax);
            } else if (returns.type == ValueType::Int &&
                       narrow_code == kDtByte) {
                ctx.emitter.and_r32_imm32(Reg::eax, 0xFFu);
            }
        } else if (need_value) {
            return common::Status::failure(
                "codegen not implemented for library command " +
                command_label(command) + " return value");
        }

        ctx.emitter.add_r32_imm32(Reg::esp, kMdataSize);  // 释放返回槽
    }

    // W35a：释放 owned 临时文本实参（静态/动态库一致）。返回值先保存到
    // 栈上；若返回文本指针与某个实参相同（库借用输入），跳过该实参。
    // W20c4：owned 字节集临时实参同样在此释放。
    // 注：动态库文本返回已由 ecxx_take_text_result 复制进 krnl_MMalloc 块，
    // 与静态库同走 TextOwner::Owned，释放路径统一为 _krnl_MFree。
    if (!owned_text_slots.empty() || !owned_bin_slots.empty() ||
        !owned_variant_slots.empty() || !owned_object_slots.empty()) {
        // LinkImage：esp 指向 argc 槽，实参区从 [esp+4] 开始；
        // COFF：esp 指向已释放返回槽后的实参区起点。
        const std::uint32_t arg_base = link_image_call ? 4u : 0u;
        std::uint32_t saved = 0;
        if (need_value) {
            if (returns_double) {
                ctx.emitter.sub_r32_imm32(Reg::esp, 8);
                ctx.emitter.fstp_mem64(mem(Reg::esp));
                saved = 8;
            } else if (returns_long || returns_component) {
                ctx.emitter.push_r32(Reg::edx);
                ctx.emitter.push_r32(Reg::eax);
                saved = 8;
            } else if (returns_all) {
                // C9-5：ALL 三寄存器 {lo, hi, dt} 整组保存（12B）。
                // 栈序：[esp]=lo(EAX)、[esp+4]=hi(EDX)、[esp+8]=dt(ECX)。
                ctx.emitter.push_r32(Reg::ecx);
                ctx.emitter.push_r32(Reg::edx);
                ctx.emitter.push_r32(Reg::eax);
                saved = 12;
            } else {
                ctx.emitter.push_r32(Reg::eax);
                saved = 4;
            }
        }
        for (const std::uint32_t slot : owned_text_slots) {
            if (need_value && (returns_text || returns_all)) {
                const LabelId skip = ctx.emitter.create_label();
                ctx.emitter.mov_r32_mem(
                    Reg::eax, mem(Reg::esp, slot + saved + arg_base));
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, skip);
                emit_text_free_eax(ctx);
                ctx.emitter.bind_label(skip);
            } else {
                ctx.emitter.mov_r32_mem(
                    Reg::eax, mem(Reg::esp, slot + saved + arg_base));
                emit_text_free_eax(ctx);
            }
        }
        for (const std::uint32_t slot : owned_bin_slots) {
            if (need_value && (returns_bin || returns_all)) {
                const LabelId skip = ctx.emitter.create_label();
                ctx.emitter.mov_r32_mem(
                    Reg::eax, mem(Reg::esp, slot + saved + arg_base));
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, skip);
                emit_bin_free_eax(ctx);
                ctx.emitter.bind_label(skip);
            } else {
                ctx.emitter.mov_r32_mem(
                    Reg::eax, mem(Reg::esp, slot + saved + arg_base));
                emit_bin_free_eax(ctx);
            }
        }
        // 批 3i：Variant 临时实参/接收者，VariantClear + MFree。
        for (const std::uint32_t slot : owned_variant_slots) {
            if (need_value && returns_variant) {
                const LabelId skip = ctx.emitter.create_label();
                ctx.emitter.mov_r32_mem(
                    Reg::eax, mem(Reg::esp, slot + saved + arg_base));
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, skip);
                emit_variant_clear_free(ctx, Reg::eax);
                ctx.emitter.bind_label(skip);
            } else {
                ctx.emitter.mov_r32_mem(
                    Reg::eax, mem(Reg::esp, slot + saved + arg_base));
                emit_variant_clear_free(ctx, Reg::eax);
            }
        }
        // 本批（§1）：owned 对象临时实参/接收者，ObjClear + MFree。
        for (const std::uint32_t slot : owned_object_slots) {
            if (need_value && returns_object) {
                const LabelId skip = ctx.emitter.create_label();
                ctx.emitter.mov_r32_mem(
                    Reg::eax, mem(Reg::esp, slot + saved + arg_base));
                ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp));
                ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, skip);
                emit_object_clear_free(ctx, Reg::eax);
                ctx.emitter.bind_label(skip);
            } else {
                ctx.emitter.mov_r32_mem(
                    Reg::eax, mem(Reg::esp, slot + saved + arg_base));
                emit_object_clear_free(ctx, Reg::eax);
            }
        }
        if (need_value) {
            if (returns_double) {
                ctx.emitter.fld_mem64(mem(Reg::esp));
                ctx.emitter.add_r32_imm32(Reg::esp, 8);
            } else if (returns_long || returns_component) {
                ctx.emitter.pop_r32(Reg::eax);
                ctx.emitter.pop_r32(Reg::edx);
            } else if (returns_all) {
                ctx.emitter.pop_r32(Reg::eax);
                ctx.emitter.pop_r32(Reg::edx);
                ctx.emitter.pop_r32(Reg::ecx);
            } else {
                ctx.emitter.pop_r32(Reg::eax);
            }
        }
    }
    // G2（--epk-dispatch）：挂接核心库 658/659（载入易包文件/数据）。
    // 命令本体照常执行；桩自己读文件/取字节集并注册，表达式结果改用桩
    // 返回值（ECL：成功为真；658 省略名字按文件名词干注册，659 空名假）。
    // 实参 MDATA 数组此时
    // 仍在栈顶（COFF 通路；LinkImage 通路不派发）。
    if (!link_image_call &&
        (ctx.options.epk_dispatch != nullptr ||
         ctx.options.epk_runtime_enabled) &&
        ref.kind == ast::RefKind::Core &&
        (ref.tag == 658u || ref.tag == 659u) && argc >= 1) {
        ctx.emitter.push_r32(Reg::eax);  // 暂存命令返回值（逻辑型）
        if (ref.tag == 658u) {
            // ecxx_epk_after_load(ok, path, name)
            // 栈：[esp]=暂存返回值，[esp+4]=path 槽，[esp+16]=name 槽。
            if (argc >= 2) {
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 16));
            } else {
                ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);  // 省略 → NULL
            }
            ctx.emitter.push_r32(Reg::eax);  // name
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 8));
            ctx.emitter.push_r32(Reg::eax);  // path
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 12));
            ctx.emitter.push_r32(Reg::eax);  // ok（桩忽略）
            const std::size_t call_start = ctx.emitter.size();
            ctx.emitter.call_rel32(0);
            ctx.fixups.push_back(ctx.fixup(
                static_cast<std::uint32_t>(call_start + 1),
                "_ecxx_epk_after_load", kRelRel32));
            ctx.emitter.add_r32_imm32(Reg::esp, 12);  // 清 3 参
            ctx.emitter.add_r32_imm32(Reg::esp, 4);   // 丢弃暂存值
        } else {
            // ecxx_epk_after_load_data(ok, name, data, size)
            if (argc >= 2) {
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 16));
            } else {
                ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);  // 无数据 → NULL
            }
            ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
            const LabelId null_data = ctx.emitter.create_label();
            const LabelId have_size = ctx.emitter.create_label();
            ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
            ctx.emitter.jcc_label(Condition::e, null_data);
            ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::eax, 4));
            ctx.emitter.jmp_label(have_size);
            ctx.emitter.bind_label(null_data);
            ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
            ctx.emitter.bind_label(have_size);
            ctx.emitter.push_r32(Reg::edx);   // size
            ctx.emitter.push_r32(Reg::eax);   // data
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 12));
            ctx.emitter.push_r32(Reg::eax);   // name
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 12));
            ctx.emitter.push_r32(Reg::eax);   // ok
            const std::size_t call_start = ctx.emitter.size();
            ctx.emitter.call_rel32(0);
            ctx.fixups.push_back(ctx.fixup(
                static_cast<std::uint32_t>(call_start + 1),
                "_ecxx_epk_after_load_data", kRelRel32));
            ctx.emitter.add_r32_imm32(Reg::esp, 16);  // 清 4 参
            ctx.emitter.add_r32_imm32(Reg::esp, 4);   // 丢弃暂存值
        }
        // 表达式结果 = 桩返回值（eax），不再恢复静态 krnln 的返回值。
    }
    // B99：661 `易包是否被载入`。静态桩的注册表与 krnln_static 的模块表
    // 是两套数据；658 载入后必须用桩结果覆盖，否则查询恒假。ECL 空名恒真
    // （主程序以空名登记，b82 §1.4）；显式名大小写不敏感查桩注册表。
    // 此时实参 MDATA 数组仍在栈顶（同 658/659）。
    if (!link_image_call &&
        (ctx.options.epk_dispatch != nullptr ||
         ctx.options.epk_runtime_enabled) &&
        ref.kind == ast::RefKind::Core && ref.tag == 661u) {
        ctx.emitter.push_r32(Reg::eax);  // 暂存命令返回值
        if (argc >= 1) {
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));  // name lo
        } else {
            ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);  // 无参 → 空名
        }
        ctx.emitter.push_r32(Reg::eax);  // name
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));  // 暂存返回值
        ctx.emitter.push_r32(Reg::eax);  // krnln_result（桩忽略）
        const std::size_t call_start = ctx.emitter.size();
        ctx.emitter.call_rel32(0);
        ctx.fixups.push_back(ctx.fixup(
            static_cast<std::uint32_t>(call_start + 1),
            "_ecxx_epk_is_loaded", kRelRel32));
        ctx.emitter.add_r32_imm32(Reg::esp, 12);  // 清 2 参 + 暂存值
    }
    if (link_image_call) {
        ctx.emitter.add_r32_imm32(
            Reg::esp, arg_bytes + 4 + temp_lvalue_bytes);
    } else if (arg_bytes != 0 || temp_lvalue_bytes != 0) {
        ctx.emitter.add_r32_imm32(Reg::esp,
                                  arg_bytes + temp_lvalue_bytes);
    }
    // W20c2：释放 AS_RECEIVE_VAR_ARRAY 的旧数组块（含文本/字节集元素），
    // 再给非成员数组置 owned=1，使后续扩容/退出走统一的 _krnl_MFree 路径。
    // 旧块 == 新块（库就地改写，如数组排序）时不释放，也不改所有权。
    if (!received_old_arrays.empty()) {
        const bool save_eax = need_value && !returns_double;
        if (save_eax) ctx.emitter.push_r32(Reg::eax);
        const std::int32_t saved_base = save_eax ? 4 : 0;
        const std::size_t saved_count = received_old_arrays.size();
        for (std::size_t k = 0; k < saved_count; ++k) {
            const ArrayRef& array = received_old_arrays[k];
            const std::int32_t old_offset =
                saved_base + static_cast<std::int32_t>(
                                 4 * (saved_count - 1 - k));
            const LabelId no_free = ctx.emitter.create_label();
            const LabelId done = ctx.emitter.create_label();
            emit_array_block(ctx, array, Reg::edx);  // 库写入的新块
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, old_offset));
            // 旧块 == 新块（库就地改写，如数组排序）：不释放、不改所有权。
            ctx.emitter.cmp_r32_r32(Reg::eax, Reg::edx);
            ctx.emitter.jcc_label(Condition::e, done);
            // 局部/全局定长数组的旧块在栈帧/.data，绝不能 MFree；只有
            // owned=1（本程序/库分配过堆块）时才释放。成员数组的块恒为
            // 本程序分配的堆块，无需标志。旧块为 0 时无可释放。
            ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
            ctx.emitter.jcc_label(Condition::e, no_free);
            if (!array.is_member) {
                emit_array_owned_load(ctx, array, Reg::ecx);
                ctx.emitter.test_r32_r32(Reg::ecx, Reg::ecx);
                ctx.emitter.jcc_label(Condition::e, no_free);
            }
            if (auto status = emit_free_array_block(
                    ctx, Reg::eax, array.element_type, array.element_size,
                    array.element_struct, array.element_class,
                    dll_text_array_needs_safe_free(ctx, array));
                !status.ok()) {
                return status;
            }
            // 库写入了新块（old != new）：非成员数组接管所有权。
            ctx.emitter.bind_label(no_free);
            if (!array.is_member) emit_array_owned_set(ctx, array, 1);
            ctx.emitter.bind_label(done);
        }
        // 栈布局：[esp]=保存的返回值（若 save_eax），其后依次为旧块指针。
        // 必须先弹出返回值，再丢弃旧块指针，否则 EAX 会拿到第一个旧块指针。
        if (save_eax) ctx.emitter.pop_r32(Reg::eax);
        ctx.emitter.add_r32_imm32(
            Reg::esp, static_cast<std::uint32_t>(4 * saved_count));
    }
    // 动态库文本返回也按 Owned：运行期桩固定把它复制到 krnl_MMalloc 块，
    // 与静态库返回使用同一释放路径（_krnl_MFree）。
    ctx.expr_owner = returns_text ? TextOwner::Owned : TextOwner::None;
    ctx.expr_bin_owner = returns_bin ? BinOwner::Owned : BinOwner::None;
    // 批 3i：库返回的 Variant 16B 块归调用方；作为表达式值时由上层转移/
    // 释放，语句位置已在上面释放。
    ctx.expr_variant_owned = returns_variant && need_value;
    // 本批（§1）：库返回的对象块归调用方（Owned）；作为表达式值时由上层
    // 转移/克隆/释放，语句位置已在上面清理。
    ctx.expr_object_owner =
        returns_object && need_value ? ObjectOwner::Owned : ObjectOwner::None;
    // 元素型结构返回块所有权归调用方（非语句位置）：整体赋值时
    // emit_struct_assign 按 Owned 走“释放旧块后直接安装”的转移路径。
    ctx.expr_struct_owner =
        returns_struct && need_value ? StructOwner::Owned : StructOwner::None;
    // C9-5：通用型返回值携带运行期 dt（ECX），文本/字节集块归调用方
    // （赋值接管、拼接/实参消费/语句丢弃释放）。
    ctx.expr_all_valid = returns_all && need_value;
    ctx.expr_all_owned = returns_all && need_value;
    if (dynamic_call) {
        ++ctx.dynamic_calls;
        if (returns.has_value && returns.type == ValueType::Text) {
            ++ctx.dynamic_text_calls;
        }
    } else {
        ++ctx.library_calls;
    }
    if (result_type != nullptr) *result_type = returns.type;
    return {};
}

// 求值窗口单元返回值命令（取标记组件/取事件组件/取所找到组件），后置
// eax=obj / edx=unit。expected != 0 时运行期检查 ecx==expected，否则
// MReportError(5, methodTag, offset)。ECL 1.2.5.7 对组件型方法的
// `返回 (取标记组件 (1))` 在被调方内直接做该检查并转发 EDX:EAX
// （tmp/r22-r2/win-ret_ecl.dis 0x19c-0x20b）。
// 检查前保存 obj/unit：MReportError 可能改写寄存器。
common::Status emit_unit_result_value(Context& ctx, const ast::Expr& call,
                                      std::uint32_t expected) {
    const ast::Ref* ref = ast::ref_at(ctx.program, call.ref);
    if (ref == nullptr) {
        return common::Status::failure(
            "codegen: 窗口单元返回值命令缺少引用");
    }
    ValueType result_type = ValueType::Int;
    // capture_unit_result：调用后 eax=obj / edx=unit / ecx=typeCode。
    if (auto status = emit_library_call(
            ctx, *ref, call.kids, true, &result_type, call.expr_a,
            call.extra, true);
        !status.ok()) {
        return status;
    }
    const std::uint32_t wanted = expected & ~0x20000000u;
    if (wanted == 0) return {};
    ctx.emitter.push_r32(Reg::eax);  // obj
    ctx.emitter.push_r32(Reg::edx);  // unit
    const LabelId ok = ctx.emitter.create_label();
    ctx.emitter.cmp_r32_imm32(Reg::ecx, wanted);
    ctx.emitter.jcc_label(Condition::e, ok);
    ctx.emitter.push_imm32(static_cast<std::uint32_t>(ctx.emitter.size()));
    ctx.emitter.push_imm32(ctx.method.tag);
    ctx.emitter.push_imm32(kErrorUnitTypeMismatch);
    emit_extern_call(ctx, "_krnl_MReportError");
    ctx.emitter.add_r32_imm32(Reg::esp, 12);
    ctx.emitter.bind_label(ok);
    ctx.emitter.pop_r32(Reg::edx);  // unit
    ctx.emitter.pop_r32(Reg::eax);  // obj
    return {};
}

// ---------- W22：工程 DLL 命令调用 ----------

// ---------- C9-3：EPK 返回值的跨库实例安全闸 ----------
//
// 证据 docs/reference/clone-ownership-probe.md §3.3/§4.2：
//   EPK 返回的库元素块本身是宿主堆（MFree 合法），但块内资源属于 EPK
//   侧**动态库实例**（help 0x08 惰性加载 `<库>.fne`）。消费者静态链接
//   同名 `<库>_static.lib` 时，静态析构命令释放动态实例创建的对象 →
//   0xC0000374 堆损坏。文本/字节集返回已在派发边界深拷贝；纯 POD 结构
//   的字段也是宿主堆，可安全释放。因此只对“库元素型/组件型/类对象”以及
//   递归包含它们的结构拒绝**赋值/消费**路径。
//   krnln 例外：EPK 运行期的 help 向量直接复用宿主的静态 _krnl_* 实例，
//   不存在两份实例（scripts/stub/epk_runtime_stub.c 头部说明）。
namespace {

struct EpkOwnershipRisk {
    std::string type_name;
    std::string library;   // 空 = 非库类型（类对象）
    bool class_object = false;
};

std::string epk_hex_code(std::uint32_t code) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "0x%08X", code);
    return buffer;
}

// 支持库对象类型码 → 元数据里的显示名（诊断用；读取失败回退十六进制）。
std::string epk_support_type_name(Context& ctx, std::uint32_t type_code) {
    const std::uint32_t code = type_code & ~0x20000000u;
    const std::uint32_t low = code & 0xFFFFu;
    const std::string short_name = type_code_library_short_name(ctx, code);
    if (low != 0 && !short_name.empty()) {
        auto loaded = static_library_metadata(ctx, short_name);
        if (loaded.ok()) {
            const libmeta::LibraryInfo& library = *loaded.value();
            if (low - 1u < library.types.size()) {
                return library.types[low - 1u].name;
            }
        }
    }
    return epk_hex_code(code);
}

bool epk_static_library_linked(const Context& ctx,
                               const std::string& short_name) {
    const auto* linked = ctx.options.static_library_short_names;
    if (linked == nullptr || short_name.empty()) return false;
    if (short_name == "krnln") return false;  // 宿主 help 与 EPK 共用实例
    return linked->find(short_name) != linked->end();
}

void inspect_epk_return_type(Context& ctx, std::uint32_t type_code,
                             std::vector<EpkOwnershipRisk>& risks,
                             std::uint32_t depth);

void inspect_epk_return_fields(Context& ctx,
                               const std::vector<StructField>& fields,
                               std::vector<EpkOwnershipRisk>& risks,
                               std::uint32_t depth) {
    if (depth > 16) return;
    for (const StructField& field : fields) {
        if (field.is_class) {
            const ClassLayout* cls =
                ctx.data_layout.find_class(field.type_code);
            if (cls != nullptr) {
                risks.push_back(EpkOwnershipRisk{
                    std::string(ast::string_at(ctx.program, cls->name)), {},
                    true});
            }
            continue;
        }
        if (field.is_struct) {
            inspect_epk_return_type(ctx, field.type_code, risks, depth + 1);
            continue;
        }
        if (field.is_array) {
            if (field.array_element_is_class) {
                const ClassLayout* cls =
                    ctx.data_layout.find_class(field.type_code);
                if (cls != nullptr) {
                    risks.push_back(EpkOwnershipRisk{
                        std::string(ast::string_at(ctx.program, cls->name)), {},
                        true});
                }
                continue;
            }
            if (field.array_element_is_component ||
                field.array_element_is_struct) {
                inspect_epk_return_type(ctx, field.type_code, risks,
                                        depth + 1);
                continue;
            }
            inspect_epk_return_type(ctx, field.type_code, risks, depth + 1);
            continue;
        }
        if (field.is_component) {
            const std::string library =
                type_code_library_short_name(ctx, field.type_code);
            if (epk_static_library_linked(ctx, library)) {
                risks.push_back(EpkOwnershipRisk{
                    epk_support_type_name(ctx, field.type_code), library,
                    false});
            }
            continue;
        }
        inspect_epk_return_type(ctx, field.type_code, risks, depth + 1);
    }
}

void inspect_epk_return_type(Context& ctx, std::uint32_t type_code,
                             std::vector<EpkOwnershipRisk>& risks,
                             std::uint32_t depth) {
    if (depth > 16) return;
    const std::uint32_t code = type_code & ~0x20000000u;
    if (code == 0) return;
    const std::uint32_t high = (code >> 16) & 0xFFFFu;
    const std::uint32_t low = code & 0xFFFFu;
    // 内置标量/系统类型（0x8000xxxx）与 krnln 低区（除元素型布局外）不是
    // 支持库实例对象，不需要跨实例检查。
    if (high == 0 || low == 0 || high >= 0x8000u) return;
    if (const ClassLayout* cls = ctx.data_layout.find_class(code);
        cls != nullptr) {
        risks.push_back(EpkOwnershipRisk{
            std::string(ast::string_at(ctx.program, cls->name)), {}, true});
        return;
    }
    if (const StructLayout* layout = ctx.data_layout.find_struct(code);
        layout != nullptr) {
        if (layout->from_support_element) {
            const std::string library =
                type_code_library_short_name(ctx, code);
            if (epk_static_library_linked(ctx, library)) {
                std::string name(ast::string_at(ctx.program, layout->name));
                if (name.empty()) {
                    name = epk_support_type_name(ctx, code);
                }
                risks.push_back(EpkOwnershipRisk{std::move(name), library,
                                                 false});
            }
            return;
        }
        inspect_epk_return_fields(ctx, layout->fields, risks, depth + 1);
        return;
    }
    switch (support_object_kind(ctx, code)) {
        case SupportObjectKind::Element:
        case SupportObjectKind::Component: {
            const std::string library =
                type_code_library_short_name(ctx, code);
            if (epk_static_library_linked(ctx, library)) {
                risks.push_back(EpkOwnershipRisk{
                    epk_support_type_name(ctx, code), library, false});
            }
            break;
        }
        default:
            break;
    }
}

// 赋值/消费 EPK 返回值前的硬性检查。返回失败时给出跨实例析构诊断；
// 语句丢弃路径不经过这里（只 MFree 块，不调用库析构，见 R9-4 B3）。
// C91-0(b)：类对象风险不依赖 `static_library_short_names`。krnln-only
// 工程（该集合为 nullptr）消费外部 EPK 的类返回同样会跨实例析构/访问
// EPK 侧 vtable，必须拒绝；支持库实例风险仍由 `epk_static_library_linked`
// 按实际静态链入集合判定（多库共存但无类签名时不误伤）。
common::Status check_epk_return_ownership(Context& ctx,
                                          const ast::Method& method,
                                          const ExternalEpkDispatch& dispatch) {
    if (method.ret_type == 0) return {};
    std::vector<EpkOwnershipRisk> risks;
    inspect_epk_return_type(ctx, method.ret_type, risks, 1);
    if (risks.empty()) return {};
    std::string types;
    std::string libraries;
    bool has_class = false;
    for (const EpkOwnershipRisk& risk : risks) {
        if (!types.empty()) types += "、";
        types += risk.type_name;
        if (!risk.class_object) {
            if (!libraries.empty()) libraries += "、";
            libraries += risk.library;
        } else {
            has_class = true;
        }
    }
    std::string message =
        "codegen: EPK \"" + dispatch.epk_name + "\" 方法 \"" +
        std::string(ast::string_at(ctx.program, method.name)) +
        "\" 返回 " + types + "；";
    if (!libraries.empty()) {
        message += "消费者静态链接了同名支持库（" + libraries +
                   "），该返回值由 EPK 侧动态库实例分配，不能用静态库"
                   "析构/消费（跨实例释放会导致堆损坏 0xC0000374）。"
                   "请与 EPK 使用同一动态库实例，或在 EPK 内部释放该对象。";
    }
    if (has_class) {
        if (!libraries.empty()) message += " ";
        message +=
            "类对象由 EPK 侧类实现构造/析构，消费者不能消费该返回值"
            "（跨实例释放会导致堆损坏 0xC0000374）。";
    }
    return common::Status::failure(std::move(message));
}

}  // namespace

// 首版结构参数的栈临时区上限；超过时明确报错（ECL 用 MMalloc，后续再改）。
common::Status emit_epk_dispatch_call(
    Context& ctx, const ast::Ref& ref, const ExternalEpkDispatch& dispatch,
    bool as_statement, ast::Range args, ast::ExprId receiver,
    ValueType* result_type) {
    const ast::Method* method = nullptr;
    std::uint32_t index = dispatch.consumer_index;
    if (index < ctx.program.methods.size() &&
        ctx.program.methods[index].tag == dispatch.consumer_tag) {
        method = &ctx.program.methods[index];
    } else {
        for (std::size_t i = 0; i < ctx.program.methods.size(); ++i) {
            if (ctx.program.methods[i].tag == dispatch.consumer_tag) {
                method = &ctx.program.methods[i];
                index = static_cast<std::uint32_t>(i);
                break;
            }
        }
    }
    if (method == nullptr) {
        return common::Status::failure(
            "codegen: EPK 派发找不到消费者声明桩 TAG " +
            std::to_string(dispatch.consumer_tag) + "（EPK " +
            dispatch.epk_name + "）");
    }
    // C9-3：赋值/实参/成员消费路径必须过跨库实例安全闸；语句丢弃只
    // MFree 返回块（不调用库析构），由 emit_user_call_impl 单独处理。
    if (!as_statement) {
        if (auto status =
                check_epk_return_ownership(ctx, *method, dispatch);
            !status.ok()) {
            return status;
        }
    }
    UserMethodTarget target;
    target.tag = method->tag;
    target.index = index;
    target.params = method->params;
    target.ret_type = method->ret_type;
    target.name = std::string(ast::string_at(ctx.program, method->name));
    target.symbol = "__ecxx_epk_target";
    target.emitted = true;
    return emit_user_call_impl(ctx, ref, as_statement, args, receiver,
                               result_type, &target, &dispatch);
}

// 字节集 `＋` 的 n 元链：逐项求值并调用 concat helper，中间结果拥有
// 所有权；未选中/已合并的临时块在拼接后释放。`{1,2}` 字面量按字节集
// 常量发射，不释放。调用方保证结果类型是 Binary 且 op==kOpAdd。
common::Status emit_variadic_inline(Context& ctx, std::uint16_t op,
                                    const ast::Range& kids) {
    if (kids.count < 2 ||
        kids.begin + kids.count > ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: inline operator requires at least two operands");
    }
    const std::uint32_t count = kids.count;
    auto child_at = [&](std::uint32_t index) {
        return ctx.program.arena.expr_children[kids.begin + index];
    };

    // 逻辑链（且/或）：.ec 的 21 调用形态会把 `a 且 b 且 c` 保留成
    // 3+ 实参 CallExpr（不是 Binary 树）。按左结合短路链发射：
    // 且：任一项为假 → 后续不执行，结果 0；或：任一项为真 → 结果 1。
    if (op == kOpAnd || op == kOpOr) {
        const ValueType first_type = type_of(ctx, child_at(0));
        if (auto status = emit_expr(ctx, child_at(0), 0); !status.ok()) {
            return status;
        }
        emit_normalize_bool(ctx, first_type);
        const LabelId done = ctx.emitter.create_label();
        for (std::uint32_t i = 1; i < count; ++i) {
            ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
            ctx.emitter.jcc_label(op == kOpAnd ? Condition::e
                                               : Condition::ne,
                                  done);
            const ValueType type = type_of(ctx, child_at(i));
            if (auto status = emit_expr(ctx, child_at(i), 0); !status.ok()) {
                return status;
            }
            emit_normalize_bool(ctx, type);
        }
        ctx.emitter.bind_label(done);
        return {};
    }

    // 位运算链：逐项向零截断成 32 位整数后左结合折叠（ECL 实测语义）。
    if (op == kOpBitAnd || op == kOpBitOr || op == kOpBitXor) {
        const ValueType first_type = type_of(ctx, child_at(0));
        if (auto status = emit_expr(ctx, child_at(0), 0); !status.ok()) {
            return status;
        }
        emit_value_to_int(ctx, first_type);
        for (std::uint32_t i = 1; i < count; ++i) {
            ctx.emitter.push_r32(Reg::eax);  // 左操作数（已截断）
            const ValueType type = type_of(ctx, child_at(i));
            if (auto status = emit_expr(ctx, child_at(i), 0); !status.ok()) {
                return status;
            }
            emit_value_to_int(ctx, type);
            emit_int_binary_top(ctx, op);
        }
        return {};
    }

    // 先按左结合推断整条链的结果类型（Text / Binary / Int / Double；
    // 长整数型操作数按批 67 规则提升为 Double）。
    // 与 infer_expr 的 n 元路径一致：字节集上下文里的数值数组字面量与
    // `选择(...,{..},{..})` 按字节集参与，`bin ＋ {0} ＋ {0}` 才能折叠成
    // 字节集拼接。
    ValueType final_type = type_of(ctx, child_at(0));
    ast::ExprId final_acc_id = child_at(0);
    for (std::uint32_t i = 1; i < count; ++i) {
        ValueType left = final_type;
        ValueType right = type_of(ctx, child_at(i));
        // B100-R8 项2：n 元 `{1}＋{2}＋…` 的字节集起点（与 infer_expr 一致）。
        if (op == kOpAdd &&
            literal_array_add_is_byteset(ctx, final_acc_id, child_at(i))) {
            left = ValueType::Binary;
            right = ValueType::Binary;
        }
        if (right == ValueType::Binary &&
            is_byteset_context_value(ctx, final_acc_id)) {
            left = ValueType::Binary;
        }
        if (left == ValueType::Binary &&
            is_byteset_context_value(ctx, child_at(i))) {
            right = ValueType::Binary;
        }
        // C10-3：通用型操作数在字节集链式拼接中按字节集处理。
        if (right == ValueType::Binary && left != ValueType::Binary &&
            expr_is_all_type(ctx, final_acc_id)) {
            left = ValueType::Binary;
        }
        if (left == ValueType::Binary && right != ValueType::Binary &&
            expr_is_all_type(ctx, child_at(i))) {
            right = ValueType::Binary;
        }
        if (left == ValueType::Text && right != ValueType::Text &&
            right != ValueType::Binary &&
            expr_is_all_type(ctx, child_at(i))) {
            right = ValueType::Text;
        }
        if (right == ValueType::Text && left != ValueType::Text &&
            left != ValueType::Binary &&
            expr_is_all_type(ctx, final_acc_id)) {
            left = ValueType::Text;
        }
        auto step = infer_binary_type(left, right, op);
        if (!step.ok()) return step.status();
        final_type = step.value();
        final_acc_id = child_at(i);
    }

    if (final_type == ValueType::Binary) {
        if (op != kOpAdd) {
            return common::Status::failure(
                "codegen not implemented for byteset operator " +
                std::to_string(op));
        }
        return emit_bin_concat_chain(ctx, kids);
    }

    if (final_type == ValueType::Text) {
        ensure_text_helper(ctx);
        if (auto status = emit_expr(ctx, child_at(0), 0); !status.ok()) {
            return status;
        }
        // 第一次连接时左串可能是借用/常量；此后累积值都是本链新分配的
        // owned 串（下一轮连接复制后释放）。
        TextOwner left_owner = text_operand_owner(ctx);
        ctx.emitter.push_r32(Reg::eax);  // 已连接的左串
        for (std::uint32_t i = 1; i < count; ++i) {
            if (auto status = emit_expr(ctx, child_at(i), 0); !status.ok()) {
                return status;
            }
            const TextOwner right_owner = text_operand_owner(ctx);
            std::uint32_t flags = 0;
            if (left_owner == TextOwner::Owned) flags |= 1u;
            if (right_owner == TextOwner::Owned) flags |= 2u;
            ctx.emitter.mov_r32_r32(Reg::ecx, Reg::eax);
            ctx.emitter.pop_r32(Reg::edx);
            ctx.emitter.push_imm32(flags);
            ctx.emitter.push_r32(Reg::ecx);  // 第二个参数（右串）
            ctx.emitter.push_r32(Reg::edx);  // 第一个参数（左串）
            ctx.emitter.call_label(ctx.text_helper);
            ctx.emitter.add_r32_imm32(Reg::esp, 12);
            left_owner = TextOwner::Owned;
            ctx.emitter.push_r32(Reg::eax);  // 累积结果留给下一轮
        }
        ctx.emitter.pop_r32(Reg::eax);
        ctx.expr_owner = TextOwner::Owned;
        return {};
    }

    if (final_type != ValueType::Int && final_type != ValueType::Double) {
        return common::Status::failure(
            "codegen: unsupported variadic inline operand type");
    }

    std::uint32_t index = 1;
    ValueType acc_type = type_of(ctx, child_at(0));
    // 整数阶段：只要累加值与下一操作数都是整数，就用 32 位运算。
    if (acc_type == ValueType::Double || acc_type == ValueType::Float ||
        acc_type == ValueType::Long) {
        // Float 首操作数先拓宽为 double；Long 首操作数（EDX:EAX 8B）先落
        // 8B 临时槽再 `fild QWORD` 拓宽为 double（ECL 实测，见
        // docs/reference/long-inline-add-abi.md）。两者都直接进入浮点阶段。
        emit_operand_as_double(ctx, child_at(0), acc_type);
        acc_type = ValueType::Double;
    } else if (acc_type == ValueType::Int ||
               acc_type == ValueType::Bool) {
        if (auto status = emit_expr(ctx, child_at(0), 0); !status.ok()) {
            return status;
        }
    } else {
        return common::Status::failure(
            "codegen: unsupported variadic inline operand type");
    }
    for (; index < count && acc_type != ValueType::Double; ++index) {
        const ValueType next_type = type_of(ctx, child_at(index));
        auto step = infer_binary_type(acc_type, next_type, op);
        if (!step.ok()) return step.status();
        if (step.value() == ValueType::Double) break;  // 转入浮点阶段
        if (next_type != ValueType::Int && next_type != ValueType::Bool) {
            return common::Status::failure(
                "codegen: unsupported variadic inline operand type");
        }
        ctx.emitter.push_r32(Reg::eax);  // 左操作数
        if (auto status = emit_expr(ctx, child_at(index), 0); !status.ok()) {
            return status;
        }
        emit_int_binary_top(ctx, op);
        acc_type = step.value();
    }
    if (index < count) {
        // 浮点阶段：整数累加值先提升为 double，之后逐项折叠。
        if (acc_type != ValueType::Double) {
            ctx.emitter.sub_r32_imm32(Reg::esp, 8);
            ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::eax);
            ctx.emitter.fild_mem32(mem(Reg::esp));
            ctx.emitter.fstp_mem64(mem(Reg::esp));
            acc_type = ValueType::Double;
        }
        for (; index < count; ++index) {
            const ValueType next_type = type_of(ctx, child_at(index));
            if (next_type != ValueType::Double &&
                next_type != ValueType::Float &&
                next_type != ValueType::Int &&
                next_type != ValueType::Bool &&
                next_type != ValueType::Long) {
                return common::Status::failure(
                    "codegen: unsupported variadic inline operand type");
            }
            emit_operand_as_double(ctx, child_at(index), next_type);
            emit_double_binary_top(ctx, op);
            if (index + 1 < count) {
                ctx.emitter.sub_r32_imm32(Reg::esp, 8);
                ctx.emitter.fstp_mem64(mem(Reg::esp));
            }
        }
    }
    return {};
}

// ---------- krnln reserved 1..56 内联伪命令发射 ----------
//
// 这些命令在核心库命令表里存在，但 `m_pCmdsFunc == NULL`（reserved != 0），
// 静态符号表里没有对应入口，ECL 也是编译期展开；因此必须由编译器内联
// （见 docs/reference/krnln-abi.md §6）。普通库命令（reserved==0 且
// has_impl）全部走 emit_library_call，不在此列。

// 取文本常量实参（十六进制/二进制只接受文本常量，ECL 10151/10152）。
common::Status emit_inline_numeric_text(Context& ctx, const ast::Range& args,
                                        std::uint32_t base,
                                        std::size_t max_digits,
                                        const char* command) {
    auto digits =
        inline_text_constant_argument(ctx, args, command);
    if (!digits.ok()) return digits.status();
    auto value = parse_inline_numeric_text(digits.value(), base, max_digits,
                                           command);
    if (!value.ok()) return value.status();
    ctx.emitter.mov_r32_imm32(Reg::eax, value.value());
    return {};
}

// 取程序名称(n)：ECL 只接受整数常量，编译期展开为文本常量。ECL 实测：
//   1=当前子程序名、2=当前程序集名、3=当前程序文件全路径、
//   4=程序信息中的程序名称、5=程序信息中的版本、6=路径+文件名(无扩展名)。
// ecxx 的 AST 只带 1/2；3..6 的工程元数据不在 codegen 可见范围（container
// 元数据在 CLI/文本层），按空文本编译并记录风险。
common::Status emit_inline_app_name(Context& ctx, const ast::Range& args) {
    auto which = inline_int_constant_argument(ctx, args, "取程序名称");
    if (!which.ok()) return which.status();
    std::string_view text;
    switch (which.value()) {
        case 1:
            text = ast::string_at(ctx.program, ctx.method.name);
            break;
        case 2: {
            for (const ast::Assembly& assembly : ctx.program.assemblies) {
                if (assembly.tag == ctx.method.owner) {
                    text = ast::string_at(ctx.program, assembly.name);
                    break;
                }
            }
            if (text.empty()) {
                // owner 缺失时按方法区间反查所属程序集。
                const std::ptrdiff_t method_index =
                    &ctx.method - ctx.program.methods.data();
                for (const ast::Assembly& assembly : ctx.program.assemblies) {
                    const std::uint32_t begin = assembly.methods.begin;
                    const std::uint32_t count = assembly.methods.count;
                    if (method_index >= static_cast<std::ptrdiff_t>(begin) &&
                        method_index <
                            static_cast<std::ptrdiff_t>(begin + count)) {
                        text = ast::string_at(ctx.program, assembly.name);
                        break;
                    }
                }
            }
            break;
        }
        default:
            if (ctx.warnings != nullptr) {
                ctx.warnings->push_back(
                    "取程序名称(" + std::to_string(which.value()) +
                    ") 的工程元数据在 codegen 不可见，按空文本编译");
            }
            break;
    }
    return emit_gbk_text_constant(ctx, text);
}

// 是否为空(参数)：ECL 10073/10074 只接受设置了“可空”标志的子程序参数。
// 实测 ABI：可空参数 = 值槽 + 4B 存在标志（未提供时 0）。
// 批 101e：ECL 1.2.5.7 对**任何** `通用型` 形参的 `是否为空` 报
// `错误(10051): “是否为空”库命令的参数“欲测试的参数变量”需要直接提供
// 数组或非数组变量。`（参考/非参考、可空/非可空均相同；证据
// tmp/b101e/p2_refall_opt_isempty.e 等，见
// docs/reference/b101e-ref-all-optional.md）。必须在可空标志查找之前
// 判定：`参考 通用型 可空` 虽然登记了 optional_flag_disp（ECL 确实压
// 4B 地址 + 4B 标志），但语言层仍禁止对其做 是否为空。
common::Status emit_inline_is_missing(Context& ctx, const ast::Range& args) {
    if (args.count != 1 ||
        args.begin + args.count > ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: 是否为空 requires one argument");
    }
    const ast::Expr* arg =
        ast::expr_at(ctx.program, ctx.program.arena.expr_children[args.begin]);
    if (arg == nullptr || arg->kind != ast::ExprKind::RefExpr) {
        return common::Status::failure(
            "codegen: 是否为空 只能接收子程序参数变量（ECL 10073）");
    }
    const ast::Ref* ref = ast::ref_at(ctx.program, arg->ref);
    if (ref == nullptr || ref->kind != ast::RefKind::Variable) {
        return common::Status::failure(
            "codegen: 是否为空 只能接收子程序参数变量（ECL 10073）");
    }
    // 模块 .ec 克隆/填充后 Ref 名字可能为空；回退到方法声明的参数名，
    // 保证诊断可定位（TAG 仍是权威）。
    const ast::VarDecl* declared = nullptr;
    for (std::uint32_t i = 0; i < ctx.method.params.count; ++i) {
        const std::uint32_t index = ctx.method.params.begin + i;
        if (index >= ctx.program.vars.size()) break;
        if (ctx.program.vars[index].tag != ref->tag) continue;
        declared = &ctx.program.vars[index];
        break;
    }
    if (declared != nullptr &&
        (declared->type & ~0x20000000u) == kDtAll) {
        return common::Status::failure(
            "错误(10051): “是否为空”库命令的参数“欲测试的参数变量”需要"
            "直接提供数组或非数组变量。");
    }
    const auto found = ctx.optional_flag_disp.find(ref->tag);
    if (found == ctx.optional_flag_disp.end()) {
        std::string param_name(ast::string_at(ctx.program, ref->name));
        if (param_name.empty() && declared != nullptr) {
            param_name =
                std::string(ast::string_at(ctx.program, declared->name));
        }
        if (param_name.empty()) {
            param_name = tag_hex(ref->tag);
        }
        return common::Status::failure(
            "codegen: 是否为空 测试的参数 \"" + param_name +
            "\" 没有设置\"可空\"标志，或该参数类型暂不支持可空 ABI"
            "（ECL 10074）");
    }
    const LabelId done = ctx.emitter.create_label();
    ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
    ctx.emitter.cmp_mem_imm32(mem(Reg::ebp, found->second), 0);
    ctx.emitter.jcc_label(Condition::ne, done);
    ctx.emitter.mov_r32_imm32(Reg::eax, 1);  // 未提供 → 真
    ctx.emitter.bind_label(done);
    return {};
}

// 删除成员(数组, 位置, 个数)：krnln 命令 61，reserved 38，fn==NULL，
// 无静态符号 → 编译器内联。ECL 实测语义：
//   - 位置 1 基；`个数` 省略为 1；返回**实际删除个数**（越界自动截断）；
//   - 位置是行主序扁平 1 基下标；常量位置 < 1 在编译期报 ECL 10089；
//   - 多维数组删除后转换为单维数组（命令说明）：先按运行期维头求
//     total=Π dims，再把元素区从 block+4+4*dims 前移到 block+8
//     （ECL `ecode+0x3b` + 删除序列，tmp/r33-r1/mdel2_ecl.dis）；
//   - 删除的元素若是文本/字节集，调用方负责释放（ECL 所有权规则）。
// 实现：块内原地搬移 + 更新维头；不缩容（保留容量，避免重分配与槽更新）。
common::Status emit_remove_element(Context& ctx, const ast::Range& args) {
    if (args.count < 2 || args.count > 3 ||
        args.begin + args.count > ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: 删除成员 requires array, position and optional count");
    }
    auto found = array_command_ref(
        ctx, ctx.program.arena.expr_children[args.begin]);
    if (!found.ok()) return found.status();
    const ArrayRef array = found.value();
    // D25：结构/类元素数组的元素槽是 4B 块指针；删除时先对被删元素块做
    // 递归析构（拥有型字段 + 类 _销毁）并 MFree，再按 4B 指针槽搬移。
    const bool element_indirect =
        array.element_is_struct || array.element_is_class;
    if (array.element_is_struct && array.element_struct == nullptr) {
        return common::Status::failure(
            "codegen: 删除成员 结构元素数组缺少元素布局");
    }
    if (array.element_is_class && array.element_class == nullptr) {
        return common::Status::failure(
            "codegen: 删除成员 类元素数组缺少元素布局");
    }
    // C22-3-D：组件型元素（LDT_WIN_UNIT，8B {obj,unit}）只是 8B 槽整体搬移，
    // 不构造/析构对象（ECL p_component_insert 实测 `3|8|2|8`，R22-R1 §2.6）。
    const std::uint32_t element_size =
        element_indirect ? 4u
                         : (array.element_size == 0 ? 4u
                                                    : array.element_size);

    // 常量位置 < 1：ECL 编译期 10089（运行期位置越界则返回 0 且不改数组）。
    // 复用 fold_const_number，覆盖字面量、`-1`、常量引用与算术常量表达式
    // （ECL 实测 0.5 / 0.9 / 1-2 均拒绝）。与 `插入成员` 的 10088 同型；
    // check 通路不含 codegen，因此本诊断当前为 codegen-only。
    const ast::ExprId pos_id = ctx.program.arena.expr_children[args.begin + 1];
    if (const auto position = fold_const_number(ctx.program, pos_id);
        position.has_value() && *position < 1.0) {
        return common::Status::failure(
            "codegen: “删除成员”命令的欲删除位置参数值必须大于或等于一"
            "（ECL 10089）");
    }

    // 栈：[pos][count][block] + 12B locals(total/start/removed)。
    if (auto status = emit_expr(ctx, pos_id, 0); !status.ok()) return status;
    emit_value_to_int(ctx, type_of(ctx, pos_id));
    ctx.emitter.push_r32(Reg::eax);
    if (args.count == 3) {
        const ast::ExprId count_id =
            ctx.program.arena.expr_children[args.begin + 2];
        // 省略的个数实参（`()`）等价于默认值 1（ECL 实测）。
        if (is_empty_literal(ctx, count_id)) {
            ctx.emitter.mov_r32_imm32(Reg::eax, 1);
        } else {
            if (auto status = emit_expr(ctx, count_id, 0); !status.ok())
                return status;
            emit_value_to_int(ctx, type_of(ctx, count_id));
        }
    } else {
        ctx.emitter.mov_r32_imm32(Reg::eax, 1);
    }
    ctx.emitter.push_r32(Reg::eax);
    emit_array_block(ctx, array, Reg::eax);
    ctx.emitter.push_r32(Reg::eax);
    ctx.emitter.sub_r32_imm32(Reg::esp, 12);
    // [esp]=total, [esp+4]=start, [esp+8]=removed；[esp+12]=block,
    // [esp+16]=count, [esp+20]=pos。

    const LabelId zero_result = ctx.emitter.create_label();
    const LabelId count_done = ctx.emitter.create_label();
    const LabelId copy_loop = ctx.emitter.create_label();
    const LabelId copy_done = ctx.emitter.create_label();
    const LabelId zero_loop = ctx.emitter.create_label();
    const LabelId zero_done = ctx.emitter.create_label();
    const LabelId update = ctx.emitter.create_label();
    const LabelId finish = ctx.emitter.create_label();

    ctx.emitter.mov_r32_mem(Reg::ebx, mem(Reg::esp, 12));  // block
    ctx.emitter.test_r32_r32(Reg::ebx, Reg::ebx);
    ctx.emitter.jcc_label(Condition::e, zero_result);

    // 运行期维头：dims=[block]，total=Π[block+4+4k]（ECL `ecode+0x3b`）。
    //   dims==1：total=[block+4]，保持原路径；
    //   dims>1 ：循环求乘积，删除成功后再把数据压到 block+8；
    //   dims<=0：空/畸形块按空数组返回 0（不改数组）。
    // 防御性偏离：ECL helper 不防护维数/乘积溢出，这里超限一律按空数组，
    // 避免读取越界维头或搬移巨量数据。
    // 声明维数是 uint8（≤255）；更大的运行期维头只可能来自损坏块。
    constexpr std::uint32_t kDimsGuard = 255;
    const LabelId total_1d = ctx.emitter.create_label();
    const LabelId total_done = ctx.emitter.create_label();
    const LabelId dims_loop = ctx.emitter.create_label();
    ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::ebx));  // dims
    ctx.emitter.test_r32_r32(Reg::ecx, Reg::ecx);
    ctx.emitter.jcc_label(Condition::le, zero_result);
    ctx.emitter.cmp_r32_imm32(Reg::ecx, 1);
    ctx.emitter.jcc_label(Condition::e, total_1d);
    ctx.emitter.cmp_r32_imm32(Reg::ecx, kDimsGuard);
    ctx.emitter.jcc_label(Condition::a, zero_result);
    ctx.emitter.mov_r32_imm32(Reg::eax, 1);
    ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
    ctx.emitter.bind_label(dims_loop);
    ctx.emitter.imul_r32_mem(Reg::eax, mem(Reg::ebx, Reg::edx, 4, 4));
    ctx.emitter.jcc_label(Condition::o, zero_result);  // 乘积溢出防御
    ctx.emitter.inc_r32(Reg::edx);
    ctx.emitter.cmp_r32_r32(Reg::edx, Reg::ecx);
    ctx.emitter.jcc_label(Condition::b, dims_loop);
    ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::eax);  // total
    ctx.emitter.jmp_label(total_done);
    ctx.emitter.bind_label(total_1d);
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::ebx, 4));  // 1 维长度
    ctx.emitter.mov_mem_r32(mem(Reg::esp), Reg::eax);     // total
    ctx.emitter.bind_label(total_done);

    // start = pos-1；pos<1 或 start>=total → 删除 0 个。
    ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, 20));
    ctx.emitter.cmp_r32_imm32(Reg::ecx, 1);
    ctx.emitter.jcc_label(Condition::l, zero_result);
    ctx.emitter.dec_r32(Reg::ecx);
    ctx.emitter.cmp_r32_r32(Reg::ecx, Reg::eax);
    ctx.emitter.jcc_label(Condition::ae, zero_result);
    ctx.emitter.mov_mem_r32(mem(Reg::esp, 4), Reg::ecx);  // start

    // removed = min(count, total-start)；count<=0 → 0。
    ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, 16));
    ctx.emitter.test_r32_r32(Reg::edx, Reg::edx);
    ctx.emitter.jcc_label(Condition::le, zero_result);
    ctx.emitter.sub_r32_r32(Reg::eax, Reg::ecx);  // available
    ctx.emitter.cmp_r32_r32(Reg::edx, Reg::eax);
    ctx.emitter.jcc_label(Condition::le, count_done);
    ctx.emitter.mov_r32_r32(Reg::edx, Reg::eax);
    ctx.emitter.bind_label(count_done);
    ctx.emitter.test_r32_r32(Reg::edx, Reg::edx);
    ctx.emitter.jcc_label(Condition::e, zero_result);
    ctx.emitter.mov_mem_r32(mem(Reg::esp, 8), Reg::edx);  // removed

    // 多维数组（dims>1）：删除成功后才把元素区从 block+4+4*dims 前移到
    // block+8。ECL 的删除序列在 removed>0 时才写维头/搬移（dis 0x6a9-
    // 0x6f0），因此空数组/越界路径不会改动维头。dest=block+8 < src 且
    // 正向复制，重叠安全；按元素字节宽搬运（8B 小数/日期/长整数/组件
    // 不能走浮点数值路径），结构/类元素是 4B 指针浅转移。维头在 update
    // 处统一写回 nDims=1、len=total-removed。
    {
        const LabelId compact_loop = ctx.emitter.create_label();
        const LabelId compact_done = ctx.emitter.create_label();
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::ebx));  // dims
        ctx.emitter.cmp_r32_imm32(Reg::ecx, 1);
        ctx.emitter.jcc_label(Condition::be, compact_done);
        ctx.emitter.lea_r32_mem(
            Reg::esi, mem(Reg::ebx, Reg::ecx, 4, 4));  // 旧元素区
        ctx.emitter.lea_r32_mem(Reg::edi,
                                mem(Reg::ebx, kBinHeaderSize));  // 新元素区
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp));  // total
        ctx.emitter.imul_r32_r32_imm32(Reg::edx, Reg::edx, element_size);
        ctx.emitter.jcc_label(Condition::o, zero_result);  // 字节数溢出防御
        ctx.emitter.test_r32_r32(Reg::edx, Reg::edx);
        ctx.emitter.jcc_label(Condition::e, compact_done);
        ctx.emitter.bind_label(compact_loop);
        ctx.emitter.movzx_r32_m8(Reg::eax, mem(Reg::esi));
        ctx.emitter.mov_m8_r8(mem(Reg::edi), Reg8::al);
        ctx.emitter.inc_r32(Reg::esi);
        ctx.emitter.inc_r32(Reg::edi);
        ctx.emitter.dec_r32(Reg::edx);
        ctx.emitter.jcc_label(Condition::ne, compact_loop);
        ctx.emitter.bind_label(compact_done);
    }

    // 结构/类元素：逐个析构并释放被删除的元素块（指针浅转移前）。
    if (element_indirect) {
        const LabelId free_loop = ctx.emitter.create_label();
        const LabelId free_skip = ctx.emitter.create_label();
        const LabelId free_done = ctx.emitter.create_label();
        ctx.emitter.lea_r32_mem(Reg::esi, mem(Reg::ebx, kBinHeaderSize));
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));  // start
        ctx.emitter.imul_r32_r32_imm32(Reg::eax, Reg::eax, 4);
        ctx.emitter.add_r32_r32(Reg::esi, Reg::eax);
        ctx.emitter.mov_r32_mem(Reg::edi, mem(Reg::esp, 8));  // removed
        ctx.emitter.bind_label(free_loop);
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esi));
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::e, free_skip);
        ctx.emitter.push_r32(Reg::esi);
        ctx.emitter.push_r32(Reg::edi);
        if (array.element_is_class) {
            if (auto status = emit_destroy_class_element_block(
                    ctx, *array.element_class, Reg::eax);
                !status.ok()) {
                return status;
            }
        } else {
            if (auto status = emit_destroy_struct_element_block(
                    ctx, *array.element_struct, Reg::eax);
                !status.ok()) {
                return status;
            }
        }
        ctx.emitter.pop_r32(Reg::edi);
        ctx.emitter.pop_r32(Reg::esi);
        ctx.emitter.bind_label(free_skip);
        ctx.emitter.add_r32_imm32(Reg::esi, 4);
        ctx.emitter.dec_r32(Reg::edi);
        ctx.emitter.jcc_label(Condition::ne, free_loop);
        ctx.emitter.bind_label(free_done);
    } else if (array.element_type == ValueType::Text ||
        array.element_type == ValueType::Binary) {
        const LabelId free_loop = ctx.emitter.create_label();
        const LabelId free_skip = ctx.emitter.create_label();
        const LabelId free_done = ctx.emitter.create_label();
        ctx.emitter.lea_r32_mem(Reg::esi, mem(Reg::ebx, kBinHeaderSize));
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));  // start
        ctx.emitter.imul_r32_r32_imm32(Reg::eax, Reg::eax, element_size);
        ctx.emitter.add_r32_r32(Reg::esi, Reg::eax);
        ctx.emitter.mov_r32_mem(Reg::edi, mem(Reg::esp, 8));  // removed
        ctx.emitter.bind_label(free_loop);
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esi));
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::e, free_skip);
        ctx.emitter.push_r32(Reg::esi);
        ctx.emitter.push_r32(Reg::edi);
        if (array.element_type == ValueType::Text) {
            // R17-6：被删元素若属于“曾作为 DLL 文本数组实参”的数组，
            // DLL 可把槽改成静态/外部指针 → 走 safe-free（COFF 为
            // HeapValidate 门控，LinkImage 为宿主 epk-free 门控）；
            // `加入成员`/`插入成员` 不释放元素，无需处理。字节集元素
            // 传的是临时指针数组，维持原行为。
            if (dll_text_array_needs_safe_free(ctx, array)) {
                emit_safe_text_free_eax(ctx);
            } else {
                emit_text_free_eax(ctx);
            }
        } else {
            emit_bin_free_eax(ctx);
        }
        ctx.emitter.pop_r32(Reg::edi);
        ctx.emitter.pop_r32(Reg::esi);
        ctx.emitter.bind_label(free_skip);
        ctx.emitter.add_r32_imm32(Reg::esi, element_size);
        ctx.emitter.dec_r32(Reg::edi);
        ctx.emitter.jcc_label(Condition::ne, free_loop);
        ctx.emitter.bind_label(free_done);
    } else if (array.element_type == ValueType::Variant) {
        // 变体型元素：每槽是 4B 指针 → 独立 16B VARIANT 块；删除时逐元素
        // VariantClear + MFree（ECL pC_delete OBJ 0x3db–0x405），再按 4B
        // 指针浅搬移，避免泄漏/悬空块。空槽跳过。
        const LabelId free_loop = ctx.emitter.create_label();
        const LabelId free_skip = ctx.emitter.create_label();
        const LabelId free_done = ctx.emitter.create_label();
        ctx.emitter.lea_r32_mem(Reg::esi, mem(Reg::ebx, kBinHeaderSize));
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));  // start
        ctx.emitter.imul_r32_r32_imm32(Reg::eax, Reg::eax, element_size);
        ctx.emitter.add_r32_r32(Reg::esi, Reg::eax);
        ctx.emitter.mov_r32_mem(Reg::edi, mem(Reg::esp, 8));  // removed
        ctx.emitter.bind_label(free_loop);
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esi));
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::e, free_skip);
        ctx.emitter.push_r32(Reg::esi);
        ctx.emitter.push_r32(Reg::edi);
        emit_variant_clear_free(ctx, Reg::eax);
        ctx.emitter.pop_r32(Reg::edi);
        ctx.emitter.pop_r32(Reg::esi);
        ctx.emitter.bind_label(free_skip);
        ctx.emitter.add_r32_imm32(Reg::esi, element_size);
        ctx.emitter.dec_r32(Reg::edi);
        ctx.emitter.jcc_label(Condition::ne, free_loop);
        ctx.emitter.bind_label(free_done);
    }

    // src = block+8+(start+removed)*elem；dest = block+8+start*elem；
    // remaining = total-start-removed（字节数 = remaining*elem）。
    ctx.emitter.lea_r32_mem(Reg::esi, mem(Reg::ebx, kBinHeaderSize));
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
    ctx.emitter.add_r32_mem(Reg::eax, mem(Reg::esp, 8));
    ctx.emitter.imul_r32_r32_imm32(Reg::eax, Reg::eax, element_size);
    ctx.emitter.add_r32_r32(Reg::esi, Reg::eax);
    ctx.emitter.lea_r32_mem(Reg::edi, mem(Reg::ebx, kBinHeaderSize));
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 4));
    ctx.emitter.imul_r32_r32_imm32(Reg::eax, Reg::eax, element_size);
    ctx.emitter.add_r32_r32(Reg::edi, Reg::eax);
    ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp));  // total
    ctx.emitter.sub_r32_mem(Reg::edx, mem(Reg::esp, 4));
    ctx.emitter.sub_r32_mem(Reg::edx, mem(Reg::esp, 8));
    ctx.emitter.imul_r32_r32_imm32(Reg::edx, Reg::edx, element_size);
    ctx.emitter.test_r32_r32(Reg::edx, Reg::edx);
    ctx.emitter.jcc_label(Condition::e, copy_done);
    ctx.emitter.bind_label(copy_loop);
    ctx.emitter.movzx_r32_m8(Reg::eax, mem(Reg::esi));
    ctx.emitter.mov_m8_r8(mem(Reg::edi), Reg8::al);
    ctx.emitter.inc_r32(Reg::esi);
    ctx.emitter.inc_r32(Reg::edi);
    ctx.emitter.dec_r32(Reg::edx);
    ctx.emitter.jcc_label(Condition::ne, copy_loop);
    ctx.emitter.bind_label(copy_done);

    // 清零被删除元素留下的尾部槽（removed*elem 字节），避免悬空指针。
    ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::esp, 8));
    ctx.emitter.imul_r32_r32_imm32(Reg::edx, Reg::edx, element_size);
    ctx.emitter.test_r32_r32(Reg::edx, Reg::edx);
    ctx.emitter.jcc_label(Condition::e, zero_done);
    ctx.emitter.bind_label(zero_loop);
    ctx.emitter.mov_m8_imm8(mem(Reg::edi), 0);
    ctx.emitter.inc_r32(Reg::edi);
    ctx.emitter.dec_r32(Reg::edx);
    ctx.emitter.jcc_label(Condition::ne, zero_loop);
    ctx.emitter.bind_label(zero_done);

    ctx.emitter.bind_label(update);
    // 维头改为单维，长度为 total-removed；返回实际删除个数。
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp));
    ctx.emitter.sub_r32_mem(Reg::eax, mem(Reg::esp, 8));
    ctx.emitter.mov_mem_imm32(mem(Reg::ebx, 0), 1);
    ctx.emitter.mov_mem_r32(mem(Reg::ebx, 4), Reg::eax);
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 8));
    ctx.emitter.jmp_label(finish);

    ctx.emitter.bind_label(zero_result);
    ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);

    ctx.emitter.bind_label(finish);
    ctx.emitter.add_r32_imm32(Reg::esp, 12);  // total/start/removed
    ctx.emitter.add_r32_imm32(Reg::esp, 12);  // block/count/pos
    return {};
}

// 插入成员(数组, 位置, 成员数据)：krnln 命令 60，reserved 37，fn==NULL，
// 无静态符号 → 编译器内联。ECL 1.2.5.7 静态编译 OBJ 反汇编（tmp/
// implcmd2-probe-*/p1..p5）实测语义：
//   - 位置 1 基；位置 < 1 或 > 成员数+1 时不做任何修改（常量位置 < 1 在
//     编译期报 ECL 10088）；位置 = 成员数+1 等价追加；
//   - 插入后数组转为单维（多维数组的元素区重新紧凑到块 +8 起）；
//   - 文本/字节集新成员**深拷贝**；实参若为本表达式 Owned 临时串，拷贝
//     完成后释放；旧成员指针浅转移到新块，由新块接管所有权；
//   - 与 加入成员 相同，先经 MOtherHelp(2) 做常量块 COW；
//   - 命令无返回值（表达式位置 ECL 10066）。
// 实现为“分配精确大小新块 + 分三段拷贝”，与 ECL 的 MRealloc 语义等价，
// 但按元素宽度逐字节搬移（ECL 内联序列按 4B 单元，窄元素会越界）。
common::Status emit_insert_element(Context& ctx, const ast::Range& args) {
    if (args.count != 3 ||
        args.begin + args.count > ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: 插入成员 requires array, position and value");
    }
    auto found = array_command_ref(
        ctx, ctx.program.arena.expr_children[args.begin]);
    if (!found.ok()) return found.status();
    const ArrayRef array = found.value();
    // D25 结构/类元素数组：元素槽是 4B 块指针（element_size 恒为 4），
    // 元素块独立分配；插入时对旧元素做指针浅转移，对新元素做深拷贝。
    const bool element_indirect =
        array.element_is_struct || array.element_is_class;
    if (array.element_is_struct && array.element_struct == nullptr) {
        return common::Status::failure(
            "codegen: 结构元素数组缺少元素布局");
    }
    if (array.element_is_class && array.element_class == nullptr) {
        return common::Status::failure(
            "codegen: 类元素数组缺少元素布局");
    }
    // C22-3-D：组件型元素（LDT_WIN_UNIT）8B {obj,unit} 插入只是 8B 槽整体
    // 搬移，按 `emit_component_source_pair` 取值、原样写入，不构造/析构对象
    //（ECL p_component_insert 实测 `3|8|2|8`，R22-R1 §2.6）。
    const std::uint32_t element_size =
        array.element_size == 0 ? 4u : array.element_size;

    // 常量位置 < 1：ECL 编译期 10088（运行期位置越界则静默不修改）。
    // 与 `删除成员`/bind 共用 ast::fold_const_number：字面量、`-1`、常量
    // 引用与算术常量表达式（0.5 / 1-2 均拒绝，1.5 放行）。bind 已提前报，
    // 这里保留 codegen 兜底。
    const ast::ExprId pos_id = ctx.program.arena.expr_children[args.begin + 1];
    if (const auto position = fold_const_number(ctx.program, pos_id);
        position.has_value() && *position < 1.0) {
        return common::Status::failure(
            "codegen: “插入成员”命令的欲插入位置参数值必须大于或等于一"
            "（ECL 10088）");
    }

    // 成员数据先求值并入栈（8B 元素存 8B 原始位；结构/类元素存 4B 块指针）。
    const ast::ExprId value_id =
        ctx.program.arena.expr_children[args.begin + 2];
    const ast::Expr* value_expr = ast::expr_at(ctx.program, value_id);
    // 类元素：源必须是同类型类对象（与 加入成员 一致；bind 层已按 ECL
    // 10044 检查，这里兜底避免按错误布局克隆）。
    if (array.element_is_class) {
        auto source_code = expression_type_code(ctx, value_id, 0);
        const ClassLayout* source_class =
            source_code.ok()
                ? ctx.data_layout.find_class(source_code.value())
                : nullptr;
        // C22-3-A：继承协变（与 加入成员 一致）；克隆按源运行期类分派。
        if (source_class == nullptr ||
            !source_class->derived_from(array.element_class->type_code)) {
            return common::Status::failure(
                "codegen: 类元素数组的 插入成员 需要同类型或派生类对象值"
                "（目标 \"" +
                std::string(
                    ast::string_at(ctx.program, array.element_class->name)) +
                "\"）");
        }
    }
    if (array.element_is_struct) {
        auto source_type = infer_expr(ctx, value_id, 0);
        if (!source_type.ok()) return source_type.status();
        if (source_type.value() != ValueType::Struct) {
            return common::Status::failure(
                "codegen: 结构元素数组的 插入成员 需要同类型结构值");
        }
    }
    const bool binary_literal =
        array.element_type == ValueType::Binary && value_expr != nullptr &&
        value_expr->kind == ast::ExprKind::Array;
    if (array.element_is_component) {
        // C22-3-D：组件源按 8B {obj,unit} 压栈（含 ECL 10044 类型检查）。
        if (auto status = emit_component_source_pair(
                ctx, value_id, array.element_type_code);
            !status.ok()) {
            return status;
        }
    } else if (binary_literal) {
        if (auto status = emit_byteset_literal(ctx, *value_expr);
            !status.ok()) {
            return status;
        }
    } else {
        if (auto status = emit_expr(ctx, value_id, 0); !status.ok()) {
            return status;
        }
    }
    const ValueType value_type =
        binary_literal ? ValueType::Binary : type_of(ctx, value_id);
    // 变体型元素：插入值必须是变体型（ECL pJ/pK：整数/文本 → 变体型
    // 报 10044；bind 已拦截，这里兜底避免把 4B 源指针当元素值浅存）。
    if (array.element_type == ValueType::Variant &&
        value_type != ValueType::Variant) {
        return common::Status::failure(
            "codegen: 变体型元素数组的插入值必须是变体型（ECL 10044）");
    }
    const bool deep_copy_value =
        (array.element_type == ValueType::Text &&
         value_type == ValueType::Text) ||
        (array.element_type == ValueType::Binary &&
         value_type == ValueType::Binary);
    const bool value_was_owned =
        (array.element_type == ValueType::Text
             ? ctx.expr_owner == TextOwner::Owned
             : ctx.expr_bin_owner == BinOwner::Owned);
    // C22-3-B：类/结构 Owned 临时源在克隆进新元素后完整析构源块。
    // 必须紧随实参 emit_expr 捕获（随后 emit_expr(pos) 会改写 owner 标志）。
    const bool class_source_owned =
        array.element_is_class && ctx.expr_class_owner == ClassOwner::Owned;
    const bool struct_source_owned =
        array.element_is_struct && ctx.expr_struct_owner == StructOwner::Owned;
    // 变体型 Owned 临时源（库/方法返回的 16B 块）：克隆进新元素后释放。
    const bool variant_source_owned =
        array.element_type == ValueType::Variant && ctx.expr_variant_owned;
    std::uint32_t value_bytes = 4;
    if (array.element_is_component) {
        // 8B {obj,unit} 已由 emit_component_source_pair 压栈（obj 在上）。
        value_bytes = 8;
    } else if (element_indirect) {
        // EAX = 源结构块/类对象块（借用；D25 深拷贝在写入目标槽时进行）。
        ctx.emitter.push_r32(Reg::eax);
    } else if (array.element_type == ValueType::Statement) {
        // C90-1a：语句型元素是纯值 8B，按 EDX:EAX 压栈（{lo@+0, hi@+4}）。
        if (ctx.expr_all_valid) {
            return common::Status::failure(
                "codegen: 语句型数组不能插入通用型值（ECL 1.2.5.7 "
                "语句型↔通用型 ABI 有缺陷，不复刻）");
        }
        if (auto status = emit_value_to_statement(ctx, value_type);
            !status.ok()) {
            return status;
        }
        ctx.emitter.push_r32(Reg::edx);
        ctx.emitter.push_r32(Reg::eax);
        value_bytes = 8;
    } else if (element_size == 8) {
        emit_value_to_double(ctx, value_type);
        ctx.emitter.sub_r32_imm32(Reg::esp, 8);
        ctx.emitter.fstp_mem64(mem(Reg::esp));
        value_bytes = 8;
    } else if (array.element_type == ValueType::Float) {
        emit_value_to_float(ctx, value_type);
        ctx.emitter.push_r32(Reg::eax);
    } else {
        if (value_type == ValueType::Double ||
            value_type == ValueType::Float) {
            emit_value_to_int(ctx, value_type);
        }
        ctx.emitter.push_r32(Reg::eax);
    }

    // 位置（1 基）也入栈；随后保存 ebx/esi/edi。
    if (auto status = emit_expr(ctx, pos_id, 0); !status.ok()) return status;
    emit_value_to_int(ctx, type_of(ctx, pos_id));
    ctx.emitter.push_r32(Reg::eax);
    ctx.emitter.push_r32(Reg::ebx);
    ctx.emitter.push_r32(Reg::esi);
    ctx.emitter.push_r32(Reg::edi);
    // 栈：+0 edi，+4 esi，+8 ebx，+12 位置/目标下标，+16 成员数据。

    // 常量数组块 COW（与 加入成员 同一 MOtherHelp(2) 路径）。
    emit_array_block(ctx, array, Reg::esi);  // COW 前块
    emit_array_slot_address(ctx, array, Reg::eax);
    ctx.emitter.push_r32(Reg::eax);
    ctx.emitter.push_imm32(element_size);
    ctx.emitter.mov_r32_imm32(Reg::eax, 2);
    emit_extern_call(ctx, "_krnl_MOtherHelp");
    ctx.emitter.add_r32_imm32(Reg::esp, 8);
    emit_array_block(ctx, array, Reg::ebx);  // COW 后块

    // COW 若克隆了常量块，块归本程序所有；无论后续是否真正插入，
    // 都必须登记 owned，避免克隆块泄漏（成员数组无独立标志）。
    {
        const LabelId same = ctx.emitter.create_label();
        ctx.emitter.cmp_r32_r32(Reg::ebx, Reg::esi);
        ctx.emitter.jcc_label(Condition::e, same);
        emit_array_owned_set(ctx, array, 1);
        ctx.emitter.bind_label(same);
    }

    // 旧元素总数 = 各维乘积（块为空按 0）。
    const LabelId count_done = ctx.emitter.create_label();
    const LabelId count_loop = ctx.emitter.create_label();
    ctx.emitter.xor_r32_r32(Reg::edi, Reg::edi);
    {
        const LabelId no_block = ctx.emitter.create_label();
        ctx.emitter.test_r32_r32(Reg::ebx, Reg::ebx);
        ctx.emitter.jcc_label(Condition::e, no_block);
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::ebx));  // nDims
        ctx.emitter.mov_r32_imm32(Reg::ecx, 1);
        ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.bind_label(count_loop);
        ctx.emitter.cmp_r32_r32(Reg::eax, Reg::edx);
        ctx.emitter.jcc_label(Condition::ae, count_done);
        ctx.emitter.imul_r32_mem(Reg::ecx, mem(Reg::ebx, Reg::eax, 4, 4));
        ctx.emitter.inc_r32(Reg::eax);
        ctx.emitter.jmp_label(count_loop);
        ctx.emitter.bind_label(count_done);
        ctx.emitter.mov_r32_r32(Reg::edi, Reg::ecx);
        ctx.emitter.bind_label(no_block);
    }

    // 位置守卫：pos < 1 或 pos > count+1 → 不修改（skip）。
    const LabelId skip = ctx.emitter.create_label();
    const LabelId finish = ctx.emitter.create_label();
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 12));
    ctx.emitter.cmp_r32_imm32(Reg::eax, 1);
    ctx.emitter.jcc_label(Condition::l, skip);
    ctx.emitter.mov_r32_r32(Reg::ecx, Reg::edi);
    ctx.emitter.inc_r32(Reg::ecx);
    ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
    ctx.emitter.jcc_label(Condition::g, skip);
    ctx.emitter.dec_r32(Reg::eax);  // dest_index = pos-1
    ctx.emitter.mov_mem_r32(mem(Reg::esp, 12), Reg::eax);

    // 新块大小 = align4(8 + (old+1)*元素宽)。
    ctx.emitter.mov_r32_r32(Reg::eax, Reg::edi);
    ctx.emitter.inc_r32(Reg::eax);
    ctx.emitter.imul_r32_r32_imm32(Reg::eax, Reg::eax, element_size);
    ctx.emitter.add_r32_imm32(Reg::eax, 8);
    ctx.emitter.add_r32_imm32(Reg::eax, 3);
    ctx.emitter.and_r32_imm32(Reg::eax, 0xFFFFFFFCu);
    ctx.emitter.push_r32(Reg::eax);
    emit_heap_call(ctx, "_krnl_MMalloc");
    ctx.emitter.add_r32_imm32(Reg::esp, 4);
    ctx.emitter.mov_r32_r32(Reg::ebx, Reg::eax);  // 新块
    ctx.emitter.mov_mem_imm32(mem(Reg::ebx), 1);  // nDims = 1
    ctx.emitter.mov_r32_r32(Reg::eax, Reg::edi);
    ctx.emitter.inc_r32(Reg::eax);
    ctx.emitter.mov_mem_r32(mem(Reg::ebx, 4), Reg::eax);

    // esi/edx 指向旧/新元素区；先搬前段 [0, dest)。
    {
        const LabelId no_old = ctx.emitter.create_label();
        // COW 后槽内已是可写块；重新从槽读取旧块。
        emit_array_block(ctx, array, Reg::esi);
        ctx.emitter.test_r32_r32(Reg::esi, Reg::esi);
        ctx.emitter.jcc_label(Condition::e, no_old);
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esi));  // 旧 nDims
        ctx.emitter.lea_r32_mem(Reg::esi, mem(Reg::esi, Reg::eax, 4, 4));
        ctx.emitter.bind_label(no_old);
        ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::ebx, 8));
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::esp, 12));
        ctx.emitter.imul_r32_r32_imm32(Reg::ecx, Reg::ecx, element_size);
        const LabelId copy_done = ctx.emitter.create_label();
        const LabelId copy_loop = ctx.emitter.create_label();
        ctx.emitter.test_r32_r32(Reg::ecx, Reg::ecx);
        ctx.emitter.jcc_label(Condition::e, copy_done);
        ctx.emitter.bind_label(copy_loop);
        ctx.emitter.movzx_r32_m8(Reg::eax, mem(Reg::esi));
        ctx.emitter.mov_m8_r8(mem(Reg::edx), Reg8::al);
        ctx.emitter.inc_r32(Reg::esi);
        ctx.emitter.inc_r32(Reg::edx);
        ctx.emitter.dec_r32(Reg::ecx);
        ctx.emitter.jcc_label(Condition::ne, copy_loop);
        ctx.emitter.bind_label(copy_done);
    }

    // 在 edx（= 新块 + 8 + dest*宽）写成员数据。
    if (array.element_is_component) {
        // 8B {obj,unit} 原样写入；不得走 fld/fstp 数值路径（指针位可能被
        // 浮点规范化）。组件元素非拥有，不析构/不释放源。
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 16));
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 20));
        ctx.emitter.mov_mem_r32(mem(Reg::edx, 4), Reg::eax);
    } else if (element_indirect) {
        // D25：新元素块独立分配并深拷贝源结构/类对象（ECL 实测：插入后改
        // 源不影响数组内元素）；旧元素指针已在上方浅转移到新块。
        ctx.emitter.push_r32(Reg::edx);  // 元素槽（value 移到 +20）
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 20));
        if (array.element_is_class) {
            if (auto status = emit_clone_class_element_eax(
                    ctx, *array.element_class);
                !status.ok()) {
                return status;
            }
        } else {
            if (auto status = emit_clone_struct_element_eax(
                    ctx, *array.element_struct);
                !status.ok()) {
                return status;
            }
        }
        ctx.emitter.pop_r32(Reg::edx);
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
    } else if (deep_copy_value) {
        ctx.emitter.push_r32(Reg::edx);
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 20));
        const LabelId null_source = ctx.emitter.create_label();
        const LabelId copied = ctx.emitter.create_label();
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::e, null_source);
        if (array.element_type == ValueType::Text) {
            emit_text_deep_copy_eax(ctx);
        } else {
            emit_bin_deep_copy_eax(ctx);
        }
        ctx.emitter.jmp_label(copied);
        ctx.emitter.bind_label(null_source);
        ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.bind_label(copied);
        ctx.emitter.pop_r32(Reg::edx);
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
    } else if (array.element_type == ValueType::Variant) {
        // 变体型元素：新元素是独立 16B 块，VariantCopy 深拷贝源值，元素槽
        // 只存 4B 指针（ECL pB_insert OBJ：MMalloc(16)+VariantCopy；
        // 插入后改源不影响数组内元素）。
        ctx.emitter.push_r32(Reg::edx);  // 元素槽（value 移到 +20）
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 20));
        emit_variant_copy_new_from(ctx, Reg::eax);
        ctx.emitter.pop_r32(Reg::edx);
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
    } else if (array.element_type == ValueType::Statement) {
        // C90-1a：8B 值直写 {lo@+0, hi@+4}。
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 16));
        ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 20));
        ctx.emitter.mov_mem_r32(mem(Reg::edx, 4), Reg::eax);
    } else if (element_size == 8) {
        ctx.emitter.fld_mem64(mem(Reg::esp, 16));
        ctx.emitter.fstp_mem64(mem(Reg::edx));
    } else {
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 16));
        if (element_size == 1) {
            ctx.emitter.mov_m8_r8(mem(Reg::edx), Reg8::al);
        } else if (element_size == 2) {
            ctx.emitter.mov_m16_r16(mem(Reg::edx), Reg16::ax);
        } else {
            ctx.emitter.mov_mem_r32(mem(Reg::edx), Reg::eax);
        }
    }

    // 搬后段 [dest, old) → 新块 [dest+1, old+1)。
    {
        ctx.emitter.mov_r32_r32(Reg::ecx, Reg::edi);
        ctx.emitter.sub_r32_mem(Reg::ecx, mem(Reg::esp, 12));
        ctx.emitter.imul_r32_r32_imm32(Reg::ecx, Reg::ecx, element_size);
        ctx.emitter.add_r32_imm32(Reg::edx, static_cast<std::int32_t>(
                                                  element_size));
        const LabelId copy_done = ctx.emitter.create_label();
        const LabelId copy_loop = ctx.emitter.create_label();
        ctx.emitter.test_r32_r32(Reg::ecx, Reg::ecx);
        ctx.emitter.jcc_label(Condition::e, copy_done);
        ctx.emitter.bind_label(copy_loop);
        ctx.emitter.movzx_r32_m8(Reg::eax, mem(Reg::esi));
        ctx.emitter.mov_m8_r8(mem(Reg::edx), Reg8::al);
        ctx.emitter.inc_r32(Reg::esi);
        ctx.emitter.inc_r32(Reg::edx);
        ctx.emitter.dec_r32(Reg::ecx);
        ctx.emitter.jcc_label(Condition::ne, copy_loop);
        ctx.emitter.bind_label(copy_done);
    }

    // 旧块释放（仅 owned；成员数组块恒归容器），安装新块。
    if (auto status = emit_release_owned(ctx, array); !status.ok()) {
        return status;
    }
    emit_array_store_block(ctx, array, Reg::ebx);
    emit_array_owned_set(ctx, array, 1);

    ctx.emitter.bind_label(skip);
    // C22-3-B：Owned 类/结构临时源克隆完成后完整析构源块；位置越界未插入
    // 的 skip 路径同样需要析构（源块归本表达式，不能泄漏）。
    if (class_source_owned) {
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 16));
        if (auto status = emit_destroy_class_element_block(
                ctx, *array.element_class, Reg::eax);
            !status.ok()) {
            return status;
        }
    } else if (struct_source_owned) {
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 16));
        if (auto status = emit_destroy_struct_element_block(
                ctx, *array.element_struct, Reg::eax);
            !status.ok()) {
            return status;
        }
    } else if (variant_source_owned) {
        // 变体型 Owned 临时源在 VariantCopy 后释放（与文本/字节集深拷贝
        // 后释放 owned 源一致；位置越界未插入的 skip 路径也要释放）。
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 16));
        emit_variant_clear_free(ctx, Reg::eax);
    }
    // Owned 实参（连接/库返回临时串）在深拷贝后释放。
    if (deep_copy_value && value_was_owned) {
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::esp, 16));
        if (array.element_type == ValueType::Text) {
            emit_text_free_eax(ctx);
        } else {
            emit_bin_free_eax(ctx);
        }
    }
    ctx.emitter.bind_label(finish);
    ctx.emitter.pop_r32(Reg::edi);
    ctx.emitter.pop_r32(Reg::esi);
    ctx.emitter.pop_r32(Reg::ebx);
    ctx.emitter.add_r32_imm32(Reg::esp, 4);  // 位置
    ctx.emitter.add_r32_imm32(Reg::esp, value_bytes);
    return {};
}

// 置入代码(机器码)：krnln 命令 656，reserved 45，fn==NULL。ECL 静态
// 编译 OBJ（tmp/implcmd2-probe-*/p6）实测：字节序列**原样**嵌入方法体，
// 不重定位、不对齐、不夹带额外指令（`置入代码 ({199,69,252,42,0,0,0})`
// 反汇编为 `mov DWORD PTR [ebp-0x4],0x2a`）。
common::Status emit_inline_machine_code(Context& ctx,
                                        const ast::Range& args) {
    if (args.count != 1 ||
        args.begin + args.count > ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: 置入代码 requires one byte-set argument");
    }
    std::vector<std::uint8_t> bytes;
    if (auto status = machine_code_bytes(
            ctx, ctx.program.arena.expr_children[args.begin], bytes);
        !status.ok()) {
        return status;
    }
    ctx.emitter.emit_raw_bytes(std::span<const std::uint8_t>(bytes));
    return {};
}

}  // namespace detail
}  // namespace ecxx::codegen
