#include "codegen/method_codegen_internal.h"

#include "libmeta/native_info.h"

#include "common/text_util.h"

namespace ecxx::codegen {
namespace detail {
namespace {
common::Status load_control_type_meta(
    std::string_view short_name, std::uint32_t type_index,
    std::shared_ptr<const ControlTypeMeta>& out, std::string& error);
bool window_unit_tag_space(std::uint8_t space) noexcept;
bool window_object_tag_space(std::uint8_t space) noexcept;
void debug_struct_field_miss(Context& ctx, const StructLayout& layout,
                             std::uint32_t wanted_tag);
void debug_member_base_miss(Context& ctx, ast::ExprId base_id,
                            std::uint32_t base_code,
                            const ast::Ref* member_ref);
common::Result<IndexChain> collect_index_chain(Context& ctx,
                                               const ast::Expr& expr);
void emit_path_root_storage(Context& ctx, const MemberPath& path,
                            Reg target);
void emit_path_steps(Context& ctx, const MemberPath& path, Reg target);
common::Result<MemberPath> resolve_member_path_expr(
    Context& ctx, const ast::Expr& expr, std::uint32_t depth);
[[maybe_unused]] common::Status emit_block_address(Context& ctx,
                                                   ast::ExprId id,
                                                   Reg target,
                                                   std::uint32_t depth);
#if defined(ECXX_CODEGEN_PROPERTY_METADATA)
namespace {

using libmeta::native::NativeDataTypeInfo;
using libmeta::native::NativeLibInfo;
using libmeta::native::NativePropertyInfo;

using GetNewInfFn = NativeLibInfo*(__stdcall*)();

// [address, address+bytes) 是否全部已提交可读；跨区域逐段 VirtualQuery。
bool readable_range(std::uint32_t address, std::uint64_t bytes) {
    if (address < 0x10000u) return false;
    if (bytes == 0) return true;
    if (bytes > 0x7FFFFFFFull) return false;
    std::uint64_t current = address;
    const std::uint64_t limit = static_cast<std::uint64_t>(address) + bytes;
    while (current < limit) {
        MEMORY_BASIC_INFORMATION info{};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(
                             static_cast<std::uintptr_t>(current)),
                         &info, sizeof info) == 0) {
            return false;
        }
        if (info.State != MEM_COMMIT ||
            (info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0) {
            return false;
        }
        const std::uint64_t region_end =
            static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(
                info.BaseAddress)) +
            static_cast<std::uint64_t>(info.RegionSize);
        if (region_end <= current) return false;
        current = region_end;
    }
    return true;
}

// 读取 GBK NUL 结尾串；无效指针/超长（>4096B）返回空串。
std::string read_gbk_cstring(std::uint32_t address) {
    if (address < 0x10000u) return {};
    std::string gbk;
    std::uint32_t offset = 0;
    while (offset < 4096u) {
        MEMORY_BASIC_INFORMATION info{};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(
                             static_cast<std::uintptr_t>(address + offset)),
                         &info, sizeof info) == 0) {
            return {};
        }
        if (info.State != MEM_COMMIT ||
            (info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0) {
            return {};
        }
        const std::uintptr_t base =
            reinterpret_cast<std::uintptr_t>(info.BaseAddress);
        const std::uintptr_t current =
            static_cast<std::uintptr_t>(address + offset);
        if (current < base || current >= base + info.RegionSize) return {};
        const std::size_t available =
            static_cast<std::size_t>(base + info.RegionSize - current);
        const auto* bytes =
            reinterpret_cast<const unsigned char*>(current);
        bool terminated = false;
        for (std::size_t i = 0; i < available && offset < 4096u; ++i) {
            if (bytes[i] == 0) {
                terminated = true;
                break;
            }
            gbk.push_back(static_cast<char>(bytes[i]));
            ++offset;
        }
        if (terminated) {
            auto utf8 = common::gbk_to_utf8(gbk);
            return utf8.ok() ? utf8.take() : std::string();
        }
    }
    return {};
}

}  // namespace

#endif  // ECXX_CODEGEN_PROPERTY_METADATA

std::unordered_map<std::string, std::shared_ptr<const ControlTypeMeta>>&
control_meta_cache() {
    static std::unordered_map<std::string,
                              std::shared_ptr<const ControlTypeMeta>>
        cache;
    return cache;
}

// 短名 + 库内类型下标 → 类型名/状态/属性表。失败时 error 非空。
common::Status load_control_type_meta(
    std::string_view short_name, std::uint32_t type_index,
    std::shared_ptr<const ControlTypeMeta>& out, std::string& error) {
    out.reset();
    if (short_name.empty()) {
        error = "控件类型缺少支持库短名";
        return common::Status::failure(error);
    }
    const std::string key =
        std::string(short_name) + '|' + std::to_string(type_index);
    auto& cache = control_meta_cache();
    if (const auto found = cache.find(key); found != cache.end()) {
        out = found->second;
        return {};
    }
#if defined(ECXX_CODEGEN_PROPERTY_METADATA)
    auto located = libmeta::locate_library(short_name);
    if (!located.ok()) {
        error = "找不到支持库 " + std::string(short_name) + "：" +
                located.status().to_string();
        return common::Status::failure(error);
    }
    auto wide = common::utf8_to_wide(located.value());
    if (!wide.ok()) {
        error = "支持库路径编码失败: " + located.value();
        return common::Status::failure(error);
    }
    HMODULE module = LoadLibraryExW(wide.value().c_str(), nullptr,
                                    LOAD_WITH_ALTERED_SEARCH_PATH);
    if (module == nullptr) {
        error = "无法加载支持库 " + std::string(short_name) + "（错误 " +
                std::to_string(GetLastError()) + "）";
        return common::Status::failure(error);
    }
    FARPROC proc = GetProcAddress(module, "GetNewInf");
    GetNewInfFn get_new_inf = nullptr;
    static_assert(sizeof(get_new_inf) == sizeof(proc), "function pointer size");
    std::memcpy(&get_new_inf, &proc, sizeof(get_new_inf));
    if (get_new_inf == nullptr) {
        error = "支持库 " + std::string(short_name) + " 没有 GetNewInf";
        return common::Status::failure(error);
    }
    NativeLibInfo* info = get_new_inf();
    if (info == nullptr ||
        !readable_range(static_cast<std::uint32_t>(
                            reinterpret_cast<std::uintptr_t>(info)),
                        sizeof(NativeLibInfo))) {
        error = "支持库 " + std::string(short_name) + " 的 LIB_INFO 无效";
        return common::Status::failure(error);
    }
    if (info->datatype_count <= 0 ||
        type_index >= static_cast<std::uint32_t>(info->datatype_count) ||
        !readable_range(
            info->datatypes,
            (static_cast<std::uint64_t>(type_index) + 1) *
                sizeof(NativeDataTypeInfo))) {
        error = "支持库 " + std::string(short_name) + " 缺少类型下标 " +
                std::to_string(type_index);
        return common::Status::failure(error);
    }
    const auto* types = reinterpret_cast<const NativeDataTypeInfo*>(
        static_cast<std::uintptr_t>(info->datatypes));
    const NativeDataTypeInfo& type = types[type_index];
    auto meta = std::make_shared<ControlTypeMeta>();
    meta->name = read_gbk_cstring(type.name);
    meta->eg_name = read_gbk_cstring(type.eg_name);
    meta->state = type.state;
    if (type.property_count < 0 || type.property_count > 4096) {
        error = "支持库 " + std::string(short_name) + " 类型 " +
                std::to_string(type_index) + " 的属性数量异常";
        return common::Status::failure(error);
    }
    if (type.property_count > 0 &&
        !readable_range(type.properties,
                        static_cast<std::uint64_t>(
                            static_cast<std::uint32_t>(type.property_count)) *
                            20u)) {
        error = "支持库 " + std::string(short_name) + " 类型 " +
                std::to_string(type_index) + " 的属性表越界";
        return common::Status::failure(error);
    }
    meta->properties.reserve(
        static_cast<std::size_t>(type.property_count));
    const auto* props = reinterpret_cast<const NativePropertyInfo*>(
        static_cast<std::uintptr_t>(type.properties));
    for (std::int32_t i = 0; i < type.property_count; ++i) {
        ControlPropertyMeta property;
        property.name = read_gbk_cstring(props[i].name);
        property.eg_name = read_gbk_cstring(props[i].eg_name);
        property.ud_type = static_cast<std::uint32_t>(
            static_cast<std::uint16_t>(props[i].type));
        property.state = props[i].state;
        meta->properties.push_back(std::move(property));
    }
    out = meta;
    cache.emplace(key, out);
    return {};
#else
    (void)type_index;
    error = "控件属性元数据需要 32 位构建（当前构建无法读取 32 位支持库）";
    return common::Status::failure(error);
#endif
}

// W37：发布期对**精确名称**为 `_临时子程序` 的方法不编译方法体
// （docs/reference/debug-commands.md §2.4/§4.2）。被调用时发射 7 字节
// 空桩；无人调用时由 LinkPlan 可达性裁剪删除。`_临时子程序2`/
// `临时子程序` 是普通方法，必须区分（精确比较，不做前缀/包含）。
bool window_unit_tag_space(std::uint8_t space) noexcept {
    return space == 0x16u || space == 0x26u;
}
bool window_object_tag_space(std::uint8_t space) noexcept {
    return space == 0x52u || space == 0x06u;
}

void debug_struct_field_miss(Context& ctx, const StructLayout& layout,
                             std::uint32_t wanted_tag) {
    if (std::getenv("ECXX_DEBUG_CODEGEN") == nullptr) return;
    std::fprintf(stderr,
                 "debug-member-miss: struct=%s tag=0x%08X want=0x%08X "
                 "fields=%zu\n",
                 std::string(ast::string_at(ctx.program, layout.name)).c_str(),
                 layout.type_code, wanted_tag, layout.fields.size());
    for (const StructField& field : layout.fields) {
        std::fprintf(stderr, "  field tag=0x%08X name=\"%s\" type=0x%08X\n",
                     field.tag,
                     std::string(ast::string_at(ctx.program, field.name))
                         .c_str(),
                     field.type_code);
    }
}

// 调试：成员基址不是结构/类时输出基址变量的布局信息。
void debug_member_base_miss(Context& ctx, ast::ExprId base_id,
                            std::uint32_t base_code,
                            const ast::Ref* member_ref) {
    if (std::getenv("ECXX_DEBUG_CODEGEN") == nullptr) return;
    const ast::Expr* base = ast::expr_at(ctx.program, base_id);
    std::fprintf(stderr,
                 "debug-member-base: base_code=0x%08X base_kind=%s member=0x%08X\n",
                 base_code,
                 base != nullptr ? ast::expr_kind_name(base->kind) : "?",
                 member_ref != nullptr ? member_ref->tag : 0u);
    if (base != nullptr && base->kind == ast::ExprKind::RefExpr) {
        const ast::Ref* ref = ast::ref_at(ctx.program, base->ref);
        if (ref != nullptr) {
            std::fprintf(stderr, "  base ref tag=0x%08X kind=%s name=\"%s\"\n",
                         ref->tag, ast::ref_kind_name(ref->kind),
                         std::string(ast::string_at(ctx.program, ref->name))
                             .c_str());
            if (const VariableSlot* slot = find_slot(ctx, ref->tag);
                slot != nullptr) {
                std::fprintf(stderr,
                             "  slot type=0x%08X array=%d class=%d "
                             "component=%d struct=%d\n",
                             slot->type_code, slot->is_array ? 1 : 0,
                             slot->is_class ? 1 : 0,
                             slot->is_component ? 1 : 0,
                             slot->is_struct ? 1 : 0);
            }
            if (const DataVariable* data = find_data(ctx, ref->tag);
                data != nullptr) {
                std::fprintf(stderr,
                             "  data type=0x%08X array=%d class=%d struct=%d "
                             "symbol=%s\n",
                             data->type_code, data->is_array ? 1 : 0,
                             data->is_class ? 1 : 0, data->is_struct ? 1 : 0,
                             data->symbol.c_str());
            }
            if (const StructField* field = find_self_field(ctx, ref->tag);
                field != nullptr) {
                std::fprintf(stderr, "  self field type=0x%08X\n",
                             field->type_code);
            }
        }
    }
}

common::Result<IndexChain> collect_index_chain(Context& ctx,
                                               const ast::Expr& expr) {
    IndexChain chain;
    const ast::Expr* current = &expr;
    ast::ExprId base_id = 0;
    // 防御环形 expr_a（正常 AST 不会出现）。
    const std::size_t limit = ctx.program.arena.exprs.size() + 1;
    while (current != nullptr && current->kind == ast::ExprKind::Index) {
        if (chain.terms.size() >= limit) {
            return common::Status::failure(
                "codegen: array index chain is cyclic");
        }
        IndexTerm term;
        switch (static_cast<ast::IndexKind>(current->u8a)) {
            case ast::IndexKind::Const:
                term.is_const = true;
                term.constant = current->u32a;
                break;
            case ast::IndexKind::Expr:
                if (current->expr_b == 0) {
                    return common::Status::failure(
                        "codegen: array index expression is missing");
                }
                term.expr = current->expr_b;
                break;
            case ast::IndexKind::Call:
                if (current->expr_b == 0) {
                    return common::Status::failure(
                        "codegen: array index expression is missing");
                }
                term.expr = current->expr_b;
                break;
        }
        chain.terms.push_back(term);
        base_id = current->expr_a;
        current = ast::expr_at(ctx.program, base_id);
        if (current == nullptr) {
            return common::Status::failure(
                "codegen: index base expression is missing");
        }
    }
    if (chain.terms.empty()) {
        return common::Status::failure(
            "codegen: array index expression is missing");
    }
    if (current->kind != ast::ExprKind::RefExpr &&
        current->kind != ast::ExprKind::Member) {
        return common::Status::failure(
            "codegen not implemented for array expression kind " +
            std::string(ast::expr_kind_name(current->kind)));
    }
    chain.base = base_id;
    std::reverse(chain.terms.begin(), chain.terms.end());
    return chain;
}

void emit_path_root_storage(Context& ctx, const MemberPath& path,
                            Reg target) {
    if (path.index_root != 0) {
        // D25：数组元素根（`arr[i].member`）。元素地址含运行期下标，
        // 由 emit_array_element_address 计算；结构/类元素的槽内是块指针，
        // index_root_deref 时再解引用得到块首。
        const ast::Expr* index_expr =
            ast::expr_at(ctx.program, path.index_root);
        if (index_expr == nullptr) {
            return;  // 调用方已在解析阶段校验；防御性返回。
        }
        const Reg scratch = target == Reg::edx ? Reg::ecx : Reg::edx;
        emit_array_element_address(ctx, *index_expr, scratch);
        if (target != scratch) {
            ctx.emitter.mov_r32_r32(target, scratch);
        }
        if (path.index_root_deref) {
            ctx.emitter.mov_r32_mem(target, mem(target));
        }
        return;
    }
    switch (path.root) {
        case PathRoot::GlobalSlot:
            emit_data_address(ctx, *path.data, 0, target);
            return;
        case PathRoot::StructParam:
        case PathRoot::ReferenceSlot:
            ctx.emitter.mov_r32_mem(target, mem(Reg::ebp, path.slot.disp));
            return;
        case PathRoot::LocalSlot:
        case PathRoot::ClassSlot:
            ctx.emitter.lea_r32_mem(target, mem(Reg::ebp, path.slot.disp));
            return;
        case PathRoot::SelfSlot:
            // class-model 2a：self 参数 `[ebp+disp]` 是“保存对象指针的 4B
            // 槽地址”（`&槽`），根存储地址就是它；随后的 root_block_deref
            // 再解引用得到对象块（与结构参数同形）。
            ctx.emitter.mov_r32_mem(target, mem(Reg::ebp, path.slot.disp));
            return;
    }
}

void emit_path_steps(Context& ctx, const MemberPath& path, Reg target) {
    for (const PathStep& step : path.steps) {
        if (step.offset != 0) {
            ctx.emitter.add_r32_imm32(target, step.offset);
        }
        if (step.deref) {
            ctx.emitter.mov_r32_mem(target, mem(target));
        }
    }
}

