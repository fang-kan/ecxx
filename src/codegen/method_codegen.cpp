#include "codegen/method_codegen_internal.h"

#include "ast/visit.h"

#include <memory>

namespace ecxx::codegen {
namespace detail {
namespace {
common::Status emit_class_destructor_chain(Context& ctx,
                                          const ClassLayout& cls,
                                          const VariableSlot& slot);
common::Status emit_class_destructor_chain(Context& ctx,
                                          const ClassLayout& cls,
                                          const VariableSlot& slot) {
    for (const ClassLayout* item : class_dtor_lineage(ctx, cls)) {
        if (item->dtor_tag == 0) continue;
        if (auto status = emit_class_lifecycle_call(
                ctx, item->dtor_tag, slot, false);
            !status.ok()) {
            return status;
        }
    }
    return {};
}

// 按对象块 +0 的运行期类编号派发析构链：派生 → 基。
// 基类型变量实际持有派生对象时（W89）必须走运行期类型。
}  // namespace

// 批 68：`置入代码` 扫描（任意嵌套）。模块私有方法可能用手写机器码
// 直接遍历 ECL 形参帧（edge 模块的 COM 派发器 `调用com`）；这类方法和
// 它的调用点必须保持旧 4B 传参，不能改成 12B MDATA。
namespace {
class InlineMachineCodeScanner : public ast::RecursiveVisitor {
public:
    explicit InlineMachineCodeScanner(const ast::Program& program)
        : ast::RecursiveVisitor(program) {}
    bool found = false;

protected:
    void enter_stmt(ast::StmtId, const ast::Stmt& stmt) override {
        if (found || stmt.kind != ast::StmtKind::CallStmt) return;
        const ast::Ref* ref = ast::ref_at(program(), stmt.ref);
        if (ref != nullptr && ref->bound != 0 &&
            ref->kind == ast::RefKind::Core && ref->tag == 656u) {
            found = true;
        }
    }
};

// 每线程复用同一个 visitor（seen 表只按 arena 规模分配一次，reset() 是
// O(1) 代际递增），避免每个方法构造 O(全程序节点数) 的去重数组。
struct InlineMachineCodeScanCache {
    const ast::Program* program = nullptr;
    std::size_t stmt_count = 0;
    std::size_t expr_count = 0;
    std::unique_ptr<InlineMachineCodeScanner> scanner;
};
}  // namespace

bool method_has_inline_machine_code(const ast::Program& program,
                                    const ast::Method& method) {
    if (method.body == 0) return false;
    thread_local InlineMachineCodeScanCache cache;
    const std::size_t stmt_count = program.arena.stmts.size();
    const std::size_t expr_count = program.arena.exprs.size();
    if (cache.program != &program || cache.stmt_count != stmt_count ||
        cache.expr_count != expr_count) {
        cache.scanner = std::make_unique<InlineMachineCodeScanner>(program);
        cache.program = &program;
        cache.stmt_count = stmt_count;
        cache.expr_count = expr_count;
    } else {
        cache.scanner->reset();
    }
    InlineMachineCodeScanner& scanner = *cache.scanner;
    scanner.found = false;
    scanner.visit_stmt(method.body);
    return scanner.found;
}

bool method_has_all_param(const ast::Program& program,
                          const ast::Method& method) {
    for (std::uint32_t i = 0; i < method.params.count; ++i) {
        const std::uint32_t index = method.params.begin + i;
        if (index >= program.vars.size()) break;
        const ast::VarDecl& decl = program.vars[index];
        if (decl.dims == 0 && (decl.flags & 8u) == 0 &&
            (decl.type & ~0x20000000u) == kDtAll) {
            return true;
        }
    }
    return false;
}

ValueType method_return_type(const ast::Method& method) {
    return value_type_from_code(method.ret_type);
}

// ---------- W20d：用户方法调用目标 ----------

const UserMethodTarget* find_user_target(const Context& ctx,
                                         std::uint32_t tag) {
    if (ctx.options.user_methods == nullptr) return nullptr;
    const UserMethodTable& table = *ctx.options.user_methods;
    if (table.duplicate_tags.find(tag) != table.duplicate_tags.end()) {
        return nullptr;
    }
    const auto found = table.by_tag.find(tag);
    if (found == table.by_tag.end() ||
        found->second >= table.methods.size()) {
        return nullptr;
    }
    return &table.methods[found->second];
}

std::string method_display_name(const UserMethodTarget& target) {
    if (!target.name.empty()) return "\"" + target.name + "\"";
    return "tag " + std::to_string(target.tag);
}

// ---------- 帧布局 ----------

// W24：窗口/控件/菜单对象形参判定（延迟定义）。
common::Status build_layout(Context& ctx, const LocalUseScan* scan,
                            const bool* inline_machine_code_hint) {
    const ast::Program& program = ctx.program;
    // EPK/易模块方法：ECL 外部调用方对文本形参压“4B 文本槽地址”，
    // 方法体 `[ebp+offset]` 是槽地址、`[[ebp+offset]]` 才是文本指针。
    // 只在 LinkImage 模块编译时启用；COFF/静态/exe 与非模块 LinkImage
    // 方法保持既有“直接指针”约定，字节不变。
    // C38-1（4b）：ECL 对整个模块编译单元统一使用该 ABI（p20 的私有
    // 方法 `改文本` 也写回），因此模块模式（module_mode）下所有方法都
    // 按外部文本槽寻址，而不只公开导出集合。
    const bool module_export_method =
        ctx.options.call_abi == CallAbi::kLinkImage &&
        (ctx.options.module_mode ||
         (ctx.options.link_image_export_tags != nullptr &&
          ctx.options.link_image_export_tags->find(ctx.method.tag) !=
              ctx.options.link_image_export_tags->end()));
    // 批 68：含 `置入代码` 且声明了 `通用型` 形参的方法保持旧 4B 传参。
    // 这类方法用手写机器码直接扫描 ECL 形参帧（edge `调用com`），12B
    // MDATA 会破坏其栈偏移假设；调用点也按目标的 UserMethodTarget 标志
    // 保持旧 4B 压栈。
    const bool inline_machine_code =
        inline_machine_code_hint != nullptr
            ? *inline_machine_code_hint
            : method_has_inline_machine_code(program, ctx.method);
    const bool legacy_all_abi =
        method_has_all_param(program, ctx.method) && inline_machine_code;
    // 批 99：通用型形参 ABI 不一致只约束**真正进 EPK 导出表**的方法
    // （ECL 外部调用方按 4B/8B/16B 压栈，被调方按 12B 读）。模块私有
    // 方法不对外暴露，ECL 只有模块内部调用约定，不存在该冲突；因此这里
    // 只查 link_image_export_tags，不得用 module_mode 兜底（否则会误拒
    // edge 私有 `辅助_com.调用com方法`，b99 §1.2/§5.1）。
    // 注意：module_export_method 仍服务文本形参槽 ABI（下方与 :351），
    // 不受本判定影响。
    const bool exported_method =
        ctx.options.call_abi == CallAbi::kLinkImage &&
        ctx.options.link_image_export_tags != nullptr &&
        ctx.options.link_image_export_tags->find(ctx.method.tag) !=
            ctx.options.link_image_export_tags->end();
    ctx.layout.variables.reserve(ctx.method.params.count +
                                 ctx.method.locals.count + 16);
    ctx.slot_by_tag.reserve(ctx.method.params.count + ctx.method.locals.count +
                            16);
    std::uint32_t param_disp = 8;
    // W20c2a：类方法的隐藏 self 参数固定在 [ebp+8]，声明参数后移 4B。
    // class-model 2a：`[ebp+8]` 是**保存对象块指针的 4B 槽地址**（`&槽`），
    // 不是对象块本身；方法体统一再解引用一次得到对象块（ECL 实测）。
    if (ctx.current_class != nullptr) {
        VariableSlot self_slot;
        self_slot.tag = 0;  // 不参与按 TAG 查找
        self_slot.type = ValueType::Int;
        self_slot.size = 4;
        self_slot.disp = 8;
        self_slot.is_class = true;
        self_slot.is_class_param = true;
        self_slot.class_type = ctx.current_class->type_code;
        self_slot.class_block_size = ctx.current_class->storage_size != 0
                                         ? ctx.current_class->storage_size
                                         : ctx.current_class->size;
        ctx.self_disp = 8;
        ctx.layout.variables.push_back(self_slot);
        ++ctx.layout.param_count;
        param_disp = 12;
    }
    for (std::uint32_t i = 0; i < ctx.method.params.count; ++i) {
        const std::uint32_t index = ctx.method.params.begin + i;
        if (index >= program.vars.size()) {
            return common::Status::failure(
                "codegen: parameter declaration index out of range");
        }
        const ast::VarDecl& decl = program.vars[index];
        // ECL 1.2.5.7 的通用型形参在调用方（4B）与被调方（12B {lo,hi,dt}）
        // 之间不一致，且两侧都不清栈；运行结果取决于栈残留。EPK 导出方法
        // 不能静默按整数 MDATA 打包这种错误 ABI，必须明确拒绝。
        if (exported_method && decl.dims == 0 &&
            (decl.flags & 8u) == 0 &&
            (decl.type & ~0x20000000u) == 0x80000000u) {
            return common::Status::failure(
                "codegen not implemented for EPK 导出方法 \"" +
                std::string(ast::string_at(program, ctx.method.name)) +
                "\" 的通用型形参 \"" +
                std::string(ast::string_at(program, decl.name)) +
                "\"：ECL 1.2.5.7 调用方 4B/被调方 12B 不一致，"
                "暂不支持该 ABI");
        }
        if (decl.dims != 0 || (decl.flags & 8u) != 0) {
            // W20c3b：数组参数。ECL ABI 传“调用方数组槽地址”，参数槽
            // 因此是 4B 指针的指针；块维数在运行期读取，元素类型由声明
            // 类型码给出（dims 恒为 0）。
            // W20c3b（结构/类元素）：额外压 4B 隐藏实参 = 调用方所有权
            // 标志地址（可为 0），被调方经它把 owned 变更写回调用方。
            VariableSlot slot;
            slot.tag = decl.tag;
            slot.type_code = decl.type;
            // C90-1a：数组标志位 0x20000000 不参与元素类型映射（否则
            // 语句型/长整数数组会落到 Int，按 4B 读写）。
            slot.type = value_type_from_code(decl.type & ~0x20000000u);
            slot.is_array = true;
            slot.is_array_param = true;
            slot.is_dynamic = true;  // 块头维数运行期才知道
            slot.size = 4;
            slot.disp = static_cast<std::int32_t>(param_disp);
            if (ctx.options.call_abi == CallAbi::kLinkImage) {
                // G3-C：ECL 外部调用方对数组形参只压 4B 槽地址，没有
                // 隐藏的“调用方所有权标志地址”。导出方法按 ECL ABI 使用
                // 4B 形参槽；所有权标志改用方法私有栈槽（恒 0），不再
                // 读 [ebp+disp+4]（那是下一个形参）。
                slot.array_owner_disp = 0;
                param_disp = align4(param_disp + 4);
                // 批 86（C86-1）/B133：`数组 可空` 在 LinkImage ABI 下
                // 同样携带 4B 存在标志（调用方先压标志、后压槽地址），
                // `是否为空(a)` 读取该标志（ECL 10074 口径）。
                // 模块/导出方法也必须登记并推进：link_image_cleanup_bytes
                // 的 `ret N` 与调用方实参帧对 `flags & 4` 一律计入 4B 标志，
                // 被调方若跳过会使后续形参 [ebp+disp] 整体错位、`是否为空`
                // 读不到标志（B132 布局一致性风险 1）。
                if ((decl.flags & 4u) != 0) {
                    ctx.optional_flag_disp.emplace(
                        slot.tag, static_cast<std::int32_t>(param_disp));
                    param_disp = align4(param_disp + 4);
                }
            } else {
                slot.array_owner_disp =
                    static_cast<std::int32_t>(param_disp + 4);
                // 可空数组形参（`数组 可空`）：ECL 允许 `是否为空(a)`，
                // 未提供实参为真；ECL 非可空数组形参报 10074。ecxx 内部
                // ABI 在隐藏所有权标志之后追加 4B 存在标志（与标量/结构/
                // 类可空形参同序）；调用方在形参帧内压标志。证据：
                // docs/reference/r13-p2-isempty-array-abi.md。
                if ((decl.flags & 4u) != 0) {
                    ctx.optional_flag_disp.emplace(
                        slot.tag, static_cast<std::int32_t>(param_disp + 8));
                    param_disp = align4(param_disp + 12);
                } else {
                    param_disp = align4(param_disp + 8);
                }
            }
            ctx.slot_by_tag.emplace(slot.tag, ctx.layout.variables.size());
            ctx.layout.variables.push_back(slot);
            ++ctx.layout.param_count;
            continue;
        }
        VariableSlot slot;
        slot.tag = decl.tag;
        slot.type_code = decl.type;
        slot.type = value_type_from_code(decl.type);
        // 批 68：普通 `通用型` 形参读取 12B MDATA（ECL OBJ：[ebp+8/+0xc/+0x10]）。
        // 批 101（B1）：**形参栈占位**按 ECL 改为非可空 0B / 可空 4B，
        // 读取仍是 12B（见下方 disp 推进）；`参考 通用型` 仍是 4B 指针。
        slot.is_all = !legacy_all_abi &&
                      (decl.type & ~0x20000000u) == kDtAll;
        if (is_window_unit_param_type(ctx, decl.type)) {
            // W24：窗口/控件/菜单对象形参。ECL ABI 压 8B
            // {lo=窗口对象 TAG, hi=自身/控件/菜单 TAG}；参数槽同样占 8B。
            // 第三方组件型对象（记录集等）同为 LDT_WIN_UNIT：槽内是
            // {obj, unit}，此处一并标记，属性访问据此读取 8B 槽。
            // ECL 1.2.5.7 实测（comp_ref）：`参考` 组件形参占 4B，槽内是
            // 调用方 8B 槽地址；调用方压 4B 地址、被调方解引用取 {obj,unit}。
            if ((decl.flags & 2u) != 0) {
                slot.is_object_param = false;
                slot.is_component =
                    support_object_kind(ctx, decl.type) ==
                    SupportObjectKind::Component;
                slot.is_component_ref_param = true;
                slot.is_reference = true;
                slot.type = ValueType::Int;
                slot.size = 4;
                slot.disp = static_cast<std::int32_t>(param_disp);
                param_disp = align4(param_disp + slot.size);
                if ((decl.flags & 4u) != 0) {
                    ctx.optional_flag_disp.emplace(
                        slot.tag, static_cast<std::int32_t>(param_disp));
                    param_disp = align4(param_disp + 4);
                }
                ctx.slot_by_tag.emplace(slot.tag, ctx.layout.variables.size());
                ctx.layout.variables.push_back(slot);
                ++ctx.layout.param_count;
                continue;
            }
            slot.is_object_param = true;
            slot.is_component =
                support_object_kind(ctx, decl.type) ==
                SupportObjectKind::Component;
            slot.type = ValueType::Int;
            slot.size = 8;
            slot.disp = static_cast<std::int32_t>(param_disp);
            param_disp = align4(param_disp + slot.size);
            // 可空窗口/控件/菜单对象参数：ECL ABI 在 8B {lo,hi} 之后追加
            // 4B 存在标志（未提供=0）。证据：tmp/b3b2/probe-opt（ECL OBJ
            // 实测 `cmp DWORD PTR [ebp+0x10],0`；调用方先压标志再压 hi/lo）。
            if ((decl.flags & 4u) != 0) {
                ctx.optional_flag_disp.emplace(
                    slot.tag, static_cast<std::int32_t>(param_disp));
                param_disp = align4(param_disp + 4);
            }
            ctx.slot_by_tag.emplace(slot.tag, ctx.layout.variables.size());
            ctx.layout.variables.push_back(slot);
            ++ctx.layout.param_count;
            continue;
        }
        if (ctx.data_layout.find_class(decl.type) != nullptr) {
            // W20c2（本批）：类参数 ABI（ECL 实测）。实参是“调用方 4B 对象
            // 指针槽地址”，参数槽只占 4B，槽内是该地址；访问时先取地址再
            // 解引用得到对象块。被调方修改成员/整值赋值都会写回调用方槽。
            // 普通参数与 `参考` 标志对类参数等价（ECL 实测）。
            slot.is_class = true;
            slot.is_class_param = true;
            slot.class_type = decl.type;
            slot.type = ValueType::Int;
            slot.size = 4;
            slot.disp = static_cast<std::int32_t>(param_disp);
            param_disp = align4(param_disp + slot.size);
            // 可空类参数（含 `参考 可空`）：4B 槽地址之后追加 4B 存在标志。
            if ((decl.flags & 4u) != 0) {
                ctx.optional_flag_disp.emplace(
                    slot.tag, static_cast<std::int32_t>(param_disp));
                param_disp = align4(param_disp + 4);
            }
            ctx.slot_by_tag.emplace(slot.tag, ctx.layout.variables.size());
            ctx.layout.variables.push_back(slot);
            ++ctx.layout.param_count;
            continue;
        }
        if (const StructLayout* structure =
                ctx.data_layout.find_struct(decl.type);
            structure != nullptr) {
            if (!structure->support_unsupported_reason.empty()) {
                return common::Status::failure(
                    "codegen: 参数 \"" +
                    std::string(ast::string_at(program, decl.name)) +
                    "\" 的类型不受支持：" +
                    structure->support_unsupported_reason);
            }
            // W20c1b：ECL 结构参数 ABI（实测）：实参是“调用方 4B 槽地址”，
            // 槽内是结构块指针；参数槽只占 4B，访问时二次解引用得到块首。
            // 按引用语义：被调方改成员会写回调用方结构块。
            slot.is_struct = true;
            slot.is_struct_param = true;
            slot.type = ValueType::Struct;
            slot.struct_size = structure->size;
            slot.size = 4;
            slot.disp = static_cast<std::int32_t>(param_disp);
            param_disp = align4(param_disp + slot.size);
            // 可空结构参数（`可空` 或 `参考 可空`）：4B 槽地址之后追加
            // 4B 存在标志。证据：tmp/b3b2/probe-opt ECL OBJ 实测
            // `cmp DWORD PTR [ebp+0xc],0`（sopt/sopt_ref 均如此）。
            if ((decl.flags & 4u) != 0) {
                ctx.optional_flag_disp.emplace(
                    slot.tag, static_cast<std::int32_t>(param_disp));
                param_disp = align4(param_disp + 4);
            }
            ctx.slot_by_tag.emplace(slot.tag, ctx.layout.variables.size());
            ctx.layout.variables.push_back(slot);
            ++ctx.layout.param_count;
            continue;
        }
        // W20c3a：参考参数槽只存 4B 指针（double 参考同样是指针）。
        // ECL 用户方法的**所有**文本形参（无论是否写 `参考`）都是“调用方
        // 4B 文本槽地址”：读取二次解引用，写入写回调用方槽（r38 §3.2）。
        // C39-2：普通 COFF/LinkImage 也复用参考参数的寻址规则；槽宽/形参
        // 偏移不变（4B）。`text_external_slot` 仍只标记 EPK/模块导出方法，
        // 用于写入时选择外部槽释放门控（外部槽≠所有文本槽）。
        const bool text_param = slot.type == ValueType::Text;
        // 批 66：非数组 `字节集` 形参与文本形参 ABI 同构（ECL OBJ 取证见
        // docs/reference/batch64-byteset-param.md §2）：调用方压“4B 槽
        // 地址”，被调方读取二次解引用、赋值时释放槽内旧块并写回调用方槽。
        // `参考 字节集` 与非参考逐指令相同（m1/m3），故统一 is_reference。
        // 槽宽仍为 4B，形参偏移/`ret N`/param_actual_bytes 均不变。
        const bool bin_param = slot.type == ValueType::Binary;
        slot.text_external_slot = module_export_method && text_param;
        // 变体型形参与 ECL 一致按引用 ABI：调用方压“调用方 4B 槽地址”，
        // 被调方读取二次解引用得到 16B VARIANT 块指针；`取变量地址/取变量
        // 数据地址(形参)` 返回调用方槽地址。`参考 变体型` 与普通 `变体型`
        // 因此完全等价（槽宽同为 4B，帧/`ret N` 不变）。
        slot.is_reference = (decl.flags & 2u) != 0 || text_param || bin_param ||
                            slot.type == ValueType::Variant;
        // 批 68：普通 ALL 形参读取 12B（{lo,hi,dt}）；`参考 ALL` 仍为
        // 4B 指针。批 101（B1）：`slot.size` 仍是读取语义的 12B，但
        // **被调方形参占位**按 ECL 1.2.5.7 实测改 0B/4B（见下方 disp 推进）；
        // 二者分离，读取字节数与 ECL 被调方一致（ECL 也只按 12B 读，
        // hi/dt 落在相邻实参/调用方栈残留上）。
        slot.size = slot.is_reference
                        ? 4u
                        : (slot.is_all ? 12u : value_type_size(slot.type));
        slot.disp = static_cast<std::int32_t>(param_disp);
        // 批 101（B1）：普通 `通用型` 形参的栈占位按 ECL 规则
        // **非可空 0B / 可空 4B**，后续形参偏移与 `ret N` 都据此顺延
        // （docs/reference/b101-all-present-abi.md §3.2/§4.3）：
        //   p5 `看后2(v ALL, n 整数)`：n 在 [ebp+8]（v 占 0B）；
        //   p5 `看后(v ALL 可空, n 整数 可空)`：n 值 [ebp+0xc]、
        //       n 标志 [ebp+0x10]（v 只占 4B 值槽，其 4B 标志不单独占位）；
        //   p6 `三个`：n 在 [ebp+0x14]；`混`：n 在 [ebp+0xc]。
        // 读取仍是 12B（emit_load_variable 不变），地址就是 ECL 的
        // `[ebp+disp]`：ALL 之后有形参时 hi/dt 落在下一个实参上（ECL
        // 自身的可观察行为，p5/p6 门禁 51/120）。
        // `link_image_cleanup_bytes` 原本就是 0/4B，不改；调用方 present
        // 帧（批 101 自然宽度）也不改。
        const bool plain_all = slot.is_all && !slot.is_reference;
        if (plain_all) {
            if ((decl.flags & 4u) != 0) {
                // 可空 ALL：调用方压 4B 值 + 4B 标志；ECL 只把 4B 值槽算进
                // 形参布局，标志槽与其后的形参重叠（p5 `看后` 的 n 值 =
                // v 的标志）。`是否为空(通用型)` 在 codegen 期即报 10051
                // （批 101e），此处登记仅为物理地址完整。
                ctx.optional_flag_disp.emplace(
                    slot.tag, static_cast<std::int32_t>(param_disp + 4));
            }
            param_disp = align4(param_disp +
                                (((decl.flags & 4u) != 0) ? 4u : 0u));
            ctx.slot_by_tag.emplace(slot.tag, ctx.layout.variables.size());
            ctx.layout.variables.push_back(slot);
            ++ctx.layout.param_count;
            continue;
        }
        // 可空（flags bit2）标量/文本参数：ECL ABI 在值之后多一个 4B 存在
        // 标志（未提供=0）。`是否为空(参数)` 内联读取该槽。参考参数同样
        // 支持可空（tmp/b3b2/probe-opt：`参考 可空` 整数参数 ECL 实测
        // 压 4B 指针 + 4B 标志）。
        if ((decl.flags & 4u) != 0) {
            ctx.optional_flag_disp.emplace(
                slot.tag,
                static_cast<std::int32_t>(param_disp + slot.size));
            param_disp = align4(param_disp + slot.size + 4);
        } else {
            param_disp = align4(param_disp + slot.size);
        }
        ctx.slot_by_tag.emplace(slot.tag, ctx.layout.variables.size());
        ctx.layout.variables.push_back(slot);
        ++ctx.layout.param_count;
    }
    // 标记形参的声明下标（类方法的 self 槽在 variables[0]，声明参数从 1
    // 开始）。T41：不再有 ALL 信任掩码隐藏槽。
    const std::uint32_t self_slot_count =
        ctx.current_class != nullptr ? 1u : 0u;
    for (std::uint32_t i = self_slot_count; i < ctx.layout.param_count; ++i) {
        VariableSlot& param_slot = ctx.layout.variables[i];
        param_slot.param_index = i - self_slot_count;
    }

    std::uint32_t stack = 0;
    for (std::uint32_t i = 0; i < ctx.method.locals.count; ++i) {
        const std::uint32_t index = ctx.method.locals.begin + i;
        if (index >= program.vars.size()) {
            return common::Status::failure(
                "codegen: local declaration index out of range");
        }
        const ast::VarDecl& decl = program.vars[index];
        // W20c3a：静态局部变量不占栈帧，由 ProgramDataLayout 放进进程级
        // .data（零初始化、跨调用保持）。W20c3：静态结构局部也放 .data
        // （4B 指针槽），方法序言首次进入时幂等分配/构造。
        if ((decl.flags & 1u) != 0) {
            const bool static_array =
                decl.dims != 0 || (decl.flags & 8u) != 0;
            if (static_array) {
                // 组件型支持库对象数组（8B 元素、整块零初始化）、元素型
                // 数组（krnln 系统元素如 Variant 4B 指针元素，或已合成
                // 块布局的第三方元素）与用户自定义结构/类元素数组（D25，
                // 由 data_layout 在 .data 放置块、启动序言逐元素构造、退出
                // 清理）可由 data_layout 在 .data 中放置定长块；其余定长
                // 静态数组仍保持原有限制。
                const std::uint32_t static_element_code =
                    decl.type & ~0x20000000u;
                const SupportObjectKind static_element_kind =
                    support_object_kind(ctx, static_element_code);
                bool supported_static_array =
                    static_element_kind == SupportObjectKind::Component;
                if (!supported_static_array &&
                    static_element_kind == SupportObjectKind::Element) {
                    const StructLayout* element_layout =
                        ctx.data_layout.find_struct(static_element_code);
                    const std::uint32_t element_high =
                        (static_element_code >> 16) & 0xFFFFu;
                    supported_static_array =
                        element_high == 1u ||
                        (element_layout != nullptr &&
                         element_layout->support_unsupported_reason.empty());
                }
                if (!supported_static_array) {
                    const StructLayout* element_struct =
                        ctx.data_layout.find_struct(static_element_code);
                    if (element_struct != nullptr) {
                        supported_static_array =
                            element_struct->support_unsupported_reason.empty();
                    } else if (ctx.data_layout.find_class(
                                   static_element_code) != nullptr) {
                        supported_static_array = true;
                    }
                }
                if (!array_decl_is_dynamic(program, decl) &&
                    !supported_static_array) {
                    return common::Status::failure(
                        "codegen not implemented for static local \"" +
                        std::string(ast::string_at(program, decl.name)) +
                        "\" (fixed-size static array not supported)");
                }
                // 动态静态数组：槽 + 所有权标志在 .data，不占栈帧；
                // 由数组命令首次分配，跨调用保持（ECL 实测）。
                continue;
            }
            // 类静态局部与全局类变量同语义（ECL 实测：启动序言幂等分配
            // 对象块并调用 `_初始化`，进程退出前 `_销毁`）。槽已由
            // data_layout 放进 .data，不占栈帧，直接跳过。
            // 结构静态局部同样由 data_layout 放置（可能因裁剪未保留，
            // 此时方法体也不会引用它，直接跳过）。
            continue;
        }
        // C24-6（R24-R1 A2）：发布期对方法体内（裁剪感知后）从未引用的
        // 局部完全不分配——不建栈槽、不进 layout.variables，因此零初始化/
        // Variant/Object 分配/序言构造/尾声析构/owned 释放都自然跳过。
        // 无方法体（body==0）时没有引用面可判：保守保留全部局部，维持
        // 既有布局语义（合成布局自测/声明桩路径）。
        const bool live_local =
            scan == nullptr || ctx.method.body == 0 ||
            scan->first_use.find(decl.tag) != scan->first_use.end();
        const bool dead_only =
            scan != nullptr && !live_local &&
            scan->dead_refs.find(decl.tag) != scan->dead_refs.end();
        if (!live_local && !dead_only) continue;
        // 仅被常量死分支引用：codegen 仍发射该分支（运行期不执行），需要
        // 一个不占栈帧、不参与构造/析构的死引用槽。
        const std::uint32_t stack_before = stack;
        VariableSlot slot;
        slot.tag = decl.tag;
        slot.type_code = decl.type;
        slot.type = value_type_from_code(decl.type);
        const bool array_flag =
            decl.dims != 0 || (decl.flags & 8u) != 0;
        const StructLayout* structure = array_flag
                                            ? nullptr
                                            : ctx.data_layout.find_struct(
                                                  decl.type);
        const ClassLayout* class_layout =
            array_flag ? nullptr : ctx.data_layout.find_class(decl.type);
        // 变量级组件型对象数组（元素 8B {obj,unit}）与元素型数组
        //（4B 元素块指针 + 独立元素块）均已支持；元素型复用结构元素数组
        // 的构造/析构，仅拒绝含库生命周期命令的合成布局。
        const SupportObjectKind array_element_kind =
            array_flag ? support_object_kind(ctx, decl.type & ~0x20000000u)
                       : SupportObjectKind::None;
        const bool component_array_element =
            array_element_kind == SupportObjectKind::Component;
        if (array_element_kind == SupportObjectKind::Element) {
            const std::uint32_t element_code =
                decl.type & ~0x20000000u;
            const StructLayout* element_layout =
                ctx.data_layout.find_struct(element_code);
            const std::uint32_t element_high =
                (element_code >> 16) & 0xFFFFu;
            // krnln 系统元素类型（如 Variant 0x00010031）按 4B 指针元素
            // 处理，没有合成 StructLayout（support-object-lifecycle-plan
            // §5.4）。
            const bool krnln_system_element =
                element_high == 1u && element_layout == nullptr;
            if (!krnln_system_element &&
                (element_layout == nullptr ||
                 !element_layout->support_unsupported_reason.empty())) {
                return common::Status::failure(
                    "codegen: 支持库对象数组 \"" +
                    std::string(ast::string_at(program, decl.name)) +
                    "\" 的元素类型不受支持：" +
                    (element_layout != nullptr
                         ? element_layout->support_unsupported_reason
                         : std::string("元素块布局缺失")));
            }
        }
        if (class_layout != nullptr) {
            // 类局部变量（class-model 2a）：槽只占 4B，槽内是
            // _krnl_MMalloc 分配的堆对象块指针；序言分配/清零/构造，
            // 尾声析构并 MFree。基类型变量可能被赋派生对象：块按整条
            // 派生树最大尺寸（storage_size）分配。
            slot.is_class = true;
            slot.class_type = decl.type;
            slot.type = ValueType::Int;
            slot.size = 4;
            slot.class_block_size = align4(
                class_layout->storage_size == 0 ? 4u
                                               : class_layout->storage_size);
            stack = align4(stack + slot.size);
            slot.disp = -static_cast<std::int32_t>(stack);
        } else if (!array_flag &&
                   support_object_kind(ctx, decl.type) ==
                       SupportObjectKind::Component) {
            // 组件型支持库对象局部变量：8B 栈槽 {obj, unit}，零初始化；
            // ECL 不为局部组件变量自动创建对象。（数组走下方 array_flag
            // 分支，不能在标量分支被 8B 槽拦截。）
            slot.is_component = true;
            slot.type = ValueType::Int;
            slot.size = 8;
            stack = align4(stack + slot.size);
            slot.disp = -static_cast<std::int32_t>(stack);
        } else if (structure != nullptr) {
            if (!structure->support_unsupported_reason.empty()) {
                return common::Status::failure(
                    "codegen: 局部变量 \"" +
                    std::string(ast::string_at(program, decl.name)) +
                    "\" 的类型不受支持：" +
                    structure->support_unsupported_reason);
            }
            // W20c1 阶段 3：顶层结构局部是 4B 指针槽；块在方法序言
            // _krnl_MMalloc，槽只占栈帧 4B（与 ECL 一致）。
            slot.is_struct = true;
            slot.type = ValueType::Struct;
            slot.struct_size = structure->size;
            slot.size = 4;
            stack = align4(stack + slot.size);
            slot.disp = -static_cast<std::int32_t>(stack);
        } else if (array_flag) {
            // W20c3：变量级类元素数组（局部/全局）与结构元素数组同布局：
            // 元素槽恒为 4B 对象块指针，定长块在栈帧/.data，动态块由
            // 重定义数组分配；元素对象构造/析构见序言与尾声。
            if (decl.dims != 0 &&
                decl.dim_lens.begin + decl.dim_lens.count >
                    program.arena.dim_lens.size()) {
                return common::Status::failure(
                    "codegen: array dimension lengths out of range");
            }
            std::uint32_t elements = 1;
            bool has_zero_dim = decl.dims == 0;
            slot.array_dim_lens.reserve(decl.dims);
            for (std::uint32_t d = 0; d < decl.dims; ++d) {
                const std::uint32_t length =
                    program.arena.dim_lens[decl.dim_lens.begin + d];
                if (length == 0) has_zero_dim = true;
                if (length != 0 &&
                    elements > 0xFFFFFFFFu / length) {
                    return common::Status::failure(
                        "codegen: array is too large");
                }
                elements *= length;
                slot.array_dim_lens.push_back(length);
            }
            // 阶段 2c：元素按 ECL 紧凑宽度（字节 1、短整数 2、其余 4/8）。
            // 组件型对象元素恒为 8B {obj,unit}。
            const std::uint32_t element_size =
                component_array_element
                    ? 8u
                    : scalar_type_size(slot.type_code & ~0x20000000u);
            slot.is_array = true;
            slot.type = value_type_from_code(decl.type & ~0x20000000u);
            slot.size = 4;  // 槽内存块指针
            stack = align4(stack + slot.size);
            slot.disp = -static_cast<std::int32_t>(stack);
            stack = align4(stack + 4);
            slot.array_owned_disp = -static_cast<std::int32_t>(stack);

            // 维长含 0（如声明 `"0"`）即动态数组：初始块指针为 0，
            // 由数组命令在堆上分配。其余维长仍按 W20a 在栈帧内建块。
            if (has_zero_dim) {
                slot.is_dynamic = true;
                slot.array_element_count = 0;
                slot.array_data_offset = 4u + 4u * decl.dims;
                slot.array_block_size = 0;
                slot.array_block_disp = 0;
            } else {
                const std::uint32_t data_offset = 4u + 4u * decl.dims;
                if (elements != 0 &&
                    element_size > (0xFFFFFFFFu - data_offset) / elements) {
                    return common::Status::failure(
                        "codegen: array is too large");
                }
                slot.array_element_count = elements;
                slot.array_data_offset = data_offset;
                slot.array_block_size =
                    align4(data_offset + elements * element_size);
                stack = align4(stack + slot.array_block_size);
                slot.array_block_disp = -static_cast<std::int32_t>(stack);
            }
        } else if (SupportBoxInfo box;
                   find_support_box_info(program, decl.type, &box)) {
            // 第三方/模块库「盒式对象」局部（如 e2ee `存取列表`）：4B
            // 指针槽，ECL 在序言自动构造、尾声析构（与全局盒式对象同
            // 生命周期）。此前按 4B 标量零初始化，成员命令接收者为空块
            // 导致运行期 AV（接单系统 keySeting_batch_get 从JSON载入）。
            slot.is_library_box = true;
            slot.box_type_code = box.type_code;
            slot.box_ctor = box.ctor;
            slot.box_dtor = box.dtor;
            slot.type = ValueType::Int;
            slot.size = 4;
            stack = align4(stack + slot.size);
            slot.disp = -static_cast<std::int32_t>(stack);
        } else {
            // T41（S6a-5d/T31）：ALL 局部按 ECL **0B 占位**——不前进栈、
            // 不写清零（写会覆盖相邻局部/帧）；读取仍按 12B 从 ``disp``
            // 开始（基址 = 局部区底部，见下方 post-pass）。
            // ALL 赋值被 10051 禁止，只作为 MDATA 转发/读取。
            // legacy_all_abi 方法（手写机器码扫描形参帧）保持旧 4B 槽，
            // 避免局部偏移整体漂移。
            slot.is_all = !legacy_all_abi &&
                          (decl.type & ~0x20000000u) == kDtAll;
            slot.size = slot.is_all ? 0u : value_type_size(slot.type);
            stack = align4(stack + slot.size);
            slot.disp = -static_cast<std::int32_t>(stack);
        }
        if (dead_only) {
            // 恢复栈帧推进（死引用槽不占栈帧）；槽地址只供不可达分支
            // 发射使用，运行期不会访问。
            stack = stack_before;
            slot.disp = 0;
            slot.array_block_disp = 0;
            slot.array_owned_disp = 0;
            const std::uint32_t tag = slot.tag;
            ctx.dead_slots.emplace(tag, std::move(slot));
            continue;
        }
        ctx.slot_by_tag.emplace(slot.tag, ctx.layout.variables.size());
        ctx.layout.variables.push_back(std::move(slot));
        ++ctx.layout.local_count;
    }
    // T41（S6a-T31）：普通 ALL 局部 0B；ECL e7 显示读取基址 = 局部区底部
    // （与声明顺序无关），因此局部全部布局完成后再统一把 ALL 局部的 disp
    // 指到“当前局部区底”（数组块/数组槽已计入）。只覆盖局部（param_count
    // 之后），不影响形参的 0B/4B 占位；数组 ALL 仍走显式失败路径。
    {
        const std::uint32_t all_base = stack;
        for (std::uint32_t i = ctx.layout.param_count;
             i < ctx.layout.variables.size(); ++i) {
            VariableSlot& slot = ctx.layout.variables[i];
            if (slot.is_all && !slot.is_array) {
                slot.disp = -static_cast<std::int32_t>(all_base);
            }
        }
    }
    // W20c3b：数组参数需要一个本次调用私有的“被调方已拥有堆块”标志。
    // 首次重定义/追加不释放调用方块（可能是栈块），之后的再次扩容才释放
    // 被调方自己分配的旧堆块。
    for (VariableSlot& slot : ctx.layout.variables) {
        if (!slot.is_array_param) continue;
        stack = align4(stack + 4);
        slot.array_owned_disp = -static_cast<std::int32_t>(stack);
        if (ctx.options.call_abi == CallAbi::kLinkImage &&
            slot.array_owner_disp == 0) {
            // G3-C：LinkImage 4B 数组帧没有调用方所有权标志地址；分配
            // 一个恒 0 的私有槽，供 emit_array_owner_get/set 走原路径。
            stack = align4(stack + 4);
            slot.array_owner_disp = -static_cast<std::int32_t>(stack);
        }
    }
    ctx.layout.stack_size = stack;
    return {};
}

// G1.6：ECL 用户方法 ABI 是 callee-clean `ret N`。N = 调用方为形参压入的
// 槽字节 + 类方法 self 4B（epk-dispatch-plan §2.4/§3.1）：
//   * 数组/参考/结构/类/可空标志按 ECL 实测槽宽（数组 4B、结构 4B，
//     可空再 +4B 存在标志）；
//   * 双精度/日期/长整数 8B；
//   * 通用型按 ECL 实测不清理（空体方法为普通 `ret`）；
//   * 窗口/控件/菜单对象 8B，可空 +4B；
//   * 类方法 self +4B。
// 注意 ecxx 内部数组实参多压一个“调用方所有权标志地址”（8B vs ECL 4B），
// 调用方在调用后仍需补偿这部分差量（见 emit_user_call）。
std::uint32_t link_image_cleanup_bytes(Context& ctx,
                                       const ast::Method& method,
                                       bool class_method) {
    std::uint32_t bytes = class_method ? 4u : 0u;
    for (std::uint32_t i = 0; i < method.params.count; ++i) {
        const std::uint32_t index = method.params.begin + i;
        if (index >= ctx.program.vars.size()) break;
        const ast::VarDecl& decl = ctx.program.vars[index];
        const bool is_array = decl.dims != 0 || (decl.flags & 8u) != 0;
        const bool optional = (decl.flags & 4u) != 0;
        std::uint32_t slot = 0;
        if (is_array) {
            slot = 4;
        } else if (is_window_unit_param_type(ctx, decl.type)) {
            // comp_ref：组件型 `参考` 形参只占 4B（调用方 8B 槽地址）。
            slot = (decl.flags & 2u) != 0 ? 4u : 8u;
        } else if (ctx.data_layout.find_class(decl.type) != nullptr) {
            slot = 4;
        } else if (ctx.data_layout.find_struct(decl.type) != nullptr) {
            slot = 4;
        } else if ((decl.type & ~0x20000000u) == 0x80000000u) {
            // ECL `通用型` 形参：值参空体方法尾声是普通 `ret`（abiprobe2
            // vall），ecxx 内部按 4B Int 传递，调用方负责清理这 4B。
            // `参考 通用型`（批 84）是 4B 指针，与其它参考形参一致，由
            // 被调方 `ret 4` 清理（ECL 静态 DLL 方法尾声实测 `ret 4`）。
            slot = (decl.flags & 2u) != 0 ? 4u : 0u;
        } else if ((decl.flags & 2u) != 0) {
            slot = 4;
        } else {
            slot = value_type_size(value_type_from_code(decl.type));
        }
        bytes += slot;
        // 批 86（C86-1）：LinkImage/ECL 外部帧的可空数组同样携带 4B 存在
        // 标志（调用方先压标志、后压槽地址）；标量/结构/类/组件一致。
        if (optional) bytes += 4;
    }
    return bytes;
}

// W19：控制流需要跨迭代保存的临时值（计次/变量循环）。在序言发出前
// 预扫描方法体，为每个循环节点分配隐藏栈槽；它们不在 layout.variables
// 中，因此不会被局部变量零初始化逻辑触碰。
void plan_loop_temps(Context& ctx, ast::StmtId id, std::uint32_t depth) {
    if (depth > kMaxDepth) return;
    const ast::Stmt* stmt = ast::stmt_at(ctx.program, id);
    if (stmt == nullptr) return;
    if (ast::block_is_commented(ctx.program, *stmt)) return;

    auto allocate = [&ctx]() {
        ctx.loop_temp_bytes += 4;
        return -static_cast<std::int32_t>(
            ctx.layout.stack_size + ctx.loop_temp_bytes);
    };
    auto plan_stmt_list = [&ctx, depth](ast::Range range) {
        for (std::uint32_t i = 0; i < range.count; ++i) {
            const std::uint32_t index = range.begin + i;
            if (index >= ctx.program.arena.stmt_children.size()) return;
            plan_loop_temps(ctx, ctx.program.arena.stmt_children[index],
                            depth + 1);
        }
    };

    switch (stmt->kind) {
        case ast::StmtKind::Block:
            plan_stmt_list(stmt->kids);
            break;
        case ast::StmtKind::If:
        case ast::StmtKind::IfTrue:
            plan_stmt_list(stmt->kids2);
            plan_stmt_list(stmt->kids3);
            break;
        case ast::StmtKind::Judge:
            plan_stmt_list(stmt->kids3);
            if (stmt->kids2.begin + stmt->kids2.count <=
                ctx.program.arena.cases.size()) {
                for (std::uint32_t i = 0; i < stmt->kids2.count; ++i) {
                    plan_stmt_list(
                        ctx.program.arena.cases[stmt->kids2.begin + i].body);
                }
            }
            break;
        case ast::StmtKind::Loop: {
            Context::LoopTemps temps;
            if (stmt->u16a == 7) {
                temps.count_disp = allocate();
                temps.iter_disp = allocate();
            } else if (stmt->u16a == 9) {
                temps.current_disp = allocate();
                temps.end_disp = allocate();
                temps.step_disp = allocate();
            }
            ctx.loop_temps.emplace(id, temps);
            plan_stmt_list(stmt->kids2);
            break;
        }
        default:
            break;
    }
}

// 批 3j：为每个 `寻找文件` 调用点预分配隐藏 4B 搜索句柄槽。必须在序言
// 发出前扫描（与 plan_loop_temps 同一时机），否则帧大小已定。
void plan_find_file_slots(Context& ctx, ast::StmtId id, std::uint32_t depth) {
    if (depth > kMaxDepth) return;
    const ast::Stmt* stmt = ast::stmt_at(ctx.program, id);
    if (stmt == nullptr) return;
    if (ast::block_is_commented(ctx.program, *stmt)) return;

    std::function<void(ast::ExprId, std::uint32_t)> walk_expr;
    walk_expr = [&](ast::ExprId expr_id, std::uint32_t expr_depth) {
        if (expr_id == 0 || expr_depth > kMaxDepth) return;
        const ast::Expr* expr = ast::expr_at(ctx.program, expr_id);
        if (expr == nullptr) return;
        if (expr->kind == ast::ExprKind::CallExpr) {
            const ast::Ref* ref = ast::ref_at(ctx.program, expr->ref);
            if (ref != nullptr && ref->kind == ast::RefKind::Core &&
                ref->tag == kCommandFindFile &&
                find_file_inline_enabled(ctx.method.tag) &&
                !ctx.find_file_used) {
                ctx.find_file_used = true;
                ctx.find_file_slot_bytes += 4;
                // 必须排在循环临时槽之上（最终帧 = base + loop + find）。
                ctx.find_file_disp = -static_cast<std::int32_t>(
                    ctx.layout.stack_size + ctx.loop_temp_bytes +
                    ctx.find_file_slot_bytes);
            }
        }
        if (expr->expr_a != 0) walk_expr(expr->expr_a, expr_depth + 1);
        if (expr->expr_b != 0) walk_expr(expr->expr_b, expr_depth + 1);
        ast::for_each_expr_child_list(
            *expr, [&](const ast::Range& range, ast::ChildList list) {
                if (list != ast::ChildList::Expr) return;
                for (std::uint32_t i = 0; i < range.count; ++i) {
                    const std::size_t index = range.begin + i;
                    if (index < ctx.program.arena.expr_children.size()) {
                        walk_expr(ctx.program.arena.expr_children[index],
                                  expr_depth + 1);
                    }
                }
            });
    };

    ast::for_each_stmt_expr_child(*stmt, [&](ast::ExprId child) {
        walk_expr(child, 0);
    });
    ast::for_each_stmt_child_list(
        *stmt, [&](const ast::Range& range, ast::ChildList list) {
            for (std::uint32_t i = 0; i < range.count; ++i) {
                const std::size_t index = range.begin + i;
                if (list == ast::ChildList::Stmt &&
                    index < ctx.program.arena.stmt_children.size()) {
                    plan_find_file_slots(
                        ctx, ctx.program.arena.stmt_children[index],
                        depth + 1);
                } else if (list == ast::ChildList::Expr &&
                           index < ctx.program.arena.expr_children.size()) {
                    walk_expr(ctx.program.arena.expr_children[index], 0);
                } else if (list == ast::ChildList::Case &&
                           index < ctx.program.arena.cases.size()) {
                    const ast::Case& item = ctx.program.arena.cases[index];
                    for (std::uint32_t j = 0; j < item.cond.count; ++j) {
                        const std::size_t cond_id = item.cond.begin + j;
                        if (cond_id <
                            ctx.program.arena.expr_children.size()) {
                            walk_expr(
                                ctx.program.arena.expr_children[cond_id], 0);
                        }
                    }
                    for (std::uint32_t j = 0; j < item.body.count; ++j) {
                        const std::size_t body_id = item.body.begin + j;
                        if (body_id <
                            ctx.program.arena.stmt_children.size()) {
                            plan_find_file_slots(
                                ctx,
                                ctx.program.arena.stmt_children[body_id],
                                depth + 1);
                        }
                    }
                }
            }
        });
}

// class-model 2a：为每个调用表达式预分配一个隐藏 4B 帧槽，供
// `f().m()` 这类非左值显式接收者物化“保存对象指针的槽”。保守分配
// （不判定接收者/目标是否为类），保证嵌套/提升接收者都有稳定槽；调用点
// 找不到槽时回退为调用栈物化（ABI 仍正确，清理记 backlog）。
void plan_class_receiver_slots(Context& ctx, ast::StmtId id,
                               std::uint32_t depth) {
    if (depth > kMaxDepth) return;
    const ast::Stmt* stmt = ast::stmt_at(ctx.program, id);
    if (stmt == nullptr) return;
    if (ast::block_is_commented(ctx.program, *stmt)) return;

    std::function<void(ast::ExprId, std::uint32_t)> walk_expr;
    walk_expr = [&](ast::ExprId expr_id, std::uint32_t expr_depth) {
        if (expr_id == 0 || expr_depth > kMaxDepth) return;
        const ast::Expr* expr = ast::expr_at(ctx.program, expr_id);
        if (expr == nullptr) return;
        if (expr->kind == ast::ExprKind::CallExpr &&
            ctx.class_receiver_slots.find(expr_id) ==
                ctx.class_receiver_slots.end()) {
            ctx.class_receiver_slot_bytes += 4;
            // 必须排在局部/循环/寻找文件槽之上，避免隐藏槽重叠。
            const std::int32_t disp = -static_cast<std::int32_t>(
                ctx.layout.stack_size + ctx.loop_temp_bytes +
                ctx.find_file_slot_bytes + ctx.class_receiver_slot_bytes);
            ctx.class_receiver_slots.emplace(expr_id, disp);
        }
        if (expr->expr_a != 0) walk_expr(expr->expr_a, expr_depth + 1);
        if (expr->expr_b != 0) walk_expr(expr->expr_b, expr_depth + 1);
        ast::for_each_expr_child_list(
            *expr, [&](const ast::Range& range, ast::ChildList list) {
                if (list != ast::ChildList::Expr) return;
                for (std::uint32_t i = 0; i < range.count; ++i) {
                    const std::size_t index = range.begin + i;
                    if (index < ctx.program.arena.expr_children.size()) {
                        walk_expr(ctx.program.arena.expr_children[index],
                                  expr_depth + 1);
                    }
                }
            });
    };

    ast::for_each_stmt_expr_child(*stmt, [&](ast::ExprId child) {
        walk_expr(child, 0);
    });
    ast::for_each_stmt_child_list(
        *stmt, [&](const ast::Range& range, ast::ChildList list) {
            for (std::uint32_t i = 0; i < range.count; ++i) {
                const std::size_t index = range.begin + i;
                if (list == ast::ChildList::Stmt &&
                    index < ctx.program.arena.stmt_children.size()) {
                    plan_class_receiver_slots(
                        ctx, ctx.program.arena.stmt_children[index],
                        depth + 1);
                } else if (list == ast::ChildList::Expr &&
                           index < ctx.program.arena.expr_children.size()) {
                    walk_expr(ctx.program.arena.expr_children[index], 0);
                } else if (list == ast::ChildList::Case &&
                           index < ctx.program.arena.cases.size()) {
                    const ast::Case& item = ctx.program.arena.cases[index];
                    for (std::uint32_t j = 0; j < item.cond.count; ++j) {
                        const std::size_t cond_id = item.cond.begin + j;
                        if (cond_id <
                            ctx.program.arena.expr_children.size()) {
                            walk_expr(
                                ctx.program.arena.expr_children[cond_id], 0);
                        }
                    }
                    for (std::uint32_t j = 0; j < item.body.count; ++j) {
                        const std::size_t body_id = item.body.begin + j;
                        if (body_id <
                            ctx.program.arena.stmt_children.size()) {
                            plan_class_receiver_slots(
                                ctx,
                                ctx.program.arena.stmt_children[body_id],
                                depth + 1);
                        }
                    }
                }
            }
        });
}

std::vector<const ClassLayout*> class_ctor_lineage(const Context& ctx,
                                                   const ClassLayout& cls) {
    std::vector<const ClassLayout*> lineage;
    const ClassLayout* current = &cls;
    while (current != nullptr) {
        lineage.push_back(current);
        current = class_base_layout(ctx, *current);
    }
    std::reverse(lineage.begin(), lineage.end());
    return lineage;
}

// 继承链 self → root（析构顺序）。
std::vector<const ClassLayout*> class_dtor_lineage(const Context& ctx,
                                                   const ClassLayout& cls) {
    std::vector<const ClassLayout*> lineage;
    const ClassLayout* current = &cls;
    while (current != nullptr) {
        lineage.push_back(current);
        current = class_base_layout(ctx, *current);
    }
    return lineage;
}

common::Status emit_class_constructor_chain(Context& ctx,
                                           const ClassLayout& cls,
                                           const VariableSlot& slot) {
    for (const ClassLayout* item : class_ctor_lineage(ctx, cls)) {
        if (item->ctor_tag == 0) continue;
        if (auto status = emit_class_lifecycle_call(
                ctx, item->ctor_tag, slot, true);
            !status.ok()) {
            return status;
        }
    }
    return {};
}

common::Status emit_class_runtime_destructor(Context& ctx,
                                            const ClassLayout& static_cls,
                                            const VariableSlot& slot) {
    std::vector<const ClassLayout*> descendants;
    bool any_dtor = false;
    for (const ClassLayout& candidate : ctx.data_layout.classes) {
        if (!candidate.derived_from(static_cls.type_code)) continue;
        descendants.push_back(&candidate);
        if (class_hierarchy_has_dtor(ctx, candidate)) any_dtor = true;
    }
    if (!any_dtor) return {};
    if (descendants.size() <= 1) {
        return emit_class_destructor_chain(ctx, static_cls, slot);
    }

    struct Branch {
        const ClassLayout* cls = nullptr;
        LabelId label = 0;
    };
    std::vector<Branch> branches;
    for (const ClassLayout* candidate : descendants) {
        if (candidate->type_code == static_cls.type_code) continue;
        if (!class_hierarchy_has_dtor(ctx, *candidate)) continue;
        branches.push_back(Branch{candidate, ctx.emitter.create_label()});
    }
    if (branches.empty()) {
        return emit_class_destructor_chain(ctx, static_cls, slot);
    }

    const LabelId done = ctx.emitter.create_label();
    ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::ebp, slot.disp));
    ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
    ctx.emitter.jcc_label(Condition::e, done);
    ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::eax, 0));
    for (const Branch& branch : branches) {
        emit_class_identity_cmp(ctx, Reg::ecx, *branch.cls);
        ctx.emitter.jcc_label(Condition::e, branch.label);
    }
    // 未命中：按静态类析构链（基类型/未知运行期编号安全兜底）。
    if (auto status =
            emit_class_destructor_chain(ctx, static_cls, slot);
        !status.ok()) {
        return status;
    }
    ctx.emitter.jmp_label(done);
    for (const Branch& branch : branches) {
        ctx.emitter.bind_label(branch.label);
        if (auto status =
                emit_class_destructor_chain(ctx, *branch.cls, slot);
            !status.ok()) {
            return status;
        }
        ctx.emitter.jmp_label(done);
    }
    ctx.emitter.bind_label(done);
    return {};
}

