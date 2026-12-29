#include "cli/cli_internal.h"

namespace ecxx::cli {


// ---------- 0x0D 外部易包映射重建（B18 C18-4） ----------
//
// 源 `.e` 的 0x0D 全 0 时，按 0x0C 模块记录中 EPK 依赖（space.tag>>24==4）
// 的区间从依赖 `.ec` 的 0x0D 复制易包名：区间首 TAG low24 + k 对应依赖
// 方法表第 k 条的 0x0D 名。依赖缺失/格式不符/count 不符/源方法 TAG 找不到
// 一律报错，不猜。

bool epk_path_is_absolute(std::string_view path) {
    if (path.size() >= 2 && path[1] == ':') return true;
    return !path.empty() && (path.front() == '\\' || path.front() == '/');
}


std::string strip_epk_dollar(std::string_view path) {
    std::size_t begin = 0;
    while (begin < path.size() && path[begin] == '$') ++begin;
    return std::string(path.substr(begin));
}


// 依赖路径：`$` 前缀去掉；绝对路径直接用；相对路径先相对 `.e` 所在目录，
// 再退回当前目录。找不到返回空串。
std::string resolve_epk_dependency(const std::string& e_directory,
                                   std::string_view spec) {
    const std::string raw = strip_epk_dollar(spec);
    if (raw.empty()) return {};
    if (epk_path_is_absolute(raw)) {
        return common::path_exists(raw) ? raw : std::string();
    }
    if (!e_directory.empty()) {
        std::string candidate = common::path_join(e_directory, raw);
        if (common::path_exists(candidate)) return candidate;
    }
    if (common::path_exists(raw)) return raw;
    return {};
}


common::Status parse_epk_names(std::span<const std::uint8_t> data,
                               std::size_t method_count,
                               std::vector<std::string>& names,
                               const std::string& module_name,
                               const std::string& path) {
    const auto failure = [&](std::string message) {
        return common::Status::failure("模块 \"" + module_name + "\" 依赖 " +
                                       path + " 的 0x0D 格式不合法: " +
                                       std::move(message));
    };
    names.clear();
    names.reserve(method_count);
    std::size_t position = 0;
    for (std::size_t i = 0; i < method_count; ++i) {
        if (data.size() - position < 4) {
            return failure("方法表在段中途耗尽（第 " + std::to_string(i) +
                           " 条）");
        }
        std::uint32_t length = 0;
        for (int shift = 0; shift < 32; shift += 8) {
            length |= static_cast<std::uint32_t>(
                          data[position + static_cast<std::size_t>(shift / 8)])
                      << shift;
        }
        position += 4;
        if (length > data.size() - position) {
            return failure("易包名长度越过段尾");
        }
        const std::string_view raw(
            reinterpret_cast<const char*>(data.data() + position), length);
        if (length != 0) {
            auto utf8 = common::gbk_to_utf8(raw);
            if (!utf8.ok()) {
                return failure("易包名 GBK 解码失败: " +
                               utf8.status().message());
            }
            names.push_back(utf8.take());
        } else {
            names.emplace_back();
        }
        position += length;
    }
    if (position != data.size()) {
        return failure("尾部有多余字节 " +
                       std::to_string(data.size() - position));
    }
    return {};
}


common::Result<std::vector<std::string>> rebuild_epk_method_names(
    const std::string& e_path, const model::ProgramSegment& program,
    const model::ModuleInfo& info) {
    std::vector<std::string> names(program.methods.size());
    std::unordered_map<std::uint32_t, std::size_t> methods_by_low;
    methods_by_low.reserve(program.methods.size() * 2 + 1);
    for (std::size_t i = 0; i < program.methods.size(); ++i) {
        methods_by_low.emplace(program.methods[i].tag & 0xFFFFFFu, i);
    }
    const std::string e_directory = project_directory(e_path);

    for (const model::ModuleRecord& module : info.modules.modules) {
        for (const model::ModuleSpace& space : module.spaces) {
            if ((space.tag >> 24) != 0x04u) continue;
            const std::string raw_path = strip_epk_dollar(module.path);
            const bool external = epk_path_is_absolute(raw_path);
            const std::string resolved =
                resolve_epk_dependency(e_directory, module.path);
            if (resolved.empty()) {
                if (external) {
                    return common::Status::failure(
                        "模块 \"" + module.name + "\" 依赖缺失: " +
                        module.path);
                }
                // `$` 项目内联模块：实现已在 `.e`，缺文件不影响 EPK 映射。
                continue;
            }
            auto dependency_bytes = common::read_all(resolved);
            if (!dependency_bytes.ok()) {
                return common::Status::failure(
                    "模块 \"" + module.name + "\" 依赖读取失败 " + resolved +
                    ": " + dependency_bytes.status().to_string());
            }
            container::Container dependency;
            if (auto status = dependency.parse_buffer(
                    dependency_bytes.take());
                !status.ok()) {
                return common::Status::failure(
                    "模块 \"" + module.name + "\" 依赖 " + resolved +
                    " 解析失败: " + status.to_string());
            }
            const std::size_t program_index =
                find_segment(dependency, model::kProgramSegmentTypeTag);
            if (program_index == dependency.segment_count()) {
                return common::Status::failure(
                    "模块 \"" + module.name + "\" 依赖 " + resolved +
                    " 缺少程序段 0x300");
            }
            auto dependency_program_result =
                model::ProgramSegment::parse(dependency.data(program_index));
            if (!dependency_program_result.ok()) {
                return common::Status::failure(
                    "模块 \"" + module.name + "\" 依赖 " + resolved +
                    " 程序段解析失败: " +
                    dependency_program_result.status().to_string());
            }
            const model::ProgramSegment& dependency_program =
                dependency_program_result.value();
            const std::size_t epkg_index =
                find_segment(dependency, 0x0D007319u);
            if (epkg_index == dependency.segment_count()) continue;
            std::vector<std::string> dependency_names;
            if (auto status = parse_epk_names(
                    dependency.data(epkg_index),
                    dependency_program.methods.size(), dependency_names,
                    module.name, resolved);
                !status.ok()) {
                return status;
            }
            bool any_named = false;
            for (const std::string& name : dependency_names) {
                if (!name.empty()) {
                    any_named = true;
                    break;
                }
            }
            if (!any_named) continue;  // 普通模块依赖：0x0D 全本地
            if (space.count != dependency_program.methods.size()) {
                return common::Status::failure(
                    "模块 \"" + module.name + "\" 的 0x0D 区间无法唯一映射: "
                    "count=" + std::to_string(space.count) +
                    " 依赖方法数=" +
                    std::to_string(dependency_program.methods.size()) +
                    " 路径=" + resolved);
            }
            for (std::uint32_t k = 0; k < space.count; ++k) {
                const std::uint32_t low = (space.tag & 0xFFFFFFu) + k;
                if (low > 0xFFFFFFu) {
                    return common::Status::failure(
                        "模块 \"" + module.name + "\" 方法 TAG 区间溢出");
                }
                const auto found = methods_by_low.find(low);
                if (found == methods_by_low.end()) {
                    return common::Status::failure(
                        "模块 \"" + module.name +
                        "\" 方法 TAG 0x" + hex_u32((low | 0x04000000u)) +
                        " 在源工程中不存在");
                }
                const std::string& name = dependency_names[k];
                if (name.empty()) {
                    return common::Status::failure(
                        "模块 \"" + module.name + "\" 依赖 " + resolved +
                        " 的第 " + std::to_string(k) +
                        " 条易包方法名为空，无法映射");
                }
                std::string& target = names[found->second];
                if (!target.empty() && target != name) {
                    return common::Status::failure(
                        "模块 \"" + module.name +
                        "\" 方法 TAG 重复映射到不同易包名: " + target +
                        " / " + name);
                }
                target = name;
            }
        }
    }
    return names;
}


// ---------- S3/S4：U→F 索引重映射（r31-ec-s3.md §3/§7） ----------


// 短名 → 库索引空间 U 下标（大小写不敏感，口径同 module_ec_limits）。
std::optional<std::size_t> module_ec_space_index(
    std::span<const codegen::ModuleEcLibrarySource> space,
    std::string_view short_name) {
    if (short_name.empty()) return std::nullopt;
    const std::string wanted = common::ascii_lower_copy(short_name);
    for (std::size_t i = 0; i < space.size(); ++i) {
        if (common::ascii_lower_copy(space[i].short_name) == wanted) return i;
    }
    return std::nullopt;
}


// 类型码高 16 位 → U 下标。基础类型（0x8000 段）/0/0x4000+ 模块私有类型
// 单独处理；0x4000+ 按 program.module_libraries 短名归并回 U（r31 §7 步 4）。
std::optional<std::size_t> module_ec_type_space_index(
    const ast::Program& program,
    std::span<const codegen::ModuleEcLibrarySource> space,
    std::uint32_t code) {
    constexpr std::uint32_t kArrayFlag = 0x20000000u;
    constexpr std::uint32_t kBasicBase = 0x80000000u;
    constexpr std::uint32_t kModuleBase = 0x4000u;
    const std::uint32_t bare = code & ~kArrayFlag;
    if (bare == 0 || (bare & kBasicBase) != 0) return std::nullopt;
    const std::uint32_t high = (bare >> 16) & 0xFFFFu;
    if (high == 0) return std::nullopt;
    if (high >= kModuleBase) {
        const std::size_t module_index = high - kModuleBase;
        if (module_index >= program.module_libraries.size()) {
            return std::nullopt;
        }
        return module_ec_space_index(
            space, ast::string_at(program,
                                  program.module_libraries[module_index]));
    }
    return static_cast<std::size_t>(high - 1);
}


// 库索引（U）→ F 下标；越界/已删除返回空。
std::optional<std::uint16_t> module_ec_final_index(
    std::span<const std::int32_t> map, std::size_t space_index) {
    if (space_index >= map.size()) return std::nullopt;
    const std::int32_t final_index = map[space_index];
    if (final_index < 0 || final_index > 0xFFFE) return std::nullopt;
    return static_cast<std::uint16_t>(final_index);
}


// 类型码（VarDecl/ret/DLL/成员 u32a）→ F 类型码；无法映射时原样返回。
std::uint32_t remap_module_ec_type_code(
    const ast::Program& program,
    std::span<const codegen::ModuleEcLibrarySource> space,
    std::span<const std::int32_t> map, std::uint32_t code) {
    const std::optional<std::size_t> u =
        module_ec_type_space_index(program, space, code);
    if (!u) return code;
    const std::optional<std::uint16_t> f = module_ec_final_index(map, *u);
    if (!f) return code;
    constexpr std::uint32_t kArrayFlag = 0x20000000u;
    return (code & (kArrayFlag | 0xFFFFu)) |
           (static_cast<std::uint32_t>(*f + 1) << 16);
}


// Ref → F 库下标；模块私有库（module_lib）先按短名归并回 U。
std::optional<std::uint16_t> remap_module_ec_ref_lib(
    const ast::Program& program,
    std::span<const codegen::ModuleEcLibrarySource> space,
    std::span<const std::int32_t> map, const ast::Ref& ref) {
    std::optional<std::size_t> u;
    if (ref.module_lib != ast::kNoModuleLibrary &&
        ref.module_lib < program.module_libraries.size()) {
        u = module_ec_space_index(
            space, ast::string_at(program,
                                  program.module_libraries[ref.module_lib]));
    } else if (ref.lib < map.size()) {
        u = ref.lib;
    }
    if (!u) return std::nullopt;
    return module_ec_final_index(map, *u);
}


// 声明表/方法签名里的类型码：ret/params/locals、程序集成员、全局、
// 自定义类型成员、DLL 返回/参数（S3 步 4）。
void remap_program_ec_type_codes(
    ast::Program& program,
    std::span<const codegen::ModuleEcLibrarySource> space,
    std::span<const std::int32_t> map) {
    for (ast::Method& method : program.methods) {
        method.ret_type =
            remap_module_ec_type_code(program, space, map, method.ret_type);
    }
    for (ast::VarDecl& variable : program.vars) {
        variable.type =
            remap_module_ec_type_code(program, space, map, variable.type);
    }
    for (ast::DllDecl& dll : program.dlls) {
        dll.ret_type =
            remap_module_ec_type_code(program, space, map, dll.ret_type);
    }
    for (ast::Expr& expr : program.arena.exprs) {
        if (expr.kind == ast::ExprKind::Member && expr.u32a != 0) {
            expr.u32a = remap_module_ec_type_code(program, space, map,
                                                 expr.u32a);
        }
    }
}


// Ref 库下标/库常量/类型枚举：txt/AST 通路写回（S3 步 4）。
void remap_program_ec_refs(
    ast::Program& program,
    std::span<const codegen::ModuleEcLibrarySource> space,
    std::span<const std::int32_t> map) {
    for (ast::Ref& ref : program.arena.refs) {
        const std::optional<std::uint16_t> f =
            remap_module_ec_ref_lib(program, space, map, ref);
        if (!f) continue;
        ref.lib = *f;
        ref.module_lib = ast::kNoModuleLibrary;
        if (ref.kind == ast::RefKind::LibConst) {
            // 0x1C：低 16 = 库序号 + 1；高 16 = 常量下标 + 1。
            ref.tag = (ref.tag & 0xFFFF0000u) |
                      static_cast<std::uint32_t>(*f + 1u);
        } else if (ref.kind == ast::RefKind::TypeEnum) {
            // 0x23：高 16 = 库序号 + 1；低 16 = 类型序号 + 1。
            ref.tag = (ref.tag & 0xFFFFu) |
                      (static_cast<std::uint32_t>(*f + 1u) << 16);
        }
    }
}


// `.e` 通路：从 AST 收集 21/6A 头 lib、1C 低 16、23 高 16、39 u32a 的
// 定点 patch，不改原始 ECL 字节的其它部分。
struct ModuleEcBytePatch {
    std::uint32_t offset = 0;
    std::uint8_t size = 0;
    std::uint32_t value = 0;
};


class ModuleEcPatchCollector final : public ast::RecursiveVisitor {
public:
    ModuleEcPatchCollector(
        const ast::Program& program,
        std::span<const codegen::ModuleEcLibrarySource> space,
        std::span<const std::int32_t> map,
        std::vector<ModuleEcBytePatch>& patches)
        : RecursiveVisitor(program),
          program_(program),
          space_(space),
          map_(map),
          patches_(patches) {}