// 结构变量/类变量/隐式 self 成员/全局变量 → MemberPath。
// 只处理变量根与成员链；数组下标是运行期寻址，由 emit_storage_address
// 的 Index 分支走 emit_array_element_address（统一元素地址计算）。
common::Result<MemberPath> resolve_member_path_expr(
    Context& ctx, const ast::Expr& expr, std::uint32_t depth) {
    if (depth > kMaxDepth) {
        return common::Status::failure(
            "codegen: member chain nesting exceeds 512");
    }
    if (expr.kind == ast::ExprKind::RefExpr) {
        const ast::Ref* ref = ast::ref_at(ctx.program, expr.ref);
        if (ref == nullptr || ref->kind != ast::RefKind::Variable) {
            return common::Status::failure(
                "codegen: address base is not a variable");
        }
        MemberPath path;
        if (const VariableSlot* slot = find_slot(ctx, ref->tag);
            slot != nullptr) {
            path.slot = *slot;
            if (slot->is_class) {
                // W20c2（本批）：类参数槽内是“调用方对象指针槽地址”，
                // 与结构参数一样先取槽地址再解引用到对象块。
                path.root = slot->is_class_param ? PathRoot::StructParam
                                                 : PathRoot::ClassSlot;
                path.root_block_deref = true;  // 槽（地址）→ 对象块
            } else if (slot->is_struct_param) {
                path.root = PathRoot::StructParam;
                path.root_block_deref = true;  // 槽地址 → 结构块
            } else if (slot->is_reference) {
                path.root = PathRoot::ReferenceSlot;
            } else {
                // 阶段 3：顶层结构局部是 4B 指针槽；继续访问成员前先
                // 解引用根槽得到堆块首（取变量数据地址(变量) 仍返回槽）。
                path.root = PathRoot::LocalSlot;
                path.root_block_deref = slot->is_struct;
            }
            return path;
        }
        if (const DataVariable* data = find_data(ctx, ref->tag);
            data != nullptr) {
            path.root = PathRoot::GlobalSlot;
            path.data = data;
            // 阶段 3：全局/程序集成员结构槽内是堆块指针；
            // W20c2d：全局/成员类变量槽内同样是 4B 对象块指针。
            path.root_block_deref = data->is_struct || data->is_class;
            return path;
        }
        // 类方法内未限定成员名：self 对象块 + 字段偏移。
        if (const StructField* field = find_self_field(ctx, ref->tag);
            field != nullptr) {
            path.root = PathRoot::SelfSlot;
            path.slot.tag = 0;
            path.slot.type = ValueType::Int;
            path.slot.size = 4;
            path.slot.disp = ctx.self_disp;
            path.root_block_deref = true;  // self 槽 → 对象块
            path.steps.push_back(PathStep{field->offset, false});
            // W20c2d：类字段与嵌套结构一样是 4B 指针槽，继续访问成员时
            // 需在下一步前解引用到对象块。
            path.value_indirect = field->is_struct || field->is_class;
            return path;
        }
        return common::Status::failure(
            "codegen not implemented for address base variable (窗口/菜单/"
            "控件对象 TAG 未进入数据布局)");
    }
    if (expr.kind == ast::ExprKind::Member) {
        auto resolved = resolve_member_path(ctx, expr.expr_a, depth + 1);
        if (!resolved.ok()) {
            // W24：`编辑框.字体.字号` 这类“控件子对象属性”不是窗口/控件
            // 对象本身的取址；ECL 走字体对象接口，本实现明确归类。
            if (resolved.status().message().find("address base variable") !=
                std::string::npos) {
                return common::Status::failure(
                    "codegen not implemented for nested control sub-object "
                    "property (窗口/控件对象的子对象属性，如 编辑框.字体)");
            }
            return resolved.status();
        }
        MemberPath path = std::move(resolved.value());
        auto member = resolve_member_info(ctx, expr, depth + 1);
        if (!member.ok()) return member.status();
        const StructField& field = *member.value().field;
        // 上一段路径的值若是间接结构/类（4B 指针槽），继续链式访问
        // 前先在上一段末尾解引用得到内层块。
        if (path.value_indirect) {
            if (!path.steps.empty()) path.steps.back().deref = true;
            path.value_indirect = false;
        }
        path.steps.push_back(PathStep{field.offset, false});
        path.value_indirect = field.is_struct || field.is_class;
        return path;
    }
    if (expr.kind == ast::ExprKind::Index) {
        // D25：`arr[i].member` / `arr[i].成员数组` 的根是运行期数组元素。
        // 元素必须是结构/类（元素槽内是块指针）；标量元素不能取成员。
        auto array = array_ref_for_index(ctx, expr);
        if (!array.ok()) {
            return common::Status::failure(
                "codegen: array element is not a static member path (array "
                "resolve failed: " +
                array.status().to_string() + ")");
        }
        if (!array.value().element_is_struct &&
            !array.value().element_is_class) {
            return common::Status::failure(
                "codegen: array element is not a static member path (element "
                "is not a struct/class value)");
        }
        MemberPath path;
        // 反向从 arena 指针得到表达式 ID（所有调用方都传 arena 内节点）。
        path.index_root = static_cast<ast::ExprId>(
            &expr - ctx.program.arena.exprs.data()) + 1;
        path.index_root_deref = true;
        return path;
    }
    if (expr.kind == ast::ExprKind::CallExpr) {
        return common::Status::failure(
            "codegen: 不能在结构返回值上直接取地址（ECL 同样拒绝），"
            "请先赋给结构变量");
    }
    return common::Status::failure(
        std::string("codegen not implemented for address base ") +
        ast::expr_kind_name(expr.kind));
}

// 值存储地址 → target。支持：
//   局部/全局/程序集变量、参数、参考参数、类变量、隐式 self 成员、
//   结构成员链（阶段 1：中间嵌套节点按 4B 指针槽解引用；最终成员返回
//   其存储地址，结构成员即指针槽地址）、数组元素（含成员数组/数组参数/
//   字节集下标）。
[[maybe_unused]] common::Status emit_block_address(Context& ctx,
                                                   ast::ExprId id,
                                                   Reg target,
                                                   std::uint32_t depth) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr) {
        return common::Status::failure(
            "codegen: block address expression is missing");
    }
    if (expr->kind == ast::ExprKind::Index) {
        // 阶段 0 数组元素不是结构；结构元素（D25）阶段 2 在此加解引用。
        return emit_storage_address(ctx, id, target, depth);
    }
    if (expr->kind != ast::ExprKind::RefExpr &&
        expr->kind != ast::ExprKind::Member) {
        return common::Status::failure(
            "codegen: 结构块地址的实参必须是变量或成员");
    }
    auto path = resolve_member_path(ctx, id, depth);
    if (!path.ok()) return path.status();
    emit_path_root_storage(ctx, path.value(), target);
    if (path.value().root_block_deref) {
        ctx.emitter.mov_r32_mem(target, mem(target));
    }
    emit_path_steps(ctx, path.value(), target);
    if (path.value().value_indirect) {
        ctx.emitter.mov_r32_mem(target, mem(target));
    }
    return {};
}

// 数组变量（含成员数组）的元素区首地址 = 块 + 4 + 4*nDims。
// 运行期读块头：重定义/加入成员会改写维数，不能使用编译期 data_offset。
// 块为空 → 0（ECL 空数组取数据地址返回 0）。
}  // namespace

void emit_empty_array_constant(Context& ctx, Reg target) {
    if (ctx.empty_array_symbol.empty()) {
        StaticBlock block;
        // 符号前缀 __ecxx_bin 让程序对象组装阶段把它放进 econst（与字节集
        // 常量同区），从而被 MFree/MRealloc 的 const 守卫跳过。
        // R17-6：12B = [nDims=1][dim0=0][元素 0=0]。ECL 的空块只有 8B，
        // DLL 若在 count=0 时仍解引用元素 0 会越界读到相邻 econst；这里补
        // 一个确定性 0 槽（安全性改进，count=0 的合法路径无差异）。
        block.symbol = "__ecxx_bin_empty_array_m" + symbol_scope_id(ctx);
        block.bytes.assign(12, 0);
        block.bytes[0] = 1;  // nDims
        ctx.empty_array_symbol = block.symbol;
        ctx.static_blocks.push_back(std::move(block));
    }
    const std::size_t start = ctx.emitter.size();
    ctx.emitter.mov_r32_imm32(target, 0);
    ctx.fixups.push_back(ctx.fixup(
        static_cast<std::uint32_t>(start + 1), ctx.empty_array_symbol,
        kRelDir32));
}

const WindowVariableRef* find_window_ref(const Context& ctx,
                                         const ast::Ref& ref) {
    if (ctx.options.windows == nullptr) return nullptr;
    for (const WindowVariableRef& window : *ctx.options.windows) {
        if (ref.tag != 0 &&
            (ref.tag == window.tag || ref.tag == window.object_tag ||
             ref.tag == window.self_tag)) {
            return &window;
        }
    }
    const std::string_view name = ast::string_at(ctx.program, ref.name);
    if (name.empty()) return nullptr;
    for (const WindowVariableRef& window : *ctx.options.windows) {
        if (!window.name.empty() && window.name == name) return &window;
    }
    return nullptr;
}

// ---------- W24/P5：控件/窗口/菜单属性访问解析 ----------
//
// ECL 原生 `.e` 里 `控件.属性` 是 Member(RefExpr 控件)，Member.u32a =
// 接收者库类型码（如按钮 0x0001000B），Member.ref.tag = 类型属性表内
// **1 基**属性号（含固定 8 属性）；MRead/MWriteProperty 的 propIdx 是
// 0 基（tag-1）。窗口属性（`窗口1.标题`）的 Member.u32a 是窗口对象 TAG，
// 按窗口类型 0x00010001 处理。
bool ascii_iequal(std::string_view left, std::string_view right) {
    return common::ascii_iequal(left, right);
}

// 当前方法所属窗口对象 TAG（ECL MWriteProperty 第 1 参数）。
std::uint32_t window_object_tag_for_method(Context& ctx) {
    const ast::Window* match = nullptr;
    if (ctx.method.owner != 0) {
        for (const ast::Window& window : ctx.program.windows) {
            if (window.asm_tag == ctx.method.owner) {
                match = &window;
                break;
            }
        }
    }
    if (match == nullptr && ctx.program.windows.size() == 1) {
        match = &ctx.program.windows[0];
    }
    if (match != nullptr && ctx.options.windows != nullptr) {
        const std::string name = std::string(
            ast::string_at(ctx.program, match->name));
        for (const WindowVariableRef& ref : *ctx.options.windows) {
            if (!name.empty() && ref.name == name) {
                return ref.object_tag != 0 ? ref.object_tag : ref.tag;
            }
        }
        for (const WindowVariableRef& ref : *ctx.options.windows) {
            if (ref.self_tag != 0 && ref.self_tag == match->self_tag) {
                return ref.object_tag != 0 ? ref.object_tag : ref.tag;
            }
        }
    }
    if (match != nullptr && (match->self_tag >> 24) == 0x52u) {
        return match->self_tag;
    }
    if (ctx.options.windows != nullptr &&
        ctx.options.windows->size() == 1) {
        const WindowVariableRef& ref = ctx.options.windows->front();
        return ref.object_tag != 0 ? ref.object_tag : ref.tag;
    }
    return 0;
}

// 窗口对象 TAG → 窗口自身 TAG（0x06 空间，MWriteProperty 第 2 参数）。
std::uint32_t window_self_tag_for_object(Context& ctx,
                                         std::uint32_t object_tag) {
    if (ctx.options.windows != nullptr) {
        for (const WindowVariableRef& ref : *ctx.options.windows) {
            if ((ref.object_tag != 0 && ref.object_tag == object_tag) ||
                (ref.tag != 0 && ref.tag == object_tag)) {
                return ref.self_tag;
            }
        }
    }
    for (const ast::Window& window : ctx.program.windows) {
        if (window.self_tag == object_tag) return window.self_tag;
    }
    return 0;
}

// 控件/菜单单元 TAG → 所属窗口对象 TAG（B130）。
// 平铺程序集（方法 owner 不是窗口程序集）方法引用 `控件.属性` /
// `控件.命令()` 时，方法级反查 window_object_tag_for_method 返回 0；
// 此时按控件 TAG 在窗口变量表中全局匹配登记时的所属窗口（TAG 由 CLI
// 从窗口模型写入 owner_object_tag）。TAG 跨窗口重复（歧义）返回 0，
// 由调用方按“找不到所属窗口”保守报错。
std::uint32_t window_object_tag_for_unit_tag(Context& ctx,
                                             std::uint32_t unit_tag) {
    if (unit_tag == 0 || ctx.options.windows == nullptr) return 0;
    std::uint32_t owner = 0;
    for (const WindowVariableRef& ref : *ctx.options.windows) {
        if (ref.tag != unit_tag || ref.owner_object_tag == 0) continue;
        if (owner != 0 && owner != ref.owner_object_tag) return 0;
        owner = ref.owner_object_tag;
    }
    return owner;
}

std::uint32_t window_object_tag_for_self(Context& ctx,
                                         std::uint32_t self_tag) {
    if (ctx.options.windows != nullptr) {
        for (const WindowVariableRef& ref : *ctx.options.windows) {
            if (ref.self_tag != 0 && ref.self_tag == self_tag) {
                return ref.object_tag != 0 ? ref.object_tag : ref.tag;
            }
        }
    }
    for (const ast::Window& window : ctx.program.windows) {
        if (window.self_tag == self_tag &&
            (window.self_tag >> 24) == 0x52u) {
            return window.self_tag;
        }
    }
    return 0;
}

// 属性 UD 类型 → MDATA/DATA_TYPE 类型码（组件型属性访问用于类型推断）。
// UD→语言类型单一来源：libmeta::unit_property_kind（reader.h）。
std::uint32_t property_data_type_code(const ControlPropertyMeta& property) {
    switch (libmeta::unit_property_kind(property.ud_type)) {
        case libmeta::UnitPropertyKind::Number:
            return kDtDouble;
        case libmeta::UnitPropertyKind::Date:
            return kDtDate;
        case libmeta::UnitPropertyKind::Boolean:
            return kDtBool;
        case libmeta::UnitPropertyKind::Text:
            return kDtText;
        case libmeta::UnitPropertyKind::Binary:
            return kDtBin;
        case libmeta::UnitPropertyKind::Font:
            // krnln 字体（0x00010004）元素型块。
            return libmeta::kFontElementTypeCode;
        case libmeta::UnitPropertyKind::Integer:
        default:
            return kDtInt;
    }
}

common::Result<ValueType> property_value_type(
    const ControlPropertyMeta& property) {
    switch (libmeta::unit_property_kind(property.ud_type)) {
        case libmeta::UnitPropertyKind::Text:
            return ValueType::Text;
        case libmeta::UnitPropertyKind::Binary:
            // 1009/1010/1011/1012/1023/1024 都是字节集块指针。
            // 1012(UD_MUSIC)/1024(UD_CUSTOMIZE) 的 Owned 证据见
            // emit_control_property_read；1009/1010（以及本批改为字节集的
            // 1011/1023）未取得 ECL OBJ 所有权证据，保持 Borrowed。
            return ValueType::Binary;
        case libmeta::UnitPropertyKind::Boolean:
            return ValueType::Bool;
        case libmeta::UnitPropertyKind::Number:
        case libmeta::UnitPropertyKind::Date:
            // 日期内部是 8B OLE 双精度，发射/存储按 Double；静态类型身份
            // 由 expression_type_code 返回 kDtDate（P2）。
            return ValueType::Double;
        case libmeta::UnitPropertyKind::Font:
            // 值是 4B 块指针；嵌套成员（`.字体.字号`）按合成布局读写。
            return ValueType::Struct;
        case libmeta::UnitPropertyKind::Integer:
        default:
            // UD_INT/UD_COLOR/枚举以及未登记的第三方 UD 按 32 位整数处理。
            return ValueType::Int;
    }
}

