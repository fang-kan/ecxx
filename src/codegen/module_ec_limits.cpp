#include "codegen/module_ec_limits.h"

#include "ast/visit.h"
#include "common/text_util.h"

#include <algorithm>
#include <optional>
#include <string_view>
#include <unordered_map>

namespace ecxx::codegen {
namespace {

constexpr std::uint32_t kTypeArrayFlag = 0x20000000u;
constexpr std::uint32_t kModuleLibTypeBase = 0x4000u;
constexpr std::uint32_t kBasicTypeBase = 0x80000000u;
constexpr std::uint32_t kCommandReturn = 13;      // 返回
constexpr std::uint32_t kCommandAssign = 52;     // 赋值
constexpr std::uint32_t kCommandAssignChain = 53;  // 连续赋值
constexpr std::string_view kTemporarySubprogram = "_临时子程序";

// 库索引空间 U 的身份表；调用方未提供时回退到 program.libraries。
std::vector<ModuleEcLibraryIdentity> make_space(
    const ast::Program& program,
    std::span<const ModuleEcLibraryIdentity> library_space) {
    if (!library_space.empty()) {
        return std::vector<ModuleEcLibraryIdentity>(library_space.begin(),
                                                    library_space.end());
    }
    std::vector<ModuleEcLibraryIdentity> space;
    space.reserve(program.libraries.size());
    for (std::size_t i = 0; i < program.libraries.size(); ++i) {
        ModuleEcLibraryIdentity entry;
        entry.short_name = std::string(ast::string_at(program, program.libraries[i]));
        for (const ast::SupportLibDeclaration& declaration :
             program.library_declarations) {
            if (declaration.index != i) continue;
            entry.guid = std::string(ast::string_at(program, declaration.guid));
            break;
        }
        space.push_back(std::move(entry));
    }
    return space;
}

std::optional<std::size_t> find_library_by_name(
    std::span<const ModuleEcLibraryIdentity> space, std::string_view name) {
    if (name.empty()) return std::nullopt;
    const std::string wanted = common::ascii_lower_copy(name);
    for (std::size_t i = 0; i < space.size(); ++i) {
        if (common::ascii_lower_copy(space[i].short_name) == wanted) return i;
    }
    return std::nullopt;
}

std::optional<std::size_t> find_library_by_guid(
    std::span<const ModuleEcLibraryIdentity> space, std::string_view guid) {
    const std::string wanted = common::normalize_guid(guid, /*strip_tab=*/false);
    if (wanted.empty()) return std::nullopt;
    for (std::size_t i = 0; i < space.size(); ++i) {
        if (!space[i].guid.empty() &&
            common::normalize_guid(space[i].guid, /*strip_tab=*/false) == wanted) {
            return i;
        }
    }
    return std::nullopt;
}

// Ref → 库索引空间 U 下标。模块私有库（module_libraries）按短名归并回 U。
std::optional<std::size_t> library_for_ref(
    const ast::Program& program,
    std::span<const ModuleEcLibraryIdentity> space, const ast::Ref& ref) {
    if (ref.module_lib != ast::kNoModuleLibrary &&
        ref.module_lib < program.module_libraries.size()) {
        return find_library_by_name(
            space,
            ast::string_at(program, program.module_libraries[ref.module_lib]));
    }
    if (ref.lib < space.size()) return static_cast<std::size_t>(ref.lib);
    return std::nullopt;
}

// 类型码 → 库索引空间 U 下标；基础类型（0x80000000 段）/无库/越界返回空。
std::optional<std::size_t> library_for_type_code(
    const ast::Program& program,
    std::span<const ModuleEcLibraryIdentity> space, std::uint32_t code) {
    const std::uint32_t bare = code & ~kTypeArrayFlag;
    if (bare == 0 || (bare & kBasicTypeBase) != 0) return std::nullopt;
    const std::uint32_t high = (bare >> 16) & 0xFFFFu;
    if (high == 0) return std::nullopt;
    if (high >= kModuleLibTypeBase) {
        const std::size_t index = high - kModuleLibTypeBase;
        if (index >= program.module_libraries.size()) return std::nullopt;
        return find_library_by_name(
            space,
            ast::string_at(program, program.module_libraries[index]));
    }
    const std::size_t index = high - 1;
    if (index < space.size()) return index;
    return std::nullopt;
}

// 模块方法：方法 TAG 落在 0x0C 记录的 0x04 区间，或方法 owner 落在
// 0x09（程序集）区间。hidstub/eDBx 的模块方法 owner 是隐藏临时程序集，
// 只有方法 TAG 能稳定命中，因此主判定用 TAG。
bool in_module_space(std::span<const ModuleEcTagSpace> spaces,
                     std::uint32_t tag, std::uint32_t high_byte) {
    if (tag == 0) return false;
    for (const ModuleEcTagSpace& space : spaces) {
        if (((space.tag >> 24) & 0xFFu) != high_byte) continue;
        const std::uint64_t begin = space.tag;
        const std::uint64_t end = begin + space.count;
        if (tag >= begin && tag < end) return true;
    }
    return false;
}

class LimitScanner final : public ast::RecursiveVisitor {
public:
    LimitScanner(const ast::Program& program,
                 std::span<const ModuleEcLibraryIdentity> space,
                 std::span<const ModuleEcTagSpace> module_method_spaces,
                 ModuleEcLimitResult& result)
        : RecursiveVisitor(program),
          program_(program),
          space_(space),
          module_method_spaces_(module_method_spaces),
          result_(result) {}