// C22-3b/C24-6：局部变量引用面扫描（必须在 build_layout 之前调用）。
//   * `first_use`：ECL 局部变量的栈槽分配、序言构造与尾声析构都按“方法体
//     内首次引用顺序”排列（OBJ 证据见 tmp/c22-3b/*.dis）。参数/全局也会被
//     收进 map，但 build_layout 只对方法局部查表，无副作用。
//   * 发布期裁剪感知（R24-R1 A2，与 bind/module_import 的可达性扫描同口径）：
//       - `调试输出`/`输出调试文本` 等 state bit4 命令整棵子树不求值；
//       - `如果/如果真 (是否为调试版 ())` 及且/或/取反/选择的复合常量条件
//         只算活跃分支；死分支内引用记入 `dead_refs`（codegen 仍发射该
//         分支，但运行期不执行，故不构造/不析构，也不需要栈帧）。
//   * 未在任何可达位置出现的局部不进入两张表 → build_layout 不建槽，
//     零初始化/Variant/Object 分配/构造/析构/owned 释放全部自然跳过。
//   * classify_release_trim 按 RefId 缓存，避免逐算子重复读库元数据。
LocalUseScan scan_local_use(Context& ctx) {
    LocalUseScan result;
    if (ctx.method.body == 0) return result;
    const ast::Program& program = ctx.program;
    if (ast::stmt_at(program, ctx.method.body) == nullptr) return result;
    std::uint32_t next = 0;

    std::unordered_map<ast::RefId, std::int8_t> trim_cache;
    const auto release_trim_of = [&](ast::RefId id) -> ReleaseTrim {
        if (id == 0) return ReleaseTrim::None;
        const auto found = trim_cache.find(id);
        if (found != trim_cache.end()) {
            return static_cast<ReleaseTrim>(found->second);
        }
        const ast::Ref* ref = ast::ref_at(program, id);
        const ReleaseTrim value =
            ref != nullptr ? classify_release_trim(ctx, *ref)
                           : ReleaseTrim::None;
        trim_cache.emplace(id, static_cast<std::int8_t>(value));
        return value;
    };
    const auto debug_status = [&](ast::RefId id) -> int {
        switch (release_trim_of(id)) {
            case ReleaseTrim::DebugVersionTrue:
                return 1;
            case ReleaseTrim::DebugVersionFalse:
                return 0;
            default:
                return -1;
        }
    };
    const auto note = [&](ast::RefId id, bool dead) {
        const ast::Ref* ref = ast::ref_at(program, id);
        if (ref == nullptr || ref->kind != ast::RefKind::Variable ||
            ref->tag == 0) {
            return;
        }
        if (dead) {
            result.dead_refs.insert(ref->tag);
            return;
        }
        if (result.first_use.emplace(ref->tag, next).second) ++next;
    };

    std::function<void(ast::ExprId, std::uint32_t, bool)> scan_expr;
    std::function<void(ast::StmtId, std::uint32_t, bool)> scan_stmt;

    scan_expr = [&](ast::ExprId id, std::uint32_t depth, bool dead) {
        if (id == 0 || depth > kMaxDepth) return;
        const ast::Expr* expr = ast::expr_at(program, id);
        if (expr == nullptr) return;
        if (expr->ref != 0) {
            const ast::Ref* ref = ast::ref_at(program, expr->ref);
            if (ref != nullptr &&
                (ref->kind == ast::RefKind::Core ||
                 ref->kind == ast::RefKind::Lib) &&
                release_trim_of(expr->ref) == ReleaseTrim::DisabledCommand) {
                return;  // 发布期删除命令：实参整棵子树不求值
            }
            if (ref != nullptr && ref->kind == ast::RefKind::Variable) {
                note(expr->ref, dead);
            }
        }
        // 与 ast::RecursiveVisitor 同序：先标量子表达式（receiver /
        // base / index），再 Range 实参。赋值语句 lhs 先于 rhs
        // （probeO：`a.v = b.v` 的 ECL 构造序 A→B）。
        ast::for_each_expr_operand(*expr, [&](ast::ExprId child) {
            scan_expr(child, depth + 1, dead);
        });
        ast::for_each_expr_child_list(
            *expr, [&](const ast::Range& range, ast::ChildList list) {
                if (list != ast::ChildList::Expr) return;
                const auto& children = program.arena.expr_children;
                for (std::uint32_t i = 0; i < range.count; ++i) {
                    const std::size_t index = range.begin + i;
                    if (index < children.size()) {
                        scan_expr(children[index], depth + 1, dead);
                    }
                }
            });
    };

    scan_stmt = [&](ast::StmtId id, std::uint32_t depth, bool dead) {
        if (id == 0 || depth > kMaxDepth) return;
        const ast::Stmt* stmt = ast::stmt_at(program, id);
        if (stmt == nullptr) return;
        if (stmt->ref != 0) {
            const ast::Ref* ref = ast::ref_at(program, stmt->ref);
            if (ref != nullptr &&
                (ref->kind == ast::RefKind::Core ||
                 ref->kind == ast::RefKind::Lib) &&
                release_trim_of(stmt->ref) == ReleaseTrim::DisabledCommand) {
                return;  // 发布期删除命令：语句与实参都不发射
            }
        }
        // 死分支内部不再做常量裁剪：codegen 会把整个死分支照常发射，
        // 里面的所有名字引用都需要死引用槽。
        if (!dead && (stmt->kind == ast::StmtKind::If ||
                      stmt->kind == ast::StmtKind::IfTrue)) {
            const int value = ast::constant_bool_condition(
                program, stmt->kids, debug_status);
            if (value >= 0) {
                const auto& exprs = program.arena.expr_children;
                for (std::uint32_t i = 0; i < stmt->kids.count; ++i) {
                    const std::size_t index = stmt->kids.begin + i;
                    if (index < exprs.size()) {
                        scan_expr(exprs[index], depth + 1, false);
                    }
                }
                const auto scan_branch = [&](const ast::Range& range,
                                             bool branch_dead) {
                    const auto& stmts = program.arena.stmt_children;
                    for (std::uint32_t i = 0; i < range.count; ++i) {
                        const std::size_t index = range.begin + i;
                        if (index < stmts.size()) {
                            scan_stmt(stmts[index], depth + 1, branch_dead);
                        }
                    }
                };
                const ast::Range& active =
                    value != 0 ? stmt->kids2 : stmt->kids3;
                const ast::Range& inactive =
                    value != 0 ? stmt->kids3 : stmt->kids2;
                scan_branch(active, false);
                scan_branch(inactive, true);
                return;
            }
        }
        ast::for_each_stmt_expr_child(*stmt, [&](ast::ExprId child) {
            scan_expr(child, depth + 1, dead);
        });
        ast::for_each_stmt_child_list(
            *stmt, [&](const ast::Range& range, ast::ChildList list) {
                switch (list) {
                    case ast::ChildList::Stmt: {
                        const auto& children = program.arena.stmt_children;
                        for (std::uint32_t i = 0; i < range.count; ++i) {
                            const std::size_t index = range.begin + i;
                            if (index < children.size()) {
                                scan_stmt(children[index], depth + 1, dead);
                            }
                        }
                        break;
                    }
                    case ast::ChildList::Expr: {
                        const auto& children = program.arena.expr_children;
                        for (std::uint32_t i = 0; i < range.count; ++i) {
                            const std::size_t index = range.begin + i;
                            if (index < children.size()) {
                                scan_expr(children[index], depth + 1, dead);
                            }
                        }
                        break;
                    }
                    case ast::ChildList::Case:
                        for (std::uint32_t i = 0; i < range.count; ++i) {
                            const std::size_t index = range.begin + i;
                            if (index >= program.arena.cases.size()) break;
                            const ast::Case& item =
                                program.arena.cases[index];
                            for (std::uint32_t j = 0; j < item.cond.count;
                                 ++j) {
                                const std::size_t cond_id =
                                    item.cond.begin + j;
                                if (cond_id <
                                    program.arena.expr_children.size()) {
                                    scan_expr(
                                        program.arena.expr_children[cond_id],
                                        depth + 1, dead);
                                }
                            }
                            for (std::uint32_t j = 0; j < item.body.count;
                                 ++j) {
                                const std::size_t body_id =
                                    item.body.begin + j;
                                if (body_id <
                                    program.arena.stmt_children.size()) {
                                    scan_stmt(
                                        program.arena.stmt_children[body_id],
                                        depth + 1, dead);
                                }
                            }
                        }
                        break;
                    case ast::ChildList::Blob:
                        break;
                }
            });
    };

    scan_stmt(ctx.method.body, 0, false);
    return result;
}