// W24：窗口/控件/菜单对象引用。ECL 的 ECL OBJ 实测（是否已创建/载入）：
// 对象实参的 MDATA = {lo=窗口对象 TAG, hi=窗口自身/控件/菜单 TAG,
// dt=0x00010001（窗口类型码）或控件库类型码}。
common::Result<ObjectRefInfo> resolve_object_ref_expr(
    Context& ctx, const ast::Expr& expr, std::uint32_t type_hint) {
    ObjectRefInfo out;
    if (expr.kind == ast::ExprKind::RefExpr) {
        const ast::Ref* ref = ast::ref_at(ctx.program, expr.ref);
        if (ref == nullptr) {
            return common::Status::failure(
                "codegen: object reference is missing");
        }
        if (ref->kind == ast::RefKind::Window) {
            const WindowVariableRef* window = find_window_ref(ctx, *ref);
            if (window == nullptr) {
                return common::Status::failure(
                    "codegen: window reference is not in the window table");
            }
            out.window_tag = window->object_tag != 0 ? window->object_tag
                                                      : window->tag;
            out.unit_tag = window->self_tag;
            out.type_code = 0x00010001u;
            out.is_window = true;
            return out;
        }
        if (ref->kind != ast::RefKind::Variable) {
            return common::Status::failure(
                "codegen: object reference is not a variable");
        }
        const std::uint8_t space =
            static_cast<std::uint8_t>(ref->tag >> 24);
        if (window_object_tag_space(space) ||
            window_unit_tag_space(space)) {
            if (window_object_tag_space(space)) {
                out.window_tag = ref->tag;
                out.unit_tag = window_self_tag_for_object(ctx, ref->tag);
                out.type_code = 0x00010001u;
                out.is_window = true;
                if (out.unit_tag == 0) {
                    if (const WindowVariableRef* window =
                            find_window_ref(ctx, *ref);
                        window != nullptr) {
                        out.unit_tag = window->self_tag;
                        out.window_tag = window->object_tag != 0
                                             ? window->object_tag
                                             : window->tag;
                    }
                }
                return out;
            }
            out.unit_tag = ref->tag;
            // B130：优先用控件 TAG 的静态所属窗口（含平铺程序集方法，以及
            // bind 把 `窗口B.控件` 扁平化为裸控件引用的情形），找不到时
            // 才回退到方法级（窗口程序集）反查。
            out.window_tag =
                window_object_tag_for_unit_tag(ctx, ref->tag);
            if (out.window_tag == 0) {
                out.window_tag = window_object_tag_for_method(ctx);
            }
            out.type_code = type_hint;
            if (!plausible_library_type_code(out.type_code)) {
                out.type_code = 0;
            }
            if (out.type_code == 0) {
                if (const VariableSlot* slot = find_slot(ctx, ref->tag);
                    slot != nullptr &&
                    plausible_library_type_code(slot->type_code)) {
                    out.type_code = slot->type_code;
                } else if (const DataVariable* data =
                               find_data(ctx, ref->tag);
                           data != nullptr &&
                           plausible_library_type_code(data->type_code)) {
                    out.type_code = data->type_code;
                }
            }
            if (out.type_code == 0) {
                ensure_receiver_type_cache(ctx);
                if (const auto found =
                        ctx.receiver_type_by_tag.find(ref->tag);
                    found != ctx.receiver_type_by_tag.end() &&
                    plausible_library_type_code(found->second)) {
                    out.type_code = found->second;
                }
            }
            // 裸控件名（RefExpr 直接绑到控件/菜单 TAG）没有 Member 接收者
            // 反查类型码；窗口变量表随控件登记了 model::Control/Menu 的
            // 支持库类型码。ECL 实测 `复制窗口组件 (按钮1, dst)` 源 MDATA
            // dt = 按钮 0x0001000B（docs/reference/backlog-ecl-repro4.md §4.2）。
            if (out.type_code == 0) {
                if (const WindowVariableRef* window =
                        find_window_ref(ctx, *ref);
                    window != nullptr &&
                    plausible_library_type_code(window->type_code)) {
                    out.type_code = window->type_code;
                }
            }
            // 菜单/控件类型码在个别外部模块里可能缺失；dt 保持 0，由
            // 调用点（属性访问/命令接收者）再报明确诊断。
            return out;
        }
        return common::Status::failure(
            "codegen: reference 0x" + std::to_string(ref->tag) +
            " is not a window/control/menu object");
    }
    if (expr.kind == ast::ExprKind::Member) {
        const ast::Ref* member = ast::ref_at(ctx.program, expr.ref);
        const ast::Expr* base = ast::expr_at(ctx.program, expr.expr_a);
        if (member == nullptr || base == nullptr) {
            return common::Status::failure(
                "codegen: object member reference is missing");
        }
        auto base_object = resolve_object_ref_expr(ctx, *base, 0);
        if (!base_object.ok()) return base_object.status();
        if (window_unit_tag_space(
                static_cast<std::uint8_t>(member->tag >> 24))) {
            // `窗口.控件`：ECL 的 Member.tag 是控件/菜单 TAG，Member.u32a
            // 是所属窗口对象 TAG，控件类型码由外层属性/同方法缓存提供。
            out = base_object.value();
            out.unit_tag = member->tag;
            out.is_window = false;
            out.type_code = type_hint;
            if (!plausible_library_type_code(out.type_code) ||
                (out.type_code >> 24) == 0x52u) {
                out.type_code = 0;
            }
            if (out.type_code == 0) {
                ensure_receiver_type_cache(ctx);
                if (const auto found =
                        ctx.receiver_type_by_tag.find(member->tag);
                    found != ctx.receiver_type_by_tag.end() &&
                    plausible_library_type_code(found->second)) {
                    out.type_code = found->second;
                }
            }
            return out;
        }
        if (window_object_tag_space(
                static_cast<std::uint8_t>(member->tag >> 24))) {
            // `窗口.窗口自身`（罕见）：按窗口对象处理。
            out = base_object.value();
            out.window_tag = member->tag;
            out.unit_tag = window_self_tag_for_object(ctx, member->tag);
            out.type_code = 0x00010001u;
            out.is_window = true;
            return out;
        }
        return common::Status::failure(
            "codegen: member 0x" + std::to_string(member->tag) +
            " is not a window/control/menu object");
    }
    return common::Status::failure(
        "codegen: expression is not a window/control/menu object");
}

// 静态窗口/控件对象引用的控件库类型码（`窗口.控件` / 裸控件 RefExpr）。
// `resolve_object_ref_expr` 只在同方法已有属性访问缓存时带类型码；控件
// 对象引用（`窗口.控件`）通常没有该缓存，必须回退到窗口变量表。CLI 已把
// 窗口 controls/menus 以控件 TAG + type_code 写入 WindowVariableRef。
common::Result<std::uint32_t> object_ref_type_code(Context& ctx,
                                                   const ast::Expr& expr) {
    auto object = resolve_object_ref_expr(ctx, expr, 0);
    if (!object.ok()) return object.status();
    std::uint32_t code = object.value().type_code;
    if (!plausible_library_type_code(code) || (code >> 24) == 0x52u) {
        code = 0;
    }
    if (code == 0 && expr.ref != 0) {
        const ast::Ref* ref = ast::ref_at(ctx.program, expr.ref);
        if (ref != nullptr) {
            ensure_receiver_type_cache(ctx);
            if (const auto found = ctx.receiver_type_by_tag.find(ref->tag);
                found != ctx.receiver_type_by_tag.end() &&
                plausible_library_type_code(found->second) &&
                (found->second >> 24) != 0x52u) {
                code = found->second;
            }
            if (code == 0) {
                if (const WindowVariableRef* window =
                        find_window_ref(ctx, *ref);
                    window != nullptr &&
                    plausible_library_type_code(window->type_code)) {
                    code = window->type_code;
                }
            }
        }
    }
    if (code == 0) {
        return common::Status::failure(
            "codegen: 无法确定窗口控件对象的类型（缺少控件类型码，TAG " +
            tag_hex(expr.ref != 0 && ast::ref_at(ctx.program, expr.ref) != nullptr
                        ? ast::ref_at(ctx.program, expr.ref)->tag
                        : 0) +
            "）");
    }
    return code;
}

// P2 防御：成员 TAG 是否属于 0x19 窗口程序集（`窗口.程序集变量`）。
// bind 阶段 1.6 已把它归一化为直接变量引用；这里只防异常入口再次落入
// 窗口属性表并报“没有属性”。变量 TAG 空间固定 0x15（本工程/探针实测），
// 先按空间过滤避免逐成员扫描。
bool window_assembly_member_tag(const Context& ctx, std::uint32_t tag) {
    if (tag == 0 || (tag >> 24) != 0x15u) return false;
    if (const DataVariable* data = find_data(ctx, tag);
        data != nullptr && (data->assembly_tag >> 24) == 0x19u) {
        return true;
    }
    for (const ast::Assembly& assembly : ctx.program.assemblies) {
        if ((assembly.tag >> 24) != 0x19u) continue;
        if (assembly.members.begin > ctx.program.vars.size() ||
            assembly.members.count >
                ctx.program.vars.size() - assembly.members.begin) {
            continue;
        }
        for (std::uint32_t i = 0; i < assembly.members.count; ++i) {
            if (ctx.program.vars[assembly.members.begin + i].tag == tag) {
                return true;
            }
        }
    }
    return false;
}

// 窗口/控件/菜单对象形参：支持库类型 state 含 LDT_WIN_UNIT（bit6）。
// krnln 的“菜单”（类型下标 2）state 无 bit6，但 ECL 实测仍按 8B 对象
// 参数传递，单独识别。
bool is_window_unit_param_type(Context& ctx, std::uint32_t type_code) {
    if (!plausible_library_type_code(type_code)) return false;
    const std::uint32_t high = (type_code >> 16) & 0xFFFFu;
    const std::uint32_t low = type_code & 0xFFFFu;
    if (low == 0) return false;
    std::string short_name;
    if (high >= kModuleLibTypeBase && high < 0x8000u) {
        // 模块导入内部库表（0x4000 + 下标）：组件型库对象形参同样按 8B
        // {obj,unit} 传递（HtmlView 等模块私有库）。
        const std::size_t at = high - kModuleLibTypeBase;
        if (at >= ctx.program.module_libraries.size()) return false;
        short_name = std::string(ast::string_at(
            ctx.program, ctx.program.module_libraries[at]));
    } else {
        if (high == 0 || high > 0x100u) return false;
        const std::uint32_t lib_index = high <= 1u ? 0u : high - 1u;
        if (lib_index >= ctx.program.libraries.size()) return false;
        short_name = std::string(ast::string_at(
            ctx.program, ctx.program.libraries[lib_index]));
        if (short_name.empty()) short_name = "krnln";
    }
    if (short_name.empty()) return false;
    const std::uint32_t type_index = low - 1u;
    std::shared_ptr<const ControlTypeMeta> meta;
    std::string error;
    if (load_control_type_meta(short_name, type_index, meta, error).ok() &&
        meta != nullptr && (meta->state & 0x40u) != 0) {
        return true;
    }
    return high == 1u && type_index == 2u;  // krnln 菜单
}

// 解析 `控件.属性` / `窗口.属性` / `菜单.属性`。is_property=false 表示
// 普通结构/类成员（调用方保持原路径）。
common::Status resolve_control_property(Context& ctx,
                                        const ast::Expr& expr,
                                        ControlPropertyAccess& out,
                                        bool& is_property) {
    is_property = false;
    if (expr.kind != ast::ExprKind::Member) return {};
    const ast::Ref* member = ast::ref_at(ctx.program, expr.ref);
    if (member == nullptr) return {};
    const ast::Expr* base = ast::expr_at(ctx.program, expr.expr_a);
    if (base == nullptr) return {};
    std::uint32_t base_tag = 0;
    std::string base_name;
    ObjectRefInfo object;
    bool object_base = false;
    if (base->kind == ast::ExprKind::RefExpr) {
        const ast::Ref* base_ref = ast::ref_at(ctx.program, base->ref);
        if (base_ref == nullptr) return {};
        if (base_ref->kind != ast::RefKind::Variable &&
            base_ref->kind != ast::RefKind::Window) {
            return {};
        }
        base_tag = base_ref->tag;
        base_name =
            std::string(ast::string_at(ctx.program, base_ref->name));
        auto resolved = resolve_object_ref_expr(ctx, *base, expr.u32a);
        if (resolved.ok()) {
            object = resolved.value();
            object_base = true;
        }
    } else if (base->kind == ast::ExprKind::Member ||
               base->kind == ast::ExprKind::Index) {
        if (base->kind == ast::ExprKind::Member) {
            // W24：`窗口.控件.属性` 的接收者是一个 Member 对象引用。
            auto resolved = resolve_object_ref_expr(ctx, *base, expr.u32a);
            if (resolved.ok()) {
                object = resolved.value();
                object_base = true;
                base_tag = object.unit_tag;
                base_name = "控件";
            }
        }
        if (!object_base) {
            // 组件型支持库字段/成员数组元素（记录集成员等）：基址不是
            // 编译期 TAG，而是结构/类块内的 8B {obj,unit} 槽；类型码由
            // 表达式推断（文本工程 expr.u32a 为 0）。
            base_name = "组件成员";
        }
    } else {
        return {};
    }
    const std::uint8_t space = object_base
        ? static_cast<std::uint8_t>(object.unit_tag >> 24)
        : static_cast<std::uint8_t>(base_tag >> 24);
    const bool unit_space =
        object_base ? !object.is_window : window_unit_tag_space(space);
    const bool object_space =
        object_base ? object.is_window : window_object_tag_space(space);
    if (!unit_space && !object_space) {
        // 文本工程的控件变量若声明了库类型，也可按类型码识别；此时只接受
        // LDT_WIN_UNIT（0x40）类型，避免误伤普通库类型/结构成员。
    }

    // P2：`窗口.控件` 的成员 TAG 是 0x16/0x26 空间的控件/菜单对象 TAG，
    // 不是窗口类型 32 项属性表里的属性。直接判定“不是属性”，交给表达式/
    // 比较/组件赋值路径按 8B {obj,unit} 对象引用处理，不再报“没有属性”。
    const bool window_receiver =
        object_base ? object.is_window
                    : window_object_tag_space(
                          static_cast<std::uint8_t>(base_tag >> 24));
    if (window_receiver && window_unit_tag(member->tag)) {
        return {};
    }
    // P2 防御：窗口程序集变量（P1 已归一化为直接变量引用）同样不是属性。
    if (window_assembly_member_tag(ctx, member->tag)) {
        return {};
    }

    std::uint32_t type_code = expr.u32a;
    if (object_base) {
        type_code = object.type_code;
        if (type_code == 0 && object.is_window) type_code = 0x00010001u;
    } else {
        if (object_space) {
            // 窗口属性的接收者类型码是窗口对象 TAG；统一按窗口类型处理。
            if (type_code == 0 || (type_code >> 24) == space ||
                type_code == 0x00010001u) {
                type_code = 0x00010001u;
            }
        }
        // 变量槽上的声明类型码是权威：模块方法体的 `expr.u32a` 可能是
        // 模块类型 TAG 的截断残值（真实样本 结构 tag 0x41010017 →
        // expr.u32a=0x17），按 0x17 查 krnln 类型表会把普通结构成员误判为
        // 窗口单元属性。非零槽类型优先覆盖。
        std::uint32_t slot_type_code = 0;
        if (base->kind == ast::ExprKind::RefExpr) {
            if (const VariableSlot* slot = find_slot(ctx, base_tag);
                slot != nullptr) {
                slot_type_code = slot->type_code;
            } else if (const DataVariable* data = find_data(ctx, base_tag);
                       data != nullptr) {
                slot_type_code = data->type_code;
            }
        }
        if (slot_type_code != 0) {
            type_code = slot_type_code;
        } else if (type_code == 0) {
            if (const VariableSlot* slot = find_slot(ctx, base_tag);
                slot != nullptr) {
                type_code = slot->type_code;
            } else if (const DataVariable* data = find_data(ctx, base_tag);
                       data != nullptr) {
                type_code = data->type_code;
            }
        }
        // 模块 .ec 方法体可能把接收者类型码写成截断的类型索引
        // （高 16 位为 0，如 0x27 / 0x17）。此时用基表达式推断的真实
        // 类型码覆盖，避免按 krnln 下拉类型表误判为窗口单元。
        const bool truncated_receiver =
            type_code != 0 && (type_code >> 16) == 0;
        if ((type_code == 0 || truncated_receiver) && !object_base) {
            // 组件型字段/成员数组元素：从成员/数组表达式推断库类型码。
            auto base_code =
                expression_type_code(ctx, expr.expr_a, 0);
            if (base_code.ok() && base_code.value() != 0) {
                type_code = base_code.value();
            }
        }
    }
    if (type_code == 0) {
        if (unit_space) {
            return common::Status::failure(
                "codegen: 无法确定控件 \"" + base_name +
                "\" 的类型（缺少接收者类型码）");
        }
        return {};
    }

    const std::uint32_t high = (type_code >> 16) & 0xFFFFu;
    const std::uint32_t low = type_code & 0xFFFFu;
    const bool module_library =
        high >= kModuleLibTypeBase && high < 0x8000u;
    if (low == 0 || (!module_library && high > 0x100u)) return {};
    std::string short_name;
    if (module_library) {
        // 模块导入内部库表（0x4000 + 下标）：组件型对象（如 HtmlView
        // 超文本浏览框）的属性访问与消费者库同协议。
        const std::size_t at = high - kModuleLibTypeBase;
        if (at >= ctx.program.module_libraries.size()) {
            if (unit_space || object_space) {
                return common::Status::failure(
                    "codegen: 控件/窗口类型码 0x" +
                    std::to_string(type_code) + " 的支持库下标越界");
            }
            return {};
        }
        short_name = std::string(ast::string_at(
            ctx.program, ctx.program.module_libraries[at]));
    } else {
        const std::uint32_t lib_index = high <= 1u ? 0u : high - 1u;
        if (lib_index >= ctx.program.libraries.size()) {
            if (unit_space || object_space) {
                return common::Status::failure(
                    "codegen: 控件/窗口类型码 0x" +
                    std::to_string(type_code) + " 的支持库下标越界");
            }
            return {};
        }
        short_name = std::string(ast::string_at(
            ctx.program, ctx.program.libraries[lib_index]));
    }
    if (short_name.empty()) {
        if (module_library) return {};
        short_name = "krnln";
    }
    const std::uint32_t type_index = low - 1u;
    std::shared_ptr<const ControlTypeMeta> meta;
    std::string meta_error;
    auto loaded = load_control_type_meta(short_name, type_index, meta,
                                         meta_error);
    if (!loaded.ok()) {
        if (unit_space || object_space) {
            return common::Status::failure(
                "codegen: 控件 \"" + base_name +
                "\" 的属性元数据不可用：" + meta_error);
        }
        return {};
    }
    if (meta == nullptr) {
        if (unit_space || object_space) {
            return common::Status::failure(
                "codegen: 无法读取控件 \"" + base_name +
                "\" 的类型属性表");
        }
        return {};
    }
    if (meta->properties.empty()) {
        if (unit_space || object_space) {
            return common::Status::failure(
                "codegen: 类型 \"" + meta->name + "\" 没有属性表，无法访问 "
                "\"" +
                std::string(ast::string_at(ctx.program, member->name)) +
                "\"");
        }
        return {};
    }
    // krnln「菜单」（0x00010003，类型下标 2）：state 没有 LDT_WIN_UNIT
    // bit6，但 ECL 仍按 8B {obj,unit} 对象处理属性读写（菜单字段/变量）。
    const bool krnln_menu = high == 1u && type_index == 2u;
    // 普通库类型只有 LDT_WIN_UNIT（bit6）才按窗口单元属性处理。
    if (!unit_space && !object_space && (meta->state & 0x40u) == 0 &&
        !krnln_menu) {
        return {};
    }

    // 组件型支持库对象变量（记录集/数据库连接等）：obj/unit 是变量 8B
    // 槽的运行期两半，不是编译期 TAG。此分支必须早于窗口/控件定位。
    const VariableSlot* component_slot = nullptr;
    const DataVariable* component_data = nullptr;
    ast::ExprId component_addr_expr = 0;
    if (!object_base && !unit_space && !object_space) {
        if (base->kind == ast::ExprKind::RefExpr) {
            if (const VariableSlot* slot = find_slot(ctx, base_tag);
                slot != nullptr && slot->is_component) {
                if (slot->is_reference) {
                    // comp_ref：组件型参考形参槽内是调用方 8B 槽地址，
                    // 由 emit_storage_address 解引用一次再取 {obj,unit}。
                    component_addr_expr = expr.expr_a;
                } else {
                    component_slot = slot;
                }
            } else if (const DataVariable* data = find_data(ctx, base_tag);
                       data != nullptr && data->is_component) {
                component_data = data;
            } else if (const StructField* field =
                           find_self_field(ctx, base_tag);
                       field != nullptr && field->is_component) {
                // 类方法内未限定组件成员：self 块 + 字段偏移。
                component_addr_expr = expr.expr_a;
            }
        } else if ((base->kind == ast::ExprKind::Member ||
                    base->kind == ast::ExprKind::Index) &&
                   (support_object_kind(ctx, type_code) ==
                        SupportObjectKind::Component ||
                    krnln_menu)) {
            // 结构/类字段、组件元素成员数组元素：8B 槽地址在发射期由
            // 成员路径/数组寻址求出。菜单字段同样是 8B {obj,unit}。
            component_addr_expr = expr.expr_a;
        }
    }

    out = ControlPropertyAccess{};
    out.type_code = type_code;
    out.type_index = type_index;
    out.type_name = meta->name;
    out.control_name = base_name;
    if (component_slot != nullptr || component_data != nullptr ||
        component_addr_expr != 0) {
        out.is_component = true;
        out.component_is_local = component_slot != nullptr;
        if (component_slot != nullptr) {
            out.component_disp = component_slot->disp;
        } else if (component_data != nullptr) {
            out.component_data = component_data;
        } else {
            out.component_addr_expr = component_addr_expr;
        }
    } else if (object_base) {
        out.window_tag = object.window_tag;
        out.unit_tag = object.unit_tag;
        if (out.window_tag == 0) {
            return common::Status::failure(
                "codegen: 控件 \"" + out.control_name +
                "\" 的属性访问找不到所属窗口（方法不在窗口程序集或缺少窗口表）");
        }
        if (out.unit_tag == 0) {
            return common::Status::failure(
                "codegen: 窗口 \"" + out.control_name +
                "\" 的属性访问缺少自身 TAG");
        }
    } else if (unit_space) {
        out.unit_tag = base_tag;
        // B130：优先按控件 TAG 反查静态所属窗口，找不到才回退方法级。
        out.window_tag =
            window_object_tag_for_unit_tag(ctx, out.unit_tag);
        if (out.window_tag == 0) {
            out.window_tag = window_object_tag_for_method(ctx);
        }
        if (out.window_tag == 0) {
            return common::Status::failure(
                "codegen: 控件 \"" + out.control_name +
                "\" 的属性访问找不到所属窗口（方法不在窗口程序集或缺少窗口表）");
        }
    } else if (space == 0x52u) {
        out.window_tag = base_tag;
        out.unit_tag = window_self_tag_for_object(ctx, out.window_tag);
        if (out.unit_tag == 0) {
            return common::Status::failure(
                "codegen: 窗口 \"" + out.control_name +
                "\" 的属性访问缺少自身 TAG");
        }
    } else {  // 0x06 窗口自身 TAG
        out.unit_tag = base_tag;
        out.window_tag = window_object_tag_for_self(ctx, out.unit_tag);
        if (out.window_tag == 0) {
            return common::Status::failure(
                "codegen: 窗口 \"" + out.control_name +
                "\" 的属性访问缺少窗口对象 TAG");
        }
    }

    std::uint32_t index = 0;
    const ControlPropertyMeta* property = nullptr;
    const std::string name =
        std::string(ast::string_at(ctx.program, member->name));
    if (!name.empty()) {
        for (std::size_t i = 0; i < meta->properties.size(); ++i) {
            if (meta->properties[i].name == name) {
                property = &meta->properties[i];
                index = static_cast<std::uint32_t>(i);
                break;
            }
        }
        if (property == nullptr) {
            for (std::size_t i = 0; i < meta->properties.size(); ++i) {
                if (!meta->properties[i].eg_name.empty() &&
                    ascii_iequal(meta->properties[i].eg_name, name)) {
                    property = &meta->properties[i];
                    index = static_cast<std::uint32_t>(i);
                    break;
                }
            }
        }
    }
    if (property == nullptr && member->tag >= 1 &&
        member->tag <= meta->properties.size()) {
        index = member->tag - 1;
        property = &meta->properties[index];
    }
    if (property == nullptr) {
        std::string label = name;
        if (label.empty()) label = "#" + std::to_string(member->tag);
        return common::Status::failure(
            "codegen: " + std::string(unit_space ? "控件" : "窗口") +
            " \"" + out.control_name + "\"（类型 \"" + meta->name +
            "\"）没有属性 \"" + label + "\"（tag " +
            std::to_string(member->tag) + "，该类型 " +
            std::to_string(meta->properties.size()) + " 个属性）");
    }
    out.property = property;
    out.property_index = index;
    is_property = true;
    return {};
}