    void scan_method(const ast::Method& method) {
        // S3 own：模块方法体/返回/参数/局部全部不计入消费者自身引用。
        // 0x04 区间按方法 TAG 判定；owner 若落在模块 0x09 程序集区间也跳过。
        if (in_module_space(module_method_spaces_, method.tag, 0x04u)) return;
        if (in_module_space(module_method_spaces_, method.owner, 0x09u)) return;
        reset();
        note_type(method.ret_type);
        note_vars(method.params);
        note_vars(method.locals);
        if (method.body != 0) visit_stmt(method.body);
    }

    void scan_window_type(std::uint32_t code) { note_type(code); }

    // 声明表（程序集成员/全局/类型成员/DLL）的对象类型码。
    void scan_type(std::uint32_t code) { note_type(code); }

    void enter_stmt(ast::StmtId id, const ast::Stmt& stmt) override {
        (void)id;
        switch (stmt.kind) {
            case ast::StmtKind::Return:
                note_core_command(kCommandReturn);
                break;
            case ast::StmtKind::Assign:
                note_core_command(kCommandAssign);
                break;
            case ast::StmtKind::AssignChain:
                note_core_command(kCommandAssignChain);
                break;
            default:
                break;
        }
        note_command_ref(stmt.ref);
    }

    void enter_expr(ast::ExprId id, const ast::Expr& expr) override {
        (void)id;
        if (expr.kind == ast::ExprKind::Literal) {
            if (expr.lit_kind ==
                static_cast<std::uint8_t>(ast::LitKind::LibConst)) {
                note_lib_const(expr);
                return;
            }
            if (expr.lit_kind ==
                static_cast<std::uint8_t>(ast::LitKind::TypeEnum)) {
                note_type_enum(expr);
                return;
            }
        }
        // Member.u32a 是接收者类型码；库类型计入 object（S4 Member 重映射
        // 同口径）。命令引用统一按 Ref.kind 过滤，变量/常量不会误计。
        if (expr.kind == ast::ExprKind::Member) note_type(expr.u32a);
        note_command_ref(expr.ref);
    }

private:
    std::string_view library_name(std::size_t library) const {
        if (library < space_.size()) return space_[library].short_name;
        return {};
    }

    void note_core_command(std::uint32_t tag) {
        if (space_.empty()) return;
        note_command(0, tag);
    }

    void note_command(std::size_t library, std::uint32_t tag) {
        if (library >= result_.libraries.size()) return;
        if (tag == 0xFFFFFFFFu) {
            result_.errors.push_back("命令序号溢出: 库 " +
                                     std::string(library_name(library)));
            return;
        }
        SupportLibraryLimits& limits = result_.libraries[library];
        limits.command = std::max(limits.command, tag + 1);
    }

    void note_command_ref(ast::RefId id) {
        const ast::Ref* ref = ast::ref_at(program_, id);
        if (ref == nullptr) return;
        if (ref->kind != ast::RefKind::Core && ref->kind != ast::RefKind::Lib) {
            return;
        }
        const std::optional<std::size_t> library =
            library_for_ref(program_, space_, *ref);
        if (!library) return;
        note_command(*library, ref->tag);
    }