    void enter_stmt(ast::StmtId id, const ast::Stmt& stmt) override {
        (void)id;
        if (stmt.kind != ast::StmtKind::CallStmt) return;
        note_call(stmt.ref, stmt.offset);
    }

    void enter_expr(ast::ExprId id, const ast::Expr& expr) override {
        (void)id;
        switch (expr.kind) {
            case ast::ExprKind::CallExpr:
            case ast::ExprKind::Unary:
            case ast::ExprKind::Binary:
                note_call(expr.ref, expr.offset);
                break;
            case ast::ExprKind::Member: {
                const std::uint32_t type_code = remap_module_ec_type_code(
                    program_, space_, map_, expr.u32a);
                if (type_code != expr.u32a) {
                    patches_.push_back(
                        {expr.offset + 5, 4, type_code});
                }
                break;
            }
            case ast::ExprKind::Literal:
                if (expr.lit_kind ==
                    static_cast<std::uint8_t>(ast::LitKind::LibConst)) {
                    const ast::Ref* ref = ast::ref_at(program_, expr.ref);
                    if (ref == nullptr) break;
                    const std::optional<std::uint16_t> f =
                        remap_module_ec_ref_lib(program_, space_, map_, *ref);
                    if (!f) break;
                    patches_.push_back(
                        {expr.offset + 1, 4,
                         (ref->tag & 0xFFFF0000u) |
                             static_cast<std::uint32_t>(*f + 1u)});
                } else if (expr.lit_kind == static_cast<std::uint8_t>(
                                                ast::LitKind::TypeEnum)) {
                    const ast::Ref* ref = ast::ref_at(program_, expr.ref);
                    if (ref == nullptr) break;
                    const std::optional<std::uint16_t> f =
                        remap_module_ec_ref_lib(program_, space_, map_, *ref);
                    if (!f) break;
                    patches_.push_back(
                        {expr.offset + 1, 4,
                         (ref->tag & 0xFFFFu) |
                             (static_cast<std::uint32_t>(*f + 1u) << 16)});
                } else if (expr.lit_kind == static_cast<std::uint8_t>(
                                                ast::LitKind::SubPtr)) {
                    // 1E <tag>：`&方法` 的 TAG 在 +1。0x500 旧 TAG 已由
                    // resolve_symbol_name_refs 按名/唯一实现体回绑到现行
                    // TAG；未回绑项保持旧 TAG（上层残余检查负责报错）。
                    const ast::Ref* ref = ast::ref_at(program_, expr.ref);
                    if (ref == nullptr) break;
                    if (ref->lib == 0xFFFEu && ref->tag != 0 &&
                        (ref->kind == ast::RefKind::SubPtr ||
                         ref->kind == ast::RefKind::Method)) {
                        patches_.push_back({expr.offset + 1, 4, ref->tag});
                    }
                }
                break;
            default:
                break;
        }
    }

private:
    void note_call(ast::RefId ref_id, std::uint32_t offset) {
        const ast::Ref* ref = ast::ref_at(program_, ref_id);
        if (ref == nullptr) return;
        // 0x500 旧方法 TAG → 现行方法 TAG：`resolve_symbol_name_refs` 已
        // 按名 + 调用形状 + 唯一实现体回绑。`6A <tag:4> <lib:2>` /
        // `21 <tag:4> <lib:2>` 的 TAG 在 `offset+1`。只在 lib=0xFFFE
        // （用户方法）时写，避免误写核心库/支持库的命令索引；未回绑的
        // Module 引用写回原 TAG 等于 no-op，由上层残余检查拒绝写出。
        if (ref->lib == 0xFFFEu && ref->tag != 0 &&
            (ref->kind == ast::RefKind::Method ||
             ref->kind == ast::RefKind::Module)) {
            patches_.push_back({offset + 1, 4, ref->tag});
        }
        if (ref->kind != ast::RefKind::Core &&
            ref->kind != ast::RefKind::Lib) {
            return;
        }
        const std::optional<std::uint16_t> f =
            remap_module_ec_ref_lib(program_, space_, map_, *ref);
        if (!f || *f == ref->lib) return;
        patches_.push_back({offset + 5, 2, *f});
    }

    const ast::Program& program_;
    std::span<const codegen::ModuleEcLibrarySource> space_;
    std::span<const std::int32_t> map_;
    std::vector<ModuleEcBytePatch>& patches_;
};


// C41-3b：A 自身方法体（seg5）中指向旧克隆 TAG 的引用需要写回提升后的
// TAG。语句/表达式是变长字节码，TAG 常落在非 4 对齐位置，按 4 字节步长
// 盲扫会漏改；这里按 AST 节点的偏移精确收集 patch。
//
// `ec_prune_consumer_clones` 已把 A 的 AST（ref.tag / Member.u32a）改写成
// 新 TAG，而 seg5 原始字节仍是旧 TAG；因此旧 TAG（映射键）与新 TAG（映射
// 值）都视为命中，写回同一个目标值。
class PromotionRefPatchCollector final : public ast::RecursiveVisitor {
public:
    PromotionRefPatchCollector(
        const ast::Program& program,
        const std::unordered_map<std::uint32_t, std::uint32_t>& clone_to_new,
        std::vector<ModuleEcBytePatch>& patches)
        : RecursiveVisitor(program),
          program_(program),
          clone_to_new_(clone_to_new),
          patches_(patches) {
        promoted_tags_.reserve(clone_to_new.size() * 2 + 1);
        for (const auto& entry : clone_to_new) {
            promoted_tags_.insert(entry.second);
        }
    }

    void enter_stmt(ast::StmtId id, const ast::Stmt& stmt) override {
        (void)id;
        // 6A <idx> <lib>：TAG 在 +1。Break/Continue 等核心引用不会命中
        // 提升 TAG，promoted_value 返回 0 时跳过。
        if (stmt.ref == 0) return;
        note_tag(stmt.ref, stmt.offset + 1);
    }

    void enter_expr(ast::ExprId id, const ast::Expr& expr) override {
        (void)id;
        switch (expr.kind) {
            case ast::ExprKind::CallExpr:
            case ast::ExprKind::Unary:
            case ast::ExprKind::Binary:
                // 21 <tag> <lib>：TAG 在 +1。
                note_tag(expr.ref, expr.offset + 1);
                break;
            case ast::ExprKind::Literal:
                // 1B <tag>：常量/子程序指针的 TAG 在 +1。
                if (expr.lit_kind ==
                        static_cast<std::uint8_t>(ast::LitKind::Const) ||
                    expr.lit_kind ==
                        static_cast<std::uint8_t>(ast::LitKind::SubPtr)) {
                    note_tag(expr.ref, expr.offset + 1);
                }
                break;
            case ast::ExprKind::Member: {
                // 39 <tag> <type>：成员 TAG 在 +1、接收者类型码在 +5。
                note_tag(expr.ref, expr.offset + 1);
                const bool array = (expr.u32a & 0x20000000u) != 0;
                const std::uint32_t base = expr.u32a & ~0x20000000u;
                const std::uint32_t mapped = promoted_value(base);
                if (mapped == 0) break;
                patches_.push_back(
                    {expr.offset + 5, 4,
                     mapped | (array ? 0x20000000u : 0u)});
                break;
            }
            case ast::ExprKind::RefExpr:
                // 38 <tag> 或 1D 38 <tag>：TAG 分别在 +1/+2。
                note_tag(expr.ref,
                         expr.offset + (expr.source == 0x1D ? 2u : 1u));
                break;
            default:
                break;
        }
    }

private:
    // 旧克隆 TAG → 新 TAG；已改写的新 TAG → 自身；其余返回 0（不 patch）。
    std::uint32_t promoted_value(std::uint32_t tag) const {
        const auto mapped = clone_to_new_.find(tag);
        if (mapped != clone_to_new_.end()) return mapped->second;
        if (promoted_tags_.count(tag) != 0) return tag;
        return 0;
    }

    void note_tag(ast::RefId ref_id, std::uint32_t offset) {
        const ast::Ref* ref = ast::ref_at(program_, ref_id);
        if (ref == nullptr) return;
        const std::uint32_t value = promoted_value(ref->tag);
        if (value == 0) return;
        patches_.push_back({offset, 4, value});
    }