// W23a：窗口对象引用（0x52/0x06 空间，或按名字回退）。
common::Result<GeneratedMethod> generate_method_ex_impl(
    const ast::Program& program, const ast::Method& method,
    const ProgramDataLayout& data_layout,
    const MethodCodegenOptions& options,
    std::vector<std::string>* warnings) {
    // W37：发布期 `_临时子程序` 方法体不编译（其常量/调用/局部变量都不进入
    // 产物），只保留 7 字节空桩；调用点由 emit_user_call 照常保留。
    // 精确名称匹配，`_临时子程序2`/`临时子程序` 不受影响。
    // W37-P0：调试版正常编译方法体（由 CLI 加入 LinkPlan 根保留）。
    if (!options.debug_build &&
        ast::string_at(program, method.name) == kTemporarySubprogramName) {
        GeneratedMethod stub;
        stub.code.assign(kTemporarySubprogramStub,
                         kTemporarySubprogramStub +
                             sizeof(kTemporarySubprogramStub));
        return stub;
    }
    Context ctx(program, method, data_layout, options, warnings);
    ctx.symbol_scope = options.symbol_scope;
    // 批 100：取本方法在方法表里的 raw-ret 分类（混合出口 → callee-clean
    // 尾声）。全量发射时方法表与 program.methods 平行，优先按下标定位
    // （重复 TAG 的方法各有独立分类）；单方法入口按 TAG 回退。
    if (options.user_methods != nullptr) {
        const UserMethodTable& table = *options.user_methods;
        const ast::Method* base = program.methods.data();
        const ast::Method* self = &method;
        const UserMethodTarget* target = nullptr;
        if (self >= base && self < base + program.methods.size()) {
            const std::size_t index =
                static_cast<std::size_t>(self - base);
            if (index < table.methods.size() &&
                table.methods[index].index == index &&
                table.methods[index].tag == method.tag) {
                target = &table.methods[index];
            }
        }
        if (target == nullptr) target = find_user_target(ctx, method.tag);
        if (target != nullptr) {
            ctx.raw_ret_callee_clean = target->raw_ret_callee_clean;
            ctx.raw_ret_cleanup = target->raw_ret_cleanup;
        }
    }
    // 方法码平均约 11KB（client 81MB/7476），按源 ecode 的 13 倍估算
    // 初始缓冲（最小 32KB，最大 4MB）以避免大方法多次翻倍拷贝；峰值只
    // 增加当前方法的缓冲。
    ctx.emitter.reserve(32u * 1024u);
    // 平均约 354 条 fixup/方法（client 265 万/7476）。
    ctx.fixups.reserve(256);

    // 生产编译不消费反汇编文本：关闭逐指令字符串构造（dump() 仅自测用）。
    ctx.emitter.set_record_text(false);
    // P1.2/P1.3：options 未提供会话级缓存时用方法内临时对象兜底
    // （兼容 generate_method 等旧入口）；正式编译由 program_object 传入。
    CodegenSharedCache fallback_shared;
    if (ctx.shared == nullptr) ctx.shared = &fallback_shared;
    CodegenWorkspace fallback_workspace;
    if (ctx.workspace == nullptr) ctx.workspace = &fallback_workspace;
    {
        CodegenWorkspace& workspace = *ctx.workspace;
        const std::size_t expr_slots = program.arena.exprs.size() + 1;
        if (workspace.expr_types.size() < expr_slots) {
            workspace.expr_types.resize(expr_slots, ValueType::Int);
            workspace.expr_stamp.resize(expr_slots, 0);
        }
        ++workspace.generation;
        if (workspace.generation == 0) {
            std::fill(workspace.expr_stamp.begin(),
                      workspace.expr_stamp.end(), 0);
            workspace.generation = 1;
        }
    }
    // W20c2a：方法 owner 是类程序集时，本方法带隐藏 self 参数。
    ctx.current_class = data_layout.find_class(method.owner);

    // 布局期警告（组件型支持库对象作为结构/类字段按未验证的 4B 槽兜底）：
    // 按 warning vector 地址去重——窗口工程先用探测 vector 调本函数，
    // 正式发射用另一个 vector，两处都应收到（见 ProgramDataLayout 注释）。
    if (warnings != nullptr && !data_layout.warnings.empty() &&
        data_layout.warnings_sink != warnings) {
        data_layout.warnings_sink = warnings;
        for (const std::string& warning : data_layout.warnings) {
            // CLI 会统一加 "exe: warning: " 前缀，这里只放正文。
            warnings->push_back(warning);
        }
    }
    // 批 68：`置入代码` 判定只算一次（build_layout 的 legacy_all_abi 与下方
    // plan_class_receiver_slots 共用同一结果）。
    const bool inline_machine_code =
        method_has_inline_machine_code(ctx.program, method);
    // C24-6：引用面扫描必须先于 build_layout——未被引用的局部不建槽，
    // 从而零初始化/序言构造/尾声析构/owned 释放都自然跳过（ECL 同形）。
    const LocalUseScan local_use = scan_local_use(ctx);
    if (auto status = build_layout(ctx, &local_use, &inline_machine_code);
        !status.ok()) {
        return status;
    }
    // C28-2：记录本方法实际保留的参数/局部类型码与返回类型，供
    // program_object 构建 typeinfos（取对象类型 Notify(1002) 查表）。
    for (const VariableSlot& slot : ctx.layout.variables) {
        ctx.shared->note_used_type(slot.type_code);
    }
    ctx.shared->note_used_type(method.ret_type);
    // 组件型支持库对象（LDT_WIN_UNIT）返回值的 8B {obj,unit} 协议在
    // emit_return / emit_component_assign / 实参路径统一实现，序言不再拒绝。
    // W19：为计次/变量循环预留隐藏栈槽，再扩展序言的 sub esp。
    if (method.body != 0) {
        plan_loop_temps(ctx, method.body, 0);
        plan_find_file_slots(ctx, method.body, 0);
        // class-model 2a：临时接收者隐藏槽必须排在 loop/find 之后。
        if (!inline_machine_code) {
            plan_class_receiver_slots(ctx, method.body, 0);
        }
    }
    ctx.layout.stack_size += ctx.loop_temp_bytes;
    ctx.layout.stack_size += ctx.find_file_slot_bytes;
    ctx.layout.stack_size += ctx.class_receiver_slot_bytes;

    // C23-1：ECL 局部变量的序言构造（_初始化）、尾声析构（_销毁）都按
    // “方法体首次引用序”排列（见 scan_local_use 的证据）。序言与尾声
    // 共用同一份首次引用序（已在 build_layout 之前算好，避免二次扫描）。
    const std::unordered_map<std::uint32_t, std::uint32_t>& first_use =
        local_use.first_use;
    // 未引用局部的排序键（防御：正常不应命中，未引用局部已不建槽）。
    constexpr std::uint64_t kUnusedLocalRank = 0x40000000ull;
    const auto local_rank = [&](const VariableSlot* slot) -> std::uint64_t {
        const auto found = first_use.find(slot->tag);
        if (found != first_use.end()) {
            return static_cast<std::uint64_t>(found->second);
        }
        return kUnusedLocalRank +
               static_cast<std::uint64_t>(slot - ctx.layout.variables.data());
    };

    ctx.epilogue = ctx.emitter.create_label();

    // 序言。
    ctx.emitter.push_r32(Reg::ebp);
    ctx.emitter.mov_r32_r32(Reg::ebp, Reg::esp);
    if (ctx.layout.stack_size != 0) {
        ctx.emitter.sub_r32_imm32(Reg::esp, ctx.layout.stack_size);
    }
    // T41：不再有 ALL 形参信任掩码序言（按 ECL 直接读栈残留）。
    // 寻找文件搜索句柄槽：ECL 序言清零（handle=0 表示未开始搜索）。
    if (ctx.find_file_used) {
        ctx.emitter.mov_mem_imm32(mem(Reg::ebp, ctx.find_file_disp), 0);
    }

    // 局部变量零初始化（ECL 默认值语义）。
    for (std::size_t i = ctx.layout.param_count;
         i < ctx.layout.variables.size(); ++i) {
        const VariableSlot& slot = ctx.layout.variables[i];
        std::uint32_t offset = 0;
        for (; offset + 4 <= slot.size; offset += 4) {
            ctx.emitter.mov_mem_imm32(
                mem(Reg::ebp, slot.disp + static_cast<std::int32_t>(offset)),
                0);
        }
        // W20c1：结构紧凑大小可为奇数，尾字节单独清零，避免越界写。
        for (; offset < slot.size; ++offset) {
            ctx.emitter.mov_m8_imm8(
                mem(Reg::ebp, slot.disp + static_cast<std::int32_t>(offset)),
                0);
        }
    }

    // 变体型局部变量：4B 槽内是独立 16B VARIANT 块（MMalloc + 清零 +
    // vt=VT_I4(3)）。ECL probe-vartext OBJ；退出时 VariantClear + MFree。
    for (std::size_t i = ctx.layout.param_count;
         i < ctx.layout.variables.size(); ++i) {
        const VariableSlot& slot = ctx.layout.variables[i];
        if (slot.type != ValueType::Variant || slot.is_array ||
            slot.is_reference) {
            continue;
        }
        emit_variant_init_eax(ctx);
        ctx.emitter.mov_mem_r32(mem(Reg::ebp, slot.disp), Reg::eax);
    }

    // 内建 `对象` 局部变量：4B 槽 → 独立 8B 块（MMalloc + 清零）。
    // ECL varrret OBJ：空对象是非 NULL 的 8B 清零块；退出 ObjClear+MFree。
    for (std::size_t i = ctx.layout.param_count;
         i < ctx.layout.variables.size(); ++i) {
        const VariableSlot& slot = ctx.layout.variables[i];
        if (slot.type != ValueType::Object || slot.is_array ||
            slot.is_reference) {
            continue;
        }
        emit_object_init_eax(ctx);
        ctx.emitter.mov_mem_r32(mem(Reg::ebp, slot.disp), Reg::eax);
    }

    // C23-1：结构/数组/类局部变量的序言构造统一放到全局/程序集初始化之后
    // 的“首次引用序”序列（见下方 merged_local_construct；ECL 实测全局
    // 对象先于局部构造：probeR/probeS 均为 `BAA|...`）。

    // W20c3：静态结构局部（flags=1）的槽在 .data（4B 指针）。首次进入
    // 方法时幂等分配父块并递归构造；跨调用保持，退出不释放（进程退出
    // 也不释放，与 ECL 一致）。
    for (std::uint32_t i = 0; i < ctx.method.locals.count; ++i) {
        const std::uint32_t index = ctx.method.locals.begin + i;
        if (index >= program.vars.size()) break;
        const ast::VarDecl& decl = program.vars[index];
        if ((decl.flags & 1u) == 0 || decl.tag == 0) continue;
        if (decl.dims != 0 || (decl.flags & 8u) != 0) continue;
        const StructLayout* structure = data_layout.find_struct(decl.type);
        if (structure == nullptr) continue;
        const DataVariable* data = data_layout.find(decl.tag);
        if (data == nullptr) continue;  // 裁剪后未保留
        // C25-1：只在发布期死分支出现的静态结构局部不构造（死分支运行期
        // 不执行；ECL 不分配/不构造未引用静态局部）。
        if (data->suppress_lifecycle) continue;
        const std::uint32_t block_size = structure->size;
        const LabelId skip = ctx.emitter.create_label();
        emit_load_data_dword(ctx, *data, 0, Reg::eax);
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::ne, skip);
        ctx.emitter.push_imm32(block_size);
        emit_heap_call(ctx, "_krnl_MMalloc");
        ctx.emitter.add_r32_imm32(Reg::esp, 4);
        emit_store_data_reg(ctx, *data, 0, Reg::eax);
        emit_clear_block(ctx, Reg::eax, block_size);
        if (auto status = emit_struct_defaults(ctx, *structure, Reg::eax);
            !status.ok()) {
            return status;
        }
        if (struct_fields_have_owned_fields(ctx, structure->fields)) {
            ctx.emitter.push_r32(Reg::ebx);
            ctx.emitter.mov_r32_r32(Reg::ebx, Reg::eax);
            auto status =
                emit_container_construct_fields(ctx, structure->fields);
            ctx.emitter.pop_r32(Reg::ebx);
            if (!status.ok()) return status;
        }
        {
            ast::Ref lifecycle_ref;
            if (support_element_lifecycle(ctx, *structure, true,
                                          lifecycle_ref)) {
                emit_load_data_dword(ctx, *data, 0, Reg::eax);
                if (auto status = emit_support_lifecycle_call(
                        ctx, *structure, Reg::eax, true);
                    !status.ok()) {
                    return status;
                }
            }
        }
        ctx.emitter.bind_label(skip);
    }

    // C23-1：结构元素/类元素定长数组的块分配与元素构造已并入下方
    // 首次引用序的局部构造序列（ECL OBJ：probeP 的 `a` 先于 `arr`）。

    // W20c3b：数组参数的私有“被调方拥有堆块”标志每次调用清零。
    for (const VariableSlot& slot : ctx.layout.variables) {
        if (!slot.is_array_param) continue;
        ctx.emitter.mov_mem_imm32(
            mem(Reg::ebp, slot.array_owned_disp), 0);
        // G3-C：LinkImage 4B 数组帧的私有“调用方所有权标志”占位槽
        // （负偏移；其它 ABI 是形参帧内的正偏移，不在此清零）。
        if (slot.array_owner_disp < 0) {
            ctx.emitter.mov_mem_imm32(
                mem(Reg::ebp, slot.array_owner_disp), 0);
        }
    }
    // W20c3b：启动方法序言写入进程级定长数组块头/槽指针。
    // 阶段 1：同时为全局/程序集结构构造嵌套结构堆块。
    if (ctx.options.init_global_arrays) {
        // W20c2：按声明顺序构造数组元素/结构/类，与 ECL 一致。
        if (auto status = emit_global_initializers_in_order(ctx);
            !status.ok()) {
            return status;
        }
    } else if (!ctx.options.module_mode && ctx.options.windows != nullptr &&
               !ctx.options.windows->empty()) {
        // 窗口工程的启动方法可能因未实现命令被降级为空桩
        // （program_object 的 W24a2 兜底），此时启动序言不会运行。
        // 全局/程序集结构槽在 .data 中零初始化，任何访问前必须先分配块；
        // 这里在**非类生命周期方法**的序言做幂等构造（槽非 0 直接跳过），
        // 保证窗口事件方法在启动方法降级时也能安全访问全局结构。
        // W20c2：类 `_初始化/_销毁` 不能再触发全局构造——它们会在启动
        // 序言构造全局对象时被回调，导致构造顺序错乱；也会在退出析构
        // 清理全局槽后重建对象（多出构造 marker）。
        bool class_lifecycle = false;
        for (const ClassLayout& cls : data_layout.classes) {
            if (cls.ctor_tag == ctx.method.tag ||
                cls.dtor_tag == ctx.method.tag) {
                class_lifecycle = true;
                break;
            }
        }
        if (!class_lifecycle) {
            if (ctx.options.global_struct_init_helper) {
                // D3-A：共享幂等 helper。全局结构/类构造整段由
                // program_object 在全部方法码之后发射一次，这里只留
                // `call rel32`（栈平衡；helper 保存/恢复 ebx/esi/edi）。
                const std::uint32_t call_at =
                    static_cast<std::uint32_t>(ctx.emitter.size());
                ctx.emitter.call_rel32(0);
                ctx.global_struct_init_calls.push_back(call_at);
            } else if (auto status = emit_global_struct_initializers(ctx);
                       !status.ok()) {
                return status;
            }
        }
    }

    // C23-1：局部结构/定长数组/类变量的序言构造统一按“方法体首次引用序”
    // 发射（ECL OBJ 证据见 docs/reference/b23-local-construct-order.md）：
    //   probeP（`a` 类局部, `arr` 类元素数组；body 先引用 a）→
    //     ECL `a [ebp-4]` @0x36 → `arr [ebp-8]` @0x65，运行 `ABB|abb`；
    //   probeQ（`s` 结构局部含类成员, `b` 类局部；body 先引用 b）→
    //     ECL `b [ebp-4]` @0x16 → `s [ebp-8]` @0x45，运行 `BA|ba`。
    // 全局/程序集对象先于任何局部构造（probeR/probeS：`BA|ab`、`BAA|aab`），
    // 因此本序列放在 init_global_arrays / 全局结构兜底之后。
    // 元素构造仍按数组内下标 0..n-1（ECL 同形）。
    // class-model 2a：局部类变量的对象块在堆上（ECL 同形）。
    //   push block_size; call _krnl_MMalloc; add esp,4
    //   [ebp+slot] = 块指针；清零；+0 写运行期类编号；
    //   构造成员（含类元素数组元素）并调用 `_初始化` 链。
    // ECL 实测多个类局部是 a(成员, ctor) → b(成员, ctor)，不是
    // “全部成员 → 全部 ctor”；emit_class_element_construct_fields 同时
    // 写头、构造成员并调用构造链，与全局/字段/元素共用同一路径。
    std::vector<const VariableSlot*> merged_local_construct;
    for (std::size_t i = ctx.layout.param_count;
         i < ctx.layout.variables.size(); ++i) {
        const VariableSlot& slot = ctx.layout.variables[i];
        if (slot.is_struct || slot.is_array || slot.is_class ||
            slot.is_library_box) {
            merged_local_construct.push_back(&slot);
        }
    }
    std::stable_sort(merged_local_construct.begin(),
                     merged_local_construct.end(),
                     [&](const VariableSlot* a, const VariableSlot* b) {
                         return local_rank(a) < local_rank(b);
                     });
    for (const VariableSlot* slot_ptr : merged_local_construct) {
        const VariableSlot& slot = *slot_ptr;
        if (slot.is_library_box) {
            // 第三方/模块库盒式对象局部：MMalloc(4) → *块=0 → 写槽 →
            // 构造命令（接收者=块）。与全局盒式对象序言同形（ECL 实测
            // jd-ecl 0x8944e1），块大小恒 4B。
            ctx.emitter.push_imm32(4);
            emit_heap_call(ctx, "_krnl_MMalloc");
            ctx.emitter.add_r32_imm32(Reg::esp, 4);
            ctx.emitter.mov_mem_imm32(mem(Reg::eax, 0), 0);
            ctx.emitter.mov_mem_r32(mem(Reg::ebp, slot.disp), Reg::eax);
            StructLayout lifecycle;
            lifecycle.type_code = slot.box_type_code;
            lifecycle.from_support_element = true;
            lifecycle.lifecycle_ctor = slot.box_ctor;
            if (auto status = emit_support_lifecycle_call(
                    ctx, lifecycle, Reg::eax, true);
                !status.ok()) {
                return status;
            }
            continue;
        }
        if (slot.is_struct) {
            // W20c1 阶段 3：局部结构变量是 4B 指针槽。序言为每个结构局部
            // _krnl_MMalloc 父块、写槽、清零，再分配/构造嵌套结构与定长
            // 成员数组（ECL 实测：进入方法即分配并构造）。
            const StructLayout* structure =
                data_layout.find_struct(slot.type_code);
            if (structure == nullptr) continue;
            const std::uint32_t block_size =
                slot.struct_size != 0 ? slot.struct_size : structure->size;
            ctx.emitter.push_imm32(block_size);
            emit_heap_call(ctx, "_krnl_MMalloc");
            ctx.emitter.add_r32_imm32(Reg::esp, 4);
            ctx.emitter.mov_mem_r32(mem(Reg::ebp, slot.disp), Reg::eax);
            emit_clear_block(ctx, Reg::eax, block_size);
            if (auto status = emit_struct_defaults(ctx, *structure, Reg::eax);
                !status.ok()) {
                return status;
            }
            if (struct_fields_have_owned_fields(ctx, structure->fields)) {
                ctx.emitter.push_r32(Reg::ebx);
                ctx.emitter.mov_r32_r32(Reg::ebx, Reg::eax);
                auto status =
                    emit_container_construct_fields(ctx, structure->fields);
                ctx.emitter.pop_r32(Reg::ebx);
                if (!status.ok()) return status;
            }
            ast::Ref lifecycle_ref;
            if (support_element_lifecycle(ctx, *structure, true,
                                          lifecycle_ref)) {
                ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::ebp, slot.disp));
                if (auto status = emit_support_lifecycle_call(
                        ctx, *structure, Reg::eax, true);
                    !status.ok()) {
                    return status;
                }
            }
            continue;
        }
        if (slot.is_array) {
            // W20a：定长数组块分配在栈帧内；槽写入块指针，块清零并写维头。
            ctx.emitter.mov_mem_imm32(
                mem(Reg::ebp, slot.array_owned_disp), 0);
            if (slot.is_dynamic) {
                // R15-1（D）：ECL 对 `文本型,"0"` 动态局部数组在方法序言即
                // `MMalloc(8)` 建 `[nDims=1][dim=0]` 块（emptytxt 探针：
                // DLL 收到非 NULL 块+8），方法退出按 owned 释放。其他元素
                // 类型尚未取证，保持空指针。
                if (slot.type == ValueType::Text) {
                    ctx.emitter.push_imm32(8);
                    emit_heap_call(ctx, "_krnl_MMalloc");
                    ctx.emitter.add_r32_imm32(Reg::esp, 4);
                    ctx.emitter.mov_mem_imm32(mem(Reg::eax, 0), 1);
                    ctx.emitter.mov_mem_imm32(mem(Reg::eax, 4), 0);
                    ctx.emitter.mov_mem_r32(mem(Reg::ebp, slot.disp),
                                            Reg::eax);
                    ctx.emitter.mov_mem_imm32(
                        mem(Reg::ebp, slot.array_owned_disp), 1);
                }
                continue;  // 动态数组初始为空指针（文本型除外）
            }
            ctx.emitter.lea_r32_mem(Reg::eax,
                                    mem(Reg::ebp, slot.array_block_disp));
            ctx.emitter.mov_mem_r32(mem(Reg::ebp, slot.disp), Reg::eax);
            const LabelId zero_loop = ctx.emitter.create_label();
            const LabelId zero_done = ctx.emitter.create_label();
            ctx.emitter.xor_r32_r32(Reg::ecx, Reg::ecx);
            ctx.emitter.bind_label(zero_loop);
            ctx.emitter.cmp_r32_imm32(Reg::ecx, slot.array_block_size);
            ctx.emitter.jcc_label(Condition::ae, zero_done);
            ctx.emitter.mov_mem_imm32(
                mem(Reg::eax, Reg::ecx, 1, 0), 0);
            ctx.emitter.add_r32_imm32(Reg::ecx, 4);
            ctx.emitter.jmp_label(zero_loop);
            ctx.emitter.bind_label(zero_done);
            ctx.emitter.mov_mem_imm32(
                mem(Reg::eax, 0),
                static_cast<std::uint32_t>(slot.array_dim_lens.size()));
            for (std::size_t d = 0; d < slot.array_dim_lens.size(); ++d) {
                ctx.emitter.mov_mem_imm32(
                    mem(Reg::eax, static_cast<std::int32_t>(4 + 4 * d)),
                    slot.array_dim_lens[d]);
            }
            // W30：结构元素数组的每个元素是独立 4B 指针槽，序言里逐个
            // 分配元素块并递归构造（与成员数组 D25 的构造语义一致）。
            if (const StructLayout* element = data_layout.find_struct(
                    slot.type_code & ~0x20000000u);
                element != nullptr) {
                if (auto status = emit_construct_indirect_array_elements(
                        ctx, element, nullptr, slot.array_element_count,
                        slot.array_data_offset);
                    !status.ok()) {
                    return status;
                }
            } else if (const ClassLayout* element_class =
                           data_layout.find_class(
                               slot.type_code & ~0x20000000u);
                       element_class != nullptr) {
                // W20c3：变量级类元素定长数组：序言为每个元素分配对象块
                // 并调用元素构造链（早于外层容器/方法体）。
                if (auto status = emit_construct_indirect_array_elements(
                        ctx, nullptr, element_class,
                        slot.array_element_count, slot.array_data_offset);
                    !status.ok()) {
                    return status;
                }
            } else if (is_com_object_type_code(slot.type_code)) {
                // 内建 `对象` 定长数组：每元素 4B 槽 → 独立 8B 清零块
                // （ECL tmp/objprobe/global/ecl.dis 的数组构造循环）。
                for (std::uint32_t i = 0; i < slot.array_element_count;
                     ++i) {
                    emit_object_init_eax(ctx);
                    ctx.emitter.mov_r32_mem(Reg::ecx,
                                            mem(Reg::ebp, slot.disp));
                    ctx.emitter.mov_mem_r32(
                        mem(Reg::ecx, static_cast<std::int32_t>(
                                          slot.array_data_offset + 4u * i)),
                        Reg::eax);
                }
            } else if ((slot.type_code & ~0x20000000u) == kDtVariant) {
                // T22p：变体型元素定长局部数组：每元素 4B 槽 → 独立 16B
                // VARIANT 块（MMalloc+清零+vt=VT_I4(3)）。ECL abi_array_elem
                // OBJ 构造期逐元素 `MMalloc(0x10)` 并写 `[ebx]=块`，与全局
                // 定长变体型数组（emit_global_fixed_array_initializer）同形。
                // 之前局部数组槽留 0，DLL 变体型实参 `a[i]` 会收到 NULL。
                for (std::uint32_t i = 0; i < slot.array_element_count;
                     ++i) {
                    emit_variant_init_eax(ctx);
                    ctx.emitter.mov_r32_mem(Reg::ecx,
                                            mem(Reg::ebp, slot.disp));
                    ctx.emitter.mov_mem_r32(
                        mem(Reg::ecx, static_cast<std::int32_t>(
                                          slot.array_data_offset + 4u * i)),
                        Reg::eax);
                }
            }
            continue;
        }
        if (!slot.is_class) continue;
        const ClassLayout* cls = data_layout.find_class(slot.class_type);
        if (cls == nullptr) {
            ctx.emitter.mov_mem_imm32(mem(Reg::ebp, slot.disp), 0);
            continue;
        }
        const std::uint32_t block_size = slot.class_block_size != 0
                                             ? slot.class_block_size
                                             : align4(cls->size);
        ctx.emitter.push_imm32(block_size);
        emit_heap_call(ctx, "_krnl_MMalloc");
        ctx.emitter.add_r32_imm32(Reg::esp, 4);
        ctx.emitter.mov_mem_r32(mem(Reg::ebp, slot.disp), Reg::eax);
        emit_clear_block(ctx, Reg::eax, block_size);
        ctx.emitter.push_r32(Reg::ebx);
        ctx.emitter.mov_r32_r32(Reg::ebx, Reg::eax);
        ctx.class_construct_path.push_back(cls->type_code);
        auto status = emit_class_object_construct_fields(ctx, *cls);
        ctx.class_construct_path.pop_back();
        ctx.emitter.pop_r32(Reg::ebx);
        if (!status.ok()) return status;
    }

    if (method.body != 0) {
        const ast::Stmt* body = ast::stmt_at(program, method.body);
        if (body == nullptr) {
            return common::Status::failure(
                "codegen: method body id out of range");
        }
        if (body->kind != ast::StmtKind::Block) {
            return common::Status::failure(
                std::string("codegen: method body is not Block (got ") +
                ast::stmt_kind_name(body->kind) + ")");
        }
        if (auto status = emit_block(ctx, *body, 0); !status.ok()) {
            return status;
        }
    }

    // 无显式返回：按返回类型给出 0 / 0.0。
    if (!ctx.terminated) {
        if (auto status = emit_default_return(ctx); !status.ok()) {
            return status;
        }
    }

    // 尾声。
    ctx.emitter.bind_label(ctx.epilogue);
    // 返回值保护：double 走 x87 临时 8B；Long/组件的返回值在 EDX:EAX，
    // 必须整对保存/恢复，否则下面的析构、文本/字节集释放、数组释放与
    // 全局清理调用会覆盖 EDX 丢高半。普通 4B 返回只保存 EAX，保持既有
    // 产物字节不变。
    const bool pair_return =
        method_return_type(ctx.method) == ValueType::Long ||
        method_return_type(ctx.method) == ValueType::Statement ||
        method_returns_support_component(ctx);
    // C9-5：通用型方法返回值是 {lo=EAX, hi=EDX, dt=ECX}，尾声的析构、
    // 释放与全局清理都会改写 ECX，必须整组三寄存器保存/恢复。
    const bool all_return =
        (ctx.method.ret_type & ~0x20000000u) == kDtAll;
    const auto save_return_value = [&]() {
        if (all_return) {
            ctx.emitter.push_r32(Reg::ecx);
            ctx.emitter.push_r32(Reg::edx);
            ctx.emitter.push_r32(Reg::eax);
        } else if (pair_return) {
            ctx.emitter.push_r32(Reg::edx);
            ctx.emitter.push_r32(Reg::eax);
        } else {
            ctx.emitter.push_r32(Reg::eax);
        }
    };
    const auto restore_return_value = [&]() {
        if (all_return) {
            ctx.emitter.pop_r32(Reg::eax);
            ctx.emitter.pop_r32(Reg::edx);
            ctx.emitter.pop_r32(Reg::ecx);
        } else if (pair_return) {
            ctx.emitter.pop_r32(Reg::eax);
            ctx.emitter.pop_r32(Reg::edx);
        } else {
            ctx.emitter.pop_r32(Reg::eax);
        }
    };
    // 批 3j：关闭本方法打开的文件搜索句柄（ECL OBJ：MOtherHelp(1,&handle)）。
    // 在局部析构之前执行（与 ECL 一致），并保存返回值寄存器/x87。
    if (ctx.find_file_used) {
        const bool double_return =
            method_return_type(ctx.method) == ValueType::Double;
        if (double_return) {
            ctx.emitter.sub_r32_imm32(Reg::esp, 8);
            ctx.emitter.fstp_mem64(mem(Reg::esp));
        } else {
            ctx.emitter.push_r32(Reg::eax);
            ctx.emitter.push_r32(Reg::edx);
        }
        // MAFindClose(void* handle)：按值传句柄（ECL `push [ebp-0x10]`）。
        ctx.emitter.mov_r32_mem(Reg::eax,
                                mem(Reg::ebp, ctx.find_file_disp));
        ctx.emitter.push_r32(Reg::eax);
        ctx.emitter.mov_r32_imm32(Reg::eax, 1);  // MOtherHelp 子命令 1
        emit_extern_call(ctx, "_krnl_MOtherHelp");
        ctx.emitter.add_r32_imm32(Reg::esp, 4);
        if (double_return) {
            ctx.emitter.fld_mem64(mem(Reg::esp));
            ctx.emitter.add_r32_imm32(Reg::esp, 8);
        } else {
            ctx.emitter.pop_r32(Reg::edx);
            ctx.emitter.pop_r32(Reg::eax);
        }
    }
    // C22-3b：类/结构/数组局部合并为一条“首次引用序”析构序列（ECL OBJ：
    // 序言分配/构造序 == 尾声析构序 == 方法体首次引用序；见
    // scan_local_first_use 的证据）。声明序只在两者一致时相同，因此不能
    // 按 “类/结构一批 → 数组一批” 分开发射。
    // 基类型变量按对象块运行期类编号派发完整“派生 → 基”析构链；
    // 类变量在 _销毁 之后释放文本/字节集/数组/类字段（ECL 的 destroy
    // 包装语义）；局部结构变量释放全部拥有型字段。
    // 参数（调用方所有）、静态局部（.data 跨调用保持）、全局/程序集成员
    // 一律不释放。
    // 首次引用序 first_use/local_rank 在序言前统一计算（C23-1）。
    std::vector<const VariableSlot*> ordered_cleanup;
    for (std::size_t i = ctx.layout.param_count;
         i < ctx.layout.variables.size(); ++i) {
        const VariableSlot& slot = ctx.layout.variables[i];
        if (slot.is_class) {
            if (data_layout.find_class(slot.class_type) == nullptr) continue;
        } else if (slot.is_struct) {
            if (data_layout.find_struct(slot.type_code) == nullptr) continue;
        } else if (!slot.is_array && !slot.is_library_box) {
            continue;
        }
        ordered_cleanup.push_back(&slot);
    }
    std::stable_sort(ordered_cleanup.begin(), ordered_cleanup.end(),
                     [&](const VariableSlot* a, const VariableSlot* b) {
                         return local_rank(a) < local_rank(b);
                     });
    if (!ordered_cleanup.empty()) {
        const bool double_return =
            method_return_type(ctx.method) == ValueType::Double;
        if (double_return) {
            ctx.emitter.sub_r32_imm32(Reg::esp, 8);
            ctx.emitter.fstp_mem64(mem(Reg::esp));
        } else {
            save_return_value();
        }
        // C22-3b：按首次引用序统一析构类/结构/数组局部（数组元素同样是
        // 局部对象，ECL 与类局部共用同一顺序，不能按类型分两批）。
        for (const VariableSlot* slot_ptr : ordered_cleanup) {
            const VariableSlot& slot = *slot_ptr;
            if (slot.is_library_box) {
                // 盒式对象局部：非空时析构命令（接收者=块）→ MFree → 清槽。
                const LabelId no_block = ctx.emitter.create_label();
                ctx.emitter.mov_r32_mem(Reg::eax,
                                        mem(Reg::ebp, slot.disp));
                ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
                ctx.emitter.jcc_label(Condition::e, no_block);
                ctx.emitter.push_r32(Reg::eax);  // 保存块指针
                if (slot.box_dtor != kNoLifecycleCommand) {
                    StructLayout lifecycle;
                    lifecycle.type_code = slot.box_type_code;
                    lifecycle.from_support_element = true;
                    lifecycle.lifecycle_dtor = slot.box_dtor;
                    if (auto status = emit_support_lifecycle_call(
                            ctx, lifecycle, Reg::eax, false);
                        !status.ok()) {
                        return status;
                    }
                }
                ctx.emitter.pop_r32(Reg::eax);
                ctx.emitter.push_r32(Reg::eax);
                emit_heap_call(ctx, "_krnl_MFree");
                ctx.emitter.add_r32_imm32(Reg::esp, 4);
                ctx.emitter.mov_mem_imm32(mem(Reg::ebp, slot.disp), 0);
                ctx.emitter.bind_label(no_block);
                continue;
            }
            if (slot.is_array) {
                ArrayRef array;
                array.slot = slot;
                const std::uint32_t element_code =
                    slot.type_code & ~0x20000000u;
                const StructLayout* element =
                    data_layout.find_struct(element_code);
                const ClassLayout* element_class =
                    data_layout.find_class(element_code);
                if (element != nullptr) {
                    array.element_is_struct = true;
                    array.element_struct = element;
                    array.element_type = ValueType::Struct;
                    array.element_type_code = element_code;
                    array.element_size = 4;
                } else if (element_class != nullptr) {
                    array.element_is_class = true;
                    array.element_class = element_class;
                    array.element_type = ValueType::Int;
                    array.element_type_code = element_code;
                    array.element_size = 4;
                } else {
                    array.element_type = slot.type;
                    array.element_type_code = slot.type_code;
                    array.element_size = scalar_type_size(element_code);
                }
                if (slot.is_dynamic ||
                    (element == nullptr && element_class == nullptr)) {
                    if (auto status =
                            emit_release_owned_with_elements(ctx, array);
                        !status.ok()) {
                        return status;
                    }
                } else if (element != nullptr || element_class != nullptr) {
                    emit_array_block(ctx, array, Reg::eax);
                    ctx.emitter.xor_r32_r32(Reg::edx, Reg::edx);
                    if (auto status =
                            emit_destroy_indirect_array_elements_from(
                                ctx, element, element_class, Reg::eax,
                                Reg::edx);
                        !status.ok()) {
                        return status;
                    }
                    // 定长数组块通常在栈帧内（owned=0，不释放）；若运行期
                    // 被重定义/加入成员替换成堆块，owned=1 时释放新块。
                    if (auto status = emit_release_owned(ctx, array);
                        !status.ok()) {
                        return status;
                    }
                }
                continue;
            }
            if (slot.is_class) {
                const ClassLayout* cls =
                    data_layout.find_class(slot.class_type);
                if (cls == nullptr) continue;
                if (auto status =
                        emit_class_runtime_destructor(ctx, *cls, slot);
                    !status.ok()) {
                    return status;
                }
                if (auto status =
                        emit_class_owned_fields_destroy(ctx, *cls, slot);
                    !status.ok()) {
                    return status;
                }
                // class-model 2a：析构后释放堆对象块并清槽（空槽跳过）。
                {
                    const LabelId no_block = ctx.emitter.create_label();
                    ctx.emitter.mov_r32_mem(Reg::eax,
                                            mem(Reg::ebp, slot.disp));
                    ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
                    ctx.emitter.jcc_label(Condition::e, no_block);
                    ctx.emitter.push_r32(Reg::eax);
                    emit_heap_call(ctx, "_krnl_MFree");
                    ctx.emitter.add_r32_imm32(Reg::esp, 4);
                    ctx.emitter.mov_mem_imm32(mem(Reg::ebp, slot.disp), 0);
                    ctx.emitter.bind_label(no_block);
                }
                continue;
            }
            if (!slot.is_struct) continue;
            const StructLayout* structure =
                data_layout.find_struct(slot.type_code);
            if (structure == nullptr) continue;
            if (struct_fields_have_owned_fields(ctx, structure->fields)) {
                if (auto status = emit_owned_fields_destroy(
                        ctx, *structure, slot.disp);
                    !status.ok()) {
                    return status;
                }
            }
            {
                ast::Ref lifecycle_ref;
                if (support_element_lifecycle(ctx, *structure, false,
                                              lifecycle_ref)) {
                    ctx.emitter.mov_r32_mem(Reg::eax,
                                            mem(Reg::ebp, slot.disp));
                    if (auto status = emit_support_lifecycle_call(
                            ctx, *structure, Reg::eax, false);
                        !status.ok()) {
                        return status;
                    }
                }
            }
            // 释放父块（空槽跳过，防止序言分配失败/异常路径）。
            const LabelId no_block = ctx.emitter.create_label();
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::ebp, slot.disp));
            ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
            ctx.emitter.jcc_label(Condition::e, no_block);
            ctx.emitter.push_r32(Reg::eax);
            emit_heap_call(ctx, "_krnl_MFree");
            ctx.emitter.add_r32_imm32(Reg::esp, 4);
            ctx.emitter.mov_mem_imm32(mem(Reg::ebp, slot.disp), 0);
            ctx.emitter.bind_label(no_block);
        }
        if (double_return) {
            ctx.emitter.fld_mem64(mem(Reg::esp));
            ctx.emitter.add_r32_imm32(Reg::esp, 8);
        } else {
            restore_return_value();
        }
    }

    // W35a：方法退出前释放文本局部变量（含循环内反复赋值的旧值链）。
    // 参数（调用方所有）、静态局部（跨调用保持、位于 .data）、全局/
    // 程序集成员不释放；返回值已保证是独立堆块/常量。
    // W20c4：字节集局部变量同一规则（左值只持有堆块或 NULL，可安全 MFree）。
    std::vector<const VariableSlot*> owned_locals;
    for (std::size_t i = ctx.layout.param_count;
         i < ctx.layout.variables.size(); ++i) {
        const VariableSlot& slot = ctx.layout.variables[i];
        if ((slot.type == ValueType::Text ||
             slot.type == ValueType::Binary ||
             slot.type == ValueType::Variant ||
             slot.type == ValueType::Object) &&
            !slot.is_array && !slot.is_struct && !slot.is_class &&
            !slot.is_reference) {
            owned_locals.push_back(&slot);
        }
    }
    if (!owned_locals.empty()) {
        const bool double_return =
            method_return_type(ctx.method) == ValueType::Double;
        if (double_return) {
            ctx.emitter.sub_r32_imm32(Reg::esp, 8);
            ctx.emitter.fstp_mem64(mem(Reg::esp));
        } else {
            save_return_value();
        }
        for (const VariableSlot* slot : owned_locals) {
            ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::ebp, slot->disp));
            if (slot->type == ValueType::Text) {
                // B100-R8 Q1：含 `强制交换变量` 的方法里文本槽可能已是
                // 整数/其它指针（ECL 编译成功且退出不崩）→ HeapValidate
                // 门控；普通方法保持原字节。
                if (ctx.force_xchg_var_used) {
                    emit_safe_text_free_eax(ctx);
                } else {
                    emit_text_free_eax(ctx);
                }
            } else if (slot->type == ValueType::Variant) {
                emit_variant_clear_free(ctx, Reg::eax);
                ctx.emitter.mov_mem_imm32(mem(Reg::ebp, slot->disp), 0);
            } else if (slot->type == ValueType::Object) {
                // 对象局部：ObjClear(块) + MFree(块)，并清槽。
                emit_object_clear_free(ctx, Reg::eax);
                ctx.emitter.mov_mem_imm32(mem(Reg::ebp, slot->disp), 0);
            } else {
                if (ctx.force_xchg_var_used) {
                    emit_safe_bin_free_eax(ctx);
                } else {
                    emit_bin_free_eax(ctx);
                }
            }
        }
        if (double_return) {
            ctx.emitter.fld_mem64(mem(Reg::esp));
            ctx.emitter.add_r32_imm32(Reg::esp, 8);
        } else {
            restore_return_value();
        }
    }

    // W30：局部数组清理已并入上方“首次引用序”统一序列（C22-3b）。
    // W20c3：启动方法退出前析构进程级类/结构元素数组并释放动态块
    //（ECL 在进程结束时执行同样的 `_销毁`）。返回值先保护在栈上。
    // W20c2：窗口工程由 program_object 判断消息循环是否已在启动方法返回前
    // 结束（模态载入窗口），只有确认结束时才置 global_cleanup，避免在消息
    // 循环期间提前析构全局元素造成悬空。
    if (ctx.options.init_global_arrays && ctx.options.global_cleanup) {
        const bool double_return =
            method_return_type(ctx.method) == ValueType::Double;
        if (double_return) {
            ctx.emitter.sub_r32_imm32(Reg::esp, 8);
            ctx.emitter.fstp_mem64(mem(Reg::esp));
        } else {
            save_return_value();
        }
        if (auto status = emit_global_cleanup_in_order(ctx); !status.ok()) {
            return status;
        }
        if (double_return) {
            ctx.emitter.fld_mem64(mem(Reg::esp));
            ctx.emitter.add_r32_imm32(Reg::esp, 8);
        } else {
            restore_return_value();
        }
    }
    ctx.emitter.mov_r32_r32(Reg::esp, Reg::ebp);
    ctx.emitter.pop_r32(Reg::ebp);
    if (ctx.options.call_abi == CallAbi::kLinkImage) {
        // LinkImage/EPK 用户方法必须与 ECL 一致：callee-clean `ret N`。
        // 空 N（无参数且非类方法）等价于 ECL 的普通 `ret`。
        const std::uint32_t cleanup = link_image_cleanup_bytes(
            ctx, ctx.method, ctx.current_class != nullptr);
        if (cleanup == 0) {
            ctx.emitter.ret();
        } else if (cleanup <= 0xFFFFu) {
            ctx.emitter.ret_imm16(static_cast<std::uint16_t>(cleanup));
        } else {
            return common::Status::failure(
                "codegen: 方法参数槽累计 " + std::to_string(cleanup) +
                " 字节，超出 ret imm16 上限");
        }
    } else if (ctx.raw_ret_callee_clean) {
        // 批 100：混合出口方法（分支/循环里的 raw ret + 普通尾声）。ECL
        // 普通子程序统一 callee-clean，普通尾声也弹实参帧；否则 raw 路径
        // 与普通路径的 ESP 不一致。N 取各 raw 出口一致的清理字节。
        if (ctx.raw_ret_cleanup == 0) {
            ctx.emitter.ret();
        } else if (ctx.raw_ret_cleanup <= 0xFFFFu) {
            ctx.emitter.ret_imm16(
                static_cast<std::uint16_t>(ctx.raw_ret_cleanup));
        } else {
            return common::Status::failure(
                "codegen: raw ret 清理字节 " +
                std::to_string(ctx.raw_ret_cleanup) +
                " 超出 ret imm16 上限（方法 \"" +
                std::string(ast::string_at(ctx.program, ctx.method.name)) +
                "\"）");
        }
    } else {
        ctx.emitter.ret();
    }

    // B98 方案 B：语句型库实参的惰性闭包体统一附在主 `ret` 之后（普通
    // 控制流不可达）。闭包体内可再出现语句型实参（嵌套闭包），循环处理
    // 到队列稳定；每个闭包体的 code 地址在其发射后回填。
    for (std::size_t i = 0; i < ctx.pending_statement_closures.size(); ++i) {
        if (auto status = emit_statement_closure_body(
                ctx, ctx.pending_statement_closures[i]);
            !status.ok()) {
            return status;
        }
    }

    // W18：文本连接 helper 附在方法码之后（普通返回不可达）。
    if (ctx.text_helper_needed) {
        emit_text_concat_helper(ctx);
    }
    if (ctx.text_cmp_needed) {
        emit_text_cmp_helper(ctx);
    }
    if (ctx.text_prefix_needed) {
        emit_text_prefix_helper(ctx);
    }
    // W20c4：字节集深拷贝 helper。
    if (ctx.bin_copy_needed) {
        emit_bin_copy_helper(ctx);
    }
    // 内联字节集 `+` / 比较 helper（label 必须在方法末尾绑定一次）。
    if (ctx.bin_concat_needed) {
        emit_bin_concat_helper(ctx);
    }
    if (ctx.bin_cmp_needed) {
        emit_bin_cmp_helper(ctx);
    }
    // W35a：文本深拷贝 helper（借用源赋值/返回值）。
    if (ctx.text_copy_needed) {
        emit_text_copy_helper(ctx);
    }
    // R15-1：DLL 文本数组元素安全释放 helper。
    if (ctx.safe_text_free_needed) {
        emit_safe_text_free_helper_body(ctx);
    }

    if (ctx.emitter.unbound_label_count() != 0) {
        return common::Status::failure("codegen: unbound label in method");
    }

    GeneratedMethod result;
    result.code = ctx.emitter.take();
    result.layout = std::move(ctx.layout);
    result.fixups = std::move(ctx.fixups);
    result.global_struct_init_calls =
        std::move(ctx.global_struct_init_calls);
    if (ctx.shared != nullptr) {
        result.fixup_symbols = ctx.shared->fixup_symbol_pool;
    }
    result.text_constants = std::move(ctx.text_constants);
    result.static_blocks = std::move(ctx.static_blocks);
    result.command_symbols = std::move(ctx.command_symbols);
    result.library_calls = ctx.library_calls;
    result.dynamic_calls = ctx.dynamic_calls;
    result.dynamic_text_calls = ctx.dynamic_text_calls;
    result.dll_calls = ctx.dll_calls;
    result.array_heap_allocs = ctx.array_heap_allocs;
    result.array_heap_frees = ctx.array_heap_frees;
    result.struct_copies = ctx.struct_copies;
    result.struct_transfers = ctx.struct_transfers;
    result.member_accesses = ctx.member_accesses;
    result.user_calls = ctx.user_calls;
    result.recursive_calls = ctx.recursive_calls;
    result.class_ctors = ctx.class_ctors;
    result.class_dtors = ctx.class_dtors;
    result.self_member_accesses = ctx.self_member_accesses;
    result.property_reads = ctx.property_reads;
    result.property_writes = ctx.property_writes;
    result.debug_statements = std::move(ctx.debug_statements);
    return result;
}

}  // namespace detail