// ---------- W22：工程 DLL 命令调用 ----------

const ast::DllDecl* find_dll_decl(const Context& ctx, std::uint32_t tag) {
    for (const ast::DllDecl& dll : ctx.program.dlls) {
        if (dll.tag == tag) return &dll;
    }
    return nullptr;
}

// DLL 返回类型（首版）：无/int/bool/byte/short/double/date/text。
// 字节集/结构/类/长整数/小数/子程序指针/对象明确拒绝（ECL 对字节集/结构为
// 错误 10016；其余本方案首版未验证）。
common::Result<DllReturnKind> classify_dll_return(
    Context& ctx, const ast::DllDecl& dll) {
    const std::uint32_t type = dll.ret_type;
    if (type == 0) return DllReturnKind::None;
    const auto name = [&ctx](std::uint32_t tag) {
        const StructLayout* structure = ctx.data_layout.find_struct(tag);
        if (structure != nullptr) {
            return std::string(ast::string_at(ctx.program, structure->name));
        }
        const ClassLayout* klass = ctx.data_layout.find_class(tag);
        if (klass != nullptr) {
            return std::string(ast::string_at(ctx.program, klass->name));
        }
        return std::string("0x") + std::to_string(tag);
    };
    if (ctx.data_layout.find_struct(type) != nullptr) {
        return common::Status::failure(
            "codegen not implemented for DLL return type struct \"" +
            name(type) + "\"");
    }
    if (ctx.data_layout.find_class(type) != nullptr) {
        return common::Status::failure(
            "codegen not implemented for DLL return type class \"" +
            name(type) + "\"");
    }
    switch (type) {
        case 0x80000000u:  // 通用型
        case 0x80000001u:  // 整数型
        case 0x80000301u:
        case 0x80000002u:  // 逻辑型
            return DllReturnKind::Int;
        case 0x80000101u:  // 字节型
            return DllReturnKind::Byte;
        case 0x80000201u:  // 短整数型
            return DllReturnKind::Short;
        case 0x80000601u:  // 双精度小数型
            return DllReturnKind::Double;
        case 0x80000003u:  // 日期时间型（EDX:EAX）
            return DllReturnKind::Date;
        case 0x80000004u:  // 文本型
            return DllReturnKind::Text;
        case 0x80000005u:  // 字节集
            return common::Status::failure(
                "codegen not implemented for DLL return type 字节集");
        case 0x80000401u:  // 长整数型：EDX:EAX（ECL OBJ，批 3d）
            return DllReturnKind::Long;
        case 0x80000501u:  // 小数型：float32 返回在 x87 ST0，调用方
                           // fstp dword（ECL OBJ tmp/r-codegen/dllf.dis）。
            return DllReturnKind::Float;
        case 0x80000006u:  // 子程序指针：4B 代码地址/整数
            return DllReturnKind::Int;
        default:
            break;
    }
    if (type >= 0x00010000u) {
        return common::Status::failure(
            "codegen not implemented for DLL return type object/library (0x" +
            std::to_string(type) + ")");
    }
    return common::Status::failure(
        "codegen not implemented for DLL return type (0x" +
        std::to_string(type) + ")");
}

const char* value_type_label(ValueType type) noexcept {
    switch (type) {
        case ValueType::Int: return "Int";
        case ValueType::Bool: return "Bool";
        case ValueType::Double: return "Double";
        case ValueType::Text: return "Text";
        case ValueType::Struct: return "Struct";
        case ValueType::Binary: return "Binary";
        case ValueType::Float: return "Float";
        case ValueType::Long: return "Long";
        case ValueType::Statement: return "Statement";
        case ValueType::Variant: return "Variant";
        case ValueType::Object: return "Object";
    }
    return "?";
}

std::string tag_hex(std::uint32_t tag) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string text = "0x";
    text.reserve(10);
    for (int shift = 28; shift >= 0; shift -= 4) {
        text.push_back(kHex[(tag >> static_cast<unsigned>(shift)) & 0x0F]);
    }
    return text;
}

// 模块预编译体成员引用过期：Member.u32a 记录的接收者类型（owner）不在
// 当前数据布局的类型表中，而基表达式已被重映射到新的类型。此时按名字
// 猜候选成员（例如两个同名“状态码”结构）会改变字段偏移，禁止；调用方
// 只输出精确诊断。
bool stale_member_owner(const Context& ctx, const ast::Expr& expr,
                        std::uint32_t base_type) {
    if (expr.kind != ast::ExprKind::Member) return false;
    const std::uint32_t owner = expr.u32a;
    if (owner == 0 || owner == base_type) return false;
    if ((owner >> 24) != 0x41u) return false;
    return ctx.data_layout.find_struct(owner) == nullptr &&
           ctx.data_layout.find_class(owner) == nullptr;
}

// 结构/类成员找不到字段时的统一诊断。owner 过期时给出
// “预编译体成员引用过期：owner 类型不在模块类型表”，否则保留原
// `struct/class "..." has no member` 文案（调用方/回归依赖该前缀）。
common::Status missing_member_status(const Context& ctx,
                                     const ast::Expr& expr,
                                     std::uint32_t base_type,
                                     std::string_view kind_name,
                                     std::string_view base_name,
                                     const ast::Ref& ref) {
    const std::string field(ast::string_at(ctx.program, ref.name));
    if (stale_member_owner(ctx, expr, base_type)) {
        return common::Status::failure(
            "预编译体成员引用过期：owner 类型不在模块类型表/别名无法唯一"
            "解析（owner " +
            tag_hex(expr.u32a) + "，基类型 " + tag_hex(base_type) + " \"" +
            std::string(base_name) + "\"，成员 \"" + field + "\" TAG " +
            tag_hex(ref.tag) + "；不猜测偏移/值）");
    }
    return common::Status::failure(
        "codegen: " + std::string(kind_name) + " \"" + std::string(base_name) +
        "\" has no member \"" + field + "\" (tag " +
        std::to_string(ref.tag) + ")");
}

// 预编译体成员按名回退：旧成员 TAG 在当前布局中不存在时，用 0x500 快照
// 解出的成员名在当前布局内唯一匹配。先按 TAG 精确查找；名字为空、0 个或
// 多于 1 个同名成员都返回 nullptr（保持原诊断），不猜偏移/值。其它调用方
// 继续使用 `field_by_tag` 的精确语义，本函数只服务过期 owner 回退路径。
const StructField* find_field_by_tag_or_unique_name(
    const StructLayout& layout, std::uint32_t tag, ast::StringId name) {
    if (const StructField* field = layout.field_by_tag(tag); field != nullptr) {
        return field;
    }
    if (name == 0) return nullptr;
    const StructField* found = nullptr;
    for (const StructField& field : layout.fields) {
        if (field.name != name) continue;
        if (found != nullptr) return nullptr;
        found = &field;
    }
    return found;
}

const StructField* find_field_by_tag_or_unique_name(
    const ClassLayout& layout, std::uint32_t tag, ast::StringId name) {
    if (const StructField* field = layout.field_by_tag(tag); field != nullptr) {
        return field;
    }
    if (name == 0) return nullptr;
    const StructField* found = nullptr;
    for (const StructField& field : layout.fields) {
        if (field.name != name) continue;
        if (found != nullptr) return nullptr;
        found = &field;
    }
    return found;
}

void debug_member_rebind_by_name(const Context& ctx, const ast::Expr& expr,
                                 const StructField& field) {
    if (std::getenv("ECXX_DEBUG_MODULE_TYPES") == nullptr) return;
    std::fprintf(stderr,
                 "debug-member-rebind-by-name: old_owner=0x%08X "
                 "new_member=0x%08X name=\"%s\"\n",
                 expr.u32a, field.tag,
                 std::string(ast::string_at(ctx.program, field.name)).c_str());
}

// 成员字段查找的唯一入口：正常 owner 只按 TAG；只有 owner 过期（不在当前
// 数据布局的类型表）、且引用带 0x500 成员名时才按名唯一回退。
template <typename Layout>
const StructField* member_field_with_stale_fallback(
    const Context& ctx, const ast::Expr& expr, std::uint32_t base_type,
    const Layout& layout, const ast::Ref& ref) {
    if (const StructField* field = layout.field_by_tag(ref.tag);
        field != nullptr) {
        return field;
    }
    // 预编译模块 .ec 方法体的成员引用可能同时带“类型索引化”的接收者码
    // （expr.u32a 高 16 位为 0，如真实样本结构 tag 0x41010017 写成
    // 0x17）和模块成员 TAG（如 255）。此时 stale_member_owner 不成立，
    // 但成员名（0x500 快照）仍在；按名唯一回退，多候选/空名仍拒绝。
    const bool truncated_owner =
        expr.u32a != 0 && (expr.u32a >> 16) == 0;
    const bool stale_owner = stale_member_owner(ctx, expr, base_type);
    if ((!stale_owner && !truncated_owner) || ref.name == 0) {
        return nullptr;
    }
    // 过期 owner 路径仍要求 0x500 快照解出的成员名；截断 owner 没有
    // 可用类型码，名字是唯一线索。
    if (stale_owner && ref.symbol_named == 0) return nullptr;
    const StructField* field =
        find_field_by_tag_or_unique_name(layout, ref.tag, ref.name);
    if (field != nullptr) debug_member_rebind_by_name(ctx, expr, *field);
    return field;
}

common::Result<ValueType> variable_type(const Context& ctx,
                                        const ast::Ref& ref) {
    const std::uint32_t tag = ref.tag;
    if (const VariableSlot* slot = find_slot(ctx, tag); slot != nullptr) {
        return slot->is_struct ? ValueType::Struct : slot->type;
    }
    if (const DataVariable* data = find_data(ctx, tag); data != nullptr) {
        return data->is_struct ? ValueType::Struct : data->type;
    }
    if (const StructField* field = find_self_field(ctx, tag);
        field != nullptr) {
        return field->is_struct ? ValueType::Struct : field->type;
    }
    if (find_window_ref(ctx, ref) != nullptr) {
        // 窗口对象在表达式里按 32 位对象 TAG 参与（库调用另行展开 MDATA）。
        return ValueType::Int;
    }
    // 诊断必须带 TAG/lib/名字来源，模块导入后的变量重映射缺口才能定位。
    return common::Status::failure(
        "codegen: unknown variable tag " + tag_hex(ref.tag) +
        " (lib=" + std::to_string(ref.lib) +
        ", kind=" + std::string(ast::ref_kind_name(ref.kind)) + ", name=\"" +
        std::string(ast::string_at(ctx.program, ref.name)) + "\")");
}

// ---------- W20c1：结构类型/成员解析 ----------

// `.e` 模块字节码的链式下标形态：`3A 21 <call>` 且基址是 0x0500FFFE
// 占位变量时，Index 并不是数组下标，而是“把调用结果作为链的一环”
// （parse_e 的 IndexKind::Call：调用实参首位可能已经是接收者，但
// is_bare_receiver 只认裸变量，于是调用被包成 Index）。该节点在
// 语义/发射上都等价于它的 expr_b 调用；占位基址不参与求值。
bool chain_index_is_call(const Context& ctx, const ast::Expr& expr) {
    if (expr.kind != ast::ExprKind::Index) return false;
    const ast::Expr* base = ast::expr_at(ctx.program, expr.expr_a);
    if (base == nullptr || base->kind != ast::ExprKind::RefExpr) return false;
    const ast::Ref* ref = ast::ref_at(ctx.program, base->ref);
    if (ref == nullptr || ref->tag != 0x0500FFFEu) return false;
    const ast::Expr* call = ast::expr_at(ctx.program, expr.expr_b);
    return call != nullptr && call->kind == ast::ExprKind::CallExpr;
}

// `.e` 链式调用（3A 21）的 0x0500FFFE 占位接收者表示隐式 self，不是真实
// 实参/接收者；模块 .ec 的导入归一化已清掉它，直接 `.e` 消费者方法
// （如 `f().成员` 里的 f 调用）需要在发射期同样归零。
bool is_placeholder_receiver_expr(const Context& ctx, ast::ExprId id) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr || expr->kind != ast::ExprKind::RefExpr) return false;
    const ast::Ref* ref = ast::ref_at(ctx.program, expr->ref);
    return ref != nullptr && ref->kind == ast::RefKind::Variable &&
           ref->tag == 0x0500FFFEu;
}