    const ast::Program& program_;
    const std::unordered_map<std::uint32_t, std::uint32_t>& clone_to_new_;
    std::unordered_set<std::uint32_t> promoted_tags_;
    std::vector<ModuleEcBytePatch>& patches_;
};


// 收集窗口/控件/菜单条目类型码（own 口径）。limit=0 表示全部窗口。
std::vector<std::uint32_t> collect_window_type_codes(
    const model::WindowSet& windows, std::size_t limit) {
    std::vector<std::uint32_t> codes;
    const std::size_t count =
        limit == 0 ? windows.windows.size()
                   : std::min(limit, windows.windows.size());
    codes.reserve(count * 4 + 4);
    for (std::size_t i = 0; i < count; ++i) {
        const model::WindowModel& window = windows.windows[i];
        if (window.self_entry.type_code != 0) {
            codes.push_back(window.self_entry.type_code);
        }
        for (const model::Control& control : window.controls) {
            if (control.type_code != 0) codes.push_back(control.type_code);
        }
        for (const model::Menu& menu : window.menus) {
            if (menu.type_code != 0) codes.push_back(menu.type_code);
        }
    }
    return codes;
}


// txt 通路：把窗口模型条目类型码改写到 F（writer 从模型重发 0x400）。
void remap_window_type_codes(
    model::WindowSet& windows,
    const ast::Program& program,
    std::span<const codegen::ModuleEcLibrarySource> space,
    std::span<const std::int32_t> map) {
    const auto remap = [&](std::uint32_t code) {
        return remap_module_ec_type_code(program, space, map, code);
    };
    for (model::WindowModel& window : windows.windows) {
        window.self_entry.type_code = remap(window.self_entry.type_code);
        for (model::Control& control : window.controls) {
            control.type_code = remap(control.type_code);
        }
        for (model::Menu& menu : window.menus) {
            menu.type_code = remap(menu.type_code);
        }
    }
}


// ---------- ec：模块工程 → .ec 易模块容器（B16-1） ----------
//
// 输入可以是模块工程 `.e`（直读，保留 0x0D EPK 名映射与内嵌模块段）或
// 文本工程目录（复用 t2e 前端，`.ec` 模式清空仅 `.e` 意义的可选段）。
// 输出容器：0x200+16=3、+24=1000；段序
// 0x200/0x100/0x400/0x300/[0x0D]/0x08/[0x0B]/0x07。
// 依据 docs/reference/ec-command-plan.md §2/§3。

// ---------- C41-3b：真实模块公开面提升（最小核心） ----------
//
// 依据 docs/reference/r41-inner-module-public.md §10.2：被提升模块的所有
// 符号按类别顺序共享 low24 计数器（0x000001 起）；自工程符号保持原空间
// 0x010001 计数器。这里只处理无窗口/无 DLL 参数的模块；遇到未取证形态
// 直接跳过该依赖并记录 warning，绝不改现有 ec 产物。
struct EcDependencyBundle {
    std::string path;
    std::string name;
    std::uint32_t flags = 0;
    model::ProgramSegment program_model;
    model::ResourceSegment resource_model;
    bool has_resource = false;
    ast::Program program;
    bool has_ast = false;
    model::ModuleInfo info;
    // 依赖 `.ec` 自身 0x08 初始模块段：模块名（UTF-8）与启动方法 TAG。
    // TAG 属于该 `.ec` 的 TAG 空间；坏数据整体忽略。
    std::vector<std::string> initial_module_names;
    std::vector<std::uint32_t> initial_module_tags;
};


ast::StringId ec_intern_string(const ast::Program& src, ast::Program& dst,
                               ast::StringId id) {
    if (id == 0) return 0;
    const std::string_view text = ast::string_at(src, id);
    if (text.empty()) return 0;
    return dst.arena.strings.intern(text);
}


ast::Range ec_copy_blob(const ast::Program& src, ast::Program& dst,
                        ast::Range range) {
    if (range.count == 0) return {};
    if (range.begin > src.arena.blobs.size() ||
        range.count > src.arena.blobs.size() - range.begin) {
        return {};
    }
    const std::uint32_t begin =
        static_cast<std::uint32_t>(dst.arena.blobs.size());
    dst.arena.blobs.insert(dst.arena.blobs.end(),
                           src.arena.blobs.begin() + range.begin,
                           src.arena.blobs.begin() + range.begin +
                               range.count);
    return {begin, range.count};
}


ast::Range ec_copy_dim_lens(const ast::Program& src, ast::Program& dst,
                            ast::Range range) {
    if (range.count == 0) return {};
    if (range.begin > src.arena.dim_lens.size() ||
        range.count > src.arena.dim_lens.size() - range.begin) {
        return {};
    }
    const std::uint32_t begin =
        static_cast<std::uint32_t>(dst.arena.dim_lens.size());
    dst.arena.dim_lens.insert(dst.arena.dim_lens.end(),
                              src.arena.dim_lens.begin() + range.begin,
                              src.arena.dim_lens.begin() + range.begin +
                                  range.count);
    return {begin, range.count};
}


ast::VarDecl ec_clone_var(const ast::Program& src, ast::Program& dst,
                          const ast::VarDecl& var) {
    ast::VarDecl copy = var;
    copy.name = ec_intern_string(src, dst, var.name);
    copy.remark = ec_intern_string(src, dst, var.remark);
    copy.dim_lens = ec_copy_dim_lens(src, dst, var.dim_lens);
    copy.extra_bytes = ec_copy_blob(src, dst, var.extra_bytes);
    copy.loc = {};
    return copy;
}


ast::ConstDecl ec_clone_const(const ast::Program& src, ast::Program& dst,
                              const ast::ConstDecl& constant) {
    ast::ConstDecl copy = constant;
    copy.name = ec_intern_string(src, dst, constant.name);
    copy.remark = ec_intern_string(src, dst, constant.remark);
    copy.text = ec_intern_string(src, dst, constant.text);
    copy.bytes = ec_copy_blob(src, dst, constant.bytes);
    copy.raw = ec_copy_blob(src, dst, constant.raw);
    copy.loc = {};
    return copy;
}


ast::Method ec_clone_method(const ast::Program& src, ast::Program& dst,
                            const ast::Method& method,
                            std::uint32_t var_base) {
    ast::Method copy = method;
    copy.name = ec_intern_string(src, dst, method.name);
    copy.remark = ec_intern_string(src, dst, method.remark);
    copy.params = {method.params.begin + var_base, method.params.count};
    copy.locals = {method.locals.begin + var_base, method.locals.count};
    copy.body = 0;
    copy.extra = {};
    copy.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
    copy.loc = {};
    return copy;
}


// 变量表重排：把各类 Range 依次连续写出，更新 Range。保持 TAG 身份不变；
// 允许 program.vars 原顺序改变（`.e`→`.ec` 模块产物不以原 var 序号为语义）。
bool ec_rebuild_variable_layout(ast::Program& program,
                                std::span<const std::uint32_t> extra_globals,
                                std::string& error) {
    std::vector<ast::VarDecl> old = std::move(program.vars);
    std::vector<bool> used(old.size(), false);
    std::unordered_set<std::uint32_t> global_tags(extra_globals.begin(),
                                                  extra_globals.end());
    std::vector<ast::VarDecl> vars;
    vars.reserve(old.size());
    const auto take_range = [&](ast::Range range) -> ast::Range {
        if (range.begin > old.size() ||
            range.count > old.size() - range.begin) {
            return {};
        }
        const std::uint32_t begin = static_cast<std::uint32_t>(vars.size());
        std::uint32_t count = 0;
        for (std::uint32_t i = 0; i < range.count; ++i) {
            const std::size_t index = range.begin + i;
            if (index >= old.size() || used[index]) continue;
            used[index] = true;
            vars.push_back(old[index]);
            ++count;
        }
        return {begin, count};
    };
    for (ast::Assembly& assembly : program.assemblies) {
        assembly.members = take_range(assembly.members);
    }
    for (ast::Method& method : program.methods) {
        method.params = take_range(method.params);
        method.locals = take_range(method.locals);
    }
    for (ast::TypeDecl& type : program.types) {
        type.members = take_range(type.members);
    }
    for (ast::DllDecl& dll : program.dlls) {
        dll.params = take_range(dll.params);
    }
    {
        const std::uint32_t begin = static_cast<std::uint32_t>(vars.size());
        std::uint32_t count = 0;
        const auto append_globals = [&](ast::Range range) {
            if (range.begin > old.size() ||
                range.count > old.size() - range.begin) {
                return;
            }
            for (std::uint32_t i = 0; i < range.count; ++i) {
                const std::size_t index = range.begin + i;
                if (index >= old.size() || used[index]) continue;
                used[index] = true;
                vars.push_back(old[index]);
                ++count;
            }
        };
        append_globals(program.globals);
        for (std::size_t i = 0; i < old.size(); ++i) {
            if (used[i] || global_tags.count(old[i].tag) == 0) continue;
            used[i] = true;
            vars.push_back(old[i]);
            ++count;
        }
        program.globals = {begin, count};
    }
    for (std::size_t i = 0; i < old.size(); ++i) {
        if (!used[i]) vars.push_back(old[i]);
    }
    program.vars = std::move(vars);
    if (program.globals.begin > program.vars.size() ||
        program.globals.count > program.vars.size() - program.globals.begin) {
        error = "变量表重排后全局区间越界";
        return false;
    }
    return true;
}


bool ec_tag_in_module_ranges(const model::ModuleInfo& info,
                             std::uint32_t tag) {
    for (const model::ModuleRecord& record : info.modules.modules) {
        for (const model::ModuleSpace& space : record.spaces) {
            if (space.count == 0) continue;
            if (model::module_range_contains(space.tag, space.count, tag)) {
                return true;
            }
        }
    }
    return false;
}


// 删除 A.e 中由 t2e 预克隆的依赖常量（0x0C 区间覆盖的 TAG）。这些常量
// 会被真实模块公开面提升替代；残留会造成消费者 ECL 10010（空常量名）。
void ec_prune_imported_constants(ast::Program& program,
                                 model::ResourceSegment* resource,
                                 const model::ModuleInfo& info) {
    const auto contains = [&info](std::uint32_t tag) {
        for (const model::ModuleRecord& record : info.modules.modules) {
            for (const model::ModuleSpace& space : record.spaces) {
                if (space.count == 0) continue;
                if (model::module_range_contains(space.tag, space.count, tag)) {
                    return true;
                }
            }
        }
        return false;
    };
    program.consts.erase(
        std::remove_if(program.consts.begin(), program.consts.end(),
                       [&contains](const ast::ConstDecl& constant) {
                           return constant.tag != 0 &&
                                  contains(constant.tag);
                       }),
        program.consts.end());
    if (resource != nullptr) {
        resource->constants.erase(
            std::remove_if(resource->constants.begin(),
                           resource->constants.end(),
                           [&contains](const model::Constant& constant) {
                               return constant.tag != 0 &&
                                      contains(constant.tag);
                           }),
            resource->constants.end());
    }
}


// 把 t2e 预克隆的依赖符号降级为私有/隐藏：真实模块输出只保留本次提升的
// 公开面，残留克隆不得进入公开声明/0x0C 区间。
void ec_hide_imported_clones(ast::Program& program,
                             const model::ModuleInfo& info) {
    const auto contains = [&info](std::uint32_t tag) {
        for (const model::ModuleRecord& record : info.modules.modules) {
            for (const model::ModuleSpace& space : record.spaces) {
                if (space.count == 0) continue;
                if (model::module_range_contains(space.tag, space.count, tag)) {
                    return true;
                }
            }
        }
        return false;
    };
    for (ast::Method& method : program.methods) {
        if (contains(method.tag)) method.attr = 0;
    }
    for (ast::TypeDecl& type : program.types) {
        if (contains(type.tag)) type.flag = 0;
    }
    for (ast::DllDecl& dll : program.dlls) {
        if (contains(dll.tag)) dll.flag = 0;
    }
    for (ast::Assembly& assembly : program.assemblies) {
        if (contains(assembly.tag)) assembly.attr = 0;
    }
    for (ast::VarDecl& var : program.vars) {
        if (contains(var.tag)) var.flags &= ~0x100u;
    }
}


struct EcPromitionOutput {
    bool promoted = false;
    std::vector<codec::MethodCodeBytes> sections;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> actions;
    std::vector<std::string> initial_modules;
    // 与 initial_modules 严格一一对应的启动方法新 TAG。
    std::vector<std::uint32_t> initial_tags;
    std::vector<std::uint32_t> global_tags;
    std::vector<std::uint32_t> section_tags;
    std::uint32_t head0 = 0;
    std::unordered_map<std::uint32_t, std::uint32_t> clone_to_new;
    std::vector<std::uint32_t> removed_methods;
    std::vector<std::string> warnings;
};


// 将 A.e 中 t2e 预克隆的依赖符号与依赖真实符号配对。返回 A 旧 TAG →
// 提升后新 TAG 的映射；调用方随后删除这些克隆并按映射修复 A 自身引用。
std::unordered_map<std::uint32_t, std::uint32_t>
ec_pair_consumer_clones(const ast::Program& program,
                        const model::ModuleInfo& info,
                        const EcDependencyBundle& dep,
                        const std::unordered_map<std::uint32_t, std::uint32_t>&
                            dep_tag_map) {
    const auto contains = [&info](std::uint32_t tag) {
        return ec_tag_in_module_ranges(info, tag);
    };
    std::unordered_map<std::uint32_t, std::uint32_t> clone_to_new;
    const auto pair_tags = [&](std::vector<std::uint32_t> clones,
                               const std::vector<std::uint32_t>& deps) {
        std::sort(clones.begin(), clones.end());
        const std::size_t count = std::min(clones.size(), deps.size());
        for (std::size_t i = 0; i < count; ++i) {
            const auto mapped = dep_tag_map.find(deps[i]);
            if (mapped != dep_tag_map.end()) {
                clone_to_new.emplace(clones[i], mapped->second);
            }
        }
    };
    std::vector<std::uint32_t> clone_ass;
    for (const ast::Assembly& assembly : program.assemblies) {
        if (contains(assembly.tag)) clone_ass.push_back(assembly.tag);
    }
    std::vector<std::uint32_t> dep_ass;
    for (const ast::Assembly& assembly : dep.program.assemblies) {
        dep_ass.push_back(assembly.tag);
    }
    pair_tags(std::move(clone_ass), dep_ass);
    std::vector<std::uint32_t> clone_methods;
    for (const ast::Method& method : program.methods) {
        if (contains(method.tag)) clone_methods.push_back(method.tag);
    }
    std::vector<std::uint32_t> dep_methods;
    for (const ast::Method& method : dep.program.methods) {
        dep_methods.push_back(method.tag);
    }
    pair_tags(std::move(clone_methods), dep_methods);
    std::vector<std::uint32_t> clone_types;
    for (const ast::TypeDecl& type : program.types) {
        if (contains(type.tag)) clone_types.push_back(type.tag);
    }
    std::vector<std::uint32_t> dep_types;
    for (const ast::TypeDecl& type : dep.program.types) {
        dep_types.push_back(type.tag);
    }
    pair_tags(std::move(clone_types), dep_types);
    std::vector<std::uint32_t> clone_dlls;
    for (const ast::DllDecl& dll : program.dlls) {
        if (contains(dll.tag)) clone_dlls.push_back(dll.tag);
    }
    std::vector<std::uint32_t> dep_dlls;
    for (const ast::DllDecl& dll : dep.program.dlls) {
        dep_dlls.push_back(dll.tag);
    }
    pair_tags(std::move(clone_dlls), dep_dlls);
    std::vector<std::uint32_t> clone_consts;
    for (const ast::ConstDecl& constant : program.consts) {
        if (contains(constant.tag)) clone_consts.push_back(constant.tag);
    }
    std::vector<std::uint32_t> dep_consts;
    if (dep.has_resource) {
        for (const model::Constant& constant : dep.resource_model.constants) {
            dep_consts.push_back(constant.tag);
        }
    } else {
        for (const ast::ConstDecl& constant : dep.program.consts) {
            dep_consts.push_back(constant.tag);
        }
    }
    pair_tags(std::move(clone_consts), dep_consts);
    // 全局变量。
    std::vector<std::uint32_t> clone_globals;
    for (std::uint32_t i = 0; i < program.globals.count; ++i) {
        const ast::VarDecl& var =
            program.vars[program.globals.begin + i];
        if (contains(var.tag)) clone_globals.push_back(var.tag);
    }
    std::vector<std::uint32_t> dep_globals;
    for (std::uint32_t i = 0; i < dep.program.globals.count; ++i) {
        dep_globals.push_back(
            dep.program.vars[dep.program.globals.begin + i].tag);
    }
    pair_tags(std::move(clone_globals), dep_globals);
    // 参数/局部/类型成员/类成员：按方法/类型/程序集配对后的 Range 顺序。
    const auto map_vars = [&](ast::Range clone_range, ast::Range dep_range) {
        if (clone_range.begin > program.vars.size() ||
            clone_range.count > program.vars.size() - clone_range.begin ||
            dep_range.begin > dep.program.vars.size() ||
            dep_range.count > dep.program.vars.size() - dep_range.begin) {
            return;
        }
        const std::size_t count =
            std::min<std::size_t>(clone_range.count, dep_range.count);
        for (std::size_t i = 0; i < count; ++i) {
            const std::uint32_t clone_tag =
                program.vars[clone_range.begin + i].tag;
            const std::uint32_t dep_tag =
                dep.program.vars[dep_range.begin + i].tag;
            const auto mapped = dep_tag_map.find(dep_tag);
            if (mapped != dep_tag_map.end()) {
                clone_to_new.emplace(clone_tag, mapped->second);
            }
        }
    };
    std::unordered_map<std::uint32_t, const ast::Method*> clone_method_by_tag;
    for (const ast::Method& method : program.methods) {
        clone_method_by_tag.emplace(method.tag, &method);
    }
    // 用配对 category 列表重新遍历（顺序一致）。
    std::vector<std::uint32_t> a_method_tags;
    for (const ast::Method& method : program.methods) {
        if (contains(method.tag)) a_method_tags.push_back(method.tag);
    }
    std::sort(a_method_tags.begin(), a_method_tags.end());
    for (std::size_t i = 0;
         i < a_method_tags.size() && i < dep.program.methods.size(); ++i) {
        const ast::Method* clone = nullptr;
        const auto found = clone_method_by_tag.find(a_method_tags[i]);
        if (found != clone_method_by_tag.end()) clone = found->second;
        if (clone == nullptr) continue;
        map_vars(clone->params, dep.program.methods[i].params);
        map_vars(clone->locals, dep.program.methods[i].locals);
    }
    std::vector<std::uint32_t> a_type_tags;
    for (const ast::TypeDecl& type : program.types) {
        if (contains(type.tag)) a_type_tags.push_back(type.tag);
    }
    std::sort(a_type_tags.begin(), a_type_tags.end());
    for (std::size_t i = 0;
         i < a_type_tags.size() && i < dep.program.types.size(); ++i) {
        const ast::TypeDecl* clone = nullptr;
        for (const ast::TypeDecl& type : program.types) {
            if (type.tag == a_type_tags[i]) {
                clone = &type;
                break;
            }
        }
        if (clone != nullptr) {
            map_vars(clone->members, dep.program.types[i].members);
        }
    }
    std::vector<std::uint32_t> a_asm_tags;
    for (const ast::Assembly& assembly : program.assemblies) {
        if (contains(assembly.tag)) a_asm_tags.push_back(assembly.tag);
    }
    std::sort(a_asm_tags.begin(), a_asm_tags.end());
    for (std::size_t i = 0;
         i < a_asm_tags.size() && i < dep.program.assemblies.size(); ++i) {
        const ast::Assembly* clone = nullptr;
        for (const ast::Assembly& assembly : program.assemblies) {
            if (assembly.tag == a_asm_tags[i]) {
                clone = &assembly;
                break;
            }
        }
        if (clone != nullptr) {
            map_vars(clone->members, dep.program.assemblies[i].members);
        }
    }
    return clone_to_new;
}


// 删除 A.e 中预克隆的依赖声明（常量已单独删除），并把 A 自身引用从旧
// 克隆 TAG 修复到提升后的新 TAG。
void ec_prune_consumer_clones(
    ast::Program& program, const model::ModuleInfo& info,
    const std::unordered_map<std::uint32_t, std::uint32_t>& clone_to_new,
    std::vector<std::uint32_t>& removed_methods) {
    const auto contains = [&info](std::uint32_t tag) {
        return ec_tag_in_module_ranges(info, tag);
    };
    program.assemblies.erase(
        std::remove_if(program.assemblies.begin(), program.assemblies.end(),
                       [&contains](const ast::Assembly& assembly) {
                           return assembly.tag != 0 && contains(assembly.tag);
                       }),
        program.assemblies.end());
    for (const ast::Method& method : program.methods) {
        if (method.tag != 0 && contains(method.tag)) {
            removed_methods.push_back(method.tag);
        }
    }
    program.methods.erase(
        std::remove_if(program.methods.begin(), program.methods.end(),
                       [&contains](const ast::Method& method) {
                           return method.tag != 0 && contains(method.tag);
                       }),
        program.methods.end());
    program.types.erase(
        std::remove_if(program.types.begin(), program.types.end(),
                       [&contains](const ast::TypeDecl& type) {
                           return type.tag != 0 && contains(type.tag);
                       }),
        program.types.end());
    program.dlls.erase(
        std::remove_if(program.dlls.begin(), program.dlls.end(),
                       [&contains](const ast::DllDecl& dll) {
                           return dll.tag != 0 && contains(dll.tag);
                       }),
        program.dlls.end());
    program.consts.erase(
        std::remove_if(program.consts.begin(), program.consts.end(),
                       [&contains](const ast::ConstDecl& constant) {
                           return constant.tag != 0 && contains(constant.tag);
                       }),
        program.consts.end());

    std::vector<ast::VarDecl> old = std::move(program.vars);
    std::vector<bool> used(old.size(), false);
    std::vector<ast::VarDecl> vars;
    vars.reserve(old.size());
    const auto take_range = [&](ast::Range range) -> ast::Range {
        if (range.begin > old.size() ||
            range.count > old.size() - range.begin) {
            return {};
        }
        const std::uint32_t begin = static_cast<std::uint32_t>(vars.size());
        std::uint32_t count = 0;
        for (std::uint32_t i = 0; i < range.count; ++i) {
            const std::size_t index = range.begin + i;
            if (index >= old.size() || used[index]) continue;
            used[index] = true;
            vars.push_back(old[index]);
            ++count;
        }
        return {begin, count};
    };
    for (ast::Assembly& assembly : program.assemblies) {
        assembly.members = take_range(assembly.members);
    }
    for (ast::Method& method : program.methods) {
        method.params = take_range(method.params);
        method.locals = take_range(method.locals);
    }
    for (ast::TypeDecl& type : program.types) {
        type.members = take_range(type.members);
    }
    for (ast::DllDecl& dll : program.dlls) {
        dll.params = take_range(dll.params);
    }
    {
        const std::uint32_t begin = static_cast<std::uint32_t>(vars.size());
        std::uint32_t count = 0;
        if (program.globals.begin <= old.size() &&
            program.globals.count <= old.size() - program.globals.begin) {
            for (std::uint32_t i = 0; i < program.globals.count; ++i) {
                const std::size_t index = program.globals.begin + i;
                if (index >= old.size() || used[index]) continue;
                if (contains(old[index].tag)) continue;
                used[index] = true;
                vars.push_back(old[index]);
                ++count;
            }
        }
        program.globals = {begin, count};
    }
    for (std::size_t i = 0; i < old.size(); ++i) {
        if (used[i] || contains(old[i].tag)) continue;
        vars.push_back(old[i]);
    }
    program.vars = std::move(vars);

    const auto remap_type = [&clone_to_new](std::uint32_t code) {
        const bool array = (code & 0x20000000u) != 0;
        const std::uint32_t base = code & ~0x20000000u;
        const auto found = clone_to_new.find(base);
        if (found == clone_to_new.end()) return code;
        return found->second | (array ? 0x20000000u : 0u);
    };
    for (ast::VarDecl& var : program.vars) var.type = remap_type(var.type);
    for (ast::Method& method : program.methods) {
        method.ret_type = remap_type(method.ret_type);
    }
    for (ast::DllDecl& dll : program.dlls) {
        dll.ret_type = remap_type(dll.ret_type);
    }
    for (ast::Assembly& assembly : program.assemblies) {
        if (assembly.base != 0 && assembly.base != 0xFFFFFFFFu) {
            const auto found = clone_to_new.find(assembly.base);
            if (found != clone_to_new.end()) assembly.base = found->second;
        }
    }
    for (ast::Ref& ref : program.arena.refs) {
        const auto found = clone_to_new.find(ref.tag);
        if (found != clone_to_new.end()) ref.tag = found->second;
    }
    for (ast::Expr& expr : program.arena.exprs) {
        expr.u32a = remap_type(expr.u32a);
    }
}


bool promote_ec_dependency(ast::Program& program,
                           model::ResourceSegment* resource,
                           const model::ModuleInfo& consumer_info,
                           EcDependencyBundle& dep,
                           EcPromitionOutput& out, std::string& error) {
    if (!dep.has_ast || dep.program.methods.empty()) return true;
    // 未取证形态：窗口程序集、DLL 带参数。跳过该依赖，不改现有产物。
    for (const ast::Assembly& assembly : dep.program.assemblies) {
        if ((assembly.tag >> 24) == 0x19u) {
            out.warnings.push_back("依赖模块 " + dep.name +
                                   " 含窗口程序集，公开面提升暂不支持");
            return true;
        }
    }
    for (const ast::DllDecl& dll : dep.program.dlls) {
        if (dll.params.count != 0) {
            out.warnings.push_back("依赖模块 " + dep.name +
                                   " 的 DLL 含参数，公开面提升暂不支持");
            return true;
        }
    }
    // 公开类（0x0B action=1；attr&1 回退）。
    std::unordered_set<std::uint32_t> public_classes;
    for (const model::PublicAction& action : dep.info.public_actions) {
        if (action.action == 1 && (action.tag >> 24) == 0x49u) {
            public_classes.insert(action.tag);
        }
    }
    for (const ast::Assembly& assembly : dep.program.assemblies) {
        if ((assembly.tag >> 24) == 0x49u && (assembly.attr & 1u) != 0) {
            public_classes.insert(assembly.tag);
        }
    }
    std::vector<std::uint32_t> public_class_new;
    for (const ast::Assembly& assembly : dep.program.assemblies) {
        if ((assembly.tag >> 24) != 0x49u) continue;
        if (public_classes.count(assembly.tag) != 0) {
            public_class_new.push_back(assembly.tag);
        }
    }

    std::unordered_map<std::uint32_t, std::uint32_t> tag_map;
    tag_map.reserve(dep.program.vars.size() * 2 + dep.program.methods.size() *
                                                 2 +
                     64);
    std::uint32_t low = 1;
    const auto alloc = [&](std::uint32_t old_tag) -> std::uint32_t {
        const std::uint32_t space = old_tag >> 24;
        const std::uint32_t tag = (space << 24) | (low & 0xFFFFFFu);
        ++low;
        tag_map.emplace(old_tag, tag);
        return tag;
    };
    // §10.2：类型→方法→程序集→DLL→常量→全局→类型成员→参数/局部→类成员。
    for (const ast::TypeDecl& type : dep.program.types) {
        if (type.tag != 0) alloc(type.tag);
    }
    for (const ast::Method& method : dep.program.methods) {
        if (method.tag != 0) alloc(method.tag);
    }
    for (const ast::Assembly& assembly : dep.program.assemblies) {
        if (assembly.tag != 0) alloc(assembly.tag);
    }
    for (const ast::DllDecl& dll : dep.program.dlls) {
        if (dll.tag != 0) alloc(dll.tag);
    }
    std::vector<std::uint32_t> const_old_tags;
    if (dep.has_resource) {
        for (const model::Constant& constant : dep.resource_model.constants) {
            if (constant.tag == 0) continue;
            const_old_tags.push_back(constant.tag);
            alloc(constant.tag);
        }
    }
    for (const ast::ConstDecl& constant : dep.program.consts) {
        if (constant.tag != 0 && tag_map.find(constant.tag) == tag_map.end()) {
            const_old_tags.push_back(constant.tag);
            alloc(constant.tag);
        }
    }
    const auto alloc_var_range = [&](ast::Range range) -> bool {
        if (range.begin > dep.program.vars.size() ||
            range.count > dep.program.vars.size() - range.begin) {
            error = "依赖模块变量区间越界";
            return false;
        }
        for (std::uint32_t i = 0; i < range.count; ++i) {
            const ast::VarDecl& var = dep.program.vars[range.begin + i];
            if (var.tag != 0 && tag_map.find(var.tag) == tag_map.end()) {
                alloc(var.tag);
            }
        }
        return true;
    };
    if (!alloc_var_range(dep.program.globals)) return false;
    for (const ast::TypeDecl& type : dep.program.types) {
        if (!alloc_var_range(type.members)) return false;
    }
    for (const ast::Method& method : dep.program.methods) {
        if (!alloc_var_range(method.params)) return false;
        if (!alloc_var_range(method.locals)) return false;
    }
    for (const ast::Assembly& assembly : dep.program.assemblies) {
        if (!alloc_var_range(assembly.members)) return false;
    }
    for (const ast::VarDecl& var : dep.program.vars) {
        if (var.tag != 0 && tag_map.find(var.tag) == tag_map.end()) {
            out.warnings.push_back("依赖模块 " + dep.name +
                                   " 含未映射变量 TAG，跳过提升");
            return true;
        }
    }

    // 提升公开类的名字：`.ec` 0x300 常为空，真实名在备注 `_-@M<名>`。
    std::unordered_map<std::uint32_t, std::string> promoted_class_names;
    {
        std::unordered_map<std::uint32_t, std::string> model_names;
        for (const model::Assembly& assembly : dep.program_model.assemblies) {
            if (!assembly.name.empty()) {
                model_names.emplace(assembly.tag, assembly.name);
            }
        }
        for (const ast::Assembly& assembly : dep.program.assemblies) {
            if ((assembly.tag >> 24) != 0x49u) continue;
            if (public_classes.count(assembly.tag) == 0) continue;
            std::string name(ast::string_at(dep.program, assembly.name));
            if (name.empty()) {
                const auto model = model_names.find(assembly.tag);
                if (model != model_names.end()) name = model->second;
            }
            if (name.empty()) {
                const std::string remark(
                    ast::string_at(dep.program, assembly.remark));
                constexpr std::string_view kPrefix = "_-@M<";
                if (remark.size() > kPrefix.size() + 1 &&
                    remark.compare(0, kPrefix.size(), kPrefix) == 0 &&
                    remark.back() == '>') {
                    name = remark.substr(kPrefix.size(),
                                         remark.size() - kPrefix.size() - 1);
                }
            }
            const auto mapped = tag_map.find(assembly.tag);
            if (!name.empty() && mapped != tag_map.end()) {
                promoted_class_names.emplace(mapped->second, std::move(name));
            }
        }
    }

    // 先建立 A.e 预克隆 TAG → 提升新 TAG 的映射，再删除克隆并修复 A 自身
    // 引用；否则 A 自身方法会调用已删除的克隆，或克隆进入模块公开区间。
    const std::unordered_map<std::uint32_t, std::uint32_t> clone_to_new =
        ec_pair_consumer_clones(program, consumer_info, dep, tag_map);
    out.clone_to_new.insert(clone_to_new.begin(), clone_to_new.end());
    ec_prune_consumer_clones(program, consumer_info, clone_to_new,
                             out.removed_methods);

    const auto remap_type_code = [&tag_map](std::uint32_t code) {
        const bool array = (code & 0x20000000u) != 0;
        const std::uint32_t base = code & ~0x20000000u;
        const std::uint32_t space = base >> 24;
        if (space != 0x41u && space != 0x49u) return code;
        const auto found = tag_map.find(base);
        if (found == tag_map.end()) return code;
        return found->second | (array ? 0x20000000u : 0u);
    };

    ast::Program& src = dep.program;
    for (ast::VarDecl& var : src.vars) {
        const auto found = tag_map.find(var.tag);
        if (found != tag_map.end()) var.tag = found->second;
        var.type = remap_type_code(var.type);
    }
    for (ast::TypeDecl& type : src.types) {
        const auto found = tag_map.find(type.tag);
        if (found != tag_map.end()) type.tag = found->second;
    }
    for (ast::DllDecl& dll : src.dlls) {
        const auto found = tag_map.find(dll.tag);
        if (found != tag_map.end()) dll.tag = found->second;
        dll.ret_type = remap_type_code(dll.ret_type);
    }
    for (ast::ConstDecl& constant : src.consts) {
        const auto found = tag_map.find(constant.tag);
        if (found != tag_map.end()) constant.tag = found->second;
    }
    for (ast::Method& method : src.methods) {
        const auto found = tag_map.find(method.tag);
        if (found != tag_map.end()) method.tag = found->second;
        const auto owner = tag_map.find(method.owner);
        if (owner != tag_map.end()) method.owner = owner->second;
        method.ret_type = remap_type_code(method.ret_type);
    }
    for (ast::Assembly& assembly : src.assemblies) {
        const auto found = tag_map.find(assembly.tag);
        if (found != tag_map.end()) assembly.tag = found->second;
        if (assembly.base != 0 && assembly.base != 0xFFFFFFFFu) {
            const auto base = tag_map.find(assembly.base);
            if (base != tag_map.end()) assembly.base = base->second;
        }
    }
    for (ast::Ref& ref : src.arena.refs) {
        if (ref.kind == ast::RefKind::LibConst ||
            ref.kind == ast::RefKind::Core || ref.kind == ast::RefKind::Lib ||
            ref.kind == ast::RefKind::TypeEnum) {
            continue;
        }
        const auto found = tag_map.find(ref.tag);
        if (found != tag_map.end()) ref.tag = found->second;
    }
    for (ast::Expr& expr : src.arena.exprs) {
        expr.u32a = remap_type_code(expr.u32a);
    }

    // 用映射后的依赖 AST 现算六段（方法体引用已按 old→new 重写）。
    std::vector<codec::MethodCodeBytes> sections;
    sections.reserve(src.methods.size());
    for (const ast::Method& method : src.methods) {
        auto emitted = codec::emit_method_code(src, method);
        if (!emitted.ok()) {
            error = "依赖模块方法编码失败: " + emitted.status().to_string();
            return false;
        }
        sections.push_back(emitted.take());
    }

    if (dep.program.globals.begin <= dep.program.vars.size() &&
        dep.program.globals.count <=
            dep.program.vars.size() - dep.program.globals.begin) {
        for (std::uint32_t i = 0; i < dep.program.globals.count; ++i) {
            const ast::VarDecl& var =
                dep.program.vars[dep.program.globals.begin + i];
            if (var.tag != 0) out.global_tags.push_back(var.tag);
        }
    }

    // 追加到 A 工程。
    const std::uint32_t var_base =
        static_cast<std::uint32_t>(program.vars.size());
    for (const ast::VarDecl& var : src.vars) {
        program.vars.push_back(ec_clone_var(src, program, var));
    }
    const std::uint32_t method_base =
        static_cast<std::uint32_t>(program.methods.size());
    for (const ast::Method& method : src.methods) {
        out.section_tags.push_back(method.tag);
        program.methods.push_back(
            ec_clone_method(src, program, method, var_base));
    }
    for (const ast::TypeDecl& type : src.types) {
        ast::TypeDecl copy = type;
        copy.name = ec_intern_string(src, program, type.name);
        copy.remark = ec_intern_string(src, program, type.remark);
        copy.members = {type.members.begin + var_base, type.members.count};
        copy.loc = {};
        program.types.push_back(copy);
    }
    for (const ast::DllDecl& dll : src.dlls) {
        ast::DllDecl copy = dll;
        copy.name = ec_intern_string(src, program, dll.name);
        copy.remark = ec_intern_string(src, program, dll.remark);
        copy.dll_name = ec_intern_string(src, program, dll.dll_name);
        copy.func_name = ec_intern_string(src, program, dll.func_name);
        copy.params = {dll.params.begin + var_base, dll.params.count};
        copy.loc = {};
        program.dlls.push_back(copy);
    }
    for (const ast::Assembly& assembly : src.assemblies) {
        ast::Assembly copy = assembly;
        copy.name = ec_intern_string(src, program, assembly.name);
        if (copy.name == 0) {
            const auto promoted = promoted_class_names.find(assembly.tag);
            if (promoted != promoted_class_names.end()) {
                copy.name = program.arena.strings.intern(promoted->second);
            }
        }
        copy.remark = ec_intern_string(src, program, assembly.remark);
        copy.members = {assembly.members.begin + var_base,
                        assembly.members.count};
        copy.methods = {assembly.methods.begin + method_base,
                        assembly.methods.count};
        copy.attr = 0;  // 提升类公开性由 0x0B action=1 表达。
        copy.loc = {};
        copy.internal_stub = false;
        program.assemblies.push_back(copy);
    }
    for (const ast::ConstDecl& constant : src.consts) {
        program.consts.push_back(ec_clone_const(src, program, constant));
    }
    if (!const_old_tags.empty() && resource != nullptr) {
        std::unordered_map<std::uint32_t, const model::Constant*> by_tag;
        for (const model::Constant& constant : dep.resource_model.constants) {
            by_tag.emplace(constant.tag, &constant);
        }
        for (const std::uint32_t old_tag : const_old_tags) {
            const auto found = by_tag.find(old_tag);
            if (found == by_tag.end()) continue;
            const auto mapped = tag_map.find(old_tag);
            if (mapped == tag_map.end()) continue;
            model::Constant copy = *found->second;
            copy.tag = mapped->second;
            resource->constants.push_back(std::move(copy));
        }
    }
    // 0x0B：提升的公开类（旧 TAG→新 TAG）。
    for (const std::uint32_t old_tag : public_class_new) {
        const auto mapped = tag_map.find(old_tag);
        if (mapped != tag_map.end()) {
            out.actions.emplace_back(mapped->second, 1u);
        }
    }
    out.sections.insert(out.sections.end(),
                        std::make_move_iterator(sections.begin()),
                        std::make_move_iterator(sections.end()));
    out.head0 += static_cast<std::uint32_t>(
        dep.program_model.assemblies.size() + dep.program_model.methods.size() +
        dep.program.vars.size() + dep.program_model.types.size() +
        dep.program_model.dlls.size() + dep.program.consts.size());
    // 0x08 初始模块段：依赖 `.ec` 记录的传递依赖（原名序）在前，自身启动
    // 方法（0x300 library_tail[1]）在后；旧 TAG 经本次 tag_map 映射。
    // 同名只保留首次；映射缺失时跳过该条并 warning，保证 names/tags 对齐。
    {
        const auto append_initial = [&out, &tag_map,
                                     &dep](const std::string& name,
                                           std::uint32_t old_tag) {
            if (name.empty()) return;
            for (const std::string& existing : out.initial_modules) {
                if (existing == name) return;
            }
            const auto mapped = tag_map.find(old_tag);
            if (mapped == tag_map.end()) {
                out.warnings.push_back("模块 " + dep.name + " 的初始模块 \"" +
                                       name + "\" 启动 TAG " +
                                       hex_u32(old_tag) +
                                       " 未映射，已跳过");
                return;
            }
            out.initial_modules.push_back(name);
            out.initial_tags.push_back(mapped->second);
        };
        const std::size_t count =
            std::min(dep.initial_module_names.size(),
                     dep.initial_module_tags.size());
        for (std::size_t i = 0; i < count; ++i) {
            append_initial(dep.initial_module_names[i],
                           dep.initial_module_tags[i]);
        }
        append_initial(dep.name, dep.program_model.library_tail[1]);
    }
    out.promoted = true;
    return true;
}


// 0x500 旧方法 TAG 未回绑残留：lib=0xFFFE、名字来自 0x500
// （`symbol_named`）、仍保持 Module/SubPtr 形态，且 TAG 不在现行方法表。
// 这是“未解析旧 TAG”的精确口径：合法的 Core/Lib/Dll/Method 引用与
// 已回绑项（kind=Method 或 TAG 命中方法表）都不会命中。
struct ResidualOldMethodTag {
    std::uint32_t tag = 0;
    ast::RefKind kind = ast::RefKind::Module;
    ast::StringId name = 0;
    std::uint32_t method_tag = 0;
    ast::StringId method_name = 0;
    bool method_public = false;
};


class ResidualOldMethodTagScanner final : public ast::RecursiveVisitor {
public:
    ResidualOldMethodTagScanner(
        const ast::Program& program,
        const std::unordered_set<std::uint32_t>& method_tags,
        std::vector<ResidualOldMethodTag>& out)
        : RecursiveVisitor(program),
          program_(program),
          method_tags_(method_tags),
          out_(out) {}