// `&方法`（RefKind::SubPtr）的 ECL 外部调用约定。规则来源与内部实现：
//   * external_bytes 直接复用 detail::link_image_cleanup_bytes()（与 ECL
//     实测 `ret N` 逐项吻合：类方法 +4 hidden this；数组/结构/类 4B；
//     8B 类型 8B；普通通用型 0；可空再 +4；参考 4B）。
//   * internal_bytes 复刻 detail::build_layout() 的形参帧宽度（COFF/exe
//     路径）：数组 8B（槽地址 + 所有权标志地址）、窗口/控件对象 8B、
//     组件型参考 4B、类/结构 4B、普通标量按 value_type_size、可空 +4。
// 两者相等时，外部 stdcall 帧与 ecxx 内部 cdecl 帧逐 4B 同构，thunk 只需
// 原样搬运 external_bytes 字节；否则（数组/通用型）不做静默翻译。
SubPtrThunkInfo subptr_thunk_info(const ast::Program& program,
                                  const ProgramDataLayout& data_layout,
                                  const ast::Method& method) {
    MethodCodegenOptions options;  // 仅需 program/data_layout，默认选项足够。
    detail::Context ctx(program, method, data_layout, options, nullptr);
    ctx.current_class = data_layout.find_class(method.owner);
    const bool class_method = ctx.current_class != nullptr;
    SubPtrThunkInfo info;
    // C96-1：ECL 每方法 4B“上次返回”槽只给返回文本/字节集且被 `&` 取址
    // （或走 vtable 适配 thunk）的目标；整数/无返回无槽。
    const ValueType return_type =
        value_type_from_code(method.ret_type & ~0x20000000u);
    if (return_type == ValueType::Text) {
        info.return_kind = SubPtrReturnKind::kText;
    } else if (return_type == ValueType::Binary) {
        info.return_kind = SubPtrReturnKind::kBinary;
    }
    info.external_bytes =
        detail::link_image_cleanup_bytes(ctx, method, class_method);
    std::uint32_t internal = class_method ? 4u : 0u;
    bool unsupported = false;
    for (std::uint32_t i = 0; i < method.params.count; ++i) {
        const std::uint32_t index = method.params.begin + i;
        if (index >= program.vars.size()) {
            unsupported = true;
            break;
        }
        const ast::VarDecl& decl = program.vars[index];
        const bool is_array = decl.dims != 0 || (decl.flags & 8u) != 0;
        const bool optional = (decl.flags & 4u) != 0;
        if (is_array) {
            // 内部 8B（槽地址 + 调用方所有权标志地址）vs ECL 外部 4B：
            // 帧不同构，首版不做翻译。
            internal += 8u;
            unsupported = true;
            continue;
        }
        if (detail::is_window_unit_param_type(ctx, decl.type)) {
            // 组件型 `参考` 4B（调用方 8B 槽地址），对象 8B {lo,hi}。
            internal += (decl.flags & 2u) != 0 ? 4u : 8u;
            if (optional) internal += 4u;
            continue;
        }
        if (data_layout.find_class(decl.type) != nullptr ||
            data_layout.find_struct(decl.type) != nullptr) {
            internal += 4u;
            if (optional) internal += 4u;
            continue;
        }
        if ((decl.type & ~0x20000000u) == 0x80000000u) {
            // 通用型：ECL 外部清理字节为 0（调用方自清），ecxx 内部按
            // 批 68 的 12B MDATA 传递，两侧帧不同构（继续拒绝 thunk）。
            internal += (decl.flags & 2u) != 0 ? 4u : 12u;
            if (optional) internal += 4u;
            unsupported = true;
            continue;
        }
        // C39-2：标量文本形参在外部帧内是 4B 指针值（COM/DLL/调用子程序/
        // 模块代码的 `&方法` 调用约定），内部 cdecl 方法接收的是该 4B 槽的
        // 地址。记录偏移，供 thunk 逐项转存并改传槽地址。
        // 批 66：标量 `字节集` 形参同样是“外部 4B 块指针值 → 内部 4B 槽
        // 地址”（ECL 用户方法 ABI，batch64 §2.6），复用同一桥接。
        const ValueType param_value_type =
            value_type_from_code(decl.type);
        if (param_value_type == ValueType::Text ||
            param_value_type == ValueType::Binary) {
            info.text_param_offsets.push_back(internal);
            // C91-1：vtable/COM thunk 用该标记区分文本/字节集深拷贝口径；
            // `&方法` SubPtr thunk 不读该标记（字节集形参已被绑定层拒绝）。
            info.text_param_is_text.push_back(
                param_value_type == ValueType::Text ? 1u : 0u);
            // C98-1：`参考`/`可空` 的对外 ABI 仍是 R5 [待证]；只有按值
            // 标量形参允许 vtable/COM 槽做块基址深拷贝桥接。
            info.text_param_is_value.push_back(
                ((decl.flags & 2u) == 0 && !optional) ? 1u : 0u);
        }
        internal += (decl.flags & 2u) != 0
                        ? 4u
                        : value_type_size(param_value_type);
        if (optional) internal += 4u;
    }
    info.internal_bytes = internal;
    info.supported = !unsupported && internal == info.external_bytes;
    return info;
}