// P2/P4 廉价过滤：Member 的接收者是否是可能带窗口单元属性表的对象。
// 只服务 expression_type_code 的“属性优先解析”，避免让普通结构成员访问
// 都走 libmeta 属性表查询（大工程类型推断热路径）；真正的属性判定仍由
// resolve_control_property 完成。
bool member_base_may_be_control_property(Context& ctx,
                                         const ast::Expr& expr) {
    const ast::Expr* base = ast::expr_at(ctx.program, expr.expr_a);
    if (base == nullptr) return false;
    if (base->kind == ast::ExprKind::Member ||
        base->kind == ast::ExprKind::Index) {
        // `窗口.控件.属性` / 组件成员 / 数组元素属性。
        return true;
    }
    if (base->kind != ast::ExprKind::RefExpr) return false;
    const ast::Ref* ref = ast::ref_at(ctx.program, base->ref);
    if (ref == nullptr) return false;
    if (ref->kind == ast::RefKind::Window) return true;
    if (ref->kind != ast::RefKind::Variable) return false;
    const std::uint8_t space = static_cast<std::uint8_t>(ref->tag >> 24);
    if (window_object_tag_space(space) || window_unit_tag_space(space)) {
        return true;
    }
    const auto plausible_code = [](std::uint32_t code) {
        return ((code >> 16) & 0xFFFFu) == 1u && (code & 0xFFFFu) != 0;
    };
    if (const VariableSlot* slot = find_slot(ctx, ref->tag);
        slot != nullptr) {
        if (slot->is_component || plausible_code(slot->type_code)) return true;
    }
    if (const DataVariable* data = find_data(ctx, ref->tag);
        data != nullptr) {
        if (data->is_component || plausible_code(data->type_code)) return true;
    }
    return false;
}

common::Result<std::uint32_t> expression_type_code(Context& ctx,
                                                   ast::ExprId id,
                                                   std::uint32_t depth) {
    if (depth > kMaxDepth) {
        return common::Status::failure(
            "codegen: type resolution nesting exceeds 512");
    }
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr) {
        return common::Status::failure(
            "codegen: null expression in type resolution");
    }
    switch (expr->kind) {
        case ast::ExprKind::RefExpr: {
            const ast::Ref* ref = ast::ref_at(ctx.program, expr->ref);
            if (ref == nullptr || ref->kind != ast::RefKind::Variable) {
                return common::Status::failure(
                    "codegen: reference is not a variable");
            }
            if (const VariableSlot* slot = find_slot(ctx, ref->tag);
                slot != nullptr) {
                return slot->type_code;
            }
            if (const DataVariable* data = find_data(ctx, ref->tag);
                data != nullptr) {
                return data->type_code;
            }
            if (const StructField* field = find_self_field(ctx, ref->tag);
                field != nullptr) {
                return field->type_code;
            }
            return common::Status::failure(
                "codegen: variable reference not in layout");
        }
        case ast::ExprKind::Member: {
            // P2/P4：控件/窗口属性成员（`日期框1.今天`、`编辑框1.字体`）
            // 的基址是没有数据槽的对象 TAG，必须先按属性表返回属性类型码：
            //   - 日期属性返回 kDtDate，`到文本`/类型检查保留日期身份；
            //   - 字体属性返回 kFontElementTypeCode，整体读/嵌套成员可解析。
            // is_property=false 时继续原有结构/类成员路径。
            if (member_base_may_be_control_property(ctx, *expr)) {
                ControlPropertyAccess access;
                bool is_property = false;
                if (resolve_control_property(ctx, *expr, access, is_property)
                        .ok() &&
                    is_property) {
                    return property_data_type_code(*access.property);
                }
            }
            // `窗口.控件`：成员 TAG 是 0x16/0x26 控件/菜单对象，类型码由
            // 静态对象引用解析（接收者缓存 → 窗口变量表），不是属性表。
            if (const ast::Ref* member_ref =
                    ast::ref_at(ctx.program, expr->ref);
                member_ref != nullptr && window_unit_tag(member_ref->tag)) {
                auto object_code = object_ref_type_code(ctx, *expr);
                if (object_code.ok()) return object_code.value();
            }
            // 组件型支持库对象属性：返回属性的 MDATA/DATA_TYPE 类型码。
            {
                auto base_code =
                    expression_type_code(ctx, expr->expr_a, depth + 1);
                if (base_code.ok()) {
                    const ast::Ref* member_ref =
                        ast::ref_at(ctx.program, expr->ref);
                    if (member_ref != nullptr) {
                        if (const libmeta::DataTypeElementInfo* element =
                                support_enum_element(ctx, base_code.value(),
                                                     member_ref->tag);
                            element != nullptr) {
                            return element->type;
                        }
                    }
                }
                // 组件型属性，以及 krnln 窗口/控件（0x0001xxxx）属性：
                // `编辑框.字体` 需要返回 UD_FONT（0x00010004）供嵌套成员
                // 解析。resolve_control_property 自身只对 LDT_WIN_UNIT/
                // 窗口单元命中属性表，普通结构成员会返回 is_property=false。
                if (base_code.ok() &&
                    (support_object_kind(ctx, base_code.value()) ==
                         SupportObjectKind::Component ||
                     ((base_code.value() >> 16) & 0xFFFFu) == 1u)) {
                    ControlPropertyAccess access;
                    bool is_property = false;
                    if (auto status = resolve_control_property(
                            ctx, *expr, access, is_property);
                        !status.ok()) {
                        return status;
                    }
                    if (is_property) {
                        return property_data_type_code(*access.property);
                    }
                }
            }
            auto member = [&]() -> common::Result<MemberInfo> {
                const ast::Ref* ref = ast::ref_at(ctx.program, expr->ref);
                auto base = expression_type_code(ctx, expr->expr_a,
                                                 depth + 1);
                if (!base.ok()) return base.status();
                if (ref == nullptr) {
                    return common::Status::failure(
                        "codegen: member reference is missing");
                }
                if (const StructLayout* layout =
                        ctx.data_layout.find_struct(base.value());
                    layout != nullptr) {
                    const StructField* field = member_field_with_stale_fallback(
                        ctx, *expr, base.value(), *layout, *ref);
                    if (field == nullptr) {
                        debug_struct_field_miss(ctx, *layout, ref->tag);
                        return missing_member_status(
                            ctx, *expr, base.value(), "struct",
                            ast::string_at(ctx.program, layout->name),
                            *ref);
                    }
                    return MemberInfo{layout, nullptr, field};
                }
                if (const ClassLayout* layout =
                        ctx.data_layout.find_class(base.value());
                    layout != nullptr) {
                    const StructField* field = member_field_with_stale_fallback(
                        ctx, *expr, base.value(), *layout, *ref);
                    if (field == nullptr) {
                        return missing_member_status(
                            ctx, *expr, base.value(), "class",
                            ast::string_at(ctx.program, layout->name),
                            *ref);
                    }
                    return MemberInfo{nullptr, layout, field};
                }
                debug_member_base_miss(ctx, expr->expr_a, base.value(), ref);
                return common::Status::failure(
                    "codegen: member access base is not a custom/class type "
                    "(base type code " +
                    tag_hex(base.value()) + ", member \"" +
                    std::string(ast::string_at(ctx.program, ref->name)) +
                    "\" tag " + tag_hex(ref->tag) + ")");
            }();
            if (!member.ok()) return member.status();
            return member.value().field->type_code;
        }
        case ast::ExprKind::Index: {
            // 链式调用结果（占位基址）的类型 = 被包调用表达式的类型。
            if (chain_index_is_call(ctx, *expr)) {
                return expression_type_code(ctx, expr->expr_b, depth + 1);
            }
            // 数组优先：字节集数组的元素类型码同样是 kDtBin，必须先按数组
            // 解析，否则会被误当成“字节集下标取单字节”。链式下标
            // a[i][j]… 由 array_ref_for_index 统一回溯到数组基址。
            auto resolved = array_ref_for_index(ctx, *expr);
            if (resolved.ok()) return resolved.value().element_type_code;
            // W20c4：字节集下标是 1 基单字节（整数语义）。
            auto base_code =
                expression_type_code(ctx, expr->expr_a, depth + 1);
            if (base_code.ok() && base_code.value() == kDtBin) {
                return kDtInt;
            }
            return common::Status::failure(
                "codegen: unknown array variable in type resolution");
        }
        case ast::ExprKind::CallExpr: {
            const ast::Ref* ref = ast::ref_at(ctx.program, expr->ref);
            // N5-1：`选择`/`多项选择` 的静态类型码。全 ALL 分支仍返回
            // kDtAll（12B 传递）；混合分支的结果是具体类型（ECL 实测：
            // 结果取具体分支类型），必须返回真实类型码，否则 `通用型`
            // 方法返回混合选择时会走原样转发、ECX 为垃圾。
            if (ref != nullptr && ref->kind == ast::RefKind::Core &&
                (ref->tag == kCommandSelect || ref->tag == kCommandChoose)) {
                return select_choose_type_code(ctx, *expr, depth + 1);
            }
            // W20c1 阶段 0：取变量地址/取变量数据地址 返回整数地址。
            if (ref != nullptr &&
                variable_address_command(ctx, *ref) !=
                    VariableAddressKind::None) {
                return kDtInt;
            }
            // 取标记组件/取事件组件：返回值是运行期窗口单元 {obj,unit,type}，
            // 声明返回类型为 ALL；具体类型由赋值目标决定（调用点做运行期
            // 类型检查）。这里返回 ALL，避免被误判成整数。
            if (ref != nullptr && is_unit_result_command(ctx, *ref)) {
                return kDtAll;
            }
            // B27-R3 / R32-1：662 的静态类型码取实参类型码（仅聚合类型：
            // 结构/类/变体型/对象）。文本/字节集/数值仍返回 ALL，保持既有
            // 消费点行为（dt 由 662 发射器写入 ECX）。模块/EPK 模式与普通
            // exe 相同（ECL p2–p6/p13 实测聚合透明）。
            if (ref != nullptr && ref->kind == ast::RefKind::Core &&
                ref->tag == kCommandCloneConstData &&
                expr->kids.count == 1 &&
                expr->kids.begin + 1 <=
                    ctx.program.arena.expr_children.size()) {
                auto arg_code = expression_type_code(
                    ctx, ctx.program.arena.expr_children[expr->kids.begin],
                    depth + 1);
                if (arg_code.ok()) {
                    const std::uint32_t raw = arg_code.value();
                    const std::uint32_t code = raw & ~0x20000000u;
                    const bool aggregate =
                        (raw != 0 &&
                         (ctx.data_layout.find_struct(raw) != nullptr ||
                          ctx.data_layout.find_class(raw) != nullptr)) ||
                        code == kDtVariant || code == kDtComObject;
                    if (aggregate) return raw;
                }
            }
            if (ref != nullptr && ref->kind == ast::RefKind::Method) {
                // P1.5：优先查会话级 tag→下标表（O(1)），避免逐表达式线性
                // 扫描 program.methods；无表时（兼容入口）退回原扫描。
                if (ctx.options.user_methods != nullptr) {
                    const auto found =
                        ctx.options.user_methods->by_tag.find(ref->tag);
                    if (found != ctx.options.user_methods->by_tag.end() &&
                        found->second < ctx.program.methods.size()) {
                        return ctx.program.methods[found->second].ret_type;
                    }
                }
                for (const ast::Method& method : ctx.program.methods) {
                    if (method.tag == ref->tag) return method.ret_type;
                }
            }
            // 通用型返回识别：库命令（含 eGrid `取数据` 等 ALL 返回）与
            // DLL 的声明返回类型。文本混合运算/字节集上下文据此把
            // 0x80000000 操作数按实际运行期值处理。
            if (ref != nullptr && ref->kind == ast::RefKind::Dll) {
                if (const ast::DllDecl* dll = find_dll_decl(ctx, ref->tag);
                    dll != nullptr) {
                    return dll->ret_type;
                }
            }
            if (ref != nullptr &&
                (ref->kind == ast::RefKind::Lib ||
                 (ref->kind == ast::RefKind::Core &&
                  !is_inline_operator(ref->tag)))) {
                const libmeta::LibraryInfo* info =
                    library_metadata_for_ref(ctx, *ref);
                if (info != nullptr && ref->tag < info->commands.size()) {
                    // P1：库元数据的返回类型是**库内类型下标**（如 eGrid
                    // `取单元格矩形` 的 8 = EGridRect），必须与变量/参数声明
                    // 和接收者类型码同规则打包成 `(lib_index+1)<<16 | low`
                    // （command_receiver_type_code 的 high 规则）。系统类型
                    // 0x8000xxxx、无返回 0 和已带高 16 位的类型码保持不变，
                    // 避免二次打包。模块私有库用内部编码 0x4000+下标。
                    std::uint32_t ret = info->commands[ref->tag].ret_type;
                    if (ret != 0 && (ret & 0xFFFF0000u) == 0) {
                        std::uint32_t high = 0;
                        if (ref->kind == ast::RefKind::Core) {
                            high = 1u;  // krnln 在 program.libraries[0]
                        } else if (ref->module_lib != ast::kNoModuleLibrary &&
                                   ref->module_lib <
                                       ctx.program.module_libraries.size()) {
                            high = kModuleLibTypeBase + ref->module_lib;
                        } else if (ref->lib != 0xFFFFu) {
                            high = static_cast<std::uint32_t>(ref->lib) + 1u;
                        }
                        if (high != 0) ret = (high << 16) | ret;
                    }
                    return ret;
                }
            }
            return common::Status::failure(
                "codegen: cannot determine call expression type");
        }
        case ast::ExprKind::Literal: {
            const auto kind = static_cast<ast::LitKind>(expr->lit_kind);
            if (kind == ast::LitKind::Const) {
                const ast::Ref* const_ref =
                    ast::ref_at(ctx.program, expr->ref);
                const ast::ConstDecl* decl =
                    const_ref != nullptr
                        ? find_const_decl(ctx.program, const_ref->tag)
                        : nullptr;
                if (decl == nullptr) {
                    return common::Status::failure(
                        missing_const_reference_error(ctx.program, const_ref));
                }
                switch (decl->kind) {
                    case ast::LitKind::Text: return kDtText;
                    // 批 67：常量按值定型（int32 内整数值 → Int）。
                    case ast::LitKind::Int:
                    case ast::LitKind::Double: {
                        const ValueType type = ecl_numeric_literal_type(
                            decl->kind, decl->value);
                        return type == ValueType::Int ? kDtInt : kDtDouble;
                    }
                    // B26：日期常量/字面量在通用型上下文里保持日期类型码
                    // （ECL 实测 `取运行时数据类型(复制易包常量([日期]))`
                    // = 0x80000003），不能落成 Double/Int。
                    case ast::LitKind::Date: return kDtDate;
                    case ast::LitKind::Bool: return kDtBool;
                    case ast::LitKind::ByteSet:
                    // txt 的资源常量声明为 Const（载荷在 bytes 中），
                    // 与 `.e` 的 ByteSet 同为字节集。
                    case ast::LitKind::Const: return kDtBin;
                    case ast::LitKind::Empty: return 0;
                    default: return kDtInt;
                }
            }
            switch (kind) {
                case ast::LitKind::Text: return kDtText;
                // 批 67：字面量按值定型，dt 与发射路径一致。
                case ast::LitKind::Int:
                case ast::LitKind::Double: {
                    const ValueType type =
                        ecl_numeric_literal_type(kind, expr->value);
                    return type == ValueType::Int ? kDtInt : kDtDouble;
                }
                // B26：日期字面量 `[Y年M月D日...]` 是值类型日期，不是整数。
                case ast::LitKind::Date: return kDtDate;
                case ast::LitKind::Bool: return kDtBool;
                case ast::LitKind::ByteSet: return kDtBin;
                case ast::LitKind::Empty: return 0;
                default: return kDtInt;
            }
        }
        default:
            return common::Status::failure(
                "codegen: cannot determine expression type code");
    }
}

// 通用型（0x80000000）实参：ECL 在文本上下文里按“运行期实际值是文本”
// 处理（模块 .ec 大量 `"..." ＋ 取值(...)`，取值返回通用型）。ecxx 目前
// 把通用型按 4B 值建模，这里在文本运算中把通用型操作数视作文本指针。
// 证据：client 模块 #29 `功能_比对两遍输单_取不一致的数据` 的
// `"表头:" ＋ 取值(k)`（取值 ret=0x80000000）；ECL 文本＋整数规则见
// docs/reference（et/docs/exe-semantics.md §7.4）。
bool expr_is_all_type(Context& ctx, ast::ExprId id) {
    if (id == 0) return false;
    auto code = expression_type_code(ctx, id, 0);
    return code.ok() && code.value() == kDtAll;
}

// 通用型（0x80000000）消费点的统一兼容判定。ECL 编译期接受通用型值进入
// 任意消费点；运行期按 ECX 携带的实际类型码校验后按目标上下文使用 4B 值
// （文本=指针、整数=值）。证据：probe-wild5 ECL OBJ
// `cmp ecx,0x80000004` + `MReportError(5,...)`，见
// docs/reference/window-text-remaining-plan.md §2.2。
// 第一阶段 ecxx 只做编译期兼容；运行期类型校验缺口记 docs/backlog.md。
bool value_type_accepts(ValueType expected, ValueType actual,
                        bool actual_is_all) {
    return actual == expected || actual_is_all;
}