    // 每个方法遍历前设置“将被写出”的方法上下文（诊断用）。
    void set_method(const ast::Method& method) noexcept { method_ = &method; }

    void enter_stmt(ast::StmtId id, const ast::Stmt& stmt) override {
        (void)id;
        note(stmt.ref);
    }
    void enter_expr(ast::ExprId id, const ast::Expr& expr) override {
        (void)id;
        note(expr.ref);
    }

private:
    void note(ast::RefId id) {
        // 诊断上限：避免坏样本刷屏；公开方法残差首个即可决定 rc=3。
        if (out_.size() >= 16) return;
        const ast::Ref* ref = ast::ref_at(program_, id);
        if (ref == nullptr) return;
        if (ref->lib != 0xFFFEu || ref->tag == 0) return;
        if (ref->symbol_named == 0 || ref->name == 0) return;
        if (ref->kind != ast::RefKind::Module &&
            ref->kind != ast::RefKind::SubPtr) {
            return;
        }
        if (method_tags_.find(ref->tag) != method_tags_.end()) return;
        ResidualOldMethodTag residual;
        residual.tag = ref->tag;
        residual.kind = ref->kind;
        residual.name = ref->name;
        if (method_ != nullptr) {
            residual.method_tag = method_->tag;
            residual.method_name = method_->name;
            residual.method_public = model::method_is_public(method_->attr);
        }
        out_.push_back(residual);
    }