common::Result<std::string> krnln_static_command_symbol(
    const libmeta::LibraryInfo& info, std::uint32_t command_index) {
    return detail::krnln_static_command_symbol_impl(info, command_index);
}

std::uint32_t DllCallTable::intern(const ast::Program& program,
                                   const ast::DllDecl& dll) {
    const auto found = by_tag.find(dll.tag);
    if (found != by_tag.end()) return found->second;
    DllCallEntry entry;
    entry.tag = dll.tag;
    entry.dll_name = std::string(ast::string_at(program, dll.dll_name));
    entry.func_name = std::string(ast::string_at(program, dll.func_name));
    const std::uint32_t index = static_cast<std::uint32_t>(entries.size());
    entries.push_back(std::move(entry));
    by_tag.emplace(dll.tag, index);
    return index;
}

common::Result<GeneratedMethod> generate_method_ex(
    const ast::Program& program, const ast::Method& method,
    const ProgramDataLayout& data_layout,
    const MethodCodegenOptions& options,
    std::vector<std::string>* warnings) {
    auto generated = detail::generate_method_ex_impl(program, method, data_layout,
                                             options, warnings);
    if (generated.ok()) return generated;

    // W24a2 的窗口工程降级策略：单个方法（窗口事件或普通方法）的未实现
    // 构造不应拖垮整份窗口/事件表。此前只有 "codegen not implemented"
    // 前缀会触发降级；把其余 codegen 细节错误（窗口/控件 TAG 缺失、
    // 变量不在布局等）统一归入同一“未实现”类别，由 program_object 发射
    // 空实现 + warning。控制台/非窗口工程保持硬错误。
    const bool window_project =
        options.windows != nullptr && !options.windows->empty();
    if (!window_project) return generated.status();
    const std::string message = generated.status().message();
    if (message.rfind("codegen not implemented", 0) == 0) {
        return generated.status();
    }
    std::string detail = message;
    if (detail.rfind("codegen: ", 0) == 0) detail.erase(0, 9);
    return common::Status::failure(
        "codegen not implemented for window project method \"" +
        std::string(ast::string_at(program, method.name)) + "\": " + detail);
}