// 嵌套属性成员（`编辑框.字体.字号` / `画板.字体.字体名称`）：内层是控件
// 属性，其 UD 类型有支持库元素型合成布局（UD_FONT 1013 → krnln 字体
// 0x00010004，7×4B）；外层是块内元素字段。字体块真实布局/写回语义尚未
// 取得 ECL OBJ（window-text-remaining-plan.md §7），第一阶段按
// “MReadProperty 返回块指针 + 字段偏移直接读写”实现；MReadProperty 若
// 返回副本，则写子成员不会回写控件（已记 backlog）。
bool resolve_nested_property_field(Context& ctx, const ast::Expr& expr,
                                   NestedPropertyField& out) {
    if (expr.kind != ast::ExprKind::Member) return false;
    const ast::Expr* inner = ast::expr_at(ctx.program, expr.expr_a);
    if (inner == nullptr || inner->kind != ast::ExprKind::Member) return false;
    ControlPropertyAccess access;
    bool is_property = false;
    if (!resolve_control_property(ctx, *inner, access, is_property).ok() ||
        !is_property) {
        return false;
    }
    const StructLayout* layout =
        ctx.data_layout.find_struct(property_data_type_code(*access.property));
    if (layout == nullptr || !layout->from_support_element) return false;
    const ast::Ref* member = ast::ref_at(ctx.program, expr.ref);
    if (member == nullptr) return false;
    const StructField* field = layout->field_by_tag(member->tag);
    if (field == nullptr || field->is_array || field->is_component ||
        field->is_class) {
        return false;
    }
    out.property = std::move(access);
    out.field = field;
    return true;
}

common::Result<MemberInfo> resolve_member_info(Context& ctx,
                                               const ast::Expr& expr,
                                               std::uint32_t depth) {
    if (expr.kind != ast::ExprKind::Member) {
        return common::Status::failure(
            "codegen: expression is not a member access");
    }
    const ast::Ref* ref = ast::ref_at(ctx.program, expr.ref);
    if (ref == nullptr) {
        return common::Status::failure(
            "codegen: member reference is missing");
    }
    auto base = expression_type_code(ctx, expr.expr_a, depth + 1);
    if (!base.ok()) return base.status();
    if (const StructLayout* layout =
            ctx.data_layout.find_struct(base.value());
        layout != nullptr) {
        const StructField* field = member_field_with_stale_fallback(
            ctx, expr, base.value(), *layout, *ref);
        if (field == nullptr) {
            debug_struct_field_miss(ctx, *layout, ref->tag);
            return missing_member_status(
                ctx, expr, base.value(), "struct",
                ast::string_at(ctx.program, layout->name), *ref);
        }
        return MemberInfo{layout, nullptr, field};
    }
    if (const ClassLayout* layout =
            ctx.data_layout.find_class(base.value());
        layout != nullptr) {
        const StructField* field = member_field_with_stale_fallback(
            ctx, expr, base.value(), *layout, *ref);
        if (field == nullptr) {
            return missing_member_status(
                ctx, expr, base.value(), "class",
                ast::string_at(ctx.program, layout->name), *ref);
        }
        return MemberInfo{nullptr, layout, field};
    }
    const ast::Expr* base_expr = ast::expr_at(ctx.program, expr.expr_a);
    debug_member_base_miss(ctx, expr.expr_a, base.value(), ref);
    return common::Status::failure(
        "codegen: member access base is not a custom/class type "
        "(base type code " +
        tag_hex(base.value()) + ", base kind " +
        std::string(base_expr != nullptr
                        ? ast::expr_kind_name(base_expr->kind)
                        : "?") +
        ", member \"" +
        std::string(ast::string_at(ctx.program, ref->name)) + "\" tag " +
        tag_hex(ref->tag) + ")");
}

// 组件型对象引用左值的类型码（变量/字段/数组元素）。ECL 对组件引用
// `=`/`≠` 按 8B `{obj,unit}` 逐 dword 比较（p_compeq/p_compeq3 OBJ）；
// 该辅助只识别存储左值，不把窗口 TAG 常量/三值命令结果纳入。
common::Result<std::uint32_t> component_ref_type_code(Context& ctx,
                                                      ast::ExprId id) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr) {
        return common::Status::failure(
            "codegen: component reference expression is missing");
    }
    bool is_component = false;
    std::uint32_t type_code = 0;
    if (expr->kind == ast::ExprKind::RefExpr) {
        const ast::Ref* ref = ast::ref_at(ctx.program, expr->ref);
        if (ref == nullptr || ref->kind != ast::RefKind::Variable) {
            return common::Status::failure(
                "codegen: component reference is not a variable");
        }
        if (const VariableSlot* slot = find_slot(ctx, ref->tag);
            slot != nullptr && slot->is_component) {
            is_component = true;
            type_code = slot->type_code;
        } else if (const DataVariable* data = find_data(ctx, ref->tag);
                   data != nullptr && data->is_component) {
            is_component = true;
            type_code = data->type_code;
        } else if (const StructField* field = find_self_field(ctx, ref->tag);
                   field != nullptr && field->is_component) {
            is_component = true;
            type_code = field->type_code;
        }
        // 裸控件引用（RefExpr 直接绑到 0x16/0x26 控件 TAG）：静态对象引用。
        if (!is_component && window_unit_tag(ref->tag)) {
            auto object_code = object_ref_type_code(ctx, *expr);
            if (object_code.ok()) {
                is_component = true;
                type_code = object_code.value();
            }
        }
    } else if (expr->kind == ast::ExprKind::Member) {
        // `窗口.控件`：静态对象引用（8B {obj,unit}），类型码来自窗口变量表。
        const ast::Ref* ref = ast::ref_at(ctx.program, expr->ref);
        if (ref != nullptr && window_unit_tag(ref->tag)) {
            auto object_code = object_ref_type_code(ctx, *expr);
            if (object_code.ok()) {
                is_component = true;
                type_code = object_code.value();
            }
        }
        if (!is_component) {
            auto member = resolve_member_info(ctx, *expr, 0);
            if (member.ok() && member.value().field->is_component) {
                is_component = true;
                type_code = member.value().field->type_code;
            }
        }
    } else if (expr->kind == ast::ExprKind::Index) {
        auto array = array_ref_for_index(ctx, *expr);
        if (array.ok() && array.value().element_is_component) {
            is_component = true;
            type_code = array.value().element_type_code;
        }
    }
    if (!is_component || !plausible_library_type_code(type_code)) {
        return common::Status::failure(
            "codegen: expression is not a component reference lvalue");
    }
    return type_code & ~0x20000000u;
}

// ---------- 表达式类型推断 ----------

std::string member_array_unsupported_message(const ast::Program& program,
                                             const StructField& field) {
    return "codegen: 成员数组 \"" +
           std::string(ast::string_at(program, field.name)) +
           "\" 元素类型 \"" + field.array_unsupported_type +
           "\" 阶段 2c 不支持（仅字节型/短整数型/整数型/逻辑型/小数型/"
           "双精度/文本型；成员 tag " +
           std::to_string(field.tag) + "）";
}

// W20c3b：统一的数组目标定义见文件前部（ArrayRef）。
std::string undeclared_local_variable_message(const Context& ctx,
                                              const ast::Ref& ref) {
    if (ref.kind != ast::RefKind::Variable || (ref.tag >> 24) != 0x25u) {
        return {};
    }
    if (find_slot(ctx, ref.tag) != nullptr) return {};
    if (find_data(ctx, ref.tag) != nullptr) return {};
    if (find_self_field(ctx, ref.tag) != nullptr) return {};
    return "codegen: 方法 \"" +
           std::string(ast::string_at(ctx.program, ctx.method.name)) +
           "\" (TAG " + tag_hex(ctx.method.tag) + ") 引用了未声明变量 \"" +
           std::string(ast::string_at(ctx.program, ref.name)) +
           "\" (local tag " + tag_hex(ref.tag) +
           ")；容器局部声明缺失或源码/字节码不一致";
}

common::Result<ArrayRef> resolve_array_ref(Context& ctx,
                                           const ast::Expr& expr) {
    // W20b2 阶段 1：成员数组。Member 表达式用 MemberPath 求数组槽地址
    // （阶段 1 起可穿过嵌套结构指针槽）；隐式 self 成员单独处理。
    if (expr.kind == ast::ExprKind::Member) {
        auto path = resolve_member_path_expr(ctx, expr, 0);
        if (!path.ok()) return path.status();
        auto member = resolve_member_info(ctx, expr, 0);
        if (!member.ok()) return member.status();
        const StructField& field = *member.value().field;
        const std::string member_name =
            std::string(ast::string_at(ctx.program, field.name));
        const std::string member_desc =
            "成员 \"" + member_name + "\", tag " +
            std::to_string(field.tag);
        // 宽松路径（B-array-from-struct-member）：声明为标量的成员在
        // 运行期被当作数组使用。真实样本
        // `g_check_ai_fields.err[i].fieldInfo.supplement.soure_list[1]`
        // 中 soure_list 的 VarDecl 是 `文本型`，但同一程序的 `.e` 在
        // 数组命令/下标位置把该 4B 槽当数组块指针使用（原始 ECL 产物
        // 如此）。允许系统基本标量（**字节集除外**：标量字节集的
        // `b[i]` 是合法单字节语义，不能被数组路径劫持）、结构、类元素；
        // 组件/变体型/通用型仍按原错误拒绝，避免把非数组块误当数组。
        const std::uint32_t element_code =
            field.type_code & ~0x20000000u;
        bool loose_scalar_member = false;
        bool loose_struct_member = false;
        bool loose_class_member = false;
        if (!field.is_array) {
            switch (element_code) {
                case kDtInt:
                case kDtBool:
                case kDtText:
                case kDtDate:
                case kDtDouble:
                case kDtFloat:
                case kDtByte:
                case kDtShort:
                case kDtInt64:
                case kDtStatement:
                    loose_scalar_member = true;
                    break;
                default:
                    break;
            }
            if (!loose_scalar_member) {
                // 结构/类元素：元素槽仍是 4B 指针（D25），按结构元素
                // 数组解释；布局缺失时保留原错误。
                if (ctx.data_layout.find_struct(element_code) != nullptr) {
                    loose_struct_member = true;
                } else if (ctx.data_layout.find_class(element_code) !=
                           nullptr) {
                    loose_class_member = true;
                }
            }
            if (!loose_scalar_member && !loose_struct_member &&
                !loose_class_member) {
                return common::Status::failure(
                    "codegen: 下标/数组命令的目标不是数组成员 (" +
                    member_desc + ")");
            }
        }
        if (field.array_unsupported) {
            return common::Status::failure(
                member_array_unsupported_message(ctx.program, field));
        }
        // W20c1：结构参数按 ECL ABI 是“指向调用方 4B 槽的指针”。MemberPath
        // 的 StructParam 根会在取成员前先解引用一层（槽地址 → 结构块），
        // 因此成员数组槽地址 = 块基址 + 字段偏移，与局部/全局结构一致。
        ArrayRef result;
        result.is_member = true;
        result.has_member_path = true;
        result.member_path = std::move(path.value());
        result.member_tag = field.tag;
        if (loose_scalar_member) {
            // 标量形声明 + 运行期数组块：元素按标量宽度/类型解释。
            result.is_dynamic = true;
            result.element_type = value_type_from_code(element_code);
            result.element_type_code = element_code;
            result.element_size = scalar_type_size(element_code);
        } else if (loose_struct_member) {
            // 结构形声明 + 运行期结构指针数组块（元素槽 4B）。
            result.is_dynamic = true;
            result.element_type = ValueType::Struct;
            result.element_type_code = element_code;
            result.element_size = 4;
            result.element_is_struct = true;
            result.element_struct =
                ctx.data_layout.find_struct(element_code);
        } else if (loose_class_member) {
            result.is_dynamic = true;
            result.element_type = ValueType::Int;
            result.element_type_code = element_code;
            result.element_size = 4;
            result.element_is_class = true;
            result.element_class =
                ctx.data_layout.find_class(element_code);
        } else {
            result.is_dynamic = field.is_dynamic;
            result.element_type = field.type;
            result.element_type_code = field.type_code;
            result.element_size = field.array_element_size;
            result.element_is_struct = field.array_element_is_struct;
            result.element_is_component = field.array_element_is_component;
        }
        if (field.array_element_is_struct) {
            result.element_struct =
                ctx.data_layout.find_struct(field.type_code);
            if (result.element_struct == nullptr) {
                return common::Status::failure(
                    "codegen: 成员数组 \"" + member_name +
                    "\" 的结构元素布局缺失");
            }
        } else if (field.array_element_is_class) {
            result.element_is_class = true;
            result.element_class =
                ctx.data_layout.find_class(field.type_code);
            result.element_type = ValueType::Int;
            if (result.element_class == nullptr) {
                return common::Status::failure(
                    "codegen: 成员数组 \"" + member_name +
                    "\" 的类元素布局缺失");
            }
        }
        return result;
    }
    if (expr.kind != ast::ExprKind::RefExpr) {
        return common::Status::failure(
            "codegen not implemented for array expression kind " +
            std::string(ast::expr_kind_name(expr.kind)));
    }
    const ast::Ref* ref = ast::ref_at(ctx.program, expr.ref);
    if (ref == nullptr || ref->kind != ast::RefKind::Variable) {
        return common::Status::failure(
            "codegen: array base is not a variable");
    }
    ArrayRef result;
    if (const VariableSlot* slot = find_slot(ctx, ref->tag);
        slot != nullptr) {
        if (!slot->is_array) {
            return common::Status::failure(
                "codegen: index/array command base is not an array variable"
                " (slot tag " + tag_hex(ref->tag) + ")");
        }
        result.slot = *slot;
        result.is_param = slot->is_array_param;
        result.is_dynamic = slot->is_array_param || slot->is_dynamic;
        result.element_type = slot->type;
        result.element_type_code = slot->type_code;
        result.element_size = scalar_type_size(
            slot->type_code & ~0x20000000u);
        // W30：局部/全局结构元素数组（D25 元素槽 = 4B 块指针）。
        const std::uint32_t element_code =
            slot->type_code & ~0x20000000u;
        if (const StructLayout* element =
                ctx.data_layout.find_struct(element_code);
            element != nullptr) {
            result.element_is_struct = true;
            result.element_struct = element;
            result.element_type = ValueType::Struct;
            result.element_type_code = element_code;
            result.element_size = 4;
        } else if (const ClassLayout* element_class =
                       ctx.data_layout.find_class(element_code);
                   element_class != nullptr) {
            // W20c3：变量级类元素数组（局部/数组参数）。
            result.element_is_class = true;
            result.element_class = element_class;
            result.element_type = ValueType::Int;
            result.element_type_code = element_code;
            result.element_size = 4;
        } else if (support_object_kind(ctx, element_code) ==
                   SupportObjectKind::Component) {
            // 组件型对象元素（LDT_WIN_UNIT）：8B {obj,unit}，非拥有，
            // 整块零初始化、无逐元素构造/析构。
            result.element_is_component = true;
            result.element_type = ValueType::Int;
            result.element_type_code = element_code;
            result.element_size = 8;
        }
        return result;
    }
    if (const DataVariable* data = find_data(ctx, ref->tag);
        data != nullptr) {
        if (!data->is_array) {
            return common::Status::failure(
                "codegen: index/array command base is not an array variable"
                " (data tag " + tag_hex(ref->tag) + ")");
        }
        result.is_global = true;
        result.data = data;
        result.is_dynamic = data->is_dynamic;
        result.element_type = data->element_type;
        result.element_type_code = data->type_code;
        result.element_size = scalar_type_size(
            data->type_code & ~0x20000000u);
        const std::uint32_t element_code =
            data->type_code & ~0x20000000u;
        if (const StructLayout* element =
                ctx.data_layout.find_struct(element_code);
            element != nullptr) {
            result.element_is_struct = true;
            result.element_struct = element;
            result.element_type = ValueType::Struct;
            result.element_type_code = element_code;
            result.element_size = 4;
        } else if (const ClassLayout* element_class =
                       ctx.data_layout.find_class(element_code);
                   element_class != nullptr) {
            // W20c3：全局/程序集类元素数组。
            result.element_is_class = true;
            result.element_class = element_class;
            result.element_type = ValueType::Int;
            result.element_type_code = element_code;
            result.element_size = 4;
        } else if (data->array_element_is_component ||
                   support_object_kind(ctx, element_code) ==
                       SupportObjectKind::Component) {
            // 组件型对象元素（LDT_WIN_UNIT）：8B {obj,unit}，非拥有。
            result.element_is_component = true;
            result.element_type = ValueType::Int;
            result.element_type_code = element_code;
            result.element_size = 8;
        }
        return result;
    }
    // W20c2a：类方法内的未限定成员名 → self 对象块 + 偏移。
    if (const StructField* field = find_self_field(ctx, ref->tag);
        field != nullptr) {
        const std::string member_desc =
            "成员 \"" +
            std::string(ast::string_at(ctx.program, field->name)) +
            "\", tag " + std::to_string(field->tag);
        if (!field->is_array) {
            return common::Status::failure(
                "codegen: 下标/数组命令的目标不是数组成员 (" +
                member_desc + ")");
        }
        if (field->array_unsupported) {
            return common::Status::failure(
                member_array_unsupported_message(ctx.program, *field));
        }
        auto path = resolve_member_path_expr(ctx, expr, 0);
        if (!path.ok()) return path.status();
        ArrayRef result;
        result.is_member = true;
        result.has_member_path = true;
        result.member_path = std::move(path.value());
        result.member_tag = field->tag;
        result.is_dynamic = field->is_dynamic;
        result.element_type = field->type;
        result.element_type_code = field->type_code;
        result.element_size = field->array_element_size;
        result.element_is_struct = field->array_element_is_struct;
        result.element_is_component = field->array_element_is_component;
        if (field->array_element_is_struct) {
            result.element_struct =
                ctx.data_layout.find_struct(field->type_code);
            if (result.element_struct == nullptr) {
                return common::Status::failure(
                    "codegen: 成员数组 \"" +
                    std::string(ast::string_at(ctx.program, field->name)) +
                    "\" 的结构元素布局缺失");
            }
        } else if (field->array_element_is_class) {
            result.element_is_class = true;
            result.element_class =
                ctx.data_layout.find_class(field->type_code);
            result.element_type = ValueType::Int;
            if (result.element_class == nullptr) {
                return common::Status::failure(
                    "codegen: 成员数组 \"" +
                    std::string(ast::string_at(ctx.program, field->name)) +
                    "\" 的类元素布局缺失");
            }
        }
        return result;
    }
    // R22-R4：局部 TAG（0x25 空间）在槽/全局/self 字段全部找不到时，
    // 不是数组布局推导失败，而是容器局部声明缺失（杂项_epk.e 的 `Arr`
    // tag 0x250252AB：源码声明已注释，但方法字节码仍引用）。给出可定位的
    // 精确诊断，不合成猜测槽。其它 TAG 空间保留原诊断。
    std::string undeclared = undeclared_local_variable_message(ctx, *ref);
    if (!undeclared.empty()) {
        return common::Status::failure(std::move(undeclared));
    }
    return common::Status::failure(
        "codegen: array variable not in layout");
}