    void note_lib_const(const ast::Expr& expr) {
        std::optional<std::size_t> library;
        if (const ast::Ref* ref = ast::ref_at(program_, expr.ref);
            ref != nullptr && ref->kind == ast::RefKind::LibConst) {
            library = library_for_ref(program_, space_, *ref);
        }
        if (!library && !space_.empty()) {
            // 合成/文本态缺少有效 ref 时按 krnln 计；不猜测其它库。
            library = 0;
        }
        if (!library || *library >= result_.libraries.size()) return;
        if (expr.u32b == 0xFFFFFFFFu) {
            result_.errors.push_back("库常量序号溢出: 库 " +
                                     std::string(library_name(*library)));
            return;
        }
        std::uint32_t value = expr.u32b + 1;
        // `.e` 的 0x1C 码高 16 位 = 下标 + 1；txt 改写后同样打包。
        if (const ast::Ref* ref = ast::ref_at(program_, expr.ref); ref != nullptr) {
            value = std::max(value, (ref->tag >> 16) & 0xFFFFu);
        }
        if (value > 0xFFFFu) {
            result_.errors.push_back(
                "库常量序号超过 u16: 库 " +
                std::string(library_name(*library)) + " 值 " +
                std::to_string(value));
            return;
        }
        SupportLibraryLimits& limits = result_.libraries[*library];
        limits.constant = std::max(limits.constant,
                                   static_cast<std::uint16_t>(value));
    }

    // TypeEnum：0x23 的 code 低 16 位 = 类型序号 + 1，高 16 位 = 库序号 + 1。
    // ECL 模块编译把它计入 object（s4x2：`#表格常量.文本型` → eGrid 0/2/0）；
    // 与 b25 的“TypeEnum 不计对象”冲突时以本轮 ECL 产物为准。
    void note_type_enum(const ast::Expr& expr) {
        const ast::Ref* ref = ast::ref_at(program_, expr.ref);
        if (ref == nullptr) return;
        const std::uint32_t ordinal = ref->tag & 0xFFFFu;
        if (ordinal == 0) return;
        std::optional<std::size_t> library = library_for_ref(program_, space_, *ref);
        if (!library && ref->lib < space_.size()) library = ref->lib;
        if (!library || *library >= result_.libraries.size()) return;
        SupportLibraryLimits& limits = result_.libraries[*library];
        limits.object = std::max(
            limits.object,
            static_cast<std::uint16_t>(
                std::min<std::uint32_t>(ordinal, 0xFFFFu)));
    }

    void note_type(std::uint32_t code) {
        if (code == 0) return;
        const std::uint32_t bare = code & ~kTypeArrayFlag;
        const std::uint16_t ordinal = static_cast<std::uint16_t>(bare & 0xFFFFu);
        if (ordinal == 0) return;  // 1 基序号，0 视为无类型
        const std::optional<std::size_t> library =
            library_for_type_code(program_, space_, code);
        if (!library || *library >= result_.libraries.size()) return;
        SupportLibraryLimits& limits = result_.libraries[*library];
        limits.object = std::max(limits.object, ordinal);
    }

    void note_vars(ast::Range range) {
        if (range.begin > program_.vars.size()) return;
        const std::size_t count =
            std::min<std::size_t>(range.count,
                                  program_.vars.size() - range.begin);
        for (std::size_t i = 0; i < count; ++i) {
            note_type(program_.vars[range.begin + i].type);
        }
    }