namespace {

// R15-12：全局容器片段（exe 合成启动 / EPK init 共用）。
//   cleanup=false, struct_only=false：按声明顺序构造全局/程序集容器
//     （启动序言语义）；
//   cleanup=true ：按声明顺序析构/释放（启动尾声语义）；
//   struct_only=true（D3-A）：只构造全局/程序集结构、类实例（窗口工程
//     每方法兜底的共享 helper，与 emit_global_struct_initializers 同构）。
// 片段没有方法栈帧、不设 current_class；保存/恢复 ebx/esi/edi 后 `ret`。
common::Result<GeneratedMethod> generate_global_fragment_impl(
    const ast::Program& program, const ast::Method& method,
    const ProgramDataLayout& data_layout,
    const MethodCodegenOptions& options,
    std::vector<std::string>* warnings, bool cleanup, bool struct_only) {
    detail::Context ctx(program, method, data_layout, options, warnings);
    ctx.symbol_scope = options.symbol_scope;
    // 与正式方法一致：生产编译只发射机器码，不构造反汇编文本。
    ctx.emitter.set_record_text(false);
    CodegenSharedCache fallback_shared;
    if (ctx.shared == nullptr) ctx.shared = &fallback_shared;
    CodegenWorkspace fallback_workspace;
    if (ctx.workspace == nullptr) ctx.workspace = &fallback_workspace;
    {
        CodegenWorkspace& workspace = *ctx.workspace;
        const std::size_t expr_slots = program.arena.exprs.size() + 1;
        if (workspace.expr_types.size() < expr_slots) {
            workspace.expr_types.resize(expr_slots, ValueType::Int);
            workspace.expr_stamp.resize(expr_slots, 0);
        }
        ++workspace.generation;
        if (workspace.generation == 0) {
            std::fill(workspace.expr_stamp.begin(),
                      workspace.expr_stamp.end(), 0);
            workspace.generation = 1;
        }
    }
    if (warnings != nullptr && !data_layout.warnings.empty() &&
        data_layout.warnings_sink != warnings) {
        data_layout.warnings_sink = warnings;
        for (const std::string& warning : data_layout.warnings) {
            warnings->push_back(warning);
        }
    }
    // 片段不是类方法（没有隐式 self），也没有方法栈帧。
    ctx.current_class = nullptr;
    // 无 prologue/epilogue，但作为被 `call` 的函数必须保持 callee-saved。
    ctx.emitter.push_r32(Reg::ebx);
    ctx.emitter.push_r32(Reg::esi);
    ctx.emitter.push_r32(Reg::edi);
    const auto emitted =
        cleanup
            ? detail::emit_global_cleanup_in_order(ctx)
            : (struct_only
                   ? detail::emit_global_struct_initializers(ctx)
                   : detail::emit_global_initializers_in_order(ctx));
    if (!emitted.ok()) return emitted;
    ctx.emitter.pop_r32(Reg::edi);
    ctx.emitter.pop_r32(Reg::esi);
    ctx.emitter.pop_r32(Reg::ebx);
    ctx.emitter.ret();
    if (ctx.emitter.unbound_label_count() != 0) {
        return common::Status::failure(
            cleanup ? "codegen: unbound label in global cleanup fragment"
                    : "codegen: unbound label in global init fragment");
    }
    GeneratedMethod result;
    result.code = ctx.emitter.take();
    result.fixups = std::move(ctx.fixups);
    if (ctx.shared != nullptr) {
        result.fixup_symbols = ctx.shared->fixup_symbol_pool;
    }
    result.text_constants = std::move(ctx.text_constants);
    result.static_blocks = std::move(ctx.static_blocks);
    result.command_symbols = std::move(ctx.command_symbols);
    result.library_calls = ctx.library_calls;
    result.dynamic_calls = ctx.dynamic_calls;
    result.dynamic_text_calls = ctx.dynamic_text_calls;
    result.dll_calls = ctx.dll_calls;
    result.array_heap_allocs = ctx.array_heap_allocs;
    result.array_heap_frees = ctx.array_heap_frees;
    result.struct_copies = ctx.struct_copies;
    result.struct_transfers = ctx.struct_transfers;
    result.member_accesses = ctx.member_accesses;
    result.user_calls = ctx.user_calls;
    result.recursive_calls = ctx.recursive_calls;
    result.class_ctors = ctx.class_ctors;
    result.class_dtors = ctx.class_dtors;
    result.self_member_accesses = ctx.self_member_accesses;
    result.property_reads = ctx.property_reads;
    result.property_writes = ctx.property_writes;
    return result;
}

}  // namespace