// 链式下标 a[i][j]… 收集：从最外层 Index 沿 expr_a 走到底，条目按源码
// 顺序返回（首维在前）。只允许基址是 RefExpr/Member。
// IndexKind::Call 表示下标是“调用形态的表达式”：parse_e 把 `a[x-1]` 的
// 运算符调用转换成了 Binary/Unary（expr_b 就是该值表达式），emit_e 也按
// 普通值写回（emit_e.cpp Index 分支）。因此这里与 Expr 同等求值，不再
// 拒绝——否则 `交换变量(a[n-1], a[1])` 等合法目标会整体降级。
common::Result<ArrayRef> array_ref_for_index(Context& ctx,
                                             const ast::Expr& expr) {
    auto chain = collect_index_chain(ctx, expr);
    if (!chain.ok()) return chain.status();
    const ast::Expr* base = ast::expr_at(ctx.program, chain.value().base);
    if (base == nullptr) {
        return common::Status::failure(
            "codegen: index base expression is missing");
    }
    return resolve_array_ref(ctx, *base);
}

common::Result<ArrayRef> array_command_ref(Context& ctx, ast::ExprId id) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr ||
        (expr->kind != ast::ExprKind::RefExpr &&
         expr->kind != ast::ExprKind::Member)) {
        return common::Status::failure(
            "codegen: array command requires an array variable");
    }
    auto resolved = resolve_array_ref(ctx, *expr);
    if (!resolved.ok()) return resolved.status();
    return resolved.value();
}

void emit_load_data_dword(Context& ctx, const DataVariable& data,
                          std::uint32_t offset, Reg target) {
    const std::size_t start = ctx.emitter.size();
    ctx.emitter.mov_r32_mem(target, mem_abs(offset));
    ctx.fixups.push_back(ctx.fixup(
        static_cast<std::uint32_t>(start + 2), data.symbol));
}

void emit_store_data_imm32(Context& ctx, const DataVariable& data,
                           std::uint32_t offset, std::uint32_t value) {
    const std::size_t start = ctx.emitter.size();
    ctx.emitter.mov_mem_imm32(mem_abs(offset), value);
    ctx.fixups.push_back(ctx.fixup(
        static_cast<std::uint32_t>(start + 2), data.symbol));
}

void emit_store_data_reg(Context& ctx, const DataVariable& data,
                         std::uint32_t offset, Reg source) {
    const std::size_t start = ctx.emitter.size();
    ctx.emitter.mov_mem_r32(mem_abs(offset), source);
    ctx.fixups.push_back(ctx.fixup(
        static_cast<std::uint32_t>(start + 2), data.symbol));
}

// W20b2：成员数组槽的地址到 target（即保存 4B 块指针的位置）。
// 阶段 1：统一按 MemberPath 寻址，中间嵌套结构成员在步骤里解引用。
// target 不得为 esp；可能改写 target 之外的 edx/ecx（全局根寻址）。
void emit_member_array_slot_address(Context& ctx, const ArrayRef& array,
                                    Reg target) {
    if (array.has_member_path) {
        emit_path_root_storage(ctx, array.member_path, target);
        if (array.member_path.root_block_deref) {
            ctx.emitter.mov_r32_mem(target, mem(target));
        }
        emit_path_steps(ctx, array.member_path, target);
        return;
    }
    ctx.emitter.lea_r32_mem(target, mem(Reg::ebp, array.slot.disp));
}

// 取数组块指针到 target（非 esp）。
void emit_array_block(Context& ctx, const ArrayRef& array, Reg target) {
    if (array.is_member) {
        emit_member_array_slot_address(ctx, array, target);
        ctx.emitter.mov_r32_mem(target, mem(target));
        return;
    }
    if (array.is_global) {
        // 符号已指向槽，偏移为符号相对 0。
        emit_load_data_dword(ctx, *array.data, 0, target);
        return;
    }
    if (array.is_param) {
        // 参数槽 -> 调用方槽 -> 块指针；空指针按空数组。
        const LabelId zero = ctx.emitter.create_label();
        const LabelId done = ctx.emitter.create_label();
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::ebp, array.slot.disp));
        ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.jcc_label(Condition::e, zero);
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::eax));
        ctx.emitter.jmp_label(done);
        ctx.emitter.bind_label(zero);
        ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
        ctx.emitter.bind_label(done);
        if (target != Reg::eax) {
            ctx.emitter.mov_r32_r32(target, Reg::eax);
        }
        return;
    }
    ctx.emitter.mov_r32_mem(target, mem(Reg::ebp, array.slot.disp));
}

// 取“保存块指针的槽地址”到 target：全局为符号地址，数组参数为调用方槽
// 地址，局部为栈槽地址。
void emit_array_slot_address(Context& ctx, const ArrayRef& array,
                             Reg target) {
    if (array.is_member) {
        emit_member_array_slot_address(ctx, array, target);
        return;
    }
    if (array.is_global) {
        emit_data_address(ctx, *array.data, 0, target);
        return;
    }
    if (array.is_param) {
        ctx.emitter.mov_r32_mem(target, mem(Reg::ebp, array.slot.disp));
        return;
    }
    ctx.emitter.lea_r32_mem(target, mem(Reg::ebp, array.slot.disp));
}

void emit_array_store_block(Context& ctx, const ArrayRef& array, Reg source) {
    if (array.is_member) {
        const Reg address =
            source == Reg::ecx ? Reg::edx : Reg::ecx;
        emit_member_array_slot_address(ctx, array, address);
        ctx.emitter.mov_mem_r32(mem(address), source);
        return;
    }
    if (array.is_global) {
        emit_store_data_reg(ctx, *array.data, 0, source);
        return;
    }
    if (array.is_param) {
        // 调用方槽地址恒非空（省略的可空实参也会传临时槽）。
        ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::ebp, array.slot.disp));
        ctx.emitter.mov_mem_r32(mem(Reg::ecx), source);
        return;
    }
    ctx.emitter.mov_mem_r32(mem(Reg::ebp, array.slot.disp), source);
}

// W20b1：取 econst 中默认空数组头 {nDims=1, dim[0]=0} 的地址到 target。
// 常量头落 econst（受 _krnl_MFree 常量保护区覆盖），方法内只生成一份。
// 与 ECL §3.3 一致：清除后的数组变量不是 0/悬空，而是指向该常量头；
// 后续 加入成员 由 MOtherHelp(2) 克隆成可写堆块。
void emit_array_owned_load(Context& ctx, const ArrayRef& array, Reg target) {
    if (array.is_member) {
        // 阶段 2b：成员数组的块恒由本程序分配（构造期/重定义/克隆），
        // “槽非 0”即 owned。返回值按布尔使用（加入成员据此决定是否
        // 走 _krnl_MRealloc 快速路径）。
        emit_array_block(ctx, array, target);
        return;
    }
    if (array.is_global) {
        emit_load_data_dword(ctx, *array.data,
                             array.data->array_owned_offset, target);
        return;
    }
    if (array.is_param) {
        // W20c3b：优先读调用方所有权标志（隐藏实参地址）；调用方未提供
        // （数组字面量/省略实参）时退回本次调用私有的标志。
        const LabelId fallback = ctx.emitter.create_label();
        const LabelId done = ctx.emitter.create_label();
        ctx.emitter.mov_r32_mem(
            Reg::ecx, mem(Reg::ebp, array.slot.array_owner_disp));
        ctx.emitter.test_r32_r32(Reg::ecx, Reg::ecx);
        ctx.emitter.jcc_label(Condition::e, fallback);
        ctx.emitter.mov_r32_mem(target, mem(Reg::ecx));
        ctx.emitter.jmp_label(done);
        ctx.emitter.bind_label(fallback);
        ctx.emitter.mov_r32_mem(
            target, mem(Reg::ebp, array.slot.array_owned_disp));
        ctx.emitter.bind_label(done);
        return;
    }
    ctx.emitter.mov_r32_mem(
        target, mem(Reg::ebp, array.slot.array_owned_disp));
}

void emit_array_owned_set(Context& ctx, const ArrayRef& array,
                          std::uint32_t value) {
    if (array.is_member) return;  // 成员数组无独立所有权标志
    if (array.is_global) {
        emit_store_data_imm32(ctx, *array.data,
                              array.data->array_owned_offset, value);
        return;
    }
    ctx.emitter.mov_mem_imm32(
        mem(Reg::ebp, array.slot.array_owned_disp), value);
    if (array.is_param) {
        // 同步调用方标志（地址为 0 时只保留本次调用的私有标志）。
        const LabelId done = ctx.emitter.create_label();
        ctx.emitter.mov_r32_mem(
            Reg::ecx, mem(Reg::ebp, array.slot.array_owner_disp));
        ctx.emitter.test_r32_r32(Reg::ecx, Reg::ecx);
        ctx.emitter.jcc_label(Condition::e, done);
        ctx.emitter.mov_mem_imm32(mem(Reg::ecx), value);
        ctx.emitter.bind_label(done);
    }
}

// W20b1：清除/重定义后把数组变量槽重置为 econst 默认空数组头（ECL §3.3）。
// 数组参数写回调用方槽并清私有 owned；全局/局部槽同形。成员数组同样写
// econst 空头（不是 0）：ECL `清除数组` 把成员数组变为“单维 0 成员数组”，
// 槽内仍是有效块指针；`加入成员` 对结构元素做深拷贝时按源头克隆出空块，
// 槽 0 会复制成 NULL，ECL 编译的 EPK 取数组成员数/数组命令行会解引用。
// 修复依据：tmp/dynarr-probe（ECL 清除数组(x.b)→加入成员 后 g[1].b 非 0，
// ecxx 修复前为 0）；真实样本 system_event.epk code+0x2ff488 AV。
void emit_array_reset_empty(Context& ctx, const ArrayRef& array) {
    if (array.is_member) {
        emit_member_array_slot_address(ctx, array, Reg::ecx);
        emit_empty_array_constant(ctx, Reg::eax);
        ctx.emitter.mov_mem_r32(mem(Reg::ecx), Reg::eax);
        return;
    }
    emit_empty_array_constant(ctx, Reg::eax);
    emit_array_store_block(ctx, array, Reg::eax);
    emit_array_owned_set(ctx, array, 0);
}

common::Status emit_array_element_address(Context& ctx,
                                          const ast::Expr& expr,
                                          Reg target) {
    auto found = array_ref_for_index(ctx, expr);
    if (!found.ok()) return found.status();
    return emit_array_element_address(ctx, expr, target, found.value());
}

common::Status emit_array_element_address(Context& ctx,
                                          const ast::Expr& expr,
                                          Reg target, const ArrayRef& array) {
    auto chain = collect_index_chain(ctx, expr);
    if (!chain.ok()) return chain.status();
    const std::uint32_t element_size = array.element_size;
    const std::vector<IndexTerm>& terms = chain.value().terms;
    const std::size_t depth = terms.size();
    if (depth == 0) {
        return common::Status::failure(
            "codegen: array index expression is missing");
    }

    // 1) 按源码顺序求值并压栈（最后一维在栈顶）。表达式求值期间不占用
    //    edx 作为块指针，避免被下标表达式自身的数组访问改写。
    for (const IndexTerm& term : terms) {
        if (term.is_const) {
            ctx.emitter.push_imm32(term.constant);
            continue;
        }
        if (auto status = emit_expr(ctx, term.expr, 0); !status.ok()) {
            return status;
        }
        // 任何数值下标（含 float）在消费点转成整数。
        emit_value_to_int(ctx, type_of(ctx, term.expr));
        ctx.emitter.push_r32(Reg::eax);
    }

    // 2) 取块指针到 edx；空块按 ECL 报运行期错误后终止。
    emit_array_block(ctx, array, Reg::edx);
    const LabelId has_block = ctx.emitter.create_label();
    ctx.emitter.test_r32_r32(Reg::edx, Reg::edx);
    ctx.emitter.jcc_label(Condition::ne, has_block);
    emit_empty_array_access_error(ctx);
    ctx.emitter.bind_label(has_block);

    // 3) 链式下标深度必须等于运行期 nDims。
    if (depth > 1) {
        ctx.emitter.cmp_mem_imm32(mem(Reg::edx),
                                  static_cast<std::uint32_t>(depth));
        const LabelId depth_ok = ctx.emitter.create_label();
        ctx.emitter.jcc_label(Condition::e, depth_ok);
        emit_empty_array_access_error(ctx);
        ctx.emitter.bind_label(depth_ok);
    }

    // 4) 行主序 Horner（edx = 块，eax = 线性下标，ecx = 当前维临时）。
    //    栈内下标按源码顺序压入（idx0 在最高地址），按 esp 偏移正向取用：
    //      acc = idx0-1
    //      acc = acc*dim[k] + (idx[k]-1)        k = 1..depth-1
    //    逐维越界检查 idx-1 < dim[k]（无符号比较同时拒绝负数下标）。
    ctx.emitter.mov_r32_mem(
        Reg::eax, mem(Reg::esp, 4 * static_cast<std::int32_t>(depth - 1)));
    ctx.emitter.dec_r32(Reg::eax);
    // 第一维越界检查：
    //   * depth == 1 是 ECL 的“平坦下标”语义——下标范围是**全部维度的
    //     总元素数**（各维乘积），不是 dim[0]。因此多维数组 `b[12]`（2,2,3）
    //     合法，`b[13]` 越界；真正的一维数组总元素数就是 dim[0]，`a[9]`
    //     （维长 3）仍报 code 1。
    //   * depth > 1 时第 k 维分别检查 idx-1 < dim[k]（下面循环）。
    // ECL 实测（w20a_multi_dim：b=9,3；docs/reference/member-arrays.md）。
    if (depth == 1) {
        const LabelId total_ok = ctx.emitter.create_label();
        // product = dim[0]*...*dim[nDims-1]；用 esi/edi 暂存并保持。
        ctx.emitter.push_r32(Reg::esi);
        ctx.emitter.push_r32(Reg::edi);
        ctx.emitter.mov_r32_mem(Reg::esi, mem(Reg::edx));  // nDims
        ctx.emitter.lea_r32_mem(Reg::edi, mem(Reg::edx, 4));
        ctx.emitter.mov_r32_imm32(Reg::ecx, 1);
        const LabelId loop = ctx.emitter.create_label();
        const LabelId loop_done = ctx.emitter.create_label();
        ctx.emitter.bind_label(loop);
        ctx.emitter.test_r32_r32(Reg::esi, Reg::esi);
        ctx.emitter.jcc_label(Condition::e, loop_done);
        ctx.emitter.imul_r32_mem(Reg::ecx, mem(Reg::edi));
        ctx.emitter.add_r32_imm32(Reg::edi, 4);
        ctx.emitter.dec_r32(Reg::esi);
        ctx.emitter.jmp_label(loop);
        ctx.emitter.bind_label(loop_done);
        ctx.emitter.pop_r32(Reg::edi);
        ctx.emitter.pop_r32(Reg::esi);
        ctx.emitter.cmp_r32_r32(Reg::eax, Reg::ecx);
        ctx.emitter.jcc_label(Condition::b, total_ok);
        emit_empty_array_access_error(ctx);
        ctx.emitter.bind_label(total_ok);
    } else {
        ctx.emitter.cmp_r32_mem(Reg::eax, mem(Reg::edx, 4));
        const LabelId first_ok = ctx.emitter.create_label();
        ctx.emitter.jcc_label(Condition::b, first_ok);
        emit_empty_array_access_error(ctx);
        ctx.emitter.bind_label(first_ok);
    }
    for (std::size_t k = 1; k < depth; ++k) {
        ctx.emitter.imul_r32_mem(
            Reg::eax,
            mem(Reg::edx, static_cast<std::int32_t>(4 + 4 * k)));
        ctx.emitter.mov_r32_mem(
            Reg::ecx,
            mem(Reg::esp,
                4 * static_cast<std::int32_t>(depth - 1 - k)));
        ctx.emitter.dec_r32(Reg::ecx);
        ctx.emitter.cmp_r32_mem(
            Reg::ecx,
            mem(Reg::edx, static_cast<std::int32_t>(4 + 4 * k)));
        const LabelId dim_ok = ctx.emitter.create_label();
        ctx.emitter.jcc_label(Condition::b, dim_ok);
        emit_empty_array_access_error(ctx);
        ctx.emitter.bind_label(dim_ok);
        ctx.emitter.add_r32_r32(Reg::eax, Reg::ecx);
    }
    ctx.emitter.add_r32_imm32(
        Reg::esp, 4 * static_cast<std::uint32_t>(depth));

    // 5) 数据区起点 = 块 + 4 + 4*nDims；加线性下标 * 元素宽。
    ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::edx));  // nDims
    ctx.emitter.lea_r32_mem(Reg::edx, mem(Reg::edx, Reg::ecx, 4, 4));
    ctx.emitter.imul_r32_r32_imm32(Reg::eax, Reg::eax, element_size);
    ctx.emitter.add_r32_r32(Reg::edx, Reg::eax);
    if (target != Reg::edx) {
        ctx.emitter.mov_r32_r32(target, Reg::edx);
    }
    return {};
}