    const ast::Program& program_;
    const std::unordered_set<std::uint32_t>& method_tags_;
    std::vector<ResidualOldMethodTag>& out_;
    const ast::Method* method_ = nullptr;
};


// 检查将被写出的方法体内是否仍有未回绑的 0x500 旧方法 TAG。发布版
// `_临时子程序` 的方法体在 writer 中替换成 19B 空桩，其中的旧 TAG 不进入
// `.ec`，跳过；`--debug-build` 保留方法体，必须一并检查。
std::vector<ResidualOldMethodTag> collect_residual_old_method_tags(
    const ast::Program& program, bool debug_build) {
    std::vector<ResidualOldMethodTag> residuals;
    std::unordered_set<std::uint32_t> method_tags;
    method_tags.reserve(program.methods.size() * 2 + 1);
    for (const ast::Method& method : program.methods) {
        if (method.tag != 0) method_tags.insert(method.tag);
    }
    ResidualOldMethodTagScanner scanner(program, method_tags, residuals);
    for (const ast::Method& method : program.methods) {
        if (method.tag == 0) continue;
        if (!debug_build && ast::string_at(program, method.name) ==
                                "_临时子程序") {
            continue;
        }
        scanner.set_method(method);
        scanner.reset();
        if (method.body != 0) scanner.visit_stmt(method.body);
        if (residuals.size() >= 16) break;
    }
    return residuals;
}


int ec_command(CommandContext& context) {
    constexpr std::string_view kUsage =
        "ec <module.e|project_dir> <out.ec> [--debug-build] [--force]"
        " [--stats] [--verbose-warnings] [--module-dir <dir>]...";
    bool force = false;
    bool stats = false;
    bool verbose_warnings = false;
    bool debug_build = false;
    bool debug_build_explicit = false;
    bool want_module_dir = false;
    std::vector<std::string> module_dirs;
    std::vector<std::string> positional;
    positional.reserve(context.args.size());
    for (const std::string_view argument : context.args) {
        const ModuleDirParse module_dir = parse_module_dir_argument(
            argument, want_module_dir, module_dirs, context.err, "ec", kUsage);
        if (module_dir == ModuleDirParse::kError) return 2;
        if (module_dir == ModuleDirParse::kConsumed) continue;
        if (argument == "--stats") {
            stats = true;
        } else if (argument == "--force") {
            force = true;
        } else if (argument == "--verbose-warnings") {
            verbose_warnings = true;
        } else if (argument == "--debug-build") {
            debug_build = true;
            debug_build_explicit = true;
        } else if (!argument.empty() && argument.front() == '-') {
            return report_unknown_option(context.err, "ec", argument, kUsage);
        } else {
            positional.emplace_back(argument);
        }
    }
    // 与 `exe` 一致：ECXX_DEBUG_BUILD=1 等价；显式参数优先（无关闭参数）。
    if (!debug_build_explicit) {
        if (const char* env = std::getenv("ECXX_DEBUG_BUILD");
            env != nullptr && std::string_view(env) == "1") {
            debug_build = true;
        }
    }
    if (want_module_dir) {
        return report_missing_module_dir_value(context.err, "ec", kUsage);
    }
    if (positional.size() != 2) {
        const std::string_view names[] = {"<module.e|project_dir>",
                                          "<out.ec>"};
        return report_positional_count(context.err, "ec", kUsage, positional,
                                       names);
    }
    const std::string input_path(positional[0]);
    const std::string output_path(positional[1]);

    // 2026-12-05：debug 统一生成可运行 exe，不写 `.ec`。直接复用 exe 的
    // debug codegen（程序类型 1000 在 debug 下按 exe 发射；公开方法保根）。
    if (debug_build) {
        const std::string exe_path = debug_exe_output_path(output_path);
        std::vector<std::string> routed_args;
        routed_args.reserve(3 + module_dirs.size() * 2);
        routed_args.emplace_back("--debug-build");
        for (const std::string& dir : module_dirs) {
            routed_args.emplace_back("--module-dir");
            routed_args.push_back(dir);
        }
        routed_args.push_back(input_path);
        routed_args.push_back(exe_path);
        std::vector<std::string_view> views;
        views.reserve(routed_args.size());
        for (const std::string& argument : routed_args) {
            views.emplace_back(argument);
        }
        CommandContext routed{"exe", views, context.out, context.err};
        const int code = exe_command_impl(routed);
        if (code == 0) {
            context.out << "ec: debug_build=on exe=" << exe_path << "\n";
        }
        return code;
    }

    // 目录输入：走 t2e 共用前端（module_ec 模式）。
    {
        std::error_code error;
        const auto wide = common::utf8_to_wide(input_path);
        if (wide.ok()) {
            const std::filesystem::path path(wide.value());
            if (std::filesystem::is_directory(path, error) && !error) {
                TxtBuildOptions options;
                options.label = "ec";
                options.stats = stats;
                options.verbose_warnings = verbose_warnings;
                options.module_ec = true;
                options.debug_build = debug_build;
                options.force = force;
                options.write_etags = false;
                options.module_dirs = std::move(module_dirs);
                return build_txt_container(context, input_path, output_path,
                                           options);
            }
        }
    }

    // `.e` 直读路径（复用 emit-e 的加载模式）。
    container::Container parsed;
    if (const common::Status status = parsed.parse_file(input_path);
        !status.ok()) {
        context.err << kProgramName << ": ec: " << status.to_string() << "\n";
        return 3;
    }
    const text::ProjectMeta project_meta = text::read_project_meta(parsed);
    if (project_meta.program_type != 1000) {
        context.err << kProgramName << ": ec: 需要易模块工程（程序类型 1000），"
                    << input_path << " 的程序类型为 "
                    << project_meta.program_type << "\n";
        return 3;
    }
    const std::size_t program_index =
        find_segment(parsed, model::kProgramSegmentTypeTag);
    if (program_index == parsed.segment_count()) {
        context.err << kProgramName << ": ec: 找不到程序段 0x300\n";
        return 3;
    }
    auto program_result = model::ProgramSegment::parse(parsed.data(program_index));
    if (!program_result.ok()) {
        context.err << kProgramName << ": ec: 程序段解析失败: "
                    << program_result.status().to_string() << "\n";
        return 3;
    }
    const model::ProgramSegment& program_model = program_result.value();

    model::ResourceSegment resource_model;
    const model::ResourceSegment* resource_ptr = nullptr;
    const std::size_t resource_index =
        find_segment(parsed, model::kResourceSegmentTypeTag);
    if (resource_index != parsed.segment_count()) {
        auto resource_result =
            model::ResourceSegment::parse(parsed.data(resource_index));
        if (!resource_result.ok()) {
            context.err << kProgramName << ": ec: 资源段解析失败: "
                        << resource_result.status().to_string() << "\n";
            return 3;
        }
        resource_model = resource_result.take();
        resource_ptr = &resource_model;
    }

    codec::set_default_source_path(input_path);
    const model::ModuleInfo module_info = model::parse_module_info(parsed);
    const model::ModuleInfoScope module_scope(&module_info);
    auto ast_result = codec::parse_e(program_model, resource_ptr);
    if (!ast_result.ok()) {
        context.err << kProgramName << ": ec: "
                    << ast_result.status().to_string() << "\n";
        return 3;
    }
    ast::Program& program = ast_result.value();

    // 入口规则：`ec`（易模块）必须以 `_启动子程序` 为唯一入口。
    {
        const EntryValidation entry =
            validate_entry(program, false, false, nullptr, false);
        if (!entry.ok) {
            print_entry_validation(context.err, "ec", entry);
            return 3;
        }
    }

    // ECL 10019：自定义数据类型成员数组维长必须 ≥1。`ec` 写 `.ec` 前
    // 直接拒绝（rc=3、无产物）；ECXX_DYNAMIC_MEMBER_CLAMP 只影响模块导入。
    {
        bind::BindResult member_check;
        bind::check_type_member_arrays(program, member_check);
        if (!member_check.ok()) {
            for (const bind::BindDiagnostic& diagnostic :
                 member_check.diagnostics) {
                context.err << kProgramName << ": ec: error["
                            << diagnostic.code << "]: "
                            << diagnostic.message << "\n";
            }
            return 3;
        }
    }

    // 0x500 旧方法 TAG 按名回绑（与 ECL 模块编译一致）：源 `.e` 的 seg5
    // 可能引用上一代方法 TAG（现行方法表已换 TAG），ECL 在模块编译期用
    // 0x500 名称 + 调用形状绑到同名、唯一有实现体的现行方法。这里只改
    // 内存 AST；`.ec` 依旧不写 0x500（ECL 模块 `.ec` 也不含该段）。
    {
        const bind::SymbolNameRebindStats rebound =
            bind::resolve_symbol_name_refs(program, nullptr,
                                           /*allow_module_stub_rebind=*/true,
                                           nullptr, /*module_project=*/true);
        for (const std::string& warning : rebound.warnings) {
            context.err << kProgramName << ": ec: warning: " << warning
                        << "\n";
        }
        // 公开方法残差比 ECL 的“静默失败（rc=0 无产物）”更严格：直接拒绝
        // 写出，避免消费者侧 10002。非公开方法 ECL 接受并原样写出（zyJson2.6
        // 实测），这里降级 warning 后继续，保持与 ECL 产物一致。
        const std::vector<ResidualOldMethodTag> residuals =
            collect_residual_old_method_tags(program, debug_build);
        bool fatal = false;
        for (const ResidualOldMethodTag& residual : residuals) {
            const char* severity =
                residual.method_public ? "error" : "warning";
            context.err << kProgramName << ": ec: " << severity
                        << "[EC_OLD_METHOD_TAG_UNRESOLVED]: 方法 "
                        << hex_u32(residual.method_tag) << " \""
                        << ast::string_at(program, residual.method_name)
                        << "\" 引用的"
                        << (residual.kind == ast::RefKind::SubPtr ? "方法地址"
                                                                  : "方法")
                        << " TAG " << hex_u32(residual.tag) << " \""
                        << ast::string_at(program, residual.name)
                        << (residual.method_public
                                ? "\" 未按 0x500 符号名回绑到唯一有实现体的同名方法\n"
                                : "\" 未回绑；该方法非公开，按 ECL 行为原样保留\n");
            if (residual.method_public) fatal = true;
        }
        if (fatal) return 3;
    }

    // R7：模块源含派生类祖先程序集成员引用（裸名 ECL_10006 / 显式成员
    // ECL_10008）时，ECL 消费者在名称连接阶段必然拒绝导入该 `.ec`。
    // 写出前用与 `check` 同源的 const 校验拦截（不改 TAG/方法码，合法
    // 模块产物逐字节不变）。
    // B101 D5：程序类型 1000 的公开方法是 ECL 模块编译根，数组命令
    // 实参错误（10050/10051/10052）在 ECL `make -p` 下致命（k1 实测）；
    // 因此这里必须加载支持库元数据并设置 module_project（窄口径数组命令
    // 检查，见 BindOptions）。其它诊断（10044/伪装代码等）保持原 warning
    // 口径。
    {
        bind::BindOptions check_options;
        check_options.project_dir = project_directory(input_path);
        check_options.source_name = input_path;
        // B101 D5：模块编译根（公开方法，窄口径数组命令检查）。
        check_options.module_project = true;
        // `.e` 内嵌的依赖方法不是本模块源码：按 0x0C 方法空间/隐藏
        // 程序集识别后跳过，避免把依赖方法体误报为祖先成员引用。
        bind::ModuleImportResult embedded_import;
        check_options.imported_method_tags = collect_e_module_method_tags(
            program, module_info, embedded_import);
        // B101：0x0C 记录的 0x49 类区间（内联模块同样没有 old→new 映射）
        // 也必须参与名称连接扫描，否则 depbad 的内联坏实现被整体跳过。
        bind::append_module_class_range_tags(program,
                                             check_options.imported_class_tags);
        auto checked = bind::check_bound_program(program, check_options);
        if (!checked.ok()) {
            context.err << kProgramName << ": ec: "
                        << checked.status().to_string() << "\n";
            return 3;
        }
        // B101：易模块源的有名空 `.数据类型`（ECL 10013）在消费者名称连接
        // 阶段必然致命，与 10006/10008 同口径拒绝写出 `.ec`。
        {
            bind::BindResult empty_check;
            bind::check_empty_data_types(program, empty_check);
            for (bind::BindDiagnostic& diagnostic :
                 empty_check.diagnostics) {
                checked.value().diagnostics.push_back(std::move(diagnostic));
            }
        }
        bool module_source_error = false;
        for (const bind::BindDiagnostic& diagnostic :
             checked.value().diagnostics) {
            if (!bind::is_module_source_fatal(diagnostic.code)) {
                continue;
            }
            module_source_error = true;
            context.err << kProgramName << ": ec: error["
                        << diagnostic.code << "]: ";
            if (!diagnostic.file.empty()) {
                context.err << diagnostic.file << ':';
                if (diagnostic.line != 0) {
                    context.err << diagnostic.line << ':';
                    if (diagnostic.column != 0) {
                        context.err << diagnostic.column << ':';
                    }
                }
                context.err << ' ';
            }
            context.err << diagnostic.message << "\n";
        }
        if (module_source_error) {
            context.err << kProgramName
                        << ": ec: 模块含 ECL 编译错误"
                           "（ECL_10006/ECL_10008/ECL_10013/ECL_10044/"
                           "ECL_10050/ECL_10051/ECL_10052/ECL_10128/"
                           "ECL_10129/ECL_10131/ECL_10134/"
                           "DECL_DLL_METHOD_DUPLICATE），已拒绝写出"
                           " .ec\n";
            return 3;
        }
    }

    // 0x0D：源 `.e` 段本身含非零易包名时原样保留；否则由 0x0C EPK 模块
    // 记录 + 依赖 `.ec` 的 0x300/0x0D 重建（B18 C18-4）。
    std::vector<std::string> epk_method_names;
    {
        const std::size_t epkg_index = find_segment(parsed, 0x0D007319u);
        bool source_has_names = false;
        if (epkg_index != parsed.segment_count()) {
            for (const std::uint8_t byte : parsed.data(epkg_index)) {
                if (byte != 0) {
                    source_has_names = true;
                    break;
                }
            }
        }
        if (!source_has_names) {
            auto rebuilt = rebuild_epk_method_names(input_path, program_model,
                                                    module_info);
            if (!rebuilt.ok()) {
                context.err << kProgramName << ": ec: "
                            << rebuilt.status().to_string() << "\n";
                return 3;
            }
            epk_method_names = rebuilt.take();
        }
    }

    // S3：按 ECL 模块编译规则重算三上限（own 只算消费者自身引用），
    // 构造 U（声明表 + 0x0C 正序模块库）→ F（删 own 全 0 声明行、模块行
    // 正序追加/合并），并把方法码/类型码/0x400 条目重映射到 F 下标。
    // 依赖缺失/不可读/无效/U 内库身份不合法都是 rc=3 硬错误，不得 warning
    // 后继续（CLAUDE.md 缺库硬错误；r31-ec-s3.md §5）。
    std::vector<model::ProgramSegment> dependency_programs;
    std::vector<EcDependencyBundle> dependency_bundles;
    std::vector<std::vector<model::SupportLib>> module_library_tables;
    std::vector<codegen::ModuleEcTagSpace> module_method_spaces;
    {
        const std::string e_directory = project_directory(input_path);
        std::unordered_map<std::string, std::size_t> parsed_by_path;
        for (const model::ModuleRecord& module :
             module_info.modules.modules) {
            for (const model::ModuleSpace& space : module.spaces) {
                module_method_spaces.push_back({space.tag, space.count});
            }
            if (module.path.empty()) {
                context.err << kProgramName << ": ec: error[EC_MODULE_PATH_MISSING]:"
                            << " 模块 \"" << module.name
                            << "\" 的 0x0C 记录没有路径，无法构造库索引空间 U\n";
                return 3;
            }
            // 解析规则与 t2e/模块导入同源（`$` → ET_ECOM_DIR/D:\e\ecom）。
            const bind::ModuleFileResolution dependency_resolution =
                bind::resolve_module_candidates(module.path, e_directory,
                                                module_dirs,
                                                module.file_size,
                                                module.file_time);
            std::string resolved = dependency_resolution.path;
            if (resolved.empty()) {
                resolved = resolve_epk_dependency(e_directory, module.path);
            }
            if (resolved.empty()) {
                std::string raw = strip_epk_dollar(module.path);
                const std::string candidate =
                    epk_path_is_absolute(raw)
                        ? raw
                        : common::path_join(e_directory, raw);
                context.err << kProgramName << ": ec: error[EC_MODULE_MISSING]:"
                            << " 模块 \"" << module.name
                            << "\" 的依赖 .ec 不存在: "
                            << absolute_path(candidate) << "\n";
                return 3;
            }
            if (dependency_resolution.ambiguous) {
                context.err << kProgramName << ": ec: error[EC_MODULE_INVALID]:"
                            << " 模块 \"" << module.name
                            << "\" 的依赖路径多候选、内容不同: " << resolved
                            << "\n";
                return 3;
            }
            const auto found = parsed_by_path.find(resolved);
            if (found != parsed_by_path.end()) {
                if (found->second < dependency_bundles.size()) {
                    dependency_bundles[found->second].flags |= module.flags;
                    if (dependency_bundles[found->second].name.empty()) {
                        dependency_bundles[found->second].name = module.name;
                    }
                }
                module_library_tables.push_back(
                    dependency_programs[found->second].support_libs);
                continue;
            }
            auto dependency_bytes = common::read_all(resolved);
            if (!dependency_bytes.ok()) {
                context.err << kProgramName
                            << ": ec: error[EC_MODULE_UNREADABLE]: 模块 \""
                            << module.name << "\" 依赖读取失败: "
                            << absolute_path(resolved) << ": "
                            << dependency_bytes.status().to_string() << "\n";
                return 3;
            }
            container::Container dependency;
            if (auto status = dependency.parse_buffer(dependency_bytes.take());
                !status.ok()) {
                context.err << kProgramName
                            << ": ec: error[EC_MODULE_INVALID]: 模块 \""
                            << module.name << "\" 依赖无效: "
                            << absolute_path(resolved) << ": "
                            << status.to_string() << "\n";
                return 3;
            }
            const std::size_t dependency_program_index =
                find_segment(dependency, model::kProgramSegmentTypeTag);
            if (dependency_program_index == dependency.segment_count()) {
                context.err << kProgramName
                            << ": ec: error[EC_MODULE_INVALID]: 模块 \""
                            << module.name << "\" 依赖无效: "
                            << absolute_path(resolved)
                            << ": 缺少程序段 0x300\n";
                return 3;
            }
            auto dependency_program = model::ProgramSegment::parse(
                dependency.data(dependency_program_index));
            if (!dependency_program.ok()) {
                context.err << kProgramName
                            << ": ec: error[EC_MODULE_INVALID]: 模块 \""
                            << module.name << "\" 依赖无效: "
                            << absolute_path(resolved) << ": "
                            << dependency_program.status().to_string() << "\n";
                return 3;
            }
            EcDependencyBundle bundle;
            bundle.path = resolved;
            bundle.name = module.name;
            bundle.flags = module.flags;
            bundle.program_model = dependency_program.value();
            bundle.info = model::parse_module_info(dependency);
            // 依赖 `.ec` 的 0x08 初始模块段：
            // u16 count + count×(u32 len + GBK name) + u32 4×count + TAG×count。
            // 只在严格对齐时采用；坏数据忽略并 warning（不崩溃）。
            {
                constexpr std::uint32_t kInitModuleTag = 0x08007319u;
                const std::size_t initial_index =
                    find_segment(dependency, kInitModuleTag);
                if (initial_index != dependency.segment_count()) {
                    const std::span<const std::uint8_t> data =
                        dependency.data(initial_index);
                    const auto read_u32_at = [&data](std::size_t offset) {
                        std::uint32_t value = 0;
                        for (int shift = 0; shift < 32; shift += 8) {
                            value |= static_cast<std::uint32_t>(
                                         data[offset +
                                              static_cast<std::size_t>(
                                                  shift / 8)])
                                     << shift;
                        }
                        return value;
                    };
                    bool valid = data.size() >= 2;
                    std::uint32_t count = 0;
                    std::size_t position = 2;
                    if (valid) {
                        count = static_cast<std::uint32_t>(data[0]) |
                                (static_cast<std::uint32_t>(data[1]) << 8);
                    }
                    std::vector<std::string> names;
                    if (valid) names.reserve(count);
                    for (std::uint32_t i = 0; valid && i < count; ++i) {
                        if (data.size() - position < 4) {
                            valid = false;
                            break;
                        }
                        const std::uint32_t length = read_u32_at(position);
                        position += 4;
                        if (length > data.size() - position) {
                            valid = false;
                            break;
                        }
                        const std::string_view raw(
                            reinterpret_cast<const char*>(data.data() +
                                                          position),
                            length);
                        position += length;
                        auto utf8 = common::gbk_to_utf8(raw);
                        if (!utf8.ok()) {
                            valid = false;
                            break;
                        }
                        names.push_back(utf8.take());
                    }
                    std::vector<std::uint32_t> tags;
                    if (valid) {
                        if (data.size() - position < 4 ||
                            read_u32_at(position) != 4 * count) {
                            valid = false;
                        } else {
                            position += 4;
                            if (data.size() - position < 4ull * count) {
                                valid = false;
                            } else {
                                tags.reserve(count);
                                for (std::uint32_t i = 0; i < count; ++i) {
                                    tags.push_back(read_u32_at(position));
                                    position += 4;
                                }
                                if (position != data.size()) valid = false;
                            }
                        }
                    }
                    if (valid) {
                        bundle.initial_module_names = std::move(names);
                        bundle.initial_module_tags = std::move(tags);
                    } else {
                        context.err << kProgramName
                                    << ": ec: warning: 模块 \"" << module.name
                                    << "\" 的 0x08 初始模块段格式无效，已忽略: "
                                    << absolute_path(resolved) << "\n";
                    }
                }
            }
            const std::size_t dependency_resource_index =
                find_segment(dependency, model::kResourceSegmentTypeTag);
            if (dependency_resource_index != dependency.segment_count()) {
                auto parsed_resource = model::ResourceSegment::parse(
                    dependency.data(dependency_resource_index));
                if (parsed_resource.ok()) {
                    bundle.resource_model = parsed_resource.take();
                    bundle.has_resource = true;
                }
            }
            {
                auto dependency_ast = codec::parse_e(
                    bundle.program_model,
                    bundle.has_resource ? &bundle.resource_model : nullptr);
                if (dependency_ast.ok()) {
                    bundle.program = dependency_ast.take();
                    bundle.has_ast = true;
                }
            }
            dependency_bundles.push_back(std::move(bundle));
            parsed_by_path.emplace(resolved, dependency_programs.size());
            dependency_programs.push_back(dependency_program.take());
            module_library_tables.push_back(
                dependency_programs.back().support_libs);
        }
    }
    // B101：依赖 `.ec` 自身（含未提升的非公开类）的方法体名称连接复核。
    // ECL 消费者导入本模块时会一并导入这些依赖，私有类的祖先成员引用
    // 同样在名称连接阶段致命；必须在写出前拒绝（rc=3、不写 `.ec`）。
    for (const EcDependencyBundle& bundle : dependency_bundles) {
        if (!bundle.has_ast) continue;
        const std::vector<bind::ModuleNameLinkDiagnostic> links =
            bind::check_module_name_link(bundle.program);
        bool fatal = false;
        for (const bind::ModuleNameLinkDiagnostic& link : links) {
            fatal = true;
            context.err << kProgramName << ": ec: error[" << link.code
                        << "]: 依赖模块 \"" << bundle.name << "\" ";
            if (!link.file.empty()) {
                context.err << link.file << ':';
                if (link.line != 0) {
                    context.err << link.line << ':';
                    if (link.column != 0) context.err << link.column << ':';
                }
                context.err << ' ';
            }
            context.err << link.message << "\n";
        }
        if (fatal) {
            context.err << kProgramName
                        << ": ec: 依赖模块含 ECL 消费者名称连接错误"
                           "（ECL_10006/ECL_10008），已拒绝写出 .ec\n";
            return 3;
        }
    }
    // 消费者自有 0x400 条目：`.e` 资源段只在有窗口时解析（winown 证据）。
    model::WindowSet consumer_windows;
    bool have_consumer_windows = false;
    if (resource_ptr != nullptr) {
        auto parsed_windows = model::WindowSet::from_resource(
            resource_model, parsed.data(resource_index));
        if (parsed_windows.ok()) {
            consumer_windows = parsed_windows.take();
            have_consumer_windows = true;
        } else {
            context.err << kProgramName << ": ec: warning: 0x400 窗口条目解析"
                        << "失败，跳过资源类型码重映射: "
                        << parsed_windows.status().to_string() << "\n";
        }
    }
    // U：声明行（原顺序）+ 依赖独占行（0x0C 模块顺序、依赖 `.ec` 表顺序）。
    std::vector<codegen::ModuleEcLibrarySource> library_space =
        codegen::build_module_ec_library_space(
            program_model.support_libs, module_library_tables);
    std::vector<codegen::ModuleEcLibraryIdentity> library_identities;
    library_identities.reserve(library_space.size());
    for (const codegen::ModuleEcLibrarySource& source : library_space) {
        library_identities.push_back({source.short_name, source.guid});
    }
    const std::vector<std::uint32_t> own_window_type_codes =
        have_consumer_windows
            ? collect_window_type_codes(consumer_windows, 0)
            : std::vector<std::uint32_t>();
    const codegen::ModuleEcLimitResult limit_result =
        codegen::scan_module_ec_limits(
            program, &program_model, dependency_programs, library_identities,
            std::span<const codegen::ModuleEcTagSpace>(module_method_spaces),
            std::span<const std::uint32_t>(own_window_type_codes),
            debug_build);
    if (!limit_result.ok()) {
        for (const std::string& error : limit_result.errors) {
            context.err << kProgramName << ": ec: " << error << "\n";
        }
        return 3;
    }

    // S3 步 3：U → F（声明 own==0 删除；模块正序追加/合并；三上限 max）。
    auto final_plan = codegen::plan_module_ec_final(
        std::span<const codegen::ModuleEcLibrarySource>(library_space),
        std::span<const codegen::SupportLibraryLimits>(
            limit_result.own_libraries),
        std::span<const std::vector<model::SupportLib>>(module_library_tables));
    if (!final_plan.ok()) {
        context.err << kProgramName << ": ec: "
                    << final_plan.status().to_string() << "\n";
        return 3;
    }
    const codegen::ModuleEcFinalPlan& plan = final_plan.value();

    // S1：F 每一行都刷新为本机已安装库；缺库/GUID/版本不符 → 硬错误。
    std::vector<codegen::ModuleEcLibrarySource> final_space;
    std::vector<codegen::SupportLibraryLimits> final_limits;
    final_space.reserve(plan.rows.size());
    final_limits.reserve(plan.rows.size());
    for (const codegen::ModuleEcFinalRow& row : plan.rows) {
        final_space.push_back({row.short_name, row.guid, row.major, row.minor,
                               row.declared});
        final_limits.push_back(row.limits);
    }
    auto refreshed_libraries = codegen::refresh_module_ec_libraries(
        std::span<const codegen::ModuleEcLibrarySource>(final_space),
        std::span<const codegen::SupportLibraryLimits>(final_limits),
        project_directory(input_path));
    if (!refreshed_libraries.ok()) {
        context.err << kProgramName << ": ec: "
                    << refreshed_libraries.status().to_string() << "\n";
        return 3;
    }
    std::vector<writer::SupportLibraryDescriptor> library_table;
    library_table.reserve(refreshed_libraries.value().size());
    for (const codegen::ModuleEcLibraryRow& row : refreshed_libraries.value()) {
        writer::SupportLibraryDescriptor descriptor;
        descriptor.short_name = row.short_name;
        descriptor.guid = row.guid;
        descriptor.major = row.major;
        descriptor.minor = row.minor;
        descriptor.display_name = row.display_name;
        descriptor.command_count_limit = row.limits.command;
        descriptor.object_ref_limit = row.limits.object;
        descriptor.constant_ref_limit = row.limits.constant;
        library_table.push_back(std::move(descriptor));
    }

    // S3 步 4/5：`.e` 通路保留 ECL 原始 seg5，只做 21/6A、1C、23、39 定点
    // 改写。必须先用**未重映射**的 Member.u32a 收集 patch，再重映射程序表
    // 类型码，避免同一类型码被映射两次。
    std::vector<codec::MethodCodeBytes> patched_sections;
    patched_sections.reserve(program.methods.size());
    {
        std::unordered_map<std::uint32_t, const model::Method*> by_tag;
        by_tag.reserve(program_model.methods.size() * 2 + 1);
        for (const model::Method& method : program_model.methods) {
            by_tag.emplace(method.tag, &method);
        }
        for (const ast::Method& method : program.methods) {
            const auto found = by_tag.find(method.tag);
            if (found == by_tag.end()) {
                context.err << kProgramName
                            << ": ec: 方法 TAG 在原始程序段中不存在: "
                            << hex_u32(method.tag) << "\n";
                return 3;
            }
            const model::Method& source = *found->second;
            codec::MethodCodeBytes copy;
            copy.seg0 = source.sections.data[0];
            copy.seg1 = source.sections.data[1];
            copy.seg2 = source.sections.data[2];
            copy.seg3 = source.sections.data[3];
            copy.seg4 = source.sections.data[4];
            copy.seg5 = source.sections.data[5];
            std::vector<ModuleEcBytePatch> patches;
            ModuleEcPatchCollector collector(
                program, library_space, plan.map, patches);
            collector.reset();
            if (method.body != 0) collector.visit_stmt(method.body);
            for (const ModuleEcBytePatch& patch : patches) {
                if (patch.offset + patch.size > copy.seg5.size()) {
                    context.err << kProgramName
                                << ": ec: 方法段 patch 越界: "
                                << hex_u32(method.tag) << " offset="
                                << patch.offset << "\n";
                    return 3;
                }
                for (std::uint8_t i = 0; i < patch.size; ++i) {
                    copy.seg5[patch.offset + i] =
                        static_cast<std::uint8_t>(patch.value >> (8 * i));
                }
            }
            patched_sections.push_back(std::move(copy));
        }
    }
    // seg5 patch 收集完成后，程序表类型码（方法返回/变量/全局/类型成员/
    // DLL/成员接收者）一次性重映射到 F。
    remap_program_ec_type_codes(program, library_space, plan.map);

    // C41-3b：0x0C bit0=1 的直接依赖公开面提升（真实模块 `.ec`）。
    std::unordered_map<std::uint32_t, codec::MethodCodeBytes>
        existing_sections;
    if (patched_sections.size() == program.methods.size()) {
        existing_sections.reserve(program.methods.size() * 2 + 1);
        for (std::size_t i = 0; i < program.methods.size(); ++i) {
            existing_sections.emplace(program.methods[i].tag,
                                      patched_sections[i]);
        }
    }
    EcPromitionOutput promotion;
    bool has_promotion = false;
    for (const EcDependencyBundle& bundle : dependency_bundles) {
        if ((bundle.flags & 1u) != 0 && bundle.has_ast) {
            has_promotion = true;
            break;
        }
    }
    for (EcDependencyBundle& bundle : dependency_bundles) {
        if ((bundle.flags & 1u) == 0) continue;
        if (!bundle.has_ast) {
            promotion.warnings.push_back("依赖模块 " + bundle.name +
                                         " 的 AST 不可用，跳过公开面提升");
            continue;
        }
        model::ResourceSegment* mutable_resource =
            resource_ptr != nullptr
                ? const_cast<model::ResourceSegment*>(resource_ptr)
                : &resource_model;
        std::string promotion_error;
        if (!promote_ec_dependency(program, mutable_resource, module_info,
                                   bundle, promotion, promotion_error)) {
            context.err << kProgramName << ": ec: " << promotion_error
                        << "\n";
            return 3;
        }
        // initial_modules/initial_tags 在 promote_ec_dependency 成功路径内
        // 按 bundle 实际提升结果追加；跳过（窗口/DLL 参数等）不追加。
    }
    // 预克隆常量必须在配对（ec_pair_consumer_clones 按旧 TAG 建立映射）之后
    // 再删除：提前删除会让常量旧 TAG 无法映射到提升后的新 TAG，A 自身方法体
    // 里的 `#常量` 引用会残留指向已删除的克隆（ECL 10002/10010）。
    if (has_promotion) {
        ec_prune_imported_constants(
            program,
            resource_ptr != nullptr
                ? const_cast<model::ResourceSegment*>(resource_ptr)
                : &resource_model,
            module_info);
    }
    if (promotion.promoted) {
        ec_hide_imported_clones(program, module_info);
        std::string layout_error;
        if (!ec_rebuild_variable_layout(program, promotion.global_tags,
                                        layout_error)) {
            context.err << kProgramName << ": ec: " << layout_error << "\n";
            return 3;
        }
        std::unordered_map<std::uint32_t, std::size_t> promoted_index;
        for (std::size_t i = 0; i < promotion.section_tags.size(); ++i) {
            promoted_index.emplace(promotion.section_tags[i], i);
        }
        std::vector<codec::MethodCodeBytes> rebuilt_sections;
        rebuilt_sections.reserve(program.methods.size());
        std::vector<ModuleEcBytePatch> ref_patches;
        PromotionRefPatchCollector ref_collector(
            program, promotion.clone_to_new, ref_patches);
        for (const ast::Method& method : program.methods) {
            const auto existing = existing_sections.find(method.tag);
            if (existing != existing_sections.end()) {
                codec::MethodCodeBytes section = existing->second;
                // A 自身方法体里指向旧克隆 TAG 的引用改为提升后的 TAG。
                ref_patches.clear();
                ref_collector.reset();
                if (method.body != 0) ref_collector.visit_stmt(method.body);
                for (const ModuleEcBytePatch& patch : ref_patches) {
                    if (patch.offset + patch.size > section.seg5.size()) {
                        context.err << kProgramName
                                    << ": ec: 方法段 patch 越界: "
                                    << hex_u32(method.tag)
                                    << " offset=" << patch.offset << "\n";
                        return 3;
                    }
                    for (std::uint8_t i = 0; i < patch.size; ++i) {
                        section.seg5[patch.offset + i] =
                            static_cast<std::uint8_t>(patch.value >> (8 * i));
                    }
                }
                rebuilt_sections.push_back(std::move(section));
                continue;
            }
            const auto promoted = promoted_index.find(method.tag);
            if (promoted != promoted_index.end() &&
                promoted->second < promotion.sections.size()) {
                rebuilt_sections.push_back(
                    promotion.sections[promoted->second]);
            }
        }
        patched_sections = std::move(rebuilt_sections);
        // 0x0D 易包方法名表与 program.methods 同序；提升方法没有 EPK 名。
        if (!epk_method_names.empty() &&
            epk_method_names.size() < program.methods.size()) {
            epk_method_names.resize(program.methods.size());
        }
    }
    for (const std::string& warning : promotion.warnings) {
        context.err << kProgramName << ": ec: warning: " << warning << "\n";
    }

    // S3 步 6：0x400 窗口/控件/菜单条目首 4B 类型码 patch。
    std::vector<writer::ContainerWriteRequest::ResourceTypePatch>
        resource_patches;
    if (have_consumer_windows) {
        const auto add_entry = [&](const model::Control& control) {
            const std::uint32_t type_code = remap_module_ec_type_code(
                program, library_space, plan.map, control.type_code);
            if (type_code != control.type_code) {
                resource_patches.push_back(
                    {control.raw_span.offset, type_code});
            }
        };
        for (const model::WindowModel& window : consumer_windows.windows) {
            add_entry(window.self_entry);
            for (const model::Control& control : window.controls) add_entry(control);
            for (const model::Menu& menu : window.menus) {
                const std::uint32_t type_code = remap_module_ec_type_code(
                    program, library_space, plan.map, menu.type_code);
                if (type_code != menu.type_code) {
                    resource_patches.push_back(
                        {menu.raw_span.offset, type_code});
                }
            }
        }
    }

    // B101：依赖提升后的最终 program 复核。提升把依赖公开面克隆进本模块，
    // ECL 消费者导入最终 `.ec` 时会对其全部类做名称连接；任何 10006/10008
    // 都必须在写出前拒绝（合法模块不产生诊断，产物字节不变）。
    {
        const std::vector<bind::ModuleNameLinkDiagnostic> links =
            bind::check_module_name_link(program);
        bool fatal = false;
        for (const bind::ModuleNameLinkDiagnostic& link : links) {
            fatal = true;
            context.err << kProgramName << ": ec: error[" << link.code
                        << "]: ";
            if (!link.file.empty()) {
                context.err << link.file << ':';
                if (link.line != 0) {
                    context.err << link.line << ':';
                    if (link.column != 0) context.err << link.column << ':';
                }
                context.err << ' ';
            }
            context.err << link.message << "\n";
        }
        if (fatal) {
            context.err << kProgramName
                        << ": ec: 模块含 ECL 消费者名称连接错误"
                           "（ECL_10006/ECL_10008），已拒绝写出 .ec\n";
            return 3;
        }
    }

    writer::ContainerWriteRequest request;
    request.program = &program;
    request.original = &parsed;
    request.program_model = promotion.promoted ? nullptr : &program_model;
    if (promotion.promoted) {
        // 自工程公开类在前、提升类在后（IDE 真实模块实测顺序）。
        for (const model::PublicAction& action : module_info.public_actions) {
            if (action.action == 1 &&
                !ec_tag_in_module_ranges(module_info, action.tag)) {
                request.module_ec_public_actions.emplace_back(action.tag, 1u);
            }
        }
        for (const auto& [tag, action] : promotion.actions) {
            request.module_ec_public_actions.emplace_back(tag, action);
        }
        request.module_ec_initial_modules = promotion.initial_modules;
        request.module_ec_head0 = promotion.head0;
        // 0x08 尾部：u32(4×count) + 每模块启动 TAG（小端）。TAG 由
        // promote_ec_dependency 按依赖 0x08 / library_tail[1] 动态映射。
        request.module_ec_initial_tail.clear();
        if (!promotion.initial_modules.empty() &&
            promotion.initial_tags.size() ==
                promotion.initial_modules.size()) {
            const std::uint32_t byte_count = static_cast<std::uint32_t>(
                4 * promotion.initial_tags.size());
            const auto append_u32 = [&request](std::uint32_t value) {
                for (int shift = 0; shift < 32; shift += 8) {
                    request.module_ec_initial_tail.push_back(
                        static_cast<std::uint8_t>(value >> shift));
                }
            };
            append_u32(byte_count);
            for (const std::uint32_t tag : promotion.initial_tags) {
                append_u32(tag);
            }
        }
    }
    request.resource_model = resource_ptr;
    if (promotion.promoted && request.resource_model == nullptr) {
        request.resource_model = &resource_model;
    }
    request.method_sections = std::span<const codec::MethodCodeBytes>(
        patched_sections.data(), patched_sections.size());
    request.resource_type_patches = std::move(resource_patches);
    request.module_ec = true;
    request.debug_build = debug_build;
    request.module_ec_libraries = std::move(library_table);
    request.module_ec_libraries_override = true;
    if (!epk_method_names.empty()) {
        request.epk_method_names = epk_method_names;
    }
    auto written = writer::write_container(request);
    if (!written.ok()) {
        context.err << kProgramName << ": ec: "
                    << written.status().to_string() << "\n";
        return 3;
    }
    const std::vector<std::uint8_t>& container_bytes = written.value();

    // B102：目标已是 EPK 声明桩时拒绝覆盖（防止把声明路径当实现输出）；
    // 目标为带实现模块则放行（正常重编）。
    if (const int code = guard_ec_target_overwrite(
            context.err, "ec", output_path, false, force);
        code != 0) {
        return code;
    }

    std::string directory;
    if (auto status = ensure_parent_directory(output_path, directory);
        !status.ok()) {
        context.err << kProgramName << ": ec: " << status.to_string() << "\n";
        return 3;
    }
    if (auto status = common::write_all(output_path, container_bytes);
        !status.ok()) {
        context.err << kProgramName << ": ec: 写入失败 " << output_path << ": "
                    << status.to_string() << "\n";
        // 写失败可能留下截断的 `.ec`；不保留半成品。
        (void)common::remove_file(output_path);
        return 3;
    }

    std::size_t public_actions = 0;
    for (const model::PublicAction& action : module_info.public_actions) {
        if (action.action == 1) ++public_actions;
    }
    context.out << "ec: file=" << output_path
                << " bytes=" << container_bytes.size()
                << " methods=" << program.methods.size()
                << " public_actions=" << public_actions << "\n";
    if (stats) {
        context.out << "ec: methods=" << program.methods.size()
                    << " assemblies=" << program.assemblies.size()
                    << " consts=" << program.consts.size() << "\n";
    }
    return 0;
}
}  // namespace ecxx::cli