    const ast::Program& program_;
    std::span<const ModuleEcLibraryIdentity> space_;
    std::span<const ModuleEcTagSpace> module_method_spaces_;
    ModuleEcLimitResult& result_;
};

std::string_view original_method_name(
    const ast::Program& program, const model::ProgramSegment* original_model,
    std::size_t index, const ast::Method& method,
    const std::unordered_map<std::uint32_t, ast::StringId>& hidden_names) {
    if (const auto found = hidden_names.find(method.tag);
        found != hidden_names.end() && found->second != 0) {
        return ast::string_at(program, found->second);
    }
    if (method.name != 0) return ast::string_at(program, method.name);
    if (original_model != nullptr && index < program.method_model_indices.size()) {
        const std::size_t model_index = program.method_model_indices[index];
        if (model_index < original_model->methods.size()) {
            return original_model->methods[model_index].name;
        }
    }
    return {};
}

}  // namespace

ModuleEcLimitResult scan_module_ec_limits(
    const ast::Program& program, const model::ProgramSegment* original_model,
    std::span<const model::ProgramSegment> dependencies,
    std::span<const ModuleEcLibraryIdentity> library_space,
    std::span<const ModuleEcTagSpace> module_method_spaces,
    std::span<const std::uint32_t> window_type_codes, bool debug_build) {
    ModuleEcLimitResult result;
    const std::vector<ModuleEcLibraryIdentity> space =
        make_space(program, library_space);
    result.libraries.resize(space.size());

    std::unordered_map<std::uint32_t, ast::StringId> hidden_names;
    hidden_names.reserve(program.hidden_method_original_names.size() * 2 + 1);
    for (const auto& entry : program.hidden_method_original_names) {
        hidden_names.emplace(entry.first, entry.second);
    }

    LimitScanner scanner(program, space, module_method_spaces, result);
    for (std::size_t i = 0; i < program.methods.size(); ++i) {
        const ast::Method& method = program.methods[i];
        if (original_method_name(program, original_model, i, method,
                                 hidden_names) == kTemporarySubprogram &&
            !debug_build) {
            // R1/p45：发布版整个 `_临时子程序` 体与变量表都不计；
            // `--debug-build` 保留方法体，故其引用面必须计入三上限。
            continue;
        }
        scanner.scan_method(method);
    }

    // 声明表：程序集成员、全局变量、自定义类型成员、DLL 返回/参数。
    // 方法返回/参数/局部已在 scan_method 中计入。
    for (const ast::Assembly& assembly : program.assemblies) {
        if (assembly.members.begin > program.vars.size()) continue;
        const std::size_t count = std::min<std::size_t>(
            assembly.members.count,
            program.vars.size() - assembly.members.begin);
        for (std::size_t i = 0; i < count; ++i) {
            scanner.scan_type(program.vars[assembly.members.begin + i].type);
        }
    }
    if (program.globals.begin <= program.vars.size()) {
        const std::size_t count = std::min<std::size_t>(
            program.globals.count,
            program.vars.size() - program.globals.begin);
        for (std::size_t i = 0; i < count; ++i) {
            scanner.scan_type(program.vars[program.globals.begin + i].type);
        }
    }
    for (const ast::TypeDecl& type : program.types) {
        if (type.members.begin > program.vars.size()) continue;
        const std::size_t count = std::min<std::size_t>(
            type.members.count, program.vars.size() - type.members.begin);
        for (std::size_t i = 0; i < count; ++i) {
            scanner.scan_type(program.vars[type.members.begin + i].type);
        }
    }
    for (const ast::DllDecl& dll : program.dlls) {
        scanner.scan_type(dll.ret_type);
        if (dll.params.begin > program.vars.size()) continue;
        const std::size_t count = std::min<std::size_t>(
            dll.params.count, program.vars.size() - dll.params.begin);
        for (std::size_t i = 0; i < count; ++i) {
            scanner.scan_type(program.vars[dll.params.begin + i].type);
        }
    }
    // 消费者自有 0x400 窗口/控件/菜单条目类型码（S3 winown）。
    for (const std::uint32_t code : window_type_codes) {
        scanner.scan_window_type(code);
    }

    // own 快照：依赖 `.ec` 头从下面开始只进 libraries，不再影响删除判定。
    result.own_libraries = result.libraries;

    // 依赖 `.ec` 头：三字段分别取 max；GUID 优先、短名兜底。
    // 匹配范围是库索引空间 U（声明行 + 依赖独占行），因此依赖独占库的
    // 三上限也会落到 U 对应行，而不是被丢弃。
    for (const model::ProgramSegment& dependency : dependencies) {
        for (const model::SupportLib& library : dependency.support_libs) {
            std::optional<std::size_t> index =
                find_library_by_guid(space, library.guid);
            if (!index) {
                index = find_library_by_name(space, library.short_name);
            }
            if (!index || *index >= result.libraries.size()) continue;
            SupportLibraryLimits& limits = result.libraries[*index];
            limits.command = std::max(limits.command,
                                      library.command_count_limit);
            limits.object = std::max(limits.object, library.object_ref_limit);
            limits.constant =
                std::max(limits.constant, library.constant_ref_limit);
        }
    }
    return result;
}

}  // namespace ecxx::codegen