common::Result<GeneratedMethod> generate_global_init_fragment(
    const ast::Program& program, const ast::Method& method,
    const ProgramDataLayout& data_layout,
    const MethodCodegenOptions& options,
    std::vector<std::string>* warnings) {
    return generate_global_fragment_impl(program, method, data_layout, options,
                                         warnings, false, false);
}

common::Result<GeneratedMethod> generate_global_cleanup_fragment(
    const ast::Program& program, const ast::Method& method,
    const ProgramDataLayout& data_layout,
    const MethodCodegenOptions& options,
    std::vector<std::string>* warnings) {
    return generate_global_fragment_impl(program, method, data_layout, options,
                                         warnings, true, false);
}

common::Result<GeneratedMethod> generate_global_struct_init_fragment(
    const ast::Program& program, const ast::Method& method,
    const ProgramDataLayout& data_layout,
    const MethodCodegenOptions& options,
    std::vector<std::string>* warnings) {
    return generate_global_fragment_impl(program, method, data_layout, options,
                                         warnings, false, true);
}

common::Result<std::vector<std::uint8_t>> generate_method(
    const ast::Program& program, const ast::Method& method,
    const MethodLayout& layout) {
    return generate_method(program, method, layout, MethodCodegenOptions{},
                           nullptr);
}

common::Result<std::vector<std::uint8_t>> generate_method(
    const ast::Program& program, const ast::Method& method,
    const MethodLayout& layout, const MethodCodegenOptions& options,
    std::vector<std::string>* warnings) {
    (void)layout;  // W17 起帧布局由方法声明自动计算。
    const ProgramDataLayout empty_layout;
    auto generated =
        generate_method_ex(program, method, empty_layout, options, warnings);
    if (!generated.ok()) return generated.status();
    return std::move(generated.value().code);
}

}  // namespace ecxx::codegen