// 阶段 2c：数组元素读/写按紧凑宽度分派（ECL 实测语义）：
//   读：1B movzx（零扩展，300→44、-1→255）、2B movsx（符号扩展，
//       70000→4464、65535→-1）、8B x87、4B 原样（文本/指针/小数同 4B）。
//   写：1B 低字节、2B 低字、4B 原样；8B 由调用方走 x87。
// 小数元素的 4B 原样读写就是 float32 位（不进 x87，保持原生表达式约定）。
void emit_array_element_load(Context& ctx, const ArrayRef& array,
                             Reg address) {
    if (array.element_type == ValueType::Long ||
        array.element_type == ValueType::Statement) {
        // R13-1/C90-1a：8B 元素（长整数/语句型）按 EDX:EAX 载入。
        // address 可能是 edx，先转存到 ecx。
        ctx.emitter.mov_r32_r32(Reg::ecx, address);
        ctx.emitter.mov_r32_mem(Reg::eax, mem(Reg::ecx));
        ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::ecx, 4));
        return;
    }
    if (array.element_size == 8) {
        ctx.emitter.fld_mem64(mem(address));
        return;
    }
    if (array.element_size == 1) {
        ctx.emitter.movzx_r32_m8(Reg::eax, mem(address));
        return;
    }
    if (array.element_size == 2) {
        ctx.emitter.movsx_r32_m16(Reg::eax, mem(address));
        return;
    }
    ctx.emitter.mov_r32_mem(Reg::eax, mem(address));
}

// 整数值在 eax；address 不得为 eax。
void emit_array_element_store_int(Context& ctx, const ArrayRef& array,
                                  Reg address) {
    if (array.element_size == 1) {
        ctx.emitter.mov_m8_r8(mem(address), Reg8::al);
        return;
    }
    if (array.element_size == 2) {
        ctx.emitter.mov_m16_r16(mem(address), Reg16::ax);
        return;
    }
    ctx.emitter.mov_mem_r32(mem(address), Reg::eax);
}

// W20c4：b[i] 的单字节地址（1 基）。不做越界检查（ECL 对字节集下标
// 越界同样没有编译期诊断；本版风险记录在任务回报）。
common::Status emit_byteset_element_address(Context& ctx,
                                            const ast::Expr& expr,
                                            Reg target) {
    if (auto status = emit_expr(ctx, expr.expr_a, 0); !status.ok()) {
        return status;
    }
    const auto kind = static_cast<ast::IndexKind>(expr.u8a);
    if (kind == ast::IndexKind::Const) {
        ctx.emitter.add_r32_imm32(
            Reg::eax, kBinHeaderSize + (expr.u32a - 1u));
        if (target != Reg::eax) {
            ctx.emitter.mov_r32_r32(target, Reg::eax);
        }
        return {};
    }
    if (expr.expr_b == 0) {
        return common::Status::failure(
            "codegen: byteset index expression is missing");
    }
    ctx.emitter.push_r32(Reg::eax);  // 块指针
    if (auto status = emit_expr(ctx, expr.expr_b, 0); !status.ok()) {
        return status;
    }
    emit_value_to_int(ctx, type_of(ctx, expr.expr_b));
    ctx.emitter.pop_r32(Reg::edx);
    ctx.emitter.dec_r32(Reg::eax);
    ctx.emitter.add_r32_r32(Reg::eax, Reg::edx);
    ctx.emitter.add_r32_imm32(Reg::eax, kBinHeaderSize);
    if (target != Reg::eax) {
        ctx.emitter.mov_r32_r32(target, Reg::eax);
    }
    return {};
}

// W20c4：取字节集长度内联读 +4；0 指针按长度 0（未赋值局部）。
// 字节集实参是消费点：Owned 临时块读完长度后由调用方释放。
common::Status emit_byteset_length(Context& ctx, const ast::Range& args) {
    if (args.count != 1 ||
        args.begin + args.count >
            ctx.program.arena.expr_children.size()) {
        return common::Status::failure(
            "codegen: 取字节集长度 requires one argument");
    }
    const ast::ExprId argument =
        ctx.program.arena.expr_children[args.begin];
    const ast::Expr* arg = ast::expr_at(ctx.program, argument);
    if (arg == nullptr) {
        return common::Status::failure(
            "codegen: 取字节集长度 argument is missing");
    }
    if (arg->kind == ast::ExprKind::Array) {
        if (auto status = emit_byteset_literal(ctx, *arg); !status.ok()) {
            return status;
        }
    } else {
        if (auto status = emit_expr(ctx, argument, 0); !status.ok()) {
            return status;
        }
        // C10-3：通用型实参进入字节集消费点：校验 dt==0x80000005（错误码
        // 5），合法值按块指针参与，并按所有权在读完长度后释放临时块。
        // 必须清除 expr_all_valid，否则外层赋值会把长度值再按 ALL 分派
        // （实测：`n＝取字节集长度(ALL())` 触发 MReportError(2)）。
        if (ctx.expr_all_valid) emit_all_as_byteset(ctx);
    }
    const BinOwner owner = ctx.expr_bin_owner;
    const LabelId zero = ctx.emitter.create_label();
    const LabelId done = ctx.emitter.create_label();
    ctx.emitter.test_r32_r32(Reg::eax, Reg::eax);
    ctx.emitter.jcc_label(Condition::e, zero);
    ctx.emitter.mov_r32_mem(Reg::edx, mem(Reg::eax, 4));  // 长度
    ctx.emitter.push_r32(Reg::edx);
    if (owner == BinOwner::Owned) {
        emit_bin_free_eax(ctx);  // eax 仍为块首
    }
    ctx.emitter.pop_r32(Reg::eax);
    ctx.emitter.jmp_label(done);
    ctx.emitter.bind_label(zero);
    ctx.emitter.xor_r32_r32(Reg::eax, Reg::eax);
    ctx.emitter.bind_label(done);
    ctx.expr_bin_owner = BinOwner::None;
    return {};
}

// W20c3a：求左值实参的数据地址（变量/成员/下标），用于参考参数。
// target 不得为 esp；中间可能改写 edx。
common::Status emit_lvalue_address(Context& ctx, ast::ExprId id, Reg target) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr) {
        return common::Status::failure(
            "codegen: reference argument is not an expression");
    }
    if (expr->kind == ast::ExprKind::Index) {
        // 数组优先：字节集数组元素类型码同样是 kDtBin，先按数组解析。
        auto array = array_ref_for_index(ctx, *expr);
        if (!array.ok()) {
            // R22-R4：字节集元素 `b[i]` 作 `参考` 实参。emit_expr 的 Index
            // 分支已有同一回退；参考实参取址此前缺少该分支，web.e 的
            // `JBEC_交换变量_asm(data[i], data[j])` 因此报
            // “index/array command base is not an array variable”。
            auto base_code = expression_type_code(ctx, expr->expr_a, 0);
            if (base_code.ok() && is_binary_type_code(base_code.value())) {
                if (auto status = emit_byteset_element_address(
                        ctx, *expr, Reg::edx);
                    !status.ok()) {
                    return status;
                }
                if (target != Reg::edx) {
                    ctx.emitter.mov_r32_r32(target, Reg::edx);
                }
                return {};
            }
            return array.status();
        }
        // emit_array_element_address 在“下标为表达式”路径里用 target 暂存
        // 块指针，再 pop 下标到 eax；target 不能是 eax，否则块指针被覆盖。
        // 数组根已在上方解析（含字节集回退判据），这里复用避免重复解析。
        if (auto status = emit_array_element_address(
                ctx, *expr, Reg::edx, array.value());
            !status.ok()) {
            return status;
        }
        if (target != Reg::edx) {
            ctx.emitter.mov_r32_r32(target, Reg::edx);
        }
        return {};
    }
    auto lvalue = resolve_lvalue(ctx, id);
    if (!lvalue.ok()) return lvalue.status();
    const LValue& value = lvalue.value();
    // 成员（含嵌套结构成员/类成员/未限定 self 成员）：统一走 MemberPath。
    if (value.member_expr != 0) {
        return emit_storage_address(ctx, id, target, 0);
    }
    if (value.is_global) {
        emit_data_address(ctx, *value.data, 0, target);
        return {};
    }
    if (value.is_struct) {
        // 批 3e：ECL OBJ 实测（tmp/b3e/probe-structref.dis 401114/40111d）
        // 结构按参考传出时压“4B 槽地址”，不是块首。局部/全局/成员结构
        // 槽在本方法帧/数据区；结构参数槽内已是调用方槽地址，直接转发。
        // 参考 通用型 接收结构实参也走同一 ABI。
        if (value.slot.is_struct_param) {
            ctx.emitter.mov_r32_mem(target, mem(Reg::ebp, value.slot.disp));
        } else {
            ctx.emitter.lea_r32_mem(target, mem(Reg::ebp, value.slot.disp));
        }
        return {};
    }
    if (value.slot.is_class_param) {
        // W20c2（本批）：类参数槽内已是调用方对象指针槽地址；再按类参数
        // 传出时直接转发该地址（与结构参数一致）。
        ctx.emitter.mov_r32_mem(target, mem(Reg::ebp, value.slot.disp));
        return {};
    }
    if (value.slot.is_class) {
        // 局部类变量的“对象指针槽地址”即槽本身（类参数实参 ABI）。
        ctx.emitter.lea_r32_mem(target, mem(Reg::ebp, value.slot.disp));
        return {};
    }
    if (value.slot.is_reference) {
        // 参考参数再按参考传出：槽内已是调用方数据地址。
        ctx.emitter.mov_r32_mem(target, mem(Reg::ebp, value.slot.disp));
        return {};
    }
    ctx.emitter.lea_r32_mem(target, mem(Reg::ebp, value.slot.disp));
    return {};
}

// ---------- W20c1 阶段 0/1：统一变量路径与取地址 ----------
//
// 目标（docs/reference/nested-struct-plan.md §3）：把“值存储地址”与
// “结构块地址”收敛为一套 MemberPath + 两个发射器。
//
// 不变量（阶段 1/2/3：嵌套结构成员与顶层结构变量都是 4B 指针槽）：
//   storage(变量/成员/元素) = 值的存储地址；结构变量/成员的 storage 是
//     它的 4B 指针槽地址（与 ECL 的 取变量数据地址 语义一致）；
//   block(结构值)           = 结构块首 = [storage]（再解引用一次）。
// 类对象块、结构参数的 storage 分别是 4B 槽地址 / 调用方 4B 槽地址。

// 根存储地址（不含步骤）。
common::Result<MemberPath> resolve_member_path(Context& ctx, ast::ExprId id,
                                               std::uint32_t depth) {
    if (depth > kMaxDepth) {
        return common::Status::failure(
            "codegen: member chain nesting exceeds 512");
    }
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr) {
        return common::Status::failure(
            "codegen: address expression is missing");
    }
    auto result = resolve_member_path_expr(ctx, *expr, depth);
    if (!result.ok() &&
        result.status().message().find("address base variable") !=
            std::string::npos) {
    }
    return result;
}

common::Status emit_storage_address(Context& ctx, ast::ExprId id,
                                    Reg target, std::uint32_t depth) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr) {
        return common::Status::failure(
            "codegen: address expression is missing");
    }
    if (expr->kind == ast::ExprKind::Index) {
        // emit_array_element_address 内部用 edx 暂存块指针，target 不能
        // 是 eax；统一走 edx 再转存。
        if (auto status =
                emit_array_element_address(ctx, *expr, Reg::edx);
            !status.ok()) {
            return status;
        }
        if (target != Reg::edx) {
            ctx.emitter.mov_r32_r32(target, Reg::edx);
        }
        return {};
    }
    if (expr->kind != ast::ExprKind::RefExpr &&
        expr->kind != ast::ExprKind::Member) {
        return common::Status::failure(
            "codegen: 取变量地址/取变量数据地址 的实参必须是变量、成员或"
            "数组元素");
    }
    // D25：`arr[i].member` 的存储地址含运行期下标，静态 MemberPath 无法
    // 表达；emit_member_address 逐级求址（元素块由 Index 根解引用）。
    if (expr->kind == ast::ExprKind::Member &&
        member_chain_has_index(ctx.program, id)) {
        return emit_member_address(ctx, *expr, target, depth);
    }
    auto path = resolve_member_path(ctx, id, depth);
    if (!path.ok()) return path.status();
    emit_path_root_storage(ctx, path.value(), target);
    // 有成员步骤时才需要“槽 → 块”的根解引用；根变量本身的 storage
    // 就是它的槽地址（类变量/结构参数与 ECL 的取变量地址语义一致）。
    if (!path.value().steps.empty() && path.value().root_block_deref) {
        ctx.emitter.mov_r32_mem(target, mem(target));
    }
    emit_path_steps(ctx, path.value(), target);
    return {};
}

// 结构值的块首地址 → target。阶段 3：结构变量/成员/参数的 storage 是
// 4B 指针槽，块首 = [storage]；嵌套结构成员由 value_indirect 打开。
// 阶段 0 的取地址命令只需要 storage；本函数供成员链寻址复用。
void emit_array_data_address(Context& ctx, const ArrayRef& array,
                             Reg target) {
    const LabelId empty = ctx.emitter.create_label();
    const LabelId done = ctx.emitter.create_label();
    emit_array_block(ctx, array, Reg::edx);
    ctx.emitter.test_r32_r32(Reg::edx, Reg::edx);
    ctx.emitter.jcc_label(Condition::e, empty);
    ctx.emitter.mov_r32_mem(Reg::ecx, mem(Reg::edx));
    ctx.emitter.lea_r32_mem(target, mem(Reg::edx, Reg::ecx, 4, 4));
    ctx.emitter.jmp_label(done);
    ctx.emitter.bind_label(empty);
    ctx.emitter.mov_r32_imm32(target, 0);
    ctx.emitter.bind_label(done);
}

// 实参是否是数组变量（不是下标）。只做形态判定，不产生代码。
// B100-T9：数值算术非左值表达式（bit16 接收变量/数组地址的临时值）。
bool is_temp_lvalue_numeric_expr(Context& ctx, ast::ExprId id,
                                 ValueType* out_type) {
    const ast::Expr* expr = ast::expr_at(ctx.program, id);
    if (expr == nullptr ||
        (expr->kind != ast::ExprKind::Binary &&
         expr->kind != ast::ExprKind::Unary)) {
        return false;
    }
    const ValueType type = type_of(ctx, id);
    switch (type) {
        case ValueType::Int:
        case ValueType::Double:
        case ValueType::Float:
        case ValueType::Long:
            break;
        default:
            return false;
    }
    if (out_type != nullptr) *out_type = type;
    return true;
}

common::Result<bool> expression_is_array_variable(Context& ctx,
                                                  const ast::Expr& expr) {
    if (expr.kind == ast::ExprKind::RefExpr) {
        const ast::Ref* ref = ast::ref_at(ctx.program, expr.ref);
        if (ref == nullptr || ref->kind != ast::RefKind::Variable) {
            return false;
        }
        if (const VariableSlot* slot = find_slot(ctx, ref->tag);
            slot != nullptr) {
            return slot->is_array;
        }
        if (const DataVariable* data = find_data(ctx, ref->tag);
            data != nullptr) {
            return data->is_array;
        }
        if (const StructField* field = find_self_field(ctx, ref->tag);
            field != nullptr) {
            return field->is_array;
        }
        return false;
    }
    if (expr.kind == ast::ExprKind::Member) {
        auto member = resolve_member_info(ctx, expr, 0);
        if (!member.ok()) return member.status();
        return member.value().field->is_array;
    }
    return false;
}

// spec `取变量地址` / `取变量数据地址` 的内联发射，结果在 eax（整数）。
//   data=false（取变量地址）：所有左值都返回其存储槽地址；数组返回槽
//     地址（局部栈槽/全局符号/数组参数的调用方槽）。
//   data=true（取变量数据地址）：
//     数组变量 → 元素区首地址；文本/字节集 → 槽内数据指针；
//     其它（标量/结构/成员/数组元素）→ 存储地址。
// 字节集块的“数据地址” = 块 + 8；空块（NULL）保持 0。
// （`取变量数据地址(字节集)` 与 DLL 字节集参数使用同一数据指针语义。）
void emit_binary_data_pointer(Context& ctx, Reg reg) {
    X86Emitter& e = ctx.emitter;
    const LabelId zero = e.create_label();
    const LabelId done = e.create_label();
    e.test_r32_r32(reg, reg);
    e.jcc_label(Condition::e, zero);
    e.add_r32_imm32(reg, kBinHeaderSize);
    e.jmp_label(done);
    e.bind_label(zero);
    e.xor_r32_r32(reg, reg);
    e.bind_label(done);
}

}  // namespace detail
}  // namespace ecxx::codegen
