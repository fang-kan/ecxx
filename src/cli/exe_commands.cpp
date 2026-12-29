#include "cli/cli_internal.h"

#include "common/library_env.h"
#include "text/gbk_text_check.h"

#include <filesystem>
#include <optional>

namespace ecxx::cli {

// 定义在本文件后部（UTF-8 ↔ std::filesystem::path）。
std::filesystem::path utf8_native_path(std::string_view path);
std::string utf8_native_string(const std::filesystem::path& path);

namespace {

// 读取 UTF-16 环境变量并转 UTF-8（Git Bash 等把中文路径按本地代码页传入
// 时，std::getenv 的窄字节不是 UTF-8；GetEnvironmentVariableW 直接拿宽字符）。
std::string env_utf8(const wchar_t* name) {
    wchar_t buffer[4096];
    const DWORD length =
        GetEnvironmentVariableW(name, buffer, sizeof(buffer) / sizeof(buffer[0]));
    if (length == 0 || length >= sizeof(buffer) / sizeof(buffer[0])) {
        return {};
    }
    auto text =
        common::wide_to_utf8(std::wstring_view(buffer, length));
    return text.ok() ? text.take() : std::string();
}

// 诊断（ECXX_DIAG_EPK_DIR）：把目录下每个 `.epk` 的库描述表与宿主
// LinkImage 库表逐项对齐。EPK 装载时按短名/GUID 在宿主已加载库中解析；
// 宿主缺库会在首次调用该库命令/类型时表现为 NULL 描述符 AV。显式开关
// 才执行，默认不读目录、不影响产物。返回失败表示发现缺库。
common::Status audit_epk_directory(
    std::string_view utf8_dir,
    const std::vector<codegen::StaticLibraryInfo>& host_libraries,
    const std::vector<std::string>* import_keys, std::ostream& err) {
    std::unordered_set<std::string> host_names;
    host_names.insert("krnln");
    for (const codegen::StaticLibraryInfo& library : host_libraries) {
        host_names.insert(common::ascii_lower_copy(library.short_name));
    }
    std::error_code ec;
    const std::filesystem::path directory =
        utf8_native_path(utf8_dir);
    if (directory.empty() ||
        !std::filesystem::is_directory(directory, ec) || ec) {
        return common::Status::failure(
            "diag-linkimage: ECXX_DIAG_EPK_DIR 不是目录: " +
            std::string(utf8_dir));
    }
    std::vector<std::filesystem::path> epks;
    for (std::filesystem::recursive_directory_iterator it(directory, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec) || ec) continue;
        std::string name = utf8_native_string(it->path().filename());
        std::string lower = common::ascii_lower_copy(name);
        if (lower.size() >= 4 &&
            lower.compare(lower.size() - 4, 4, ".epk") == 0) {
            epks.push_back(it->path());
        }
    }
    if (ec) {
        return common::Status::failure(
            "diag-linkimage: ECXX_DIAG_EPK_DIR 枚举失败: " + ec.message());
    }
    std::sort(epks.begin(), epks.end());
    std::size_t missing_libs = 0;
    std::size_t broken_bindings = 0;
    std::size_t parsed = 0;
    // EPK 文件名（去扩展名，ASCII 大写）→ 导出键 `方法@GUID` 集合。
    std::unordered_map<std::string, std::unordered_set<std::string>>
        epk_exports;
    const auto upper_ascii = [](std::string text) {
        for (char& ch : text) {
            if (ch >= 'a' && ch <= 'z') {
                ch = static_cast<char>(ch - 'a' + 'A');
            }
        }
        return text;
    };
    for (const std::filesystem::path& path : epks) {
        const std::string display = utf8_native_string(path.filename());
        auto bytes = common::read_all(utf8_native_string(path));
        if (!bytes.ok()) {
            err << "diag-linkimage: EPK " << display
                << " 读取失败: " << bytes.status().to_string() << "\n";
            continue;
        }
        auto image = codegen::parse_link_image(bytes.value());
        if (!image.ok()) {
            err << "diag-linkimage: EPK " << display
                << " 解析失败: " << image.status().to_string() << "\n";
            continue;
        }
        ++parsed;
        const codegen::LinkImageSummary& summary = image.value();
        err << "diag-linkimage: EPK " << display
            << " libs=" << summary.libraries.size()
            << " imports=" << summary.epk_import_count
            << " exports=" << summary.exports.size() << "\n";
        {
            std::string stem = display;
            if (stem.size() >= 4) stem.resize(stem.size() - 4);
            auto& keys = epk_exports[upper_ascii(stem)];
            for (const codegen::LinkImageExport& export_info :
                 summary.exports) {
                keys.insert(export_info.name + "@" + export_info.guid);
            }
        }
        for (const std::string& short_name : summary.libraries) {
            if (short_name.empty()) continue;
            const std::string key =
                common::ascii_lower_copy(short_name);
            if (host_names.find(key) != host_names.end()) continue;
            ++missing_libs;
            err << "diag-linkimage: WARN EPK " << display
                << " 声明库 \"" << short_name
                << "\" 不在宿主 LinkImage 库表（EPK 装载可能自行加载；"
                   "若未加载则该库槽为 NULL）\n";
        }
    }
    // 宿主 LinkImage import 记录：`UPPER(EPK名).方法@GUID`。逐键确认目标
    // EPK 文件存在且 export 表含 `方法@GUID`；否则装载后首次派发会走到
    // “无法找到所输入的子程序”。
    if (import_keys != nullptr) {
        for (const std::string& key : *import_keys) {
            const std::size_t dot = key.find('.');
            if (dot == std::string::npos) {
                ++broken_bindings;
                err << "diag-linkimage: import 键格式非法 \"" << key
                    << "\"（缺少 EPK 名段）\n";
                continue;
            }
            const std::string epk_name = key.substr(0, dot);
            const std::string export_key = key.substr(dot + 1);
            const auto found = epk_exports.find(epk_name);
            if (found == epk_exports.end()) {
                ++broken_bindings;
                err << "diag-linkimage: import 键 \"" << key
                    << "\" 找不到对应 EPK 文件 \"" << epk_name
                    << ".epk\"（大小写不敏感）\n";
                continue;
            }
            if (found->second.find(export_key) == found->second.end()) {
                ++broken_bindings;
                err << "diag-linkimage: import 键 \"" << key
                    << "\" 不在 " << epk_name
                    << ".epk 的 export 表（运行期报无法找到子程序）\n";
            }
        }
    }
    if (missing_libs != 0) {
        err << "diag-linkimage: WARN 共 " << missing_libs
            << " 个 EPK 声明库不在宿主表（已审计 " << parsed
            << " 个 EPK）；宿主按 EPK 描述惰性加载时可自愈，加载失败则"
               "该库槽为 NULL\n";
    }
    if (broken_bindings != 0) {
        return common::Status::failure(
            "diag-linkimage: EPK 审计发现 " +
            std::to_string(broken_bindings) +
            " 个 import 绑定问题（已审计 " + std::to_string(parsed) +
            " 个 EPK）；运行期报无法找到子程序/NULL 描述符崩溃");
    }
    return {};
}

}  // namespace



// W23a：把已链接 PE32 的 OptionalHeader.Subsystem 改为指定值
// （2=WINDOWS，3=CONSOLE）。入口保持不变。
bool patch_pe_subsystem(const std::string& path, std::uint16_t subsystem) {
    auto file = common::read_all(path);
    if (!file.ok()) return false;
    std::vector<std::uint8_t>& data = file.value();
    auto read_u32 = [&data](std::size_t offset) -> std::uint32_t {
        return static_cast<std::uint32_t>(data[offset]) |
               (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
               (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
               (static_cast<std::uint32_t>(data[offset + 3]) << 24);
    };
    if (data.size() < 0x40) return false;
    const std::uint32_t pe = read_u32(0x3C);
    if (pe > data.size() || data.size() - pe < 24 + 70) return false;
    if (data[pe] != 'P' || data[pe + 1] != 'E' || data[pe + 2] != 0 ||
        data[pe + 3] != 0) {
        return false;
    }
    const std::size_t optional = pe + 24;
    if (data[optional] != 0x0B || data[optional + 1] != 0x01) return false;
    const std::size_t field = optional + 68;  // PE32 Subsystem
    data[field] = static_cast<std::uint8_t>(subsystem & 0xFF);
    data[field + 1] = static_cast<std::uint8_t>((subsystem >> 8) & 0xFF);
    return common::write_all(path, data).ok();
}


// 批 74/75/78：DLL 导出 ABI 白名单（ECL 1.2.5.7 实测，
// docs/reference/dll-export-types.md §2/§3/§8）。
//   形参：整数/字节/短整数/逻辑/子程序指针 4B 值；长整数/双精度/日期
//         8B 值；小数 4B float 位；文本 4B（仅值参，导出侧传 GBK C 串
//         指针，thunk 物化槽）；`参考` + 任一非文本基本类型 4B 槽地址。
//   返回：无返回、整数族、长整数、小数、双精度、日期、子程序指针、文本、
//         字节集、语句型（EDX:EAX 原样，b83 §4.1）。
//   值参通用型由 CLI 单独 rc=3（ECL 通用型 ABI 缺陷）；语句型内部 8B
//   布局见 C90-1a、DLL/EPK 导出见 C90-1b；`参考 通用型/语句型` 按 ECL
//   实测均为 4B 指针（批 84 / b83 §2.4）；数组/可空/字节集/对象/自定义/
//   类按 ECL 错误码拒绝。
namespace {

bool dll_export_int32_type(std::uint32_t type_code) noexcept {
    switch (type_code) {
        case 0:
        case 0x80000001u:  // 整数型
        case 0x80000301u:  // 整数型（.e 声明口径）
        case 0x80000101u:  // 字节型
        case 0x80000201u:  // 短整数型
        case 0x80000002u:  // 逻辑型
            return true;
        default:
            return false;
    }
}

bool dll_export_int64_type(std::uint32_t type_code) noexcept {
    return type_code == 0x80000401u;  // 长整数型
}

bool dll_export_float_type(std::uint32_t type_code) noexcept {
    return type_code == 0x80000501u;  // 小数型
}

bool dll_export_double_type(std::uint32_t type_code) noexcept {
    return type_code == 0x80000601u;  // 双精度小数型
}

bool dll_export_date_type(std::uint32_t type_code) noexcept {
    return type_code == 0x80000003u;  // 日期时间型
}

bool dll_export_text_type(std::uint32_t type_code) noexcept {
    return type_code == 0x80000004u;  // 文本型
}

bool dll_export_binary_type(std::uint32_t type_code) noexcept {
    return type_code == 0x80000005u;  // 字节集
}

bool dll_export_subptr_type(std::uint32_t type_code) noexcept {
    return type_code == 0x80000006u;  // 子程序指针
}

// 通用型（含数组标志位）；ECL 导出 ABI 缺陷，ecxx 明确拒绝。
bool dll_export_generic_type(std::uint32_t type_code) noexcept {
    return (type_code & ~0x20000000u) == 0x80000000u;
}

bool dll_export_statement_type(std::uint32_t type_code) noexcept {
    // C90-1b：内部 8B 布局（C90-1a）+ DLL/EPK 导出 ABI 均已实现。
    return type_code == 0x80000008u;
}

// 基本数据类型（ECL 10063 口径）：含通用型/日期/语句型/子程序指针，
// 不含字节集/对象/自定义类型/类。
bool dll_export_basic_type(std::uint32_t type_code) noexcept {
    return dll_export_int32_type(type_code) ||
           dll_export_int64_type(type_code) ||
           dll_export_float_type(type_code) ||
           dll_export_double_type(type_code) ||
           dll_export_date_type(type_code) ||
           dll_export_text_type(type_code) ||
           dll_export_subptr_type(type_code) ||
           dll_export_generic_type(type_code) ||
           dll_export_statement_type(type_code);
}

// 形参类型码 → 导出 ABI 类别。`参考` 非文本基本类型统一 kRef（4B 槽
// 地址，与类型宽度无关）；`参考 通用型` 也是 4B 指针（指向调用方 12B
// MDATA，ECL 实测，批 84）；`参考 语句型` 是 4B 指针指向调用方 8B 值
// （b83 §2.4，C90-1b）。文本/字节集/对象/自定义/类由调用方先行分类报错。
bool dll_export_param_kind(std::uint32_t type_code, bool is_reference,
                           codegen::DllExportKind& kind) noexcept {
    if (is_reference) {
        if (!dll_export_basic_type(type_code) ||
            dll_export_text_type(type_code)) {
            return false;
        }
        kind = codegen::DllExportKind::kRef;
        return true;
    }
    if (dll_export_int32_type(type_code)) {
        kind = codegen::DllExportKind::kInt32;
        return true;
    }
    if (dll_export_int64_type(type_code)) {
        kind = codegen::DllExportKind::kInt64;
        return true;
    }
    if (dll_export_float_type(type_code)) {
        kind = codegen::DllExportKind::kFloat;
        return true;
    }
    if (dll_export_double_type(type_code)) {
        kind = codegen::DllExportKind::kDouble;
        return true;
    }
    if (dll_export_date_type(type_code)) {
        kind = codegen::DllExportKind::kDate;
        return true;
    }
    if (dll_export_text_type(type_code)) {
        kind = codegen::DllExportKind::kText;
        return true;
    }
    if (dll_export_subptr_type(type_code)) {
        kind = codegen::DllExportKind::kSubPtr;
        return true;
    }
    if (dll_export_statement_type(type_code)) {
        // C90-1b：语句型值参 2 dword（thunk `ret 8`；b83 §4.1）。
        kind = codegen::DllExportKind::kStatement;
        return true;
    }
    return false;
}

// 返回类型码 → 导出 ABI 类别（0 = 无返回，由调用方先行处理）。
// 非基本类型返回 false → ECL 10062；通用型由调用方单独 rc=3。
bool dll_export_return_kind(std::uint32_t type_code,
                            codegen::DllExportKind& kind) noexcept {
    if (dll_export_int32_type(type_code)) {
        kind = codegen::DllExportKind::kInt32;
        return true;
    }
    if (dll_export_int64_type(type_code)) {
        kind = codegen::DllExportKind::kInt64;
        return true;
    }
    if (dll_export_float_type(type_code)) {
        kind = codegen::DllExportKind::kFloat;
        return true;
    }
    if (dll_export_double_type(type_code)) {
        kind = codegen::DllExportKind::kDouble;
        return true;
    }
    if (dll_export_date_type(type_code)) {
        kind = codegen::DllExportKind::kDate;
        return true;
    }
    if (dll_export_text_type(type_code)) {
        kind = codegen::DllExportKind::kText;
        return true;
    }
    if (dll_export_subptr_type(type_code)) {
        kind = codegen::DllExportKind::kSubPtr;
        return true;
    }
    if (dll_export_statement_type(type_code)) {
        // C90-1b：语句型返回 EDX:EAX 原样，thunk 不做转换（b83 §4.1）。
        kind = codegen::DllExportKind::kStatement;
        return true;
    }
    if (dll_export_binary_type(type_code)) {
        kind = codegen::DllExportKind::kBinary;
        return true;
    }
    return false;
}

std::uint32_t dll_export_kind_dwords(codegen::DllExportKind kind) noexcept {
    return (kind == codegen::DllExportKind::kInt64 ||
            kind == codegen::DllExportKind::kDouble ||
            kind == codegen::DllExportKind::kDate ||
            kind == codegen::DllExportKind::kStatement)
               ? 2u
               : 1u;
}

}  // namespace


// 定义在本文件；事件重建需要支持库短名顺序（类型码高位 - 1）。
std::vector<std::string> program_library_names(const ast::Program& program) {
    std::vector<std::string> names;
    names.reserve(program.libraries.size() +
                  program.module_libraries.size());
    for (const ast::StringId id : program.libraries) {
        std::string name(ast::string_at(program, id));
        if (!name.empty()) names.push_back(std::move(name));
    }
    // 模块 `.ec` 引用、消费者库表未声明的支持库：与消费者库走同一套
    // 静态/动态加载逻辑（内部模块库表，不写回 .e 输出库表）。
    for (const ast::StringId id : program.module_libraries) {
        std::string name(ast::string_at(program, id));
        if (!name.empty()) names.push_back(std::move(name));
    }
    if (names.empty()) names.push_back("krnln");
    return names;
}


// `.e` 库表的版本段是十进制串（如 "2"/"9"）；空或非数字视为未声明。
std::int32_t parse_declared_version(std::string_view text) {
    if (text.empty()) return -1;
    std::int32_t value = 0;
    for (const char ch : text) {
        if (ch < '0' || ch > '9') return -1;
        if (value > 100000000) return -1;
        value = value * 10 + (ch - '0');
    }
    return value;
}


// `.e` 库表声明（GUID/版本/命令上限）→ codegen 加载校验视图；txt 工程
// 没有声明，返回空表。
std::vector<codegen::SupportLibDeclaration> program_library_declarations(
    const ast::Program& program) {
    std::vector<codegen::SupportLibDeclaration> declarations;
    declarations.reserve(program.library_declarations.size());
    for (const ast::SupportLibDeclaration& declaration :
         program.library_declarations) {
        std::string short_name(
            ast::string_at(program, declaration.short_name));
        if (short_name.empty() &&
            declaration.index < program.libraries.size()) {
            short_name = std::string(ast::string_at(
                program, program.libraries[declaration.index]));
        }
        if (short_name.empty()) continue;
        codegen::SupportLibDeclaration item;
        item.short_name = std::move(short_name);
        item.guid = std::string(ast::string_at(program, declaration.guid));
        item.major =
            parse_declared_version(ast::string_at(program, declaration.major));
        item.minor =
            parse_declared_version(ast::string_at(program, declaration.minor));
        item.command_count_limit = declaration.command_count_limit;
        declarations.push_back(std::move(item));
    }
    return declarations;
}


// 启动窗口选择（对齐 ECL）：优先工程自有窗口；只有模块窗口时，若启动方法
// 的调用图里出现“载入 (窗口…)”（含被调用/模块导入的方法体），选该窗口。
// 模块窗口由 t2e 写进消费者 0x400，TAG 落在 0x00E00000 段，不能用资源顺序
// 第一个窗口的旧规则；也不应仅因“导入了带窗口的模块”就无条件弹窗。
namespace {

constexpr std::uint32_t kLoadWinCoreTag = 200;

class StartupWindowScan final : public ast::RecursiveVisitor {
public:
    explicit StartupWindowScan(const ast::Program& program)
        : RecursiveVisitor(program) {}

    std::vector<ast::Ref> load_refs;  // 载入 (窗口X) 的窗口引用
    std::vector<std::uint32_t> callees;
    std::size_t dynamic_loads = 0;  // 载入 目标不是静态窗口引用

    // 复用一个 scan 对象逐方法扫描：RecursiveVisitor 的去重数组按 arena
    // 规模分配，逐方法构造会造成 O(方法数 × arena) 的清零/分配（client 工程
    // 实测数十秒）。reset_scan 只做 O(1) 代际递增并清空本轮结果。
    void reset_scan() {
        load_refs.clear();
        callees.clear();
        dynamic_loads = 0;
        reset();
    }

protected:
    void enter_stmt(ast::StmtId, const ast::Stmt& stmt) override {
        if (stmt.kind != ast::StmtKind::CallStmt) return;
        note_call(stmt.ref, stmt.kids);
    }

    // 表达式位置的调用同样进入可达图：`ok ＝ 载入(窗口1, , 假)` 或
    // `f(载入(...))` 会嵌窗口但不会产生 CallStmt。只扫 CallStmt 会漏掉
    // 这些 `载入`，窗口资源不会被写入 eform，`find_window_ref` 随后报
    // unknown variable tag。
    void enter_expr(ast::ExprId, const ast::Expr& expr) override {
        if (expr.kind != ast::ExprKind::CallExpr) return;
        note_call(expr.ref, expr.kids);
    }

private:
    // ref 是调用目标；args 是该调用的实参区间（CallStmt.kids 与
    // CallExpr.kids 都指向 arena.expr_children）。
    void note_call(ast::RefId ref_id, const ast::Range& args) {
        const ast::Ref* ref = ast::ref_at(program(), ref_id);
        if (ref == nullptr) return;
        if (ref->kind != ast::RefKind::Core ||
            ref->tag != kLoadWinCoreTag) {
            if (ref->tag != 0 && (ref->kind == ast::RefKind::Method ||
                                  ref->kind == ast::RefKind::Module)) {
                callees.push_back(ref->tag);
            }
            return;
        }
        // 载入 (窗口, 父窗口, 是否模态)：第一个实参是窗口 RefExpr。
        // t2e 写出的 `.e` 中该 ref.tag 是窗口对象 TAG（0x52xxxxxx）。
        if (args.count == 0 ||
            args.begin >= program().arena.expr_children.size()) {
            ++dynamic_loads;
            return;
        }
        const ast::Expr* arg =
            ast::expr_at(program(), program().arena.expr_children[args.begin]);
        if (arg == nullptr || arg->kind != ast::ExprKind::RefExpr) {
            ++dynamic_loads;
            return;
        }
        const ast::Ref* window = ast::ref_at(program(), arg->ref);
        if (window == nullptr || (window->tag == 0 && window->name == 0)) {
            ++dynamic_loads;
            return;
        }
        load_refs.push_back(*window);
    }
};

// 返回 WindowSet 下标；找不到返回 kNoWindowTarget。
constexpr std::size_t kNoWindowTarget = static_cast<std::size_t>(-1);

std::unordered_map<std::uint32_t, std::size_t> make_window_tag_map(
    const model::WindowSet& windows) {
    std::unordered_map<std::uint32_t, std::size_t> by_tag;
    by_tag.reserve(windows.windows.size() * 2 + 1);
    for (std::size_t i = 0; i < windows.windows.size(); ++i) {
        const model::WindowModel& window = windows.windows[i];
        if (window.object_tag != 0) by_tag.emplace(window.object_tag, i);
        if (window.self_tag != 0) by_tag.emplace(window.self_tag, i);
    }
    return by_tag;
}

// 窗口引用 → WindowSet 下标。TAG 优先，文本工程/重绑定场景按名称回退。
std::size_t resolve_window_ref(
    const ast::Program& program, const model::WindowSet& windows,
    const std::unordered_map<std::uint32_t, std::size_t>& by_tag,
    const ast::Ref& ref) {
    if (ref.tag != 0) {
        const auto found = by_tag.find(ref.tag);
        if (found != by_tag.end()) return found->second;
    }
    if (ref.name != 0) {
        const std::string_view name = ast::string_at(program, ref.name);
        if (!name.empty()) {
            for (std::size_t i = 0; i < windows.windows.size(); ++i) {
                if (std::string_view(windows.windows[i].name) == name) {
                    return i;
                }
            }
        }
    }
    return kNoWindowTarget;
}

// 启动方法调用图中第一个可解析的 `载入 (窗口X)`（ECL p3：启动窗口不是
// 资源顺序第一个，而是启动方法实际载入的窗口）。
std::size_t find_loaded_window_index(const ast::Program& program,
                                     const model::WindowSet& windows) {
    if (windows.windows.empty()) return kNoWindowTarget;
    const auto window_by_tag = make_window_tag_map(windows);
    const ast::Method* startup = nullptr;
    for (const ast::Method& method : program.methods) {
        if (ast::string_at(program, method.name) == "_启动子程序") {
            startup = &method;
            break;
        }
    }
    if (startup == nullptr) {
        for (const ast::Method& method : program.methods) {
            if (ast::string_at(program, method.name) == "启动子程序") {
                startup = &method;
                break;
            }
        }
    }
    if (startup == nullptr) return kNoWindowTarget;
    std::unordered_map<std::uint32_t, const ast::Method*> by_tag;
    by_tag.reserve(program.methods.size() * 2 + 1);
    for (const ast::Method& method : program.methods) {
        if (method.tag != 0) by_tag.emplace(method.tag, &method);
    }
    std::vector<std::uint32_t> pending{startup->tag};
    std::unordered_set<std::uint32_t> visited{startup->tag};
    StartupWindowScan scan(program);
    while (!pending.empty()) {
        const std::uint32_t tag = pending.back();
        pending.pop_back();
        const auto found = by_tag.find(tag);
        if (found == by_tag.end()) continue;
        scan.reset_scan();
        scan.visit_stmt(found->second->body);
        for (const ast::Ref& target : scan.load_refs) {
            const std::size_t index =
                resolve_window_ref(program, windows, window_by_tag, target);
            if (index != kNoWindowTarget) return index;
        }
        for (const std::uint32_t callee : scan.callees) {
            if (by_tag.find(callee) == by_tag.end()) continue;
            if (visited.insert(callee).second) pending.push_back(callee);
        }
    }
    return kNoWindowTarget;
}

// W23：eform 需要嵌入的窗口集合。ECL 会裁掉从未被 `载入` 的窗口
// （p3：只载入窗口2 → eform 只含窗口2；p3b：两个都载入 → 两个都含）。
// 这里扫描全工程方法：线程入口/事件方法里的 `载入` 不在启动方法的直接
// 调用图里，但运行期仍会执行（client 的窗口链经过线程/反馈事件）。
struct WindowEmbedAnalysis {
    std::vector<std::size_t> indices;  // 升序、去重
    std::vector<std::uint32_t> unknown_targets;
    std::size_t dynamic_loads = 0;
    std::vector<std::string> dynamic_methods;
};

WindowEmbedAnalysis collect_embedded_windows(
    const ast::Program& program, const model::WindowSet& windows) {
    WindowEmbedAnalysis out;
    if (windows.windows.empty()) return out;
    const auto by_tag = make_window_tag_map(windows);
    std::vector<std::uint8_t> seen(windows.windows.size(), 0);
    // 一次构造、逐方法 reset：避免每个方法都按 arena 规模清零（O(n²)）。
    StartupWindowScan scan(program);
    for (const ast::Method& method : program.methods) {
        scan.reset_scan();
        scan.visit_stmt(method.body);
        if (scan.dynamic_loads != 0) {
            out.dynamic_loads += scan.dynamic_loads;
            out.dynamic_methods.push_back(
                std::string(ast::string_at(program, method.name)));
        }
        for (const ast::Ref& target : scan.load_refs) {
            const std::size_t index =
                resolve_window_ref(program, windows, by_tag, target);
            if (index == kNoWindowTarget) {
                if (target.tag != 0 &&
                    std::find(out.unknown_targets.begin(),
                              out.unknown_targets.end(),
                              target.tag) == out.unknown_targets.end()) {
                    out.unknown_targets.push_back(target.tag);
                }
                continue;
            }
            if (seen[index] == 0) {
                seen[index] = 1;
                out.indices.push_back(index);
            }
        }
    }
    std::sort(out.indices.begin(), out.indices.end());
    return out;
}

}  // namespace

// EPK 模块窗口嵌入分析（epk-generation-remaining §2.5）：以模块根
// （LinkPlan 同口径的公开非类方法 + 启动方法）为起点沿用户方法调用图
// 求可达集合，只把**可达方法**里的静态 `载入 (窗口X)` 目标加入嵌入集合；
// 嵌入窗口的事件方法进入可达集合后继续扫描（事件可能再载入其它窗口），
// 迭代到不动点。模块模式不使用 exe 的“无载入时嵌入第一个窗口”规则。
ModuleWindowReach analyze_module_window_reach(
    const ast::Program& program, const model::WindowSet& windows,
    const std::vector<model::EventRecord>& window_events,
    const std::vector<std::uint32_t>& root_tags) {
    ModuleWindowReach out;
    if (windows.windows.empty() || program.methods.empty()) return out;
    // 每个窗口的事件方法 TAG：嵌入窗口后这些方法即使没有静态调用点
    // 也会在运行期执行，必须并入可达集合。
    std::vector<std::vector<std::uint32_t>> window_event_methods(
        windows.windows.size());
    {
        model::ModuleInfo module_info;
        module_info.events = window_events;
        auto objects =
            model::build_window_objects(windows, program, module_info);
        if (objects.ok()) {
            const auto& object_list = objects.value().objects;
            for (const model::WindowEventBinding& event :
                 objects.value().events) {
                if (!event.method_found) continue;
                if (event.window_object_index >= object_list.size()) continue;
                const std::size_t index =
                    object_list[event.window_object_index].window_model_index;
                if (index >= window_event_methods.size()) continue;
                std::vector<std::uint32_t>& tags = window_event_methods[index];
                if (std::find(tags.begin(), tags.end(), event.method_tag) ==
                    tags.end()) {
                    tags.push_back(event.method_tag);
                }
            }
        }
    }
    const auto window_by_tag = make_window_tag_map(windows);
    std::unordered_map<std::uint32_t, const ast::Method*> method_by_tag;
    method_by_tag.reserve(program.methods.size() * 2 + 1);
    for (const ast::Method& method : program.methods) {
        if (method.tag != 0) method_by_tag.emplace(method.tag, &method);
    }
    std::vector<std::uint8_t> embedded(windows.windows.size(), 0);
    std::unordered_set<std::uint32_t> visited;
    std::vector<std::uint32_t> pending;
    const auto enqueue = [&](std::uint32_t tag) {
        if (tag == 0) return;
        if (method_by_tag.find(tag) == method_by_tag.end()) return;
        if (visited.insert(tag).second) pending.push_back(tag);
    };
    for (const std::uint32_t tag : root_tags) enqueue(tag);
    StartupWindowScan scan(program);
    while (!pending.empty()) {
        const std::uint32_t tag = pending.back();
        pending.pop_back();
        const auto found = method_by_tag.find(tag);
        if (found == method_by_tag.end()) continue;
        scan.reset_scan();
        scan.visit_stmt(found->second->body);
        if (scan.dynamic_loads != 0) {
            out.dynamic_loads += scan.dynamic_loads;
            out.dynamic_methods.push_back(
                std::string(ast::string_at(program, found->second->name)));
        }
        for (const ast::Ref& target : scan.load_refs) {
            const std::size_t index =
                resolve_window_ref(program, windows, window_by_tag, target);
            if (index == kNoWindowTarget) {
                if (target.tag != 0 &&
                    std::find(out.unknown_targets.begin(),
                              out.unknown_targets.end(),
                              target.tag) == out.unknown_targets.end()) {
                    out.unknown_targets.push_back(target.tag);
                }
                continue;
            }
            if (embedded[index] != 0) continue;
            embedded[index] = 1;
            out.indices.push_back(index);
            for (const std::uint32_t event_tag : window_event_methods[index]) {
                enqueue(event_tag);
            }
        }
        for (const std::uint32_t callee : scan.callees) enqueue(callee);
    }
    std::sort(out.indices.begin(), out.indices.end());
    return out;
}

namespace {

// 批 85（C85-1）：DLL 工程的窗口嵌入集合。ECL 以
// 「公开导出方法（与 dll_export_specs 同口径：attr&8、排除类程序集、
// 发布版不导出 `_临时子程序`）+ `_启动子程序` + 直接引入模块的启动方法」
// 为可达根，只嵌入可达 `载入` 的窗口（事件方法闭包由
// analyze_module_window_reach 自动并入）；无任何可达 `载入` 时返回空集合，
// build_exe_window_image 保持 form=4B 且不发射事件方法（ECL noload/unreach）。
std::vector<std::size_t> dll_window_embed_indices(
    const ast::Program& program, const model::WindowSet& windows,
    const std::vector<model::EventRecord>& window_events,
    const std::vector<std::uint32_t>& imported_method_tags,
    const std::vector<std::uint32_t>& module_startup_tags) {
    if (windows.windows.empty() || program.methods.empty()) return {};
    std::vector<std::uint32_t> roots = codegen::module_export_method_tags(
        program,
        imported_method_tags.empty() ? nullptr : &imported_method_tags);
    // 与 exe DLL 导出集合一致：`_临时子程序` 发布版不导出，也不作为根。
    std::unordered_set<std::uint32_t> temporary_tags;
    for (const ast::Method& method : program.methods) {
        if (ast::string_at(program, method.name) == "_临时子程序") {
            temporary_tags.insert(method.tag);
        }
    }
    if (!temporary_tags.empty()) {
        roots.erase(
            std::remove_if(
                roots.begin(), roots.end(),
                [&temporary_tags](std::uint32_t tag) {
                    return temporary_tags.find(tag) != temporary_tags.end();
                }),
            roots.end());
    }
    const auto startup = codegen::find_startup_method(program);
    if (startup.ok() && startup.value() < program.methods.size()) {
        roots.push_back(program.methods[startup.value()].tag);
    }
    roots.insert(roots.end(), module_startup_tags.begin(),
                 module_startup_tags.end());
    return analyze_module_window_reach(program, windows, window_events, roots)
        .indices;
}

// 只读窗口引用（无 `载入`）时方法码仍需解析窗口对象/控件 TAG，但模块
// 不写 form。这里给出与 make_window_variable_refs + 组件表同口径的引用。
std::vector<window::WindowVariableRef> module_window_variable_refs(
    const model::WindowSet& windows) {
    std::vector<window::WindowVariableRef> refs;
    refs.reserve(windows.windows.size() + 16);
    std::unordered_set<std::uint32_t> component_tags;
    component_tags.reserve(64);
    for (const model::WindowModel& window : windows.windows) {
        window::WindowVariableRef ref;
        ref.tag = window.object_tag;
        ref.object_tag = window.object_tag;
        ref.self_tag = window.self_tag;
        ref.name = window.name;
        refs.push_back(std::move(ref));
        const auto add_component = [&refs, &component_tags](
                                       std::uint32_t tag,
                                       std::uint32_t type_code,
                                       const std::string& name,
                                       std::uint32_t owner_object_tag) {
            if (tag == 0 || !component_tags.insert(tag).second) return;
            window::WindowVariableRef component;
            component.tag = tag;
            component.object_tag = tag;
            component.type_code = type_code;
            component.owner_object_tag = owner_object_tag;
            component.name = name;
            refs.push_back(std::move(component));
        };
        for (const model::Control& control : window.controls) {
            add_component(control.tag, control.type_code, control.name,
                          window.object_tag);
        }
        for (const model::Menu& menu : window.menus) {
            add_component(menu.tag, menu.type_code, menu.name,
                          window.object_tag);
        }
    }
    return refs;
}


// W13c：`.e → exe` 的伪装代码/非法块/缺循环尾严格诊断。
// 只检查 LinkPlan 保留的方法：ECL 编译过的真实工程里，解析器尚未覆盖的
// 字节码会在不可达方法中留下 RawStmt；若对全量方法报错会误伤（test3/client
// 等）。可达方法的 RawStmt/TextCode 原本也会让 codegen 失败，这里提前给出
// 稳定错误码 PARSE_DISGUISED_CODE。
const char* exe_parse_diagnostic_code(std::string_view message) {
    static constexpr std::string_view kCodes[] = {
        "PARSE_BLOCK_INVALID", "PARSE_LOOP_TAIL_MISSING",
        "PARSE_DISGUISED_CODE"};
    for (const std::string_view code : kCodes) {
        if (message.find(code) != std::string_view::npos) {
            return code.data();
        }
    }
    return nullptr;
}

// 不可达方法报告上限：避免 test3/client 这类真实工程刷屏；其余只给总数。
constexpr std::size_t kMaxUnreachableParseGapReport = 50;

using ParseGapKey = std::pair<std::uint32_t, std::size_t>;

class DisguisedStmtScan final : public ast::RecursiveVisitor {
public:
    DisguisedStmtScan(const ast::Program& program, std::string_view source,
                      std::set<ParseGapKey>& seen, std::ostream& err,
                      std::size_t& errors)
        : RecursiveVisitor(program), program_(program), source_(source),
          seen_(seen), err_(err), errors_(errors) {}

    // 复用 visitor：RecursiveVisitor 的去重数组按 arena 规模分配，逐方法
    // 构造会造成 O(方法数 × arena) 的分配/清零（大工程可达数分钟）。
    void begin(std::uint32_t method_index, std::uint32_t method_tag) {
        reset();
        method_index_ = method_index;
        method_tag_ = method_tag;
    }

    void enter_stmt(ast::StmtId, const ast::Stmt& stmt) override {
        if (stmt.kind != ast::StmtKind::TextCode &&
            stmt.kind != ast::StmtKind::RawStmt) {
            return;
        }
        // 0x20 注释/调试文本行：ECL 不编译、不产生指令，不是解析缺口。
        if (stmt.kind == ast::StmtKind::TextCode &&
            ast::text_code_flags(program_, stmt) == 0x0020u) {
            return;
        }
        // 同一缺口已由 program.diagnostics 报过，避免重复输出。
        if (!seen_.insert({method_index_, stmt.offset}).second) return;
        const bool text_code = stmt.kind == ast::StmtKind::TextCode;
        err_ << source_ << ": method[" << hex_u32(method_tag_) << "]@"
             << stmt.offset << ": error PARSE_DISGUISED_CODE: 伪装代码："
             << (text_code
                     ? std::string(ast::string_at(program_, stmt.text))
                     : std::string("<RawStmt>"))
             << "，严格编译拒绝\n";
        ++errors_;
    }

private:
    const ast::Program& program_;
    std::string_view source_;
    std::uint32_t method_index_;
    std::uint32_t method_tag_;
    std::set<ParseGapKey>& seen_;
    std::ostream& err_;
    std::size_t& errors_;
};

// 只报告、不阻断：扫描不可达方法体里的 TextCode/RawStmt。诊断数组里已有的
// 缺口（按 method/offset 去重）由调用方先登记到 seen，避免重复输出。
class DisguisedStmtWarningScan final : public ast::RecursiveVisitor {
public:
    DisguisedStmtWarningScan(
        const ast::Program& program, std::string_view source,
        std::set<ParseGapKey>& seen, std::ostream& warn,
        std::size_t& report_total, std::size_t& report_shown)
        : RecursiveVisitor(program), program_(program), source_(source),
          seen_(seen), warn_(warn), report_total_(report_total),
          report_shown_(report_shown) {}

    void begin(std::uint32_t method_index, std::uint32_t method_tag) {
        reset();
        method_index_ = method_index;
        method_tag_ = method_tag;
    }

    void enter_stmt(ast::StmtId, const ast::Stmt& stmt) override {
        if (stmt.kind != ast::StmtKind::TextCode &&
            stmt.kind != ast::StmtKind::RawStmt) {
            return;
        }
        // 0x20 注释/调试文本行：ECL 不编译、不产生指令，不是解析缺口。
        if (stmt.kind == ast::StmtKind::TextCode &&
            ast::text_code_flags(program_, stmt) == 0x0020u) {
            return;
        }
        const ParseGapKey key{method_index_, stmt.offset};
        if (!seen_.insert(key).second) return;
        ++report_total_;
        if (report_shown_ >= kMaxUnreachableParseGapReport) return;
        ++report_shown_;
        const bool text_code = stmt.kind == ast::StmtKind::TextCode;
        warn_ << source_ << ": method[" << hex_u32(method_tag_) << "]@"
              << stmt.offset << ": warning PARSE_DISGUISED_CODE: 伪装代码："
              << (text_code
                      ? std::string(ast::string_at(program_, stmt.text))
                      : std::string("<RawStmt>"))
              << "（不可达方法，未参与编译；--strict-all 可升级为错误）\n";
    }

private:
    const ast::Program& program_;
    std::string_view source_;
    std::uint32_t method_index_;
    std::uint32_t method_tag_;
    std::set<ParseGapKey>& seen_;
    std::ostream& warn_;
    std::size_t& report_total_;
    std::size_t& report_shown_;
};

// 返回错误数。plan_active=false（--no-prune）时检查全部方法；strict_all=true
// 时忽略 LinkPlan，对全程序方法严格报错（默认关闭，避免误伤 test3/client）。
// 不可达方法中的解析缺口只输出非阻断 warning，不改变返回值/退出码。
std::size_t check_e_parse_strict(
    const ast::Program& program, const codegen::LinkPlan& plan,
    bool plan_active, bool strict_all, std::string_view source,
    const std::unordered_set<std::uint32_t>* imported_methods,
    std::ostream& err, std::ostream& warn) {
    // 导入的模块方法体来自第三方 `.ec`：解析器尚未覆盖的字节码会留下
    // RawStmt/TextCode。ECL 能编译这些模块，ecxx 不应把“解析器覆盖缺口”
    // 升级为整个工程失败（可达的缺口方法由 codegen 单点降级为空实现）。
    const auto imported = [&](std::uint32_t method_index) {
        return imported_methods != nullptr &&
               imported_methods->find(program.methods[method_index].tag) !=
                   imported_methods->end();
    };
    const auto in_scope = [&](std::uint32_t method_index) {
        if (imported(method_index)) return false;
        return strict_all || !plan_active || plan.method_kept(method_index);
    };
    std::size_t errors = 0;
    std::size_t report_total = 0;
    std::size_t report_shown = 0;
    std::set<ParseGapKey> seen;
    const auto report_unreachable =
        [&](std::uint32_t method_index, std::uint32_t method_tag,
            std::size_t offset, const char* code, std::string_view message) {
            ++report_total;
            if (report_shown >= kMaxUnreachableParseGapReport) return;
            ++report_shown;
            warn << source << ": method[" << hex_u32(method_tag) << "]@"
                 << offset << ": warning " << code << ": " << message
                 << "（不可达方法，未参与编译；--strict-all 可升级为错误）\n";
        };
    for (const ast::Diagnostic& item : program.diagnostics) {
        const char* code = exe_parse_diagnostic_code(item.message);
        if (code == nullptr) continue;
        const bool has_method =
            item.method != 0 && item.method <= program.methods.size();
        const std::uint32_t method_index =
            has_method ? item.method - 1 : 0;
        std::string message = item.message;
        const std::string prefix = std::string(code) + ": ";
        if (message.rfind(prefix, 0) == 0) message.erase(0, prefix.size());
        if (has_method && !in_scope(method_index)) {
            seen.insert({method_index, item.offset});
            report_unreachable(method_index,
                               program.methods[method_index].tag, item.offset,
                               code, message);
            continue;
        }
        if (has_method) seen.insert({method_index, item.offset});
        err << source << ": ";
        if (has_method) {
            err << "method[" << hex_u32(program.methods[method_index].tag)
                << "]@" << item.offset;
        } else {
            err << "seg" << static_cast<unsigned>(item.segment) << "@"
                << item.offset;
        }
        err << ": error " << code << ": " << message << "\n";
        ++errors;
    }
    DisguisedStmtScan strict_scan(program, source, seen, err, errors);
    DisguisedStmtWarningScan warning_scan(program, source, seen, warn,
                                          report_total, report_shown);
    for (std::size_t index = 0; index < program.methods.size(); ++index) {
        const ast::Method& method = program.methods[index];
        if (in_scope(static_cast<std::uint32_t>(index))) {
            strict_scan.begin(static_cast<std::uint32_t>(index), method.tag);
            strict_scan.visit_stmt(method.body);
        } else if (!strict_all) {
            warning_scan.begin(static_cast<std::uint32_t>(index), method.tag);
            warning_scan.visit_stmt(method.body);
        }
    }
    if (report_total != 0) {
        warn << "exe: warning: 不可达方法解析缺口报告 " << report_total
             << " 条（默认不阻断编译；--strict-all 可升级为错误）\n";
        if (report_total > report_shown) {
            warn << "exe: warning: 另有 " << (report_total - report_shown)
                 << " 条不可达解析缺口未显示\n";
        }
    }
    return errors;
}

}  // namespace


// W23a：窗口工程 → eform/typeinfos/启动包装所需的 WindowImage。`.e` 与
// txt 两条 exe 通路共用：输入已是合并后的 WindowSet + 0x0A 事件表。
common::Status build_exe_window_image(
    const ast::Program& program, const model::WindowSet& windows,
    const std::vector<model::EventRecord>& window_events,
    const codegen::StaticLibrarySet* static_libraries,
    window::WindowBackend* window_backend, std::ostream& err,
    window::WindowImage* window_launch,
    std::vector<window::WindowVariableRef>* window_refs,
    const std::vector<std::size_t>* module_embed_indices) {
    if (window_launch == nullptr || windows.windows.empty()) return {};
    std::size_t startup_index = kNoWindowTarget;
    std::vector<std::size_t> embed_indices;
    if (module_embed_indices != nullptr) {
        // EPK 模块：嵌入集合已由可达 `载入` 分析给出；空集合 = 不写 form
        // （ECL 模块不带启动窗口，也不使用“资源顺序第一个窗口”兜底）。
        embed_indices = *module_embed_indices;
        if (embed_indices.empty()) {
            if (window_refs != nullptr) {
                *window_refs = module_window_variable_refs(windows);
            }
            return {};
        }
        std::sort(embed_indices.begin(), embed_indices.end());
        embed_indices.erase(
            std::unique(embed_indices.begin(), embed_indices.end()),
            embed_indices.end());
        // 没有启动窗口：form 头只依赖嵌入集合，镜像的 object_tag/self_tag
        // 字段取第一个嵌入窗口（模块启动包装已关闭，不会用到）。
        startup_index = embed_indices.front();
    } else {
        // 模块窗口的 TAG 低 24 位从 0xE00000 起分配，与工程自有窗口
        // 的 0x010001 序号区分。模块窗口本身不是启动窗口（由 `载入 (...)` 创建）；
        // 若资源段只有模块窗口，只有启动方法的调用图里确实出现“载入
        // (该窗口)”时才把它作为启动窗口（如消费者 `_启动子程序` 调用模块
        // 公开的“弹出”方法）。否则保持旧行为：不自动启动，避免仅导入带
        // 窗口模块的工程在启动时被窗口阻塞。
        const auto is_module_window_tag = [](std::uint32_t tag) {
            return tag != 0 && (tag & 0x00F00000u) == 0x00E00000u;
        };
        // 来源明确时不再凭 TAG 猜测（工程窗口 TAG 的低 24 位可能与模块
        // TAG 空间重叠，如 0x19E00312）：
        //   - module_window_flags：`.e` 资源通路按模块窗口程序集 TAG +
        //     窗口名匹配后的逐窗口来源（覆盖 t2e 内联的模块窗口）；
        //   - project_window_count：txt 通路在追加 `imported.windows`
        //     前记录的工程窗口数（工程窗口是前缀）。
        // 两者都缺失时退回 TAG 段判定。
        const bool have_module_flags =
            windows.module_window_flags.size() == windows.windows.size();
        const bool have_project_window_count =
            windows.project_window_count != 0;
        const auto is_project_window = [&](std::size_t index) {
            if (have_module_flags) {
                return windows.module_window_flags[index] == 0;
            }
            if (have_project_window_count) {
                return index < windows.project_window_count;
            }
            return !is_module_window_tag(windows.windows[index].object_tag);
        };
        // W23：有 `_启动子程序` 时启动窗口 = 启动方法调用图中第一个载入
        // 目标（ECL p3）；没有载入时保持旧行为 = 资源顺序第一个工程窗口。
        bool have_startup_window = false;
        const bool has_startup_method =
            count_named_methods(program, "_启动子程序") != 0;
        if (!has_startup_method) {
            // 窗口入口规则（用户 2026-12-04）：没有 `_启动子程序` 时必须有
            // 且只有一个名为 `_启动窗口` 的窗口；不再用“第一个窗口”兜底。
            std::size_t named_count = 0;
            std::size_t named_index = kNoWindowTarget;
            for (std::size_t i = 0; i < windows.windows.size(); ++i) {
                if (windows.windows[i].name == "_启动窗口") {
                    ++named_count;
                    named_index = i;
                }
            }
            if (named_count == 0) {
                return common::Status::failure(
                    "找不到入口：需要 _启动子程序 或 _启动窗口");
            }
            if (named_count > 1) {
                return common::Status::failure(
                    "找到多个入口：_启动窗口 有 " +
                    std::to_string(named_count) + " 个");
            }
            startup_index = named_index;
            have_startup_window = true;
        } else {
            const std::size_t startup_loaded =
                find_loaded_window_index(program, windows);
            if (startup_loaded != kNoWindowTarget) {
                startup_index = startup_loaded;
                have_startup_window = true;
            } else {
                for (std::size_t i = 0; i < windows.windows.size(); ++i) {
                    if (is_project_window(i)) {
                        startup_index = i;
                        have_startup_window = true;
                        break;
                    }
                }
            }
        }
        if (!have_startup_window) return {};
        // W23：eform 嵌入所有被静态 `载入` 引用的窗口（含启动窗口）。
        // 无任何载入时只嵌启动窗口，产物与旧单窗口完全一致。
        WindowEmbedAnalysis embed = collect_embedded_windows(program, windows);
        embed_indices = embed.indices;
        if (std::find(embed_indices.begin(), embed_indices.end(),
                      startup_index) == embed_indices.end()) {
            embed_indices.push_back(startup_index);
        }
        std::sort(embed_indices.begin(), embed_indices.end());
        if (embed.dynamic_loads != 0) {
            err << "exe: warning: " << embed.dynamic_loads
                << " 处 `载入` 目标不是静态窗口引用，无法嵌入 eform"
                   "（运行期载入可能失败）";
            if (!embed.dynamic_methods.empty()) {
                constexpr std::size_t kMaxNames = 5;
                err << "：";
                const std::size_t shown =
                    std::min(kMaxNames, embed.dynamic_methods.size());
                for (std::size_t i = 0; i < shown; ++i) {
                    if (i != 0) err << ", ";
                    err << embed.dynamic_methods[i];
                }
                if (embed.dynamic_methods.size() > shown) {
                    err << " 等 " << embed.dynamic_methods.size() << " 个方法";
                }
            }
            err << "\n";
        }
        for (const std::uint32_t tag : embed.unknown_targets) {
            err << "exe: warning: `载入` 目标窗口 TAG 0x" << std::hex
                << std::uppercase << tag << std::dec
                << " 不在窗口资源中，无法嵌入 eform\n";
        }
    }
    // W23b：0x0A 事件 → eform 事件对（方法偏移稍后回填）。
    std::vector<window::WindowEventInput> event_inputs;
    std::size_t event_skipped = 0;
    model::ModuleInfo window_modules;
    window_modules.events = window_events;
    auto objects =
        model::build_window_objects(windows, program, window_modules);
    if (objects.ok()) {
        // 只收集已嵌入窗口的事件；未嵌入窗口的事件不进入 eform，
        // 也不计入 skipped（不是解析失败）。
        const auto& object_list = objects.value().objects;
        for (const model::WindowEventBinding& event :
             objects.value().events) {
            if (event.window_object_index >= object_list.size()) {
                ++event_skipped;
                continue;
            }
            const std::size_t model_index =
                object_list[event.window_object_index].window_model_index;
            if (std::find(embed_indices.begin(), embed_indices.end(),
                          model_index) == embed_indices.end()) {
                continue;
            }
            if (!event.method_found) {
                ++event_skipped;
                continue;
            }
            window::WindowEventInput input;
            input.target_tag = event.target_tag;
            input.event_id = event.event_id;
            input.method_tag = event.method_tag;
            event_inputs.push_back(input);
        }
    }
    // 窗口统一使用核心库（krnln）后端。未指定后端时（如调试
    // 命令）回退到本地 krnln 实例。无窗口工程不会走到这里。
    window::KrnlnBackend default_backend;
    window::WindowBackend* backend =
        window_backend != nullptr ? window_backend : &default_backend;
    window::WindowBuildOptions build_options;
    build_options.index = static_cast<std::uint32_t>(startup_index);
    build_options.events = std::move(event_inputs);
    build_options.address_slots = &windows.window_address_slots;
    // typeinfos 的库集合必须与 codegen/templates 完全一致：动态
    // 支持库不进入静态 libinfos/typeinfos（run_exe 的
    // static_only_libraries 过滤规则相同）。模块私有库可能把
    // 带类型的纯动态库（如 rocket_support 59 类型）带进来，若这里
    // 仍用未过滤列表，typeinfos 尺寸会与模板校验不一致。
    std::vector<codegen::StaticLibraryInfo> window_static_libraries;
    if (static_libraries != nullptr) {
        window_static_libraries.reserve(static_libraries->libraries.size());
        for (const codegen::StaticLibraryInfo& library :
             static_libraries->libraries) {
            if (!library.dynamic) {
                window_static_libraries.push_back(library);
            }
        }
    }
    build_options.libraries =
        !window_static_libraries.empty() ? &window_static_libraries : nullptr;
    // 控件类型码高字对应的完整库短名表（含被过滤的动态库与模块库）。
    const std::vector<std::string> window_library_names =
        program_library_names(program);
    build_options.library_names = &window_library_names;
    if (std::getenv("ECXX_DEBUG_WINDOW_EVENTS") != nullptr) {
        std::fprintf(stderr, "win-events: model_windows=%zu events=%zu\n",
                     windows.windows.size(), window_events.size());
        for (const model::WindowModel& model : windows.windows) {
            std::fprintf(stderr,
                         "  win name=[%s] obj=0x%X self=0x%X asm=0x%X "
                         "controls=%zu\n",
                         model.name.c_str(), model.object_tag,
                         model.self_tag, model.asm_tag,
                         model.controls.size());
        }
        for (const model::EventRecord& event : window_events) {
            std::fprintf(stderr,
                         "  evt win=0x%X target=0x%X id=0x%X method=0x%X\n",
                         event.window_tag, event.target_tag, event.event_id,
                         event.method_tag);
        }
        std::fprintf(stderr, "  embed_indices=%zu:", embed_indices.size());
        for (const std::size_t index : embed_indices) {
            std::fprintf(stderr, " %zu", index);
        }
        std::fprintf(stderr, "\n  build_events=%zu\n",
                     build_options.events.size());
        for (const window::WindowEventInput& input : build_options.events) {
            std::fprintf(stderr, "  bevt target=0x%X id=0x%X method=0x%X\n",
                         input.target_tag, input.event_id, input.method_tag);
        }
        for (const model::WindowModel& model : windows.windows) {
            std::size_t self_count = 0;
            for (const window::WindowEventInput& input : build_options.events) {
                if (input.target_tag == model.self_tag) ++self_count;
            }
            std::fprintf(stderr, "  winself name=[%s] self=0x%X count=%zu\n",
                         model.name.c_str(), model.self_tag, self_count);
        }
    }
    window::WindowImage image;
    common::Status build_status;
    if (auto* krnln_backend =
            dynamic_cast<window::KrnlnBackend*>(backend);
        krnln_backend != nullptr) {
        build_status = krnln_backend->build_image_multi(
            windows, embed_indices, startup_index, build_options, image);
    } else {
        build_status =
            backend->build_image(windows, build_options, image);
    }
    if (!build_status.ok()) return build_status;
    codegen::trace_peak_memory("load.window_image");
    *window_launch = std::move(image);
    window_launch->skipped_events += event_skipped;
    if (window_refs != nullptr) {
        *window_refs = window_launch->variables;
        // W24a2：窗口组件（控件/菜单）在 `.e` 字节码里以单元 TAG
        // （0x16/0x26）作为普通变量值参与赋值、传参和比较；ECL 运行期
        // 用该 TAG 整数表示组件句柄（`全局_数据库连接 ＝ 数据库连接1`）。
        // codegen 的窗口变量表此前只登记窗口对象/自身 TAG，普通
        // RefExpr 引用控件会报 "unknown variable tag"，导致整段窗口
        // 方法降级为空实现。这里把组件 TAG 也登记为可解析引用：
        // tag/object_tag 都是组件单元 TAG，self_tag 留空，避免污染
        // “窗口自身 TAG → 窗口对象 TAG”的查找。
        std::unordered_set<std::uint32_t> component_tags;
        component_tags.reserve(64);
        const auto add_component = [&window_refs, &component_tags](
                                       std::uint32_t tag,
                                       std::uint32_t type_code,
                                       const std::string& name,
                                       std::uint32_t owner_object_tag) {
            if (tag == 0 || !component_tags.insert(tag).second) {
                return;
            }
            window::WindowVariableRef ref;
            ref.tag = tag;
            ref.object_tag = tag;
            ref.type_code = type_code;
            ref.owner_object_tag = owner_object_tag;
            ref.name = name;
            window_refs->push_back(std::move(ref));
        };
        for (const model::WindowModel& window : windows.windows) {
            for (const model::Control& control : window.controls) {
                add_component(control.tag, control.type_code, control.name,
                              window.object_tag);
            }
            for (const model::Menu& menu : window.menus) {
                add_component(menu.tag, menu.type_code, menu.name,
                              window.object_tag);
            }
        }
    }
    return {};
}


std::uint64_t double_to_bits(double value) {
    std::uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}


// 读取参考 `.e` 的 0x400 资源段常量表（不解析方法体，不改变全局
// parse_e 源路径）。值按 ast::LitKind 平面化，便于 bind 层恢复。
common::Status load_reference_constants(std::string_view path,
                                        bind::ReferenceConstantSource& out) {
    out.path = std::string(path);
    container::Container parsed;
    if (auto status = parsed.parse_file(path); !status.ok()) return status;
    const std::size_t resource_index =
        find_segment(parsed, model::kResourceSegmentTypeTag);
    if (resource_index == parsed.segment_count()) {
        return common::Status::failure("找不到资源段 0x400");
    }
    auto resource = model::ResourceSegment::parse(parsed.data(resource_index));
    if (!resource.ok()) return resource.status();
    const std::vector<model::Constant>& constants = resource.value().constants;
    out.constants.reserve(constants.size());
    for (const model::Constant& constant : constants) {
        bind::ReferenceConstant recovered;
        recovered.tag = constant.tag;
        recovered.flags = constant.flags;
        recovered.name = constant.name;
        recovered.remark = constant.remark;
        switch (constant.kind) {
            case model::ConstantKind::Number:
                recovered.kind = ast::LitKind::Double;
                recovered.value = double_to_bits(constant.double_value);
                break;
            case model::ConstantKind::Bool:
                recovered.kind = ast::LitKind::Bool;
                recovered.value = constant.bool_value ? 0xFFFFu : 0u;
                break;
            case model::ConstantKind::Date:
                recovered.kind = ast::LitKind::Date;
                recovered.value = double_to_bits(constant.double_value);
                break;
            case model::ConstantKind::Text:
                recovered.kind = ast::LitKind::Text;
                recovered.text = constant.text_utf8;
                break;
            case model::ConstantKind::Resource:
                recovered.kind = ast::LitKind::ByteSet;
                recovered.bytes = constant.bytes;
                break;
            case model::ConstantKind::Unknown:
                recovered.kind = ast::LitKind::Empty;
                recovered.unknown_kind = true;
                recovered.bytes = constant.bytes;
                break;
        }
        recovered.raw_block = constant.raw_block;
        recovered.raw_offset =
            static_cast<std::uint32_t>(constant.raw_offset);
        out.constants.push_back(std::move(recovered));
    }
    return {};
}


// R17-5b：按本机 .fne/.fnr 元数据构建“发布版删除命令”索引（CMD_INFO
// state bit4；krnln 197/198/199/607 等）。codegen 的 classify_release_trim
// 在发布编译整条删除这些命令，EPK 可达性/派发目标必须同口径按 trim 后的
// AST 计算，否则被删语句里的外部易包调用仍会启用运行期派发。
// 调试版不收集这些命令（保留发射），但仍收集 debug_version（是否为调试版
// 在两种模式下都常量折叠）；元数据缺失只表示“不裁剪”。
bind::ReleaseTrimTable build_release_trim_table(const ast::Program& program,
                                                bool debug_build) {
    bind::ReleaseTrimTable table;
    table.debug_build = debug_build;
    std::unordered_set<std::string> seen;
    const auto add_library = [&](ast::StringId id) {
        std::string name(ast::string_at(program, id));
        if (name.empty() || !seen.insert(name).second) return;
        auto loaded = libmeta::load_library(name);
        if (!loaded.ok()) return;
        codegen::ReleaseTrimCommandSets sets =
            codegen::release_trim_commands(*loaded.value(), debug_build);
        if (!sets.disabled.empty()) {
            table.commands.emplace(name, std::move(sets.disabled));
        }
        if (!sets.debug_version.empty()) {
            table.debug_version.emplace(std::move(name),
                                        std::move(sets.debug_version));
        }
    };
    for (const ast::StringId id : program.libraries) add_library(id);
    for (const ast::StringId id : program.module_libraries) add_library(id);
    return table;
}


// 按 lib/module_lib 下标预解析的快速索引（逐引用 O(log n)）。
struct ReleaseTrimIndex {
    std::vector<const std::vector<std::uint32_t>*> by_lib;
    std::vector<const std::vector<std::uint32_t>*> by_module_lib;
    std::vector<const std::vector<std::uint32_t>*> by_debug_lib;
    std::vector<const std::vector<std::uint32_t>*> by_debug_module_lib;
    const bind::ReleaseTrimTable* table = nullptr;

    void build(const ast::Program& program,
               const bind::ReleaseTrimTable* source) {
        if (source == nullptr) return;
        table = source;
        by_lib.reserve(program.libraries.size());
        by_debug_lib.reserve(program.libraries.size());
        for (const ast::StringId id : program.libraries) {
            const std::string name(ast::string_at(program, id));
            by_lib.push_back(source->find(name));
            by_debug_lib.push_back(source->find_debug_version(name));
        }
        by_module_lib.reserve(program.module_libraries.size());
        by_debug_module_lib.reserve(program.module_libraries.size());
        for (const ast::StringId id : program.module_libraries) {
            const std::string name(ast::string_at(program, id));
            by_module_lib.push_back(source->find(name));
            by_debug_module_lib.push_back(source->find_debug_version(name));
        }
    }

    bool disabled(const ast::Ref& ref) const noexcept {
        return contains(commands_for(ref), ref.tag);
    }

    // R18-R4：`是否为调试版` 常量折叠状态：-1=不是；0=发布假；1=调试真。
    int debug_version_status(const ast::Ref& ref) const noexcept {
        if (table == nullptr) return -1;
        if (ref.kind != ast::RefKind::Core &&
            ref.kind != ast::RefKind::Lib) {
            return -1;
        }
        const std::vector<std::uint32_t>* commands = nullptr;
        if (ref.module_lib != ast::kNoModuleLibrary) {
            if (ref.module_lib < by_debug_module_lib.size()) {
                commands = by_debug_module_lib[ref.module_lib];
            }
        } else if (ref.lib < by_debug_lib.size()) {
            commands = by_debug_lib[ref.lib];
        }
        if (!contains(commands, ref.tag)) return -1;
        return table->debug_build ? 1 : 0;
    }

private:
    static bool contains(const std::vector<std::uint32_t>* commands,
                         std::uint32_t tag) noexcept {
        if (commands == nullptr || commands->empty()) return false;
        return std::binary_search(commands->begin(), commands->end(), tag);
    }

    const std::vector<std::uint32_t>* commands_for(
        const ast::Ref& ref) const noexcept {
        if (table == nullptr) return nullptr;
        if (ref.kind != ast::RefKind::Core &&
            ref.kind != ast::RefKind::Lib) {
            return nullptr;
        }
        if (ref.module_lib != ast::kNoModuleLibrary) {
            return ref.module_lib < by_module_lib.size()
                       ? by_module_lib[ref.module_lib]
                       : nullptr;
        }
        return ref.lib < by_lib.size() ? by_lib[ref.lib] : nullptr;
    }
};


// W23a：同时返回第一个窗口的运行期启动表、窗口变量表与程序段头字。
common::Result<ast::Program> load_exe_program_e(
    std::string_view path, window::WindowImage* window_launch,
    std::vector<window::WindowVariableRef>* window_refs,
    std::uint32_t* head0, codegen::StaticLibrarySet* static_libraries,
    const link::TargetProfile& target, bool allow_dynamic,
    window::WindowBackend* window_backend, std::ostream& err,
    std::vector<std::uint8_t>* program_icon,
    std::vector<std::uint32_t>* imported_method_tags,
    std::vector<bind::ExternalEpkCall>* external_epk_calls,
    std::vector<bind::ModuleEpkReachability>* epk_reachability,
    std::vector<bind::ExternalEpkMethod>* external_epk_methods,
    std::vector<std::uint32_t>* imported_method_new_tags,
    model::WindowSet* window_set_out,
    std::vector<model::EventRecord>* window_events_out,
    std::span<const bind::ReferenceConstantSource> recover_sources,
    std::vector<std::uint32_t>* reexport_const_tags,
    std::vector<std::uint32_t>* reexport_const_flags,
    std::vector<bind::UnimplementedModuleMethod>* unimplemented_methods,
    // R15-5：只有默认 `exe` 普通编译路径允许模块方法/声明的惰性合并；
    // check/t2e/EPK/--no-prune/--strict-all 保持 eager（false）。
    bool lazy_modules_allowed,
    // R17-5a：带出程序类型（0=Windows GUI/1=控制台/…），用于链接后决定
    // PE 子系统；缺省不关心。
    int* program_type_out,
    // R17-5b：按 trim 后的 AST 扫描模块 EPK 调用边。release_trim 控制是否
    // 启用扫描；debug_build 决定 `是否为调试版` 常量折叠方向（R18-R4）。
    bool release_trim, bool debug_build,
    // C18-7：直接引入模块的初始化方法 TAG（按 0x0C 顺序），供 exe 启动桩
    // 在消费者启动方法前调用。模块无 `_启动子程序` 时不追加。
    std::vector<std::uint32_t>* module_startup_tags,
    // R30-R4 T2：--module-dir 显式搜索目录。
    const std::vector<std::string>& module_dirs,
    // 只有 exe 通路把模块缺失/多候选内容不同升级为错误（rc=3）；
    // link-image/epk 调试通路保持既有容错。
    bool strict_module_resolution,
    // 批 98：已合并 0x0C 模块的记录/路径视图（LinkImage +0x34 用）。
    std::vector<codegen::LinkImageModuleFeature>* link_modules,
    // S6a-RT：带出工程元数据（名称/描述/作者/.e 程序类型），供 RT_VERSION。
    text::ProjectMeta* project_meta_out) {
    // R15-10：阶段耗时（仅 ECXX_STAGE_TRACE 时输出，用于 import/codegen
    // 分项 A/B；不影响产物/退出码）。
    const bool stage_trace = std::getenv("ECXX_STAGE_TRACE") != nullptr;
    auto stage_clock = std::chrono::steady_clock::now();
    const auto stage_phase = [&stage_clock, stage_trace](const char* name) {
        if (!stage_trace) return;
        const auto now = std::chrono::steady_clock::now();
        std::fprintf(stderr, "stage-trace: exe-phase %s %.1fms\n", name,
                     std::chrono::duration<double, std::milli>(now -
                                                               stage_clock)
                         .count());
        stage_clock = now;
    };
    container::Container parsed;
    if (auto status = parsed.parse_file(path); !status.ok()) return status;
    codegen::trace_peak_memory("load.container");
    const std::size_t program_index =
        find_segment(parsed, model::kProgramSegmentTypeTag);
    if (program_index == parsed.segment_count()) {
        return common::Status::failure("找不到程序段 0x300");
    }
    auto program_result = model::ProgramSegment::parse(parsed.data(program_index));
    if (!program_result.ok()) return program_result.status();
    stage_phase("main-model");
    codegen::trace_peak_memory("load.program_model");
    const model::ProgramSegment& program_model = program_result.value();
    if (head0 != nullptr) *head0 = program_model.head0;
    if (program_icon != nullptr) *program_icon = program_model.icon;
    if (program_type_out != nullptr || project_meta_out != nullptr) {
        const text::ProjectMeta meta = text::read_project_meta(parsed);
        if (program_type_out != nullptr) *program_type_out = meta.program_type;
        if (project_meta_out != nullptr) *project_meta_out = meta;
    }

    model::ResourceSegment resource_model;
    const model::ResourceSegment* resource = nullptr;
    const std::size_t resource_index =
        find_segment(parsed, model::kResourceSegmentTypeTag);
    if (resource_index != parsed.segment_count()) {
        auto resource_result =
            model::ResourceSegment::parse(parsed.data(resource_index));
        if (!resource_result.ok()) return resource_result.status();
        resource_model = resource_result.take();
        resource = &resource_model;
    }

    stage_phase("main-resource");
    const model::ModuleInfo module_info = model::parse_module_info(parsed);
    const model::ModuleInfoScope module_scope(&module_info);
    codec::set_default_source_path(path);
    auto program = codec::parse_e(program_model, resource);
    if (!program.ok()) return program;
    stage_phase("main-parse");
    codegen::trace_peak_memory("load.parse_e");

    // B101：0x400 窗口对象/控件/菜单 → 程序集 TAG/单元 TAG/类型码，供
    // 文本行展开后的窗口接收者预绑定（ECL 先解析窗口组件再查成员）。这里
    // 只做绑定输入，解析失败静默忽略；正式 WindowSet（模块窗口合并等）仍
    // 在 bind 后构建（模块窗口不在 hint 内，文本行引用属 P2）。
    bind::BindOptions text_code_hint;
    if (resource != nullptr) {
        auto hint_windows = model::WindowSet::from_resource(
            resource_model, parsed.data(resource_index));
        if (hint_windows.ok()) {
            fill_window_text_code_bindings(hint_windows.value(),
                                           text_code_hint);
        }
    }

    // B101：`.e` 无 TAG 文本行按 ECL 语义当源码解析。语法展开必须在模块
    // 导入前（新引用要落在 imported_ref_begin 之前，LinkPlan 才按消费者
    // 引用跟踪可达性）；名称绑定在导入后另行执行。
    bind::BindOptions text_code_syntax_options;
    text_code_syntax_options.source_name = std::string(path);
    bind::BindResult text_code_result;
    bind::TextCodeExpansion text_code_expansion;
    bind::expand_text_code_syntax(program.value(), text_code_syntax_options,
                                  text_code_result, text_code_expansion);

    // 用户源码类型声明校验必须在模块导入前（模块已预编译类型不重校验）。
    {
        bind::BindResult type_check;
        bind::check_type_member_arrays(program.value(), type_check);
        if (!type_check.ok()) {
            return common::Status::failure(
                type_check.diagnostics.empty()
                    ? std::string("错误(10019): 自定义数据类型中数组"
                                  "成员的成员数目不能为 0 。")
                    : type_check.diagnostics.front().message);
        }
    }

    // W6b：.e 消费者按 0x0C 模块记录导入 .ec，并把 lib=0xFFFE 的模块
    // 引用从原模块 TAG 重映射到合并后的方法/常量 TAG。导入结果保留到
    // 窗口阶段：直接 .e 消费者（IDE 0x0C 格式）不会把模块窗口写进 0x400，
    // 必须在这里按 t2e 消费者的同一口径并入运行期 WindowSet。
    bind::ModuleImportResult module_import;
    {
        // R17-5b：发布版删除命令（krnln 输出调试文本等）在模块方法体里
        // 的整棵子树不参与 EPK 调用边扫描（与 codegen trim 同口径）。
        bind::ReleaseTrimTable trim_table;
        bind::ModuleImportOptions module_options;
        // R30-R4 T2：exe 对模块缺失/多候选内容不同硬失败（rc=3），
        // 并把 --module-dir 传入解析器。
        module_options.search_dirs = module_dirs;
        module_options.missing_is_error = strict_module_resolution;
        module_options.ambiguous_is_error = strict_module_resolution;
        // 批 49（P7）：无 0x0C/0x0F 模块记录时 trim 表只被模块导入使用，
        // 构建它要遍历支持库元数据（S2.e 实测约 +4.4MB 峰值）；此时直接
        // 跳过，语义不变（import_e_program_modules 也不会导入模块）。
        if (release_trim && !e_module_specs(module_info).empty()) {
            trim_table =
                build_release_trim_table(program.value(), debug_build);
            if (!trim_table.empty()) module_options.release_trim = &trim_table;
            codegen::trace_peak_memory("load.release_trim");
        }
        // W24a2：0x0C 模块记录按 model 层解析结果逐条取路径（与 check
        // 共用 import_e_program_modules，避免两套导入口径漂移）。
        if (auto status = import_e_program_modules(
                program.value(), module_info, path, err, "exe",
                &module_import, lazy_modules_allowed, &module_options);
            !status.ok()) {
            return status;
        }
        // 模块导入的自定义数据类型（TypeDecl）成员数组维长 0：ECL_10019
        // 致命（rc=3、无产物）。类/普通/窗口程序集动态数组维长 0 合法。
        {
            bind::BindResult imported_type_check;
            bind::check_type_member_arrays(program.value(),
                                           imported_type_check);
            append_module_type_member_array_errors(module_import,
                                                   imported_type_check);
            if (!imported_type_check.ok()) {
                return common::Status::failure(
                    imported_type_check.diagnostics.empty()
                        ? std::string("错误(10019): 自定义数据类型成员数组"
                                      "必须指定 ≥1 的维长。")
                        : imported_type_check.diagnostics.front().message);
            }
        }
        // B101：空数据类型 10013 覆盖模块导入的公开类型（ECL 在名称连接
        // 阶段致命，exe 在 bind 有错时 rc=3 无产物）。
        {
            bind::BindResult empty_check;
            bind::check_empty_data_types(program.value(), empty_check);
            if (!empty_check.ok()) {
                return common::Status::failure(
                    empty_check.diagnostics.empty()
                        ? std::string("错误(10013): 自定义数据类型无成员变量。")
                        : empty_check.diagnostics.front().message);
            }
        }
        if (imported_method_tags != nullptr) {
            *imported_method_tags = module_import.preserved_tags;
        }
        if (reexport_const_tags != nullptr) {
            *reexport_const_tags = module_import.reexport_const_tags;
        }
        if (reexport_const_flags != nullptr) {
            *reexport_const_flags = module_import.reexport_const_flags;
        }
        if (external_epk_calls != nullptr) {
            *external_epk_calls = module_import.external_epk_calls;
        }
        if (epk_reachability != nullptr) {
            *epk_reachability = std::move(module_import.epk_reachability);
        }
        if (external_epk_methods != nullptr) {
            *external_epk_methods = module_import.external_epk_methods;
        }
        if (unimplemented_methods != nullptr) {
            *unimplemented_methods =
                module_import.unimplemented_method_tags;
        }
        if (module_startup_tags != nullptr) {
            *module_startup_tags = module_import.module_startup_tags;
        }
        // EPK 生成（G3）：收集 0x0C 模块导入的方法合并后 TAG，
        // 用于把“模块接口声明桩/克隆方法”排除出本工程导出/声明。
        if (imported_method_new_tags != nullptr) {
            *imported_method_new_tags = module_import.merged_method_tags;
            std::sort(imported_method_new_tags->begin(),
                      imported_method_new_tags->end());
            imported_method_new_tags->erase(
                std::unique(imported_method_new_tags->begin(),
                            imported_method_new_tags->end()),
                imported_method_new_tags->end());
        }
    }
    stage_phase("module-import");
    codegen::trace_peak_memory("load.modules");

    // 批 98（b98 §A）：把“实际成功合并（保留符号）”的 0x0C 模块映射回
    // module_info 记录，带出 Σ space.count 与记录 size/FILETIME。只使用
    // 已解析的 module_info / module_import，不重复解析模块。
    if (link_modules != nullptr) {
        link_modules->clear();
        // e_module_specs 会跳过 path 为空的记录；按同一过滤顺序建索引。
        std::vector<const model::ModuleRecord*> records;
        records.reserve(module_info.modules.modules.size());
        for (const model::ModuleRecord& record : module_info.modules.modules) {
            if (!record.path.empty()) records.push_back(&record);
        }
        const std::size_t merged = module_import.module_paths.size();
        link_modules->reserve(merged);
        for (std::size_t i = 0; i < merged; ++i) {
            const std::size_t spec_index =
                i < module_import.module_spec_indices.size()
                    ? module_import.module_spec_indices[i]
                    : i;
            if (spec_index >= records.size()) continue;
            const model::ModuleRecord& record = *records[spec_index];
            codegen::LinkImageModuleFeature feature;
            feature.name = i < module_import.module_names.size()
                               ? module_import.module_names[i]
                               : record.name;
            feature.file_path = i < module_import.module_paths.size()
                                    ? module_import.module_paths[i]
                                    : record.path;
            std::uint64_t space_count = 0;
            for (const model::ModuleSpace& space : record.spaces) {
                space_count += space.count;
            }
            feature.space_count = static_cast<std::uint32_t>(space_count);
            feature.record_file_size = record.file_size;
            feature.record_file_time = record.file_time;
            link_modules->push_back(std::move(feature));
        }
    }

    // 显式常量恢复（exe --recover-constants，默认关闭）：只在模块导入/
    // remap 之后、0x500 按名回绑之前补当前常量表缺失的旧 TAG。顺序很重要：
    // 先补声明，resolve_symbol_name_refs 才能把旧 TAG 按名唯一命中并清
    // symbol_named；codegen 随后用同一 TAG 查到恢复值。
    if (!recover_sources.empty()) {
        const bind::ConstantRecoveryReport recovery =
            bind::recover_missing_constants(program.value(), recover_sources);
        for (const std::string& line : recovery.log) err << line << "\n";
        for (const std::string& warning : recovery.warnings) {
            err << "exe: warning: " << warning << "\n";
        }
        if (recovery.recovered != 0 || recovery.skipped != 0) {
            err << "exe: constant-recover: recovered=" << recovery.recovered
                << " skipped=" << recovery.skipped << "\n";
        }
    }

    // W50k：0x500 符号名回绑（只在 exe/check 的合并 AST 上生效，不写回
    // `.e`/txt）。模块导入已按 tag_map 重映射消费者引用；这里处理剩余的
    // “符号 TAG”（类型别名、局部变量、模块方法）按名绑定。
    {
        const std::vector<std::uint32_t> imported_tags =
            collect_e_module_method_tags(program.value(), module_info,
                                         module_import);
        const std::unordered_set<std::uint32_t> imported_tag_set(
            imported_tags.begin(), imported_tags.end());
        const bool module_project =
            program_type_out != nullptr && *program_type_out == 1000;
        const bind::SymbolNameRebindStats rebound =
            bind::resolve_symbol_name_refs(
                program.value(), &imported_tag_set,
                /*allow_module_stub_rebind=*/false, &imported_tag_set,
                module_project);
        for (const std::string& warning : rebound.warnings) {
            err << "exe: warning: " << warning << "\n";
        }
        if (std::getenv("ECXX_DEBUG_MODULE_TYPES") != nullptr ||
            std::getenv("ECXX_DEBUG_CODEGEN") != nullptr) {
            err << "debug-symbol-rebind: type_aliases="
                << rebound.type_aliases
                << " variables=" << rebound.variable_refs
                << " module_methods=" << rebound.module_method_refs
                << " ambiguous_vars=" << rebound.ambiguous_variable_refs
                << " ambiguous_methods=" << rebound.ambiguous_module_refs
                << " unresolved_methods=" << rebound.unresolved_module_refs
                << " unimplemented_methods="
                << rebound.unimplemented_module_refs
                << " dlls=" << rebound.dll_refs
                << " ambiguous_dlls=" << rebound.ambiguous_dll_refs
                << " unresolved_dlls=" << rebound.unresolved_dll_refs
                << " members=" << rebound.member_refs
                << " ambiguous_members=" << rebound.ambiguous_member_refs
                << " unresolved_members=" << rebound.unresolved_member_refs
                << " constants=" << rebound.constant_refs
                << " ambiguous_constants=" << rebound.ambiguous_constant_refs
                << " unresolved_constants="
                << rebound.unresolved_constant_refs
                << " const_owner_blocks=" << rebound.constant_owner_blocks
                << " const_owner_ambiguous_blocks="
                << rebound.constant_owner_ambiguous_blocks
                << " const_owner_unresolved_blocks="
                << rebound.constant_owner_unresolved_blocks
                << " const_owner_refs=" << rebound.constant_owner_refs
                << " const_owner_ambiguous_refs="
                << rebound.constant_owner_ambiguous_refs
                << " const_owner_unresolved_refs="
                << rebound.constant_owner_unresolved_refs
                << " window_asm_members="
                << rebound.window_assembly_member_refs << "\n";
        }
    }

    stage_phase("rebind");
    // W6b/W20c2a：链式接收者调用（`f().m(a)`）的统一形态归一化，必须在
    // codegen/prune 之前完成。
    normalize_chain_receiver_calls(program.value());
    stage_phase("normalize-chain");

    // W24a1/C9-1：按工程实际支持库生成 typeinfos/libinfos 描述。必须早于
    // bind/codegen：`.e` 库表声明的 GUID/版本/命令数上限不满足硬性基线时
    // 直接失败（普通/--dynamic/--independent/--static/--epk-dispatch 一致），
    // 不允许 warning 后降级或自动回退动态库。
    if (static_libraries != nullptr) {
        auto libraries = codegen::load_static_libraries(
            program_library_names(program.value()), project_directory(path),
            target, allow_dynamic,
            program_library_declarations(program.value()));
        if (!libraries.ok()) return libraries.status();
        *static_libraries = libraries.take();
    }
    stage_phase("static-libs");
    codegen::trace_peak_memory("load.static_libs");

    // 返回值检查（ECL 10044/10022/10066）：.e 直接 exe 通路此前完全
    // 跳过 bind 校验，这里补上只读的返回检查（不引入完整引用校验）。
    // W13c/10092：同时升级伪装代码/非法块/缺循环尾与变量自赋值。
    const auto return_check_phase_start = std::chrono::steady_clock::now();
    {
        bind::BindOptions check_options;
        check_options.project_dir = project_directory(path);
        check_options.source_name = std::string(path);
        // B101：展开文本行的窗口接收者预绑定（ECL 30/34，见
        // bind_textcode_window.cpp）：窗口对象名、控件/菜单单元 TAG/类型码。
        // exe 的 `.e` 通路此前完全没有 control_types，控件接收者无法定型。
        check_options.window_component_names =
            std::move(text_code_hint.window_component_names);
        check_options.window_components =
            std::move(text_code_hint.window_components);
        check_options.window_objects = std::move(text_code_hint.window_objects);
        check_options.window_component_groups =
            std::move(text_code_hint.window_component_groups);
        check_options.control_types = std::move(text_code_hint.control_types);
        // B101f：DLL 工程（程序类型 2）的公开导出方法必须作为检查根，
        // 即使没有被任何代码调用（ECL 检查其方法体的 10051 等）。
        check_options.dll_project =
            program_type_out != nullptr && *program_type_out == 2;
        // B101 D5：易模块工程（程序类型 1000）的公开方法也是编译根，
        // 但只做数组命令实参错误（10050/10051/10052）的窄口径检查。
        check_options.module_project =
            program_type_out != nullptr && *program_type_out == 1000;
        // 本工程实际填充了模块声明桩时跳过 CallChecker（填充签名不完整，
        // 会误报 10041/10044）；没有填充的工程仍执行完整调用检查。
        check_options.module_declarations_filled =
            module_import.stats.filled_declaration_methods != 0;
        // C25-3：模块导入克隆的 DLL 声明 TAG 在模块编译期已由 ECL 校验，
        // exe 通路的 10057/10053 检查必须同样跳过（复用声明桩由 bind 侧按
        // 0x0C 记录区间跳过）。
        check_options.preserved_tags = module_import.preserved_tags;
        // B101：跨模块同名方法/常量按模块导入顺序选择（最后模块优先）。
        check_options.imported_module_spaces = module_import.module_spaces;
        // C25-4：祖先程序集成员访问（10008/10006）扫描必须把模块实现方法
        // 整体跳过；口径与 `.e check` 一致（0x0C 区间 + 隐藏名 +
        // merged_method_tags），不能只用 merged_method_tags。
        check_options.imported_method_tags = collect_e_module_method_tags(
            program.value(), module_info, module_import);
        // T16：导入模块类程序集 TAG，绑定期检查导入方法体的 10006/10008。
        check_options.imported_class_tags =
            bind::imported_module_class_tags(module_import);
        // B125：继承链填充的实现体按实际声明类做名称连接（见 BindOptions）。
        check_options.imported_method_resolution_owners =
            module_import.imported_method_resolution_owners;
        // B101：0x0C 内联模块（tag_map 为空）的 0x49 类区间也要参与扫描。
        bind::append_module_class_range_tags(program.value(),
                                             check_options.imported_class_tags);
        check_options.imported_ref_begin = module_import.imported_ref_begin;
        check_options.imported_stmt_begin = module_import.imported_stmt_begin;
        check_options.imported_expr_begin = module_import.imported_expr_begin;
        check_options.hidden_module_symbols = module_import.hidden_symbols;
        // 模块类程序集变量对消费者按名不可见（ECL 10008，b26 §4 P1）。
        check_options.module_member_tags = module_import.cloned_member_tags;
        std::sort(check_options.module_member_tags.begin(),
                  check_options.module_member_tags.end());
        // B100 R6 Q1：被可达 `载入 (窗口X)` 引用的窗口的事件方法是检查根。
        // 事件表 = 消费方 0x0A + 实际合并的模块窗口事件（与后续窗口镜像
        // 同口径）。`.e` 的 `载入` 引用按窗口对象 TAG 匹配，无需先解析
        // WindowSet（避免与后续窗口镜像重复解析资源段）。
        {
            std::vector<model::EventRecord> check_events = module_info.events;
            if (!module_import.events.empty()) {
                std::unordered_set<std::uint32_t> merged_window_tags;
                merged_window_tags.reserve(module_import.windows.size() * 2 + 1);
                for (const bind::ModuleWindowRecord& record :
                     module_import.windows) {
                    merged_window_tags.insert(record.model.object_tag);
                }
                check_events.reserve(check_events.size() +
                                     module_import.events.size());
                for (const bind::ModuleEventRecord& event :
                     module_import.events) {
                    if (!event.remapped) continue;
                    if (merged_window_tags.find(event.window_tag) ==
                        merged_window_tags.end()) {
                        continue;
                    }
                    model::EventRecord record;
                    record.window_tag = event.window_tag;
                    record.target_tag = event.target_tag;
                    record.event_id = event.event_id;
                    record.method_tag = event.method_tag;
                    check_events.push_back(record);
                }
            }
            if (!check_events.empty()) {
                auto by_tag_lookup = make_window_event_method_lookup(
                    model::WindowSet{}, check_events);
                // 空 WindowSet 没有窗口名→TAG 表：用前面从 0x400 收集的
                // window_objects 补上，供 reachable_methods 按名查询启动
                // 窗口 `_启动窗口` 的事件方法（窗口程序入口根）。
                auto window_tags = std::make_shared<std::unordered_map<
                    std::string, std::pair<std::uint32_t, std::uint32_t>>>();
                window_tags->reserve(check_options.window_objects.size());
                for (const auto& entry : check_options.window_objects) {
                    if (entry.second.object_tag != 0 ||
                        entry.second.self_tag != 0) {
                        (*window_tags)[entry.first] = {
                            entry.second.object_tag, entry.second.self_tag};
                    }
                }
                check_options.window_event_methods =
                    [by_tag_lookup = std::move(by_tag_lookup),
                     window_tags](std::uint32_t tag, std::string_view name)
                        -> std::vector<std::uint32_t> {
                    if (tag == 0 && !name.empty()) {
                        const auto found =
                            window_tags->find(std::string(name));
                        if (found != window_tags->end()) {
                            for (const std::uint32_t candidate :
                                 {found->second.first,
                                  found->second.second}) {
                                if (candidate == 0) continue;
                                auto methods = by_tag_lookup(candidate, {});
                                if (!methods.empty()) return methods;
                            }
                        }
                    }
                    return by_tag_lookup(tag, name);
                };
                // B123：事件方法的空白 `返回 ()` ECL 接受（返回类型来自
                // 事件签名），直接按 0x0A 事件记录的方法 TAG 判定。
                check_options.event_method_tags =
                    make_event_method_predicate(check_events);
            }
        }
        // B101：导入完成后对文本行展开的新引用做窄口径绑定；必须在
        // 返回值/发射检查之前，展开语句才能参与 codegen。
        bind::bind_expanded_text_code(program.value(), check_options,
                                      text_code_result, text_code_expansion);
        bind::BindResult checked;
        const auto return_check_call_start =
            std::chrono::steady_clock::now();
        bind::check_returns_with_libraries(program.value(), check_options,
                                           checked);
        for (bind::BindDiagnostic& diagnostic : text_code_result.diagnostics) {
            if (diagnostic.severity == bind::Severity::Error) {
                ++checked.stats.errors;
            } else {
                ++checked.stats.warnings;
            }
            checked.diagnostics.insert(checked.diagnostics.begin(),
                                       std::move(diagnostic));
        }
        // B101：模块 `.ec` 自身（含未并入消费者的非公开类）的 10006/10008；
        // ECL 导入期致命，exe 必须与 check 同码拒绝（rc=3、无产物）。
        append_module_name_link_diagnostics(module_import, checked);
        if (stage_trace) {
            // 批 49：相位中不属于 bind 内部的准备（BindOptions/模块 TAG
            // 收集/排序）与调用墙钟（含 Symbols 表析构）。phase =
            // phase-prep + call；call 内的符号表构建/扫描/建表/逐方法检查
            // 见 bind 的 `return-check split` 行。
            const auto return_check_call_end =
                std::chrono::steady_clock::now();
            std::fprintf(stderr,
                         "stage-trace: return-check phase-prep=%.1fms "
                         "call=%.1fms\n",
                         std::chrono::duration<double, std::milli>(
                             return_check_call_start -
                             return_check_phase_start)
                             .count(),
                         std::chrono::duration<double, std::milli>(
                             return_check_call_end -
                             return_check_call_start)
                             .count());
        }
        if (!checked.ok()) {
            print_bind_diagnostics(checked, err);
            return common::Status::failure(
                "绑定失败: errors=" +
                std::to_string(checked.stats.errors));
        }
    }
    stage_phase("return-check");
    codegen::trace_peak_memory("load.return_check");

    if ((window_launch != nullptr || window_set_out != nullptr) &&
        (resource != nullptr || !module_import.windows.empty())) {
        model::WindowSet windows;
        if (resource != nullptr) {
            auto parsed_windows = model::WindowSet::from_resource(
                resource_model, parsed.data(resource_index));
            if (!parsed_windows.ok()) return parsed_windows.status();
            windows = parsed_windows.take();
        }
        codegen::trace_peak_memory("load.window_set");
        // 模块窗口：直接 `.e` 消费者（IDE 0x0C 格式）的资源段不含模块
        // 窗口，import_modules 解析出的窗口/事件必须在这里并入，口径与
        // t2e 消费者链路一致（t2e 把模块窗口写进 0x400 的同一份模型）。
        // import_modules 已按消费者内联窗口/程序集名去重（同名跳过并告警），
        // 这里只追加真正需要合并的记录并重建资源段的地址槽。
        // `.e` 资源通路的窗口来源按 import_modules 记录的模块窗口身份
        // （消费者空间 0x19 程序集 TAG + 窗口名）逐条判定：资源段里被
        // t2e 写入的模块窗口会被同名程序集复用（reuse_consumer），没有
        // ModuleWindowRecord，但仍必须排除在“工程自有窗口”之外，否则启动
        // 窗口判定会把模块窗口当启动窗口（GUI 启动路径挂起）。来源可判定
        // 时写 module_window_flags（权威），不再按 0xE TAG 段猜测（工程
        // 窗口 TAG 的低 24 位可能与模块 TAG 空间重叠）。
        const std::size_t resource_window_count = windows.windows.size();
        std::vector<std::uint8_t> module_window_flags;
        if (!module_import.window_identities.empty()) {
            module_window_flags.assign(resource_window_count, 0);
            for (std::size_t i = 0; i < resource_window_count; ++i) {
                const model::WindowModel& window = windows.windows[i];
                for (const bind::ModuleWindowIdentity& identity :
                     module_import.window_identities) {
                    if (identity.asm_tag == 0 ||
                        identity.asm_tag != window.asm_tag) {
                        continue;
                    }
                    if (identity.name != window.name) continue;
                    module_window_flags[i] = 1;
                    break;
                }
            }
        } else {
            // 导入模块没有任何窗口（或没有导入模块）：资源段窗口全部是
            // 工程自有窗口。保持旧口径，不退回 TAG 段判定（工程窗口 TAG
            // 的低 24 位可能落在 0xE00000 段）。
            windows.project_window_count = resource_window_count;
        }
        if (std::getenv("ECXX_DEBUG_WINDOW_ORIGIN") != nullptr) {
            std::size_t module_count = 0;
            for (const std::uint8_t flag : module_window_flags) {
                module_count += flag;
            }
            err << "debug-window: identities="
                << module_import.window_identities.size()
                << " resource=" << resource_window_count
                << " module=" << module_count << "\n";
        }
        std::unordered_set<std::uint32_t> merged_window_tags;
        if (!module_import.windows.empty()) {
            merged_window_tags.reserve(module_import.windows.size() * 2 + 1);
            windows.windows.reserve(windows.windows.size() +
                                    module_import.windows.size());
            for (bind::ModuleWindowRecord& record : module_import.windows) {
                merged_window_tags.insert(record.model.object_tag);
                windows.windows.push_back(std::move(record.model));
            }
            windows.window_object_tags.clear();
            windows.window_object_tags.reserve(windows.windows.size());
            for (const model::WindowModel& window : windows.windows) {
                windows.window_object_tags.push_back(window.object_tag);
            }
            windows.window_address_slots.resize(windows.windows.size() + 1, 0);
        }
        if (!module_window_flags.empty()) {
            // 追加进来的合并记录全部是模块窗口。
            module_window_flags.resize(windows.windows.size(), 1);
            windows.module_window_flags = std::move(module_window_flags);
        }
        // 模块 0x0A/条目扩展事件已由 import_modules 重映射到消费者
        // TAG 空间；只并入实际合并窗口的事件（同名内联窗口跳过时其
        // 事件不能重复绑定）。
        std::vector<model::EventRecord> window_events = module_info.events;
        if (!merged_window_tags.empty()) {
            window_events.reserve(module_info.events.size() +
                                  module_import.events.size());
            for (const bind::ModuleEventRecord& event :
                 module_import.events) {
                if (!event.remapped) continue;
                if (merged_window_tags.find(event.window_tag) ==
                    merged_window_tags.end()) {
                    continue;
                }
                model::EventRecord record;
                record.window_tag = event.window_tag;
                record.target_tag = event.target_tag;
                record.event_id = event.event_id;
                record.method_tag = event.method_tag;
                window_events.push_back(record);
            }
        }
        if (window_launch != nullptr) {
            // 批 85（C85-1）：DLL 工程按导出/启动方法可达性裁剪窗口；
            // 空集合保持 form=4B（ECL noload/unreach），不走 exe 的
            // “无载入兜底嵌入第一个窗口”规则。
            std::vector<std::size_t> dll_embed_indices;
            const std::vector<std::size_t>* embed_indices = nullptr;
            if (program_type_out != nullptr && *program_type_out == 2) {
                dll_embed_indices = dll_window_embed_indices(
                    program.value(), windows, window_events,
                    module_import.preserved_tags,
                    module_import.module_startup_tags);
                embed_indices = &dll_embed_indices;
            }
            if (auto status = build_exe_window_image(
                    program.value(), windows, window_events, static_libraries,
                    window_backend, err, window_launch, window_refs,
                    embed_indices);
                !status.ok()) {
                return status;
            }
        }
        // EPK 模块通路：先带回窗口模型/事件，可达 `载入` 分析后再构建
        // form（模块不使用 exe 的“启动窗口/全工程载入”规则）。
        if (window_set_out != nullptr) *window_set_out = std::move(windows);
        if (window_events_out != nullptr) {
            *window_events_out = std::move(window_events);
        }
    }
    stage_phase("window-image");
    return program;
}


std::filesystem::path utf8_native_path(std::string_view path) {
    auto wide = common::utf8_to_wide(path);
    return wide.ok() ? std::filesystem::path(wide.value())
                     : std::filesystem::path();
}


std::string utf8_native_string(const std::filesystem::path& path) {
    auto text = common::wide_to_utf8(path.wstring());
    return text.ok() ? text.take() : std::string();
}


// 官方 t2e 的接收者形态：接收者在 expr_a，不在 kids；写 .e 时紧跟 21 头
// 写成裸 `38 <tag> 37`，不进入实参表。parse_txt 把接收者同时放进 kids
// 首位，ECL 会把它算成一个实参（10041）。
void strip_receiver_from_call_arguments(ast::Program& program) {
    const auto is_method_ref = [&program](ast::RefId id) {
        const ast::Ref* ref = ast::ref_at(program, id);
        return ref != nullptr && ref->kind == ast::RefKind::Method;
    };
    for (ast::Expr& expr : program.arena.exprs) {
        if (expr.kind != ast::ExprKind::CallExpr || expr.expr_a == 0 ||
            expr.kids.count == 0 || !is_method_ref(expr.ref)) {
            continue;
        }
        if (expr.kids.begin >= program.arena.expr_children.size() ||
            program.arena.expr_children[expr.kids.begin] != expr.expr_a) {
            continue;
        }
        const std::uint32_t begin = static_cast<std::uint32_t>(
            program.arena.expr_children.size());
        for (std::uint32_t i = 1; i < expr.kids.count; ++i) {
            const std::uint32_t index = expr.kids.begin + i;
            if (index < program.arena.expr_children.size()) {
                program.arena.expr_children.push_back(
                    program.arena.expr_children[index]);
            }
        }
        expr.kids.begin = begin;
        expr.kids.count = static_cast<std::uint32_t>(
                              program.arena.expr_children.size()) -
                          begin;
    }
    for (ast::Stmt& stmt : program.arena.stmts) {
        if (stmt.kind != ast::StmtKind::CallStmt || stmt.expr_a == 0 ||
            stmt.kids.count == 0 || !is_method_ref(stmt.ref)) {
            continue;
        }
        // CallStmt.kids 与 CallExpr.kids 同源（expr_children 区间），
        // 不能用 stmt_children 解释。
        if (stmt.kids.begin >= program.arena.expr_children.size() ||
            program.arena.expr_children[stmt.kids.begin] != stmt.expr_a) {
            continue;
        }
        const std::uint32_t begin = static_cast<std::uint32_t>(
            program.arena.expr_children.size());
        for (std::uint32_t i = 1; i < stmt.kids.count; ++i) {
            const std::uint32_t index = stmt.kids.begin + i;
            if (index < program.arena.expr_children.size()) {
                program.arena.expr_children.push_back(
                    program.arena.expr_children[index]);
            }
        }
        stmt.kids.begin = begin;
        stmt.kids.count = static_cast<std::uint32_t>(
                              program.arena.expr_children.size()) -
                          begin;
    }
}


// 官方 t2e 的接收者节点是裸 38：`38 <tag> 37`，不写 `1D`、不登记段 3。
// parse_txt 对所有调用（用户方法/核心库/支持库/DLL）都不设置 source，
// 因此这里不再按 RefKind 过滤；链式接收者（Member/Index）必须递归到链根
// RefExpr，否则 `arr[i].方法()` 的链根仍会写成 `1D 38`。
void mark_receiver_source(ast::Program& program) {
    const auto mark = [&program](auto&& self, ast::ExprId receiver) -> void {
        ast::Expr* expr = ast::expr_at(program, receiver);
        if (expr == nullptr) return;
        if (expr->kind == ast::ExprKind::RefExpr) {
            // 隐式链占位基（0x0500FFFE）不是真实接收者：它的 source 由
            // 绑定阶段按 ECL 形态决定——`f().m()` 接收者链基为 0x38，
            // 值上下文 `f().字段` 为 0x1D。这里改写成 0x38 会丢掉 `1D`
            // （官方 1.e `测试` seg5：`1D 38 FE FF 00 05 3A 21`）。
            const ast::Ref* ref = ast::ref_at(program, expr->ref);
            if (ref != nullptr && ref->tag == 0x0500FFFEu) return;
            expr->source = 0x38;
            return;
        }
        if (expr->kind == ast::ExprKind::Member ||
            expr->kind == ast::ExprKind::Index) {
            self(self, expr->expr_a);  // 只递归链基，不碰下标 expr_b。
        }
        // CallExpr 接收者（f().m()）走既有 3A 21 链路径，保持现状。
    };
    for (ast::Expr& expr : program.arena.exprs) {
        if (expr.kind != ast::ExprKind::CallExpr || expr.expr_a == 0) continue;
        mark(mark, expr.expr_a);
    }
    for (ast::Stmt& stmt : program.arena.stmts) {
        if (stmt.kind != ast::StmtKind::CallStmt || stmt.expr_a == 0) continue;
        mark(mark, stmt.expr_a);
    }
}


// 文本工程绑定。parse_txt 已把类程序集名解析成类型码（0x49 TAG），但
// bind 默认会把程序集 TAG 重新分配到 0x09 空间；类变量的类型码不会随
// assembly_map 重映射（bind 只重映射 type_map），因此把本工程类 TAG 放进
// bind 的保留集，保持 0x49 TAG 与类变量/参数/返回值类型码一致。
// 注意：bind 对保留 TAG 按“模块导入”语义降级公开位；本工程类需在绑定后
// 恢复 attr，避免 t2e 写出时丢失公开类。
common::Result<bind::BindResult> bind_txt_program(
    text::ParseTxtProject& project, const bind::BindOptions& options) {
    ast::Program& program = project.program;
    const std::vector<std::uint32_t>& class_tags =
        project.class_assembly_tags;

    bind::BindOptions bind_options = options;
    // 严格回环：tagmap 已把固定 TAG 写进声明（parse_txt::apply_tagmap），
    // 这里只把值清单交给 assign_tags 原样保留。
    if (!project.fixed_tags.empty()) {
        bind_options.fixed_tags.insert(bind_options.fixed_tags.end(),
                                       project.fixed_tags.begin(),
                                       project.fixed_tags.end());
    }
    // R14-6：严格 tagmap 的 `引用` 条目携带源 `.e` 的真实引用 TAG；
    // 只在该通路允许 bind 在按名歧义时用 TAG 裁决。非严格 t2e、check、
    // `.e` 载入不打开。
    bind_options.trust_tag_refs = project.strict;
    if (project.strict && !project.method_ref_tags.empty()) {
        bind_options.strict_ref_tags.reserve(
            project.method_ref_tags.size() * 2 + 1);
        for (const auto& [method_tag, refs] : project.method_ref_tags) {
            auto& target = bind_options.strict_ref_tags[method_tag];
            target.reserve(refs.size());
            for (const text::ParseTxtRefTag& ref : refs) {
                target.push_back({ref.name, ref.kind, ref.tag});
            }
        }
    }
    // 控件 TAG → 类型码（prebind 从窗口模型填入）：`[成员:<控件TAG>]`
    // 接收者的静态类型只能由窗口模型提供。
    if (!project.control_types.empty()) {
        for (const auto& [tag, type] : project.control_types) {
            bind_options.control_types.emplace(tag, type);
        }
    }
    std::vector<std::pair<std::uint32_t, std::uint32_t>> class_attr;
    class_attr.reserve(class_tags.size());
    for (const std::uint32_t tag : class_tags) {
        for (const ast::Assembly& assembly : program.assemblies) {
            if (assembly.tag == tag) {
                class_attr.emplace_back(tag, assembly.attr);
                break;
            }
        }
        bind_options.preserved_tags.push_back(tag);
    }

    // B104 T11：txt 通路与 `.e` 同口径。parse_txt 无法解析的 raw 行以
    // StmtKind::TextCode 保留；`.e` 通路在绑定前调用 expand_text_code_syntax
    // 按 ECL 源码语义解析（非法行 ECL_14/30/37，合法行正常编译）。txt 此前
    // 直接交给 bind_program，raw 行只会得到 PARSE_DISGUISED_CODE 硬错；这里
    // 复用同一入口，使同一 raw 文本在 `.e` 与 txt 工程下同码。
    // 展开必须发生在 bind_program 之前：TextCode 被替换为解析结果/空语句后，
    // binder 才不会把它当伪装代码；模块导入已由调用方完成（parse_txt 预载
    // 或 load_exe_program_txt），imported_method_tags 已就位——导入模块方法
    // 体的解析缺口保持原样，不参与消费者源码展开。
    // t2e/e2t 走 tolerant=true，expand 内部直接返回，产物/字节不变。
    bind::BindResult text_code_result;
    bind::TextCodeExpansion text_code_expansion;
    if (!options.tolerant) {
        bind::expand_text_code_syntax(program, bind_options, text_code_result,
                                      text_code_expansion);
    }

    auto bound = bind::bind_program(program, bind_options);
    if (!bound.ok()) return bound;

    // 模块导入完成后，对展开产生的新引用做窄口径绑定（与 `.e` 的
    // check/exe 同序）；名称连接错误同样映射到 ECL_30/34/37。
    if (!options.tolerant) {
        bind::bind_expanded_text_code(program, bind_options, bound.value(),
                                      text_code_expansion);
        // TextCode 展开诊断（ECL_14/30/37）与普通绑定诊断合并，让
        // check/exe 的 errors/exit code 与 `.e` 通路一致。
        for (bind::BindDiagnostic& diagnostic : text_code_result.diagnostics) {
            if (diagnostic.severity == bind::Severity::Error) {
                ++bound.value().stats.errors;
            } else {
                ++bound.value().stats.warnings;
            }
            bound.value().diagnostics.insert(
                bound.value().diagnostics.begin(), std::move(diagnostic));
        }
    }

    // 文本工程 bind 早于 `text::assign_window_tags`：`窗口X.程序集成员`
    // 的成员 TAG 已由 binder 解析，但 Window 引用 TAG 仍为 0，`.e` 通路的
    // 归一化（按 TAG 命中）无法生效。这里在 bind 完成后按窗口名补做同一
    // 改写，codegen 才能把窗口程序集成员当直接变量访问。
    if (!options.tolerant) {
        bind::normalize_txt_window_assembly_members(program);
    }

    // 恢复本工程类的公开位（保留 TAG 触发的导入降级只应作用于模块）。
    for (const auto& [tag, attr] : class_attr) {
        for (ast::Assembly& assembly : program.assemblies) {
            if (assembly.tag == tag) {
                assembly.attr = attr;
                break;
            }
        }
    }

    // 官方 t2e 的接收者形态：接收者在 expr_a，不在 kids（见函数注释）。
    // 所有文本工程（含普通控制台/窗口工程）都必须归一化，不能只在
    // 存在类程序集时执行，否则库成员命令的接收者会写成 `1D 38`。
    strip_receiver_from_call_arguments(program);
    mark_receiver_source(program);
    return bound;
}


namespace {

// 文本工程的 form 致命诊断（未知组件类型、基本属性类型不符等）与 t2e /
// check 同口径：不降级为 warning，在 codegen/link 前直接失败，不产出坏 exe。
common::Status reject_fatal_txt_form(const text::ParseTxtProject& project,
                                     std::ostream& err) {
    std::vector<const text::FormJsonDiagnostic*> fatal;
    for (const text::FormJsonDiagnostic& diagnostic : project.form_diagnostics) {
        if (diagnostic.fatal) fatal.push_back(&diagnostic);
    }
    if (fatal.empty()) return {};
    err << "exe: 窗口 form 错误（" << fatal.size() << " 项）\n";
    for (const text::FormJsonDiagnostic* diagnostic : fatal) {
        err << "  exe: error: " << diagnostic->file;
        if (!diagnostic->path.empty()) {
            err << " " << diagnostic->path;
        }
        err << ": " << diagnostic->message << "\n";
    }
    return common::Status::failure("窗口 form 错误（" +
                                   std::to_string(fatal.size()) + " 项）");
}

// form.json `事件` 方法名无法解析：t2e 拒绝写出、check 报 error。exe 必须
// 同样在绑定失败前拒绝，不能写出 method_tag=0 的坏 0x0A 记录。
common::Status reject_unresolved_txt_form_events(
    const ast::Program& program, const text::ParseTxtProject& project,
    std::ostream& err) {
    std::vector<std::string> class_names;
    std::vector<std::string> files;
    class_names.reserve(project.windows.size());
    files.reserve(project.windows.size());
    for (const text::ParseTxtWindow& window : project.windows) {
        class_names.push_back(window.class_name);
        files.push_back(window.relative_path);
    }
    const std::vector<FormEventMethodIssue> issues =
        unresolved_form_event_methods(program, project.window_set,
                                      class_names, files);
    if (issues.empty()) return {};
    for (const FormEventMethodIssue& issue : issues) {
        err << "exe: error: ";
        if (!issue.file.empty()) err << issue.file;
        if (!issue.path.empty()) {
            if (!issue.file.empty()) err << ":";
            err << issue.path << ": ";
        }
        err << issue.message << "\n";
    }
    return common::Status::failure("窗口事件方法无法解析，已拒绝编译");
}

}  // namespace


common::Result<ast::Program> load_exe_program_txt(
    std::string_view directory, std::ostream& err,
    std::vector<bind::ExternalEpkMethod>* external_epk_methods,
    model::WindowSet* window_set_out,
    std::vector<model::EventRecord>* window_events_out,
    std::vector<std::uint32_t>* reexport_const_tags,
    std::vector<std::uint32_t>* reexport_const_flags,
    std::vector<bind::UnimplementedModuleMethod>* unimplemented_methods,
    std::vector<std::uint8_t>* program_icon,
    // R17-5a：带出程序类型，exe 通路据此决定 PE 子系统。
    int* program_type_out,
    // R17-5b：按 trim 后的 AST 扫描模块 EPK 调用边；debug_build 决定
    // `是否为调试版` 分支裁剪方向（R18-R4）。
    bool release_trim, bool debug_build,
    // C18-7：直接引入模块的启动方法 TAG（0x0C 顺序）。
    std::vector<std::uint32_t>* module_startup_tags,
    // R30-R4 T2：--module-dir 显式搜索目录。
    const std::vector<std::string>& module_dirs,
    // 只有 exe 通路把模块缺失/多候选内容不同升级为错误（rc=3）；
    // link-image/epk 调试通路保持既有容错。
    bool strict_module_resolution,
    // S6a-RT：带出工程元数据（名称/描述/作者），供 RT_VERSION 生成。
    text::ProjectMeta* project_meta_out,
    // `--tolerate-missing-resource`：资源清单/文件缺失回到旧告警行为。
    bool tolerate_missing_resource) {
    // R17-5b：模块导入前按需构建“发布版删除命令”索引（首次调用时真实
    // 程序集库表已就绪）。debug_build / check / t2e 传 false → 空指针。
    std::optional<bind::ReleaseTrimTable> trim_table;
    bind::ModuleImportOptions module_options;
    // R30-R4 T2：exe 对模块缺失/多候选内容不同硬失败（rc=3）。
    module_options.search_dirs = module_dirs;
    module_options.missing_is_error = strict_module_resolution;
    module_options.ambiguous_is_error = strict_module_resolution;
    const auto module_options_for =
        [&](const ast::Program& program) -> const bind::ModuleImportOptions* {
        if (!release_trim) return &module_options;
        if (!trim_table.has_value()) {
            trim_table = build_release_trim_table(program, debug_build);
        }
        if (!trim_table->empty()) module_options.release_trim = &*trim_table;
        return &module_options;
    };
    // R12：配置模块在 parse_txt 的 resolve_pending 之前完整导入，模块
    // 公开方法/类型/常量等作为普通声明参与名字解析；parse 之后不再二次
    // 导入（strict 由 parse_txt 内部跳过，这里保留防御性回退）。
    text::ParseTxtOptions parse_options;
    parse_options.module_search_dirs = module_dirs;
    parse_options.tolerate_missing_resource = tolerate_missing_resource;
    // 用户决策：文本代码不得依赖显式 TAG，必须使用窗口/控件/声明名称。
    parse_options.reject_explicit_tags = true;
    bind::BindOptions options;
    options.project_dir = std::string(directory);
    bind::ModuleImportResult imported;
    bool preloaded = false;
    parse_options.preload_modules =
        [&](ast::Program& program,
            const std::vector<text::ModuleSpec>& specs,
            std::string_view module_project_dir) {
            preloaded = true;
            return import_configured_modules(
                program, specs, module_project_dir, options, &imported, err,
                false, module_options_for(program));
        };
    auto loaded = text::parse_txt(directory, parse_options);
    if (!loaded.ok()) return loaded.status();
    text::ParseTxtProject& project = loaded.value();
    if (program_type_out != nullptr) {
        *program_type_out = project.meta.program_type;
    }
    if (project_meta_out != nullptr) {
        *project_meta_out = project.meta;
    }
    // P0：form 结构/类型致命错误（未知组件类型、基本属性类型不符等）与
    // check/t2e 同口径，在继续编译前拒绝，避免产出带 0 类型控件的 exe。
    if (auto status = reject_fatal_txt_form(project, err); !status.ok()) {
        return status;
    }
    // C19-1：parse 告警输出后移到 bind 之后，按 bind 结果回收已解析项。
    // filter_resolved=false 用于 bind 失败/提前返回：原样输出，不丢诊断。
    auto emit_parse_warnings = [&](bool filter_resolved) {
        for (const text::ParseTxtWarning& warning : project.warnings) {
            // B104 T11：raw 行已由 bind_txt_program 按 `.e` 同一口径展开
            // （非法行 ECL_14/30/37；合法行正常编译）。parse 期的“无法
            // 解析的行已按原文保留”警告不再适用，避免同一行同时出现
            // txt/`.e` 两套口径。t2e/e2t 不走本函数，仍保留该 warning。
            if (warning.message.rfind("PARSE_DISGUISED_CODE", 0) == 0) {
                continue;
            }
            if (filter_resolved &&
                parse_warning_resolved_by_bind(project.program, warning)) {
                continue;
            }
            err << "exe: warning: ";
            if (!warning.file.empty()) {
                err << warning.file << ":" << warning.line << ": ";
            }
            err << warning.message << "\n";
        }
    };
    // 文本工程自带 `图标.ico`（缺失时 parse_txt 已回退 `资源/default.ico`）：
    // 交给 exe 资源写入，避免所有 txt 产物都退回默认图标。
    if (program_icon != nullptr && !project.icon.empty()) {
        *program_icon = project.icon;
    }

    // 用户源码类型声明校验必须在模块导入前（模块已预编译类型不重校验）。
    {
        bind::BindResult type_check;
        bind::check_type_member_arrays(project.program, type_check);
        if (!type_check.ok()) {
            emit_parse_warnings(false);
            return common::Status::failure(
                type_check.diagnostics.empty()
                    ? std::string("错误(10019): 自定义数据类型中数组"
                                  "成员的成员数目不能为 0 。")
                    : type_check.diagnostics.front().message);
        }
    }

    // 与 t2e 同一套窗口/控件预绑定（W25/P1）：exe <txt dir> 与 check <dir>
    // 必须使用相同的绑定结果，产物行为才与 .e 通路一致。
    prebind_txt_window_controls(project, directory, "exe", err);
    // 用户决策（2026-11-21）：窗口/控件/属性同名一律编译报错。form 窗口
    // 分组进入 BindOptions，由 Symbols::build 统一判重（check/exe 同码）。
    fill_window_text_code_bindings(project.window_set, options);
    for (std::size_t i = 0;
         i < options.window_component_groups.size() &&
         i < project.windows.size();
         ++i) {
        options.window_component_groups[i].source_file =
            common::path_join(directory, project.windows[i].relative_path);
    }

    if (!preloaded && !project.strict) {
        if (auto status = import_configured_modules(
                project.program, project.meta.modules, directory, options,
                &imported, err, false,
                module_options_for(project.program));
            !status.ok()) {
            emit_parse_warnings(false);
            return status;
        }
    }
    // 模块导入的自定义数据类型（TypeDecl）成员数组维长 0：ECL_10019 致命；
    // 类/普通/窗口程序集动态数组维长 0 合法。
    {
        bind::BindResult imported_type_check;
        bind::check_type_member_arrays(project.program, imported_type_check);
        append_module_type_member_array_errors(imported, imported_type_check);
        if (!imported_type_check.ok()) {
            emit_parse_warnings(false);
            return common::Status::failure(
                imported_type_check.diagnostics.empty()
                    ? std::string("错误(10019): 自定义数据类型成员数组必须"
                                  "指定 ≥1 的维长。")
                    : imported_type_check.diagnostics.front().message);
        }
    }
    // B101：空数据类型 10013 覆盖模块导入的公开类型（ECL 名称连接致命）。
    {
        bind::BindResult empty_check;
        bind::check_empty_data_types(project.program, empty_check);
        if (!empty_check.ok()) {
            emit_parse_warnings(false);
            return common::Status::failure(
                empty_check.diagnostics.empty()
                    ? std::string("错误(10013): 自定义数据类型无成员变量。")
                    : empty_check.diagnostics.front().message);
        }
    }
    if (external_epk_methods != nullptr) {
        *external_epk_methods = std::move(imported.external_epk_methods);
    }
    if (unimplemented_methods != nullptr) {
        *unimplemented_methods = imported.unimplemented_method_tags;
    }
    if (module_startup_tags != nullptr) {
        *module_startup_tags = imported.module_startup_tags;
    }
    if (reexport_const_tags != nullptr) {
        *reexport_const_tags = imported.reexport_const_tags;
    }
    if (reexport_const_flags != nullptr) {
        *reexport_const_flags = imported.reexport_const_flags;
    }
    // B100 R6 Q1 / B100-R7 Q2：被可达 `载入 (窗口X)` 引用的窗口事件方法
    // 是检查根。T13b 已接入 check <dir> / check <.e> / exe <.e>；txt 直编
    // 通路（本函数）此前漏接，导致 `exe <txt dir>` 不检查事件方法体。
    // 事件表延迟构建（bind 分配方法 TAG 后才按方法名解析），类名向量
    // 必须在本函数内存活到 bind 结束（lookup 持有其指针）。
    std::vector<std::string> txt_window_class_names;
    txt_window_class_names.reserve(project.windows.size());
    for (const text::ParseTxtWindow& window : project.windows) {
        txt_window_class_names.push_back(window.class_name);
    }
    options.window_event_methods = make_txt_window_event_method_lookup(
        project.program, project.window_set, txt_window_class_names,
        directory);
    // B123：事件方法的空白 `返回 ()` ECL 接受（返回类型来自事件签名）。
    options.event_method_tags = make_event_method_predicate(
        options.window_event_methods, project.window_set);
    // B101f：DLL 工程（程序类型 2）的公开导出方法作为检查根。
    options.dll_project = project.meta.program_type == 2;
    // B101 D5：易模块工程（程序类型 1000）的公开方法也是编译根（窄口径）。
    options.module_project = project.meta.program_type == 1000;
    auto bound = bind_txt_program(project, options);
    if (!bound.ok()) {
        emit_parse_warnings(false);
        return bound.status();
    }
    // B101：导入模块方法体的 10006/10008（binder 对导入方法早退）与模块
    // `.ec` 自身（含非公开类）的名称连接错误：ECL 导入期致命，exe 拒绝。
    bind::check_imported_name_link(project.program, options, bound.value());
    append_module_name_link_diagnostics(imported, bound.value());
    if (!bound.value().ok()) {
        emit_parse_warnings(false);
        print_bind_diagnostics(bound.value(), err);
        return common::Status::failure(
            "绑定失败: errors=" +
            std::to_string(bound.value().stats.errors));
    }
    emit_parse_warnings(true);
    // P0：form.json `事件` 方法名无法解析与 t2e/check 同口径拒绝（绑定后
    // 方法 TAG 已分配），不写出 method_tag=0 的坏事件记录。
    if (auto status = reject_unresolved_txt_form_events(
            project.program, project, err);
        !status.ok()) {
        return status;
    }

    // 窗口工程：与 t2e 同一口径规范 0x52/0x06/0x16/0x26 TAG（同步绑定后
    // 的 Window 引用），再按方法名恢复 0x0A 事件；模块窗口/事件在其后
    // 并入（模块 TAG 已由 import_modules 分配并重映射）。
    std::vector<model::EventRecord> window_events;
    if (!project.windows.empty()) {
        auto tagged = text::assign_window_tags(
            project.program, txt_window_class_names, project.window_set);
        if (!tagged.ok()) return tagged.status();
        for (const std::string& message : tagged.value().warnings) {
            err << "exe: warning: " << message << "\n";
        }
        std::vector<writer::FromTxtEvent> txt_events;
        append_form_window_events(project.program, project.window_set,
                                  txt_events);
        collect_txt_window_events(project.program, project.window_set,
                                  directory, txt_events);
        (void)relocate_form_method_tags(project.program, project.window_set,
                                        err);
        for (const writer::FromTxtEvent& event : txt_events) {
            model::EventRecord record;
            record.window_tag = event.window_tag;
            record.target_tag = event.target_tag;
            record.event_id = event.event_id;
            record.method_tag = event.method_tag;
            window_events.push_back(record);
        }
    }
    // 此刻 project.window_set 只含工程自有窗口（模块窗口尚未在下面追加）：
    // 记录来源。启动窗口判定必须按来源，不能按 TAG 段猜测——模块方法/
    // 窗口 TAG 从 0xE00000 起分配后，工程窗口的低 24 位也可能落在该段。
    project.window_set.project_window_count =
        project.window_set.windows.size();
    if (!imported.windows.empty()) {
        model::WindowSet& windows = project.window_set;
        windows.windows.reserve(windows.windows.size() +
                                imported.windows.size());
        for (bind::ModuleWindowRecord& record : imported.windows) {
            windows.windows.push_back(std::move(record.model));
        }
        windows.window_object_tags.clear();
        windows.window_object_tags.reserve(windows.windows.size());
        for (const model::WindowModel& window : windows.windows) {
            windows.window_object_tags.push_back(window.object_tag);
        }
        windows.window_address_slots.resize(windows.windows.size() + 1, 0);
        for (const bind::ModuleEventRecord& event : imported.events) {
            if (!event.remapped) continue;
            model::EventRecord record;
            record.window_tag = event.window_tag;
            record.target_tag = event.target_tag;
            record.event_id = event.event_id;
            record.method_tag = event.method_tag;
            window_events.push_back(record);
        }
    }
    if (window_set_out != nullptr) {
        *window_set_out = std::move(project.window_set);
    }
    if (window_events_out != nullptr) {
        *window_events_out = std::move(window_events);
    }
    ast::Program program = std::move(project.program);
    return program;
}


// W23b：把 AST 中的库常量字面量（LitKind::LibConst）解析成实际值，
// 使窗口事件方法（如“可否被关闭”里的信息框按钮/返回值常量）可编译。
// 仅 exe 通路使用；返回未解析数。
std::size_t resolve_lib_constants(ast::Program& program, std::ostream& err) {
    // 按库短名缓存：模块私有库的 ref.lib 都是 0xFFFF 哨兵，不能用下标
    // 做缓存键（dp1/commobj 等会串库）。
    std::unordered_map<std::string,
                       std::shared_ptr<const libmeta::LibraryInfo>>
        cache;
    std::size_t unresolved = 0;
    for (ast::Expr& expr : program.arena.exprs) {
        if (expr.kind != ast::ExprKind::Literal ||
            static_cast<ast::LitKind>(expr.lit_kind) !=
                ast::LitKind::LibConst) {
            continue;
        }
        const ast::Ref* ref = ast::ref_at(program, expr.ref);
        if (ref == nullptr) {
            ++unresolved;
            continue;
        }
        const std::string_view short_name =
            ast::library_name_for_ref(program, *ref);
        if (short_name.empty()) {
            ++unresolved;
            continue;
        }
        auto& info = cache[std::string(short_name)];
        if (!info) {
            auto loaded = libmeta::load_library(short_name);
            if (!loaded.ok()) {
                ++unresolved;
                continue;
            }
            info = loaded.take();
        }
        const std::uint32_t index = expr.u32b;
        if (index >= info->constants.size()) {
            ++unresolved;
            continue;
        }
        const libmeta::ConstInfo& constant = info->constants[index];
        // libmeta::NativeConstInfo.type：0=NULL、1=NUM、2=BOOL、3=TEXT
        // （tools/libmeta/dump_krnln.py 的 CT；int64-variant-libconst-plan
        // §3.1/§3.5）。ECL OBJ 证据：TEXT→econst GBK 串；NUM 整数值且
        // int32 范围内→4B Int 立即数（#白色=0xFFFFFF）；否则→Double 位
        // （#pi=0x400921fb54411744）；BOOL→0/1 逻辑型。
        if (constant.type == 3) {  // TEXT
            expr.lit_kind =
                static_cast<std::uint8_t>(ast::LitKind::Text);
            expr.text = program.arena.strings.intern(constant.text);
            continue;
        }
        if (constant.type == 2) {  // BOOL
            expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Bool);
            expr.value = constant.value != 0.0 ? 1u : 0u;
            continue;
        }
        if (constant.type != 1) {  // NULL 或未知类型：不猜测
            ++unresolved;
            continue;
        }
        const double number = constant.value;
        if (std::floor(number) == number && number >= -2147483648.0 &&
            number <= 2147483647.0) {
            expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
            expr.value = static_cast<std::uint64_t>(
                static_cast<std::int64_t>(number));
        } else {
            expr.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Double);
            std::memcpy(&expr.value, &number, sizeof(number));
        }
    }
    if (unresolved != 0) {
        err << "exe: warning: 库常量未解析 " << unresolved << " 个\n";
    }
    return unresolved;
}


// 收集“可达方法体内实际引用”的方法/模块 TAG 与名字。EPK 派发表只登记
// 这些引用命中的外部方法（ECL 普通产物只发出被调方法的 import 键）。
// plan 为空（--no-prune）时扫描全部方法；否则只扫 LinkPlan keep 的方法。
class ReachableEpkRefCollector : public ast::RecursiveVisitor {
public:
    using ast::RecursiveVisitor::RecursiveVisitor;

    void set_output(std::unordered_set<std::uint32_t>* tags,
                    std::unordered_set<std::string>* names) {
        tags_ = tags;
        names_ = names;
    }
    // R17-5b：发布版删除命令的整棵子树不参与可达性（与 codegen trim 同口径）。
    void set_release_trim(const ReleaseTrimIndex* trim) { trim_ = trim; }

protected:
    void enter_stmt(ast::StmtId id, const ast::Stmt& stmt) override {
        (void)id;
        if (trimmed(stmt.ref)) {
            skip_children();
            return;
        }
        note(stmt.ref);
        // R18-R4：`如果/如果真 (是否为调试版 ())` 死分支不参与 EPK 可达性。
        trim_debug_version_branch(stmt);
    }
    void enter_expr(ast::ExprId id, const ast::Expr& expr) override {
        (void)id;
        if (trimmed(expr.ref)) {
            skip_children();
            return;
        }
        note(expr.ref);
    }

private:
    // R18-R4/C19-6：条件是可证明常量（直接 `是否为调试版()` 或
    // 且/或/取反/选择 复合常量表达式）时，只遍历活跃分支
    // （发布版 else、调试版 then）；无法证明时返回 false，走默认全遍历。
    bool trim_debug_version_branch(const ast::Stmt& stmt) {
        if (trim_ == nullptr) return false;
        if (stmt.kind != ast::StmtKind::If &&
            stmt.kind != ast::StmtKind::IfTrue) {
            return false;
        }
        const int value = ast::constant_bool_condition(
            program(), stmt.kids, [this](ast::RefId id) {
                const ast::Ref* ref = ast::ref_at(program(), id);
                return ref != nullptr ? trim_->debug_version_status(*ref)
                                      : -1;
            });
        if (value < 0) return false;
        // 条件引用本身仍需保留（其子表达式/引用照常访问）。
        const auto& exprs = program().arena.expr_children;
        for (std::uint32_t i = 0; i < stmt.kids.count; ++i) {
            const std::size_t index = stmt.kids.begin + i;
            if (index < exprs.size()) visit_expr(exprs[index]);
        }
        const ast::Range& branch = value != 0 ? stmt.kids2 : stmt.kids3;
        const auto& stmts = program().arena.stmt_children;
        for (std::uint32_t i = 0; i < branch.count; ++i) {
            const std::size_t index = branch.begin + i;
            if (index < stmts.size()) visit_stmt(stmts[index]);
        }
        skip_children();
        return true;
    }

    bool trimmed(ast::RefId id) const {
        if (trim_ == nullptr || id == 0) return false;
        const ast::Ref* ref = ast::ref_at(program(), id);
        return ref != nullptr && trim_->disabled(*ref);
    }

    void note(ast::RefId id) {
        if (id == 0 || tags_ == nullptr) return;
        const ast::Ref* ref = ast::ref_at(program(), id);
        if (ref == nullptr || ref->tag == 0) return;
        if (ref->kind != ast::RefKind::Method &&
            ref->kind != ast::RefKind::SubPtr &&
            ref->kind != ast::RefKind::Module) {
            return;
        }
        // RefKind::Module（lib=0xFFFE）在 txt 通路可能不置 bound；TAG 有效
        // 即可作为“实际被引用”的证据。
        if (ref->bound == 0 && ref->kind != ast::RefKind::Module) return;
        tags_->insert(ref->tag);
        if (names_ == nullptr) return;
        const std::string_view name = ast::string_at(program(), ref->name);
        if (!name.empty()) names_->emplace(name);
    }

    std::unordered_set<std::uint32_t>* tags_ = nullptr;
    std::unordered_set<std::string>* names_ = nullptr;
    const ReleaseTrimIndex* trim_ = nullptr;
};


void collect_reachable_epk_refs(const ast::Program& program,
                                const codegen::LinkPlan* plan,
                                std::unordered_set<std::uint32_t>& tags,
                                std::unordered_set<std::string>& names,
                                const ReleaseTrimIndex* release_trim = nullptr) {
    ReachableEpkRefCollector collector(program);
    collector.set_output(&tags, &names);
    collector.set_release_trim(release_trim);
    for (std::size_t i = 0; i < program.methods.size(); ++i) {
        if (plan != nullptr && !plan->method_kept(i)) continue;
        collector.reset();
        collector.visit_stmt(program.methods[i].body);
    }
}


bool epk_external_referenced(
    const bind::ExternalEpkMethod& external,
    const std::unordered_set<std::uint32_t>& tags,
    const std::unordered_set<std::string>& names) {
    if (external.consumer_tag != 0 &&
        tags.find(external.consumer_tag) != tags.end()) {
        return true;
    }
    if (external.module_tag != 0 &&
        tags.find(external.module_tag) != tags.end()) {
        return true;
    }
    return !external.method_name.empty() &&
           names.find(external.method_name) != names.end();
}


// W25：解析 `-ver A.B.C.D`（与 ECL 相同，1~4 段，缺省段补 0）。
bool parse_window_version(std::string_view text,
                          window::WindowVersion& version) {
    std::uint32_t parts[4] = {0, 0, 0, 0};
    std::size_t count = 0;
    std::size_t pos = 0;
    while (pos <= text.size()) {
        const std::size_t dot = text.find('.', pos);
        const std::string_view part =
            text.substr(pos, dot == std::string_view::npos
                                 ? std::string_view::npos
                                 : dot - pos);
        if (part.empty() || count >= 4) return false;
        std::uint32_t value = 0;
        for (const char ch : part) {
            if (ch < '0' || ch > '9') return false;
            value = value * 10 + static_cast<std::uint32_t>(ch - '0');
            if (value > 0xFFFF) return false;
        }
        parts[count++] = value;
        if (dot == std::string_view::npos) break;
        pos = dot + 1;
    }
    if (count == 0) return false;
    version.major = static_cast<std::uint16_t>(parts[0]);
    version.minor = static_cast<std::uint16_t>(parts[1]);
    version.build = static_cast<std::uint16_t>(parts[2]);
    version.revision = static_cast<std::uint16_t>(parts[3]);
    return true;
}


namespace {

// 批 81（C81-1a）：独立编译（ECL `-d` 可观察语义）辅助。
// 研究/实测见 docs/reference/b81-independent-modes.md §2.4/§2.9。

constexpr std::uint32_t kDefaultSystemVersion = 0x00060005u;  // 5.6

bool outlibdir_invalid_char(char ch) noexcept {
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
            return true;
        default:
            return false;
    }
}

bool outlibdir_space(char ch) noexcept {
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' ||
           ch == '\v' || ch == '\f';
}

// ECL 1.2.5.7 `-outlibdir` 校验文案（tmp/r81/log/libdir_*.out.txt 实测）。
// 含空白不在 ECL 可表达范围内（CLI 会掉进交互对话框），ecxx 明确报错。
bool validate_outlibdir(std::string_view name, std::string& message) {
    const auto fail = [&message](std::string text) {
        message = std::move(text);
        return false;
    };
    if (name.empty()) {
        return fail("-outlibdir 的输出目录名称不能为空!");
    }
    for (const char ch : name) {
        if (outlibdir_invalid_char(ch)) {
            return fail(
                "-outlibdir 是输出目录名称而不是路径,不能包含 \\ / : * ? "
                "\" < > | 等字符!");
        }
    }
    auto wide = common::utf8_to_wide(name);
    if (!wide.ok()) {
        return fail("-outlibdir 的输出目录名称不是合法的 UTF-8 文本");
    }
    if (wide.value().size() > 259) {
        return fail("-outlibdir 的输出目录名称过长,最多 259 个字符!");
    }
    if (name == "." || name == "..") {
        return fail("-outlibdir 的输出目录名称无效: " + std::string(name) +
                    " !");
    }
    const char last = name.back();
    if (last == ' ' || last == '.') {
        return fail("-outlibdir 的输出目录名称不能以空格或点结尾!");
    }
    for (const char ch : name) {
        if (outlibdir_space(ch)) {
            return fail(
                "-outlibdir 的输出目录名称不能包含空白字符"
                "（ECL CLI 无法表达此类名称）!");
        }
    }
    return true;
}

std::uint32_t read_le32(const unsigned char* data) noexcept {
    return static_cast<std::uint32_t>(data[0]) |
           (static_cast<std::uint32_t>(data[1]) << 8) |
           (static_cast<std::uint32_t>(data[2]) << 16) |
           (static_cast<std::uint32_t>(data[3]) << 24);
}

// `.e`：文件偏移 0x6C = 8B 容器头 + 100B 段头 = 0x200 系统信息段数据；
// +0 u16 主版本、+2 u16 次版本，小端 u32 = 主 | 次<<16（本机 5.6 →
// 0x00060005 → E_N60005）。
// 批 98（T18-B）：不得把任意容器字节当版本读。首段必须通过容器签名、
// 段 magic、头校验和、类型（0x02 系统信息）与段长边界检查；任一不符
// 返回明确诊断（调用方 rc=3）。文件打不开/短于首段时保留旧的默认 5.6，
// 由后续装载阶段给出权威错误，避免改变既有缺文件诊断。
common::Result<std::uint32_t> read_e_system_version(std::string_view path) {
    auto wide = common::utf8_to_wide(path);
    if (!wide.ok()) return kDefaultSystemVersion;
    HANDLE file = CreateFileW(
        wide.value().c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return kDefaultSystemVersion;
    LARGE_INTEGER file_size{};
    const BOOL sized = GetFileSizeEx(file, &file_size);
    unsigned char header[0x70] = {};
    DWORD read = 0;
    const BOOL ok = ReadFile(file, header, sizeof(header), &read, nullptr);
    CloseHandle(file);
    if (!ok || read < sizeof(header) || !sized || file_size.QuadPart < 0) {
        return kDefaultSystemVersion;
    }
    const std::uint64_t size =
        static_cast<std::uint64_t>(file_size.QuadPart);
    const auto failure = [](std::string message, std::uint64_t offset) {
        return common::Status::failure(std::move(message), offset);
    };
    if (std::memcmp(header, container::kFileSignature,
                    container::kFileSignatureSize) != 0) {
        return failure("独立编译读取系统版本失败：文件签名不是 CNWTEPRG",
                       0);
    }
    // 首段头从文件偏移 8 开始；0x6C 是它的数据起始偏移。
    const std::uint32_t magic = read_le32(header + 8);
    if (magic != container::kSegmentMagic) {
        return failure(
            "独立编译读取系统版本失败：首段 magic 不是 0x15117319（实际 0x" +
                common::format_hex_u32(magic, 8) + "）",
            8);
    }
    const std::uint32_t stored_check = read_le32(header + 0x0C);
    const std::uint32_t computed_check = container::segment_checksum(
        std::span<const std::uint8_t>(header + 0x10, 92));
    if (stored_check != computed_check) {
        return failure(
            "独立编译读取系统版本失败：首段头校验和不符（存储 0x" +
                common::format_hex_u32(stored_check, 8) + "，计算 0x" +
                common::format_hex_u32(computed_check, 8) + "）",
            0x0C);
    }
    const std::uint32_t type_tag = read_le32(header + 0x10);
    if (static_cast<std::uint8_t>(type_tag >> 24) != 0x02) {
        return failure(
            "独立编译读取系统版本失败：首段不是系统信息段（类型 TAG 0x" +
                common::format_hex_u32(type_tag, 8) + "）",
            0x10);
    }
    const std::uint32_t data_length = read_le32(header + 0x40);
    if (data_length < 4 ||
        static_cast<std::uint64_t>(data_length) > size - 0x6C) {
        return failure(
            "独立编译读取系统版本失败：系统信息段长度 " +
                std::to_string(data_length) + " 越界（文件 " +
                std::to_string(size) + " 字节）",
            0x40);
    }
    const std::uint32_t value = read_le32(header + 0x6C);
    return value == 0 ? kDefaultSystemVersion : value;
}

// 文本工程：配置.config.json 的 `系统版本` {主版本,次版本}；缺省 5.6。
std::uint32_t read_txt_system_version(std::string_view project_dir) {
    const std::string path =
        common::path_join(project_dir, "配置.config.json");
    auto bytes = common::read_all(path);
    if (!bytes.ok()) return kDefaultSystemVersion;
    std::string_view text(
        reinterpret_cast<const char*>(bytes.value().data()),
        bytes.value().size());
    if (text.size() >= 3 && static_cast<std::uint8_t>(text[0]) == 0xEF &&
        static_cast<std::uint8_t>(text[1]) == 0xBB &&
        static_cast<std::uint8_t>(text[2]) == 0xBF) {
        text.remove_prefix(3);
    }
    auto parsed = common::json::parse(text);
    if (!parsed.ok() || !parsed.value().is_object()) {
        return kDefaultSystemVersion;
    }
    std::int64_t major = 5;
    std::int64_t minor = 6;
    if (const auto* value = parsed.value().find("系统版本");
        value != nullptr && value->is_object()) {
        if (const auto* item = value->find("主版本");
            item != nullptr && item->is_number()) {
            major = item->as_int64();
        }
        if (const auto* item = value->find("次版本");
            item != nullptr && item->is_number()) {
            minor = item->as_int64();
        }
    }
    if (major < 0 || major > 0xFFFF || minor < 0 || minor > 0xFFFF) {
        return kDefaultSystemVersion;
    }
    return static_cast<std::uint32_t>(major) |
           (static_cast<std::uint32_t>(minor) << 16);
}

std::string format_default_outlibdir(std::uint32_t version) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "E_N%X",
                  static_cast<unsigned>(version));
    return std::string(buffer);
}

// 声明类型码 → 支持库短名。类型码高 16 位 = 库下标+1（krnln=1），
// 0x4000..0x7FFF = 模块库下标；0x8000+ 是内建类型、0 表示无库。数组位
// 0x20000000 需剥离。
std::string_view library_short_name_for_type_code(
    const ast::Program& program, std::uint32_t type_code) {
    const std::uint32_t clean = type_code & ~0x20000000u;
    const std::uint32_t high = (clean >> 16) & 0xFFFFu;
    if (high == 0 || high >= 0x8000u) return {};
    if (high >= 0x4000u) {
        const std::size_t at = high - 0x4000u;
        if (at >= program.module_libraries.size()) return {};
        return ast::string_at(program, program.module_libraries[at]);
    }
    const std::size_t lib = high - 1u;
    if (lib >= program.libraries.size()) return {};
    return ast::string_at(program, program.libraries[lib]);
}

// 扫描全程序（prune 之前）的 RefKind::Lib 引用，返回被引用的支持库短名。
// ECL `-d` 判据是“程序里存在命令引用”，包括从未被调用的子程序（epsilon
// 实测），不是启动可达性。RefKind::Core 是 krnln（恒打包），无需收集。
//
// B135：声明中使用的库类型同样是“引用”——例如局部变量 `b, 位图` 只为
// BmpOperate 贡献类型引用而无命令引用，但其构造/析构/复制走运行期库，
// LinkImage 库表必须包含它（独立 exe 无链接器，静态符号不可用）。
// program.vars 平铺了全局/程序集成员/参数/局部/类型成员，一并扫描；再补
// 方法返回类型。内建类型与 krnln 不计入。
std::unordered_set<std::string> referenced_library_short_names(
    const ast::Program& program) {
    std::unordered_set<std::string> names;
    names.reserve(program.libraries.size() +
                  program.module_libraries.size());
    for (const ast::Ref& ref : program.arena.refs) {
        if (ref.kind != ast::RefKind::Lib) continue;
        if (ref.module_lib != ast::kNoModuleLibrary) {
            if (ref.module_lib < program.module_libraries.size()) {
                std::string name(
                    ast::string_at(program,
                                   program.module_libraries[ref.module_lib]));
                if (!name.empty()) names.insert(std::move(name));
            }
            continue;
        }
        if (ref.lib < program.libraries.size()) {
            std::string name(
                ast::string_at(program, program.libraries[ref.lib]));
            if (!name.empty()) names.insert(std::move(name));
        }
    }
    auto add_decl_type = [&](std::uint32_t type_code) {
        const std::string_view name =
            library_short_name_for_type_code(program, type_code);
        if (name.empty() || name == "krnln") return;
        names.insert(std::string(name));
    };
    for (const ast::VarDecl& var : program.vars) add_decl_type(var.type);
    for (const ast::Method& method : program.methods) {
        add_decl_type(method.ret_type);
    }
    return names;
}

struct RuntimeLibraryFile {
    std::string path;
    std::string file_name;
    std::string sha256;
    std::string sha8;
};

bool fill_runtime_file(const std::string& path, RuntimeLibraryFile& out) {
    auto sha = codegen::sha256_file_hex(path);
    if (!sha.ok()) return false;
    out.path = path;
    out.file_name = common::file_name(path);
    out.sha256 = sha.value();
    out.sha8 = out.sha256.substr(0, 8);
    return true;
}

// 构建期在统一搜索目录中按目录顺序查找 `<短名>.fnr`（ECL 同短名 .fnr
// 优先），否则 `<短名>.fne`。目录源由调用方用
// `common::support_library_dirs(project_dir, target.support_lib_search_dirs)`
// 构建：--e-home/ECXX_E_HOME/注册表/ecxx.exe 目录派生 lib 优先，旧硬编码
// D:\e\lib、C:\e\lib 与 profile 显式目录仅作兜底。与编译期元数据使用
// 同一集合，避免“元数据可读但独立打包找不到运行期文件”。
bool locate_named_runtime_file(std::string_view short_name,
                               const std::vector<std::string>& dirs,
                               RuntimeLibraryFile& out,
                               std::string& searched_dirs) {
    for (const std::string& dir : dirs) {
        if (dir.empty()) continue;
        if (!searched_dirs.empty()) searched_dirs += "、";
        searched_dirs += dir;
        for (const char* extension : {".fnr", ".fne"}) {
            const std::string candidate = common::path_join(
                dir, std::string(short_name) + extension);
            if (!common::path_exists(candidate)) continue;
            if (fill_runtime_file(candidate, out)) return true;
        }
    }
    return false;
}

// 精确文件名查找（用于独立 debug 额外打包 `krnln.fne`）：先查调用方给
// 的同目录提示，再按统一搜索目录顺序查。与 `locate_named_runtime_file`
// 不同，不会把 `.fnr` 当替代。
bool locate_exact_runtime_file(std::string_view dir_hint,
                               std::string_view file_name,
                               const std::vector<std::string>& dirs,
                               RuntimeLibraryFile& out,
                               std::string& searched_dirs) {
    std::vector<std::string> order;
    if (!dir_hint.empty()) order.emplace_back(dir_hint);
    for (const std::string& dir : dirs) {
        if (dir.empty()) continue;
        if (std::find(order.begin(), order.end(), dir) == order.end()) {
            order.push_back(dir);
        }
    }
    for (const std::string& dir : order) {
        if (!searched_dirs.empty()) searched_dirs += "、";
        searched_dirs += dir;
        const std::string candidate =
            common::path_join(dir, std::string(file_name));
        if (!common::path_exists(candidate)) continue;
        if (fill_runtime_file(candidate, out)) return true;
    }
    return false;
}

// 动态库资产：同目录存在同短名 `.fnr` 时按 ECL 规则优先（运行期文件），
// 否则沿用分类阶段选定的 `.fne`（其 SHA 已算好）。只认同目录，避免与
// 元数据版本不一致的 `.fnr`。
RuntimeLibraryFile runtime_file_for_dynamic(
    const codegen::StaticLibraryInfo& library) {
    RuntimeLibraryFile out;
    if (library.dynamic_path.empty()) return out;
    const std::string dir = common::parent_path(library.dynamic_path);
    const std::string fnr =
        common::path_join(dir, library.short_name + ".fnr");
    if (common::path_exists(fnr) && fill_runtime_file(fnr, out)) {
        return out;
    }
    out.path = library.dynamic_path;
    out.file_name = library.dynamic_file_name;
    out.sha256 = library.dynamic_sha256;
    out.sha8 = library.dynamic_sha8;
    return out;
}

codegen::DynamicLibrarySpec make_independent_asset(
    const codegen::StaticLibraryInfo& library,
    const RuntimeLibraryFile& file, bool extract_only) {
    codegen::DynamicLibrarySpec spec;
    spec.short_name = library.short_name;
    spec.guid = library.guid;
    spec.file_name = file.file_name;
    spec.path = file.path;
    spec.sha256 = file.sha256;
    spec.sha8 = file.sha8;
    spec.resource_name = std::string(codegen::kDynamicResourcePrefix) +
                         library.short_name + "_" + file.sha8;
    spec.format_version = library.format_version;
    spec.major = library.major;
    spec.minor = library.minor;
    spec.build = library.build;
    spec.command_count = library.dynamic_command_count;
    spec.allow_embedded = true;
    spec.extract_only = extract_only;
    return spec;
}

// `exe --debug-build` 成功产出后写 `<out.exe>.ecxxmap.json`（失败只告警，
// 不影响 exe 交付）。文本工程额外带源码行 text；`.e` 输入只含方法/语句
// 范围。
void write_debug_map_sidecar(CommandContext& context,
                             const ast::Program& program,
                             const codegen::ProgramObject& object,
                             const std::string& exe_path, bool debug_build,
                             bool input_is_e, const std::string& input) {
    if (!debug_build) return;
    const std::string map_path = exe_path + ".ecxxmap.json";
    const std::string project_dir = input_is_e ? std::string() : input;
    if (auto status =
            write_debug_map(program, object, map_path, project_dir);
        !status.ok()) {
        context.err << "exe: warning: 写入调试映射失败: "
                    << status.to_string() << "\n";
        return;
    }
    context.out << "exe: debugmap=" << map_path << "\n";
}

}  // namespace


int exe_command_impl(CommandContext& context) {
    // W22a1：三种编译模式（对应 ECL default/-d/-s 的动态维度）：
    //   默认（= --dynamic）= 运行期从外部目录加载 .fne，不嵌入；
    //   --static         = 纯静态，缺 <短名>_static.lib 直接失败；
    //   --independent    = 外部找不到时从 exe 内嵌 RT_RCDATA 原子解包。
    enum class DynamicMode { kExternal, kStatic, kIndependent };
    DynamicMode dynamic_mode = DynamicMode::kExternal;
    // 窗口统一使用核心库（krnln）后端：eform/typeinfos/MLoadBeginWin。
    bool no_prune = false;
    // G2：声明式模块（0x0D 外部易包）方法运行期派发。普通/独立编译在
    // 工程存在可达外部易包引用时默认启用（与 ECL 普通编译一致：生成
    // `EPK名.方法@GUID` import 键，运行期加载 EPK）；--no-epk-dispatch
    // 关闭（诊断用）。静态编译不启用，继续保持 ECL 10148 硬错误。
    bool epk_dispatch = false;
    bool epk_dispatch_disabled = false;
    // C39-3：显式 `--epk-dispatch` 且工程声明了模块、但没有可达外部方法
    // 调用时，仍链接 EPK 运行期桩并挂接 658/659，复刻 ECL 的载入名/启动
    // 桩语义（匿名/同名/版本探针）；不启用方法派发（空表）。
    bool epk_dispatch_explicit = false;
    bool epk_runtime_enabled = false;
    // W13c 扩展：默认只对 LinkPlan 可达方法严格；--strict-all 对全程序报错。
    bool strict_all = false;
    // 资源清单/文件缺失默认硬错误；显式开关回到旧告警行为。
    bool tolerate_missing_resource = false;
    // 文本工程 `--lossy-gbk`：GBK 不可表示字符替换为 '?' 并告警；默认
    // 严格（check/exe/t2e 同口径）。`.e` 输入已是 GBK，不受影响。
    bool lossy_gbk = false;
    // C10-3 / 批 101c：默认复刻 ECL 1.2.5.7 的具体类型通用型返回；
    // `--strict-all-return` 恢复正确 ABI。
    bool strict_all_return = false;
    // W37-P0：调试版语义开关。显式 --debug-build 优先于环境变量。
    bool debug_build = false;
    bool debug_build_explicit = false;
    // W31b：可选外部目标 profile（JSON）；缺省用内置 Windows x86。
    // 也接受环境变量 ECXX_TARGET_PROFILE。
    constexpr std::string_view kTargetProfileOption = "--target-profile";
    constexpr std::string_view kTargetProfileAssign = "--target-profile=";
    std::string target_profile_path;
    bool want_target_profile = false;
    // 批 81（C81-1a）：`--outlibdir <名>` 仅 --independent 生效。
    constexpr std::string_view kOutLibDirOption = "--outlibdir";
    constexpr std::string_view kOutLibDirAssign = "--outlibdir=";
    std::string outlibdir_option;
    bool outlibdir_seen = false;
    bool want_outlibdir = false;
    // 显式常量恢复（默认关闭）：参考 `.e` 可重复给出，或用 `;` 分隔。
    constexpr std::string_view kRecoverConstantsOption = "--recover-constants";
    constexpr std::string_view kRecoverConstantsAssign =
        "--recover-constants=";
    std::vector<std::string> recover_constant_paths;
    bool want_recover_constants = false;
    bool recover_option_seen = false;
    // W25：RT_VERSION 文件版本。ECL `make` 默认 1.0.0.0；`-ver` 可覆盖。
    window::WindowVersion window_version;
    bool want_window_version = false;
    // `--recover-constants=` 值支持 `;` 分隔的多个参考 `.e`。
    const auto add_recover_paths = [&recover_constant_paths](
                                       std::string_view value) {
        std::size_t begin = 0;
        while (begin <= value.size()) {
            const std::size_t end = value.find(';', begin);
            const std::string_view part =
                value.substr(begin, end == std::string_view::npos
                                        ? std::string_view::npos
                                        : end - begin);
            if (!part.empty()) {
                recover_constant_paths.emplace_back(part);
            }
            if (end == std::string_view::npos) break;
            begin = end + 1;
        }
    };
    // R30-R4 T2：--module-dir 显式模块搜索目录（命令行顺序）。
    bool want_module_dir = false;
    std::vector<std::string> module_dirs;
    std::vector<std::string> positional;
    positional.reserve(context.args.size());
    for (const std::string_view argument : context.args) {
        const ModuleDirParse module_dir = parse_module_dir_argument(
            argument, want_module_dir, module_dirs, context.err, "exe",
            "exe [选项] <file.e|project_dir> <out.exe>");
        if (module_dir == ModuleDirParse::kError) return 2;
        if (module_dir == ModuleDirParse::kConsumed) continue;
        if (want_target_profile) {
            target_profile_path = std::string(argument);
            want_target_profile = false;
        } else if (want_outlibdir) {
            outlibdir_option = std::string(argument);
            want_outlibdir = false;
        } else if (want_recover_constants) {
            add_recover_paths(argument);
            want_recover_constants = false;
        } else if (want_window_version) {
            if (!parse_window_version(argument, window_version)) {
                context.err << kProgramName << ": exe: -ver 需要 4 段版本号"
                            << "（如 1.0.0.0）: " << argument << "\n";
                return 2;
            }
            want_window_version = false;
        } else if (argument == "-ver" || argument == "--ver") {
            want_window_version = true;
        } else if (argument == "--static") {
            dynamic_mode = DynamicMode::kStatic;
        } else if (argument == "--dynamic") {
            dynamic_mode = DynamicMode::kExternal;
        } else if (argument == "--independent") {
            dynamic_mode = DynamicMode::kIndependent;
        } else if (argument == "--no-prune") {
            no_prune = true;
        } else if (argument == "--epk-dispatch") {
            epk_dispatch = true;
            epk_dispatch_explicit = true;
            epk_dispatch_disabled = false;
        } else if (argument == "--no-epk-dispatch") {
            epk_dispatch = false;
            epk_dispatch_disabled = true;
        } else if (argument == "--strict-all") {
            strict_all = true;
        } else if (argument == "--tolerate-missing-resource") {
            tolerate_missing_resource = true;
        } else if (argument == "--lossy-gbk") {
            lossy_gbk = true;
        } else if (argument == "--quiet" || argument == "--json") {
            // R30-C30-3a：输出模式由 exe_command 包装层统一处理，这里只
            // 避免被当作位置参数。
        } else if (argument == "--strict-all-return") {
            strict_all_return = true;
        } else if (argument == "--debug-build") {
            debug_build = true;
            debug_build_explicit = true;
        } else if (argument == kRecoverConstantsOption) {
            want_recover_constants = true;
            recover_option_seen = true;
        } else if (argument.rfind(kRecoverConstantsAssign, 0) == 0) {
            recover_option_seen = true;
            add_recover_paths(argument.substr(kRecoverConstantsAssign.size()));
        } else if (argument == kOutLibDirOption) {
            want_outlibdir = true;
            outlibdir_seen = true;
        } else if (argument.rfind(kOutLibDirAssign, 0) == 0) {
            outlibdir_option = std::string(argument.substr(
                kOutLibDirAssign.size()));
            outlibdir_seen = true;
        } else if (argument == kTargetProfileOption) {
            want_target_profile = true;
        } else if (argument.rfind(kTargetProfileAssign, 0) == 0) {
            target_profile_path =
                std::string(argument.substr(kTargetProfileAssign.size()));
            if (target_profile_path.empty()) {
                context.err << kProgramName
                            << ": exe: --target-profile 需要 JSON 文件路径\n";
                return 2;
            }
        } else if (!argument.empty() && argument.front() == '-') {
            return report_unknown_option(
                context.err, "exe", argument,
                "exe <file.e|project_dir> <out.exe> [选项]");
        } else {
            positional.emplace_back(argument);
        }
    }
    if (want_module_dir) {
        return report_missing_module_dir_value(
            context.err, "exe",
            "exe [选项] <file.e|project_dir> <out.exe>");
    }
    if (want_target_profile) {
        context.err << kProgramName
                    << ": exe: --target-profile 需要 JSON 文件路径\n";
        return 2;
    }
    if (want_outlibdir) {
        context.err << kProgramName
                    << ": exe: --outlibdir 需要输出目录名称\n";
        return 2;
    }
    // 批 81：`--outlibdir` 仅独立编译生效；其它模式明确诊断后忽略
    // （与 docs/reference/b81-independent-modes.md §6.1 一致）。
    bool independent_outlibdir = false;
    if (outlibdir_seen) {
        if (dynamic_mode != DynamicMode::kIndependent) {
            context.err << kProgramName
                        << ": exe: warning: --outlibdir 仅独立编译"
                           "（--independent）有效，当前模式忽略\n";
            outlibdir_option.clear();
        } else {
            std::string message;
            if (!validate_outlibdir(outlibdir_option, message)) {
                context.err << kProgramName << ": exe: error: " << message
                            << "\n";
                return 3;
            }
            independent_outlibdir = true;
        }
    }
    if (want_recover_constants ||
        (recover_option_seen && recover_constant_paths.empty())) {
        context.err << kProgramName
                    << ": exe: --recover-constants 需要参考 .e 路径\n";
        return 2;
    }
    if (want_window_version) {
        context.err << kProgramName << ": exe: -ver 需要版本号"
                    << "（如 1.0.0.0）\n";
        return 2;
    }
    // W37-P0：ECXX_DEBUG_BUILD=1 作为等价开关；显式参数优先（无关闭参数，
    // 显式给出即为开）。
    if (!debug_build_explicit) {
        if (const char* env = std::getenv("ECXX_DEBUG_BUILD");
            env != nullptr && std::string_view(env) == "1") {
            debug_build = true;
        }
    }
    // 2026-12-04：静态编译不支持调试模式（支持库普遍没有 *_static.lib 的
    // 调试版）。必须在任何 codegen/链接前拒绝，避免静默降级或产出半成品。
    if (dynamic_mode == DynamicMode::kStatic && debug_build) {
        context.err
            << kProgramName
            << ": exe: 错误 STATIC_DEBUG_UNSUPPORTED: 静态编译不支持调试模式\n"
               "  `--static` 与 `--debug-build` 互斥；静态库普遍不提供调试版。\n"
               "  修复：去掉 `--debug-build`（静态发布），或改用默认/"
               "`--independent` 调试编译：\n"
               "    ecxx exe --static proj out.exe\n"
               "    ecxx exe --debug-build proj out.exe\n";
        return 2;
    }
    const bool allow_dynamic = dynamic_mode != DynamicMode::kStatic;
    // 常量恢复只接入普通编译（默认/--dynamic）；静态与独立/EPK 通路本轮
    // 不接入，显式忽略并告警，避免误以为已生效。
    if (!recover_constant_paths.empty() &&
        dynamic_mode != DynamicMode::kExternal) {
        context.err << kProgramName
                    << ": exe: warning: --recover-constants 仅普通编译"
                       "（默认/--dynamic）生效，当前模式忽略\n";
        recover_constant_paths.clear();
    }
    if (positional.size() != 2) {
        const std::string_view names[] = {"<file.e|project_dir>",
                                          "<out.exe>"};
        return report_positional_count(
            context.err, "exe",
            "exe <file.e|project_dir> <out.exe> [选项]", positional, names);
    }
    const std::string input(positional[0]);
    const std::string exe_path = absolute_path(positional[1]);
    const auto start = std::chrono::steady_clock::now();

    // W31b：解析目标 profile（CLI 参数优先，其次 ECXX_TARGET_PROFILE）。
    link::TargetProfile target = link::resolved_target_profile();
    std::string effective_profile_path = target_profile_path;
    if (effective_profile_path.empty()) {
        if (const char* env = std::getenv("ECXX_TARGET_PROFILE");
            env != nullptr && *env != '\0') {
            effective_profile_path = env;
        }
    }
    if (!effective_profile_path.empty()) {
        auto loaded_profile =
            link::load_target_profile(effective_profile_path);
        if (!loaded_profile.ok()) {
            context.err << kProgramName << ": exe: 目标 profile \""
                        << effective_profile_path
                        << "\": " << loaded_profile.status().to_string()
                        << "\n";
            return 2;
        }
        target = link::resolved_target_profile(loaded_profile.take());
    }
    if (target.arch != link::TargetArch::kX86) {
        context.err << kProgramName << ": exe: 目标架构 "
                    << link::target_arch_name(target.arch)
                    << " 暂不支持（当前 codegen 只发射 i386）\n";
        return 3;
    }
    if (target.static_lib_dirs.empty()) {
        context.err << kProgramName
                    << ": exe: 目标 profile 未配置 static_lib_dirs\n";
        return 3;
    }
    // W36b：`--static` 是唯一调用外部 link.exe 的模式。默认 VC6 前置校验
    // 链接器同目录 MSPDB60.DLL/CVTRES.EXE 与 VC6 Lib/MFC Lib，缺失 rc=3；
    // 明确诊断，不回退 VC2010、不静默。
    if (dynamic_mode == DynamicMode::kStatic) {
        if (auto status = link::validate_linker_toolchain(target);
            !status.ok()) {
            context.err << kProgramName << ": exe: " << status.to_string()
                        << "\n";
            return 3;
        }
    }

    // 窗口后端对象无状态，可安全复用于 build_image 与 codegen 两个阶段；
    // 无窗口工程不会调用其接口。窗口统一使用核心库（krnln）后端。
    window::KrnlnBackend krnln_backend;
    window::WindowBackend* window_backend = &krnln_backend;

    const bool input_is_e = !path_is_directory(input);
    // 文本工程 `--lossy-gbk`：解析期（窗口属性/文本代码行）与 codegen
    // （字符串常量/类型名等）的 UTF-8 → GBK 转换统一有损替换为 '?'。
    // 默认严格；`.e` 输入已是 GBK，不受该开关影响。
    std::optional<common::GbkLossyScope> lossy_scope;
    if (lossy_gbk && !input_is_e) lossy_scope.emplace(true);
    // 批 81（C81-1a）：独立编译解包目录。`--outlibdir` 已校验；缺省
    // `E_N%X`（.e 0x6C 系统版本 / txt 配置 `系统版本`，缺省 5.6）。
    std::string outlibdir;
    if (dynamic_mode == DynamicMode::kIndependent) {
        if (independent_outlibdir) {
            outlibdir = outlibdir_option;
        } else {
            std::uint32_t version = kDefaultSystemVersion;
            if (input_is_e) {
                auto read = read_e_system_version(input);
                if (!read.ok()) {
                    context.err << kProgramName << ": exe: "
                                << read.status().to_string() << "\n";
                    return 3;
                }
                version = read.value();
            } else {
                version = read_txt_system_version(input);
            }
            outlibdir = format_default_outlibdir(version);
        }
    }
    window::WindowImage window_launch;
    std::vector<window::WindowVariableRef> window_refs;
    codegen::StaticLibrarySet static_libraries;
    std::uint32_t head0 = 0;
    // R17-5a：程序类型（0=Windows/GUI，1=控制台，2=DLL，1000=易模块…），
    // 由 load_exe_program_* 带出；GUI 工程链接后把 PE 子系统改为 WINDOWS。
    int program_type = 0;
    // S6a-RT：工程元数据（名称/描述/作者），`.e` 用户信息段 / 文本配置。
    // 用于生成与 ECL 一致的 RT_VERSION。
    text::ProjectMeta project_meta;
    // W25：0x300 程序段 icon 字段（标准 .ico）。`.e` 直接取程序段 icon；
    // 文本工程从 `图标.ico`/`资源/default.ico` 读出（load_exe_program_txt），
    // 两者都没有时链接后用 ECL 默认三张图。
    std::vector<std::uint8_t> program_icon;
    std::vector<std::uint32_t> imported_method_tags;
    // 0x0D 外部易包调用边：静态模式在 LinkPlan 之后按可达性报 ECL 10148。
    std::vector<bind::ExternalEpkCall> external_epk_calls;
    std::vector<bind::ModuleEpkReachability> epk_reachability;
    std::vector<bind::ExternalEpkMethod> external_epk_methods;
    // C18-7：直接引入模块的 `_启动子程序` TAG（0x0C 顺序）。exe 启动桩
    // 在消费者启动方法之前逐个调用；不递归内联依赖模块。
    std::vector<std::uint32_t> module_startup_tags;
    // 批 98（b98 §A）：实际保留的 0x0C 模块记录视图（LinkImage +0x34
    // 公式：全部 fresh 时 head0 + 2*Σ(Σ space.count + 1)）。
    std::vector<codegen::LinkImageModuleFeature> link_modules;
    // R12-10c：无 0x0D 且模块内只有 19B 声明桩的公开方法；LinkPlan 后
    // 可达命中即编译期错误（禁止静默本地空实现）。
    std::vector<bind::UnimplementedModuleMethod> unimplemented_module_methods;
    // txt 通路的窗口模型/事件：静态库描述加载完成后才能构建 eform
    // （typeinfos 需要静态库集合），因此先由 load_exe_program_txt 带出。
    model::WindowSet txt_windows;
    std::vector<model::EventRecord> txt_window_events;
    // `.e` 通路带出窗口模型，供入口规则（`_启动窗口`）校验。
    model::WindowSet e_windows;
    // 参考常量在编译前一次性读入；显式给出但读取失败必须硬报错（可审计），
    // 不得静默退回“未恢复”。
    std::vector<bind::ReferenceConstantSource> recover_sources;
    recover_sources.reserve(recover_constant_paths.size());
    for (const std::string& reference_path : recover_constant_paths) {
        bind::ReferenceConstantSource source;
        if (auto status = load_reference_constants(reference_path, source);
            !status.ok()) {
            context.err << kProgramName << ": exe: --recover-constants \""
                        << reference_path << "\": " << status.to_string()
                        << "\n";
            return 3;
        }
        recover_sources.push_back(std::move(source));
    }
    auto loaded = input_is_e
                      ? load_exe_program_e(input, &window_launch, &window_refs,
                                           &head0, &static_libraries, target,
                                           allow_dynamic, window_backend,
                                           context.err, &program_icon,
                                           &imported_method_tags,
                                           &external_epk_calls,
                                           &epk_reachability,
                                           &external_epk_methods,
                                           nullptr, &e_windows, nullptr,
                                           recover_sources, nullptr, nullptr,
                                           &unimplemented_module_methods,
                                           // C21-5：显式 --epk-dispatch
                                           // 不再关闭惰性模块体导入。派发
                                           // 根/目标只由可达引用决定
                                           // （C9-3），与导入策略无关；
                                           // 实测 client/接单显式开关与
                                           // 默认普通编译产物逐字节一致，
                                           // 避免 eager 全量导入的额外
                                           // AST（约 1.6–2.1 万方法）与 +2s。
                                           // 批 81：独立编译需要“全程序命令
                                           // 引用”决定打包库，模块方法体
                                           // 必须 eager 解析（惰性图会裁掉
                                           // 未调用的模块子程序）。
                                           !no_prune && !strict_all &&
                                               !debug_build &&
                                               dynamic_mode !=
                                                   DynamicMode::kIndependent,
                                           &program_type,
                                           // R18-R4：调试版也要按
                                           // `是否为调试版=真` 裁剪分支。
                                           true, debug_build,
                                           &module_startup_tags, module_dirs,
                                           true, &link_modules, &project_meta)
                      : load_exe_program_txt(input, context.err,
                                             &external_epk_methods,
                                             &txt_windows,
                                             &txt_window_events, nullptr,
                                             nullptr,
                                             &unimplemented_module_methods,
                                             &program_icon, &program_type,
                                             true, debug_build,
                                             &module_startup_tags, module_dirs,
                                             true, &project_meta,
                                             tolerate_missing_resource);
    if (!loaded.ok()) {
        context.err << kProgramName << ": exe: "
                    << loaded.status().to_string() << "\n";
        return status_is_codegen_not_implemented(loaded.status()) ? 6 : 3;
    }
    ast::Program& program = loaded.value();
    // GBK 可表示性（与 t2e/check 同一扫描）：文本工程最终写入 PE 的
    // 字符串常量/类型名/窗口文本等必须是 GBK。默认严格 rc=3；显式
    // `--lossy-gbk` 时上面的作用域已做 '?' 替换，这里只汇总警告。
    if (!input_is_e) {
        const text::GbkTextScan gbk_scan =
            text::scan_gbk_text(program, &txt_windows, &project_meta, nullptr);
        if (!gbk_scan.empty() && !lossy_gbk) {
            std::size_t shown = 0;
            for (const text::GbkTextIssue& issue : gbk_scan.issues) {
                if (shown >= 5) break;
                context.err << kProgramName << ": exe: error[GBK_UNENCODABLE]: "
                            << text::format_gbk_issue_line(issue) << "\n";
                ++shown;
            }
            if (shown < gbk_scan.issues.size()) {
                context.err << kProgramName << ": exe: error: 另有 "
                            << (gbk_scan.issues.size() - shown)
                            << " 个文本字段含 GBK 无法表示的字符\n";
            }
            context.err << kProgramName << ": exe: error: 目标 exe 文本必须为 "
                           "GBK；请改用 ASCII/GBK 字符，或加 --lossy-gbk "
                           "有损替换为 '?'（字符串常量运行期文本会变）\n";
            return 3;
        }
        if (!gbk_scan.empty()) {
            text::print_gbk_lossy_warnings(context.err, "exe", gbk_scan);
        }
    }
    // 2026-12-05：`--debug-build` 统一生成可运行 exe。DLL（2）与易模块
    // （1000）在 debug 下按控制台 exe 发射：无 DLL 导出要求，入口
    // `_启动子程序`；只有非 debug 才保留 EXE_MODULE_PROJECT 拒绝。
    const int source_program_type = program_type;
    if (debug_build && (program_type == 2 || program_type == 1000)) {
        program_type = 1;
    }
    // 入口规则（用户 2026-12-04）：exe/ec/DLL 必须以 `_启动子程序` 为唯一
    // 入口；窗口工程无 `_启动子程序` 时必须存在唯一的 `_启动窗口`。
    // 无下划线的 `启动子程序` 只是普通方法，不再当别名。
    {
        EntryValidation entry;
        if (program_type == 1000) {
            entry = entry_error_module_project(input);
        } else {
            const model::WindowSet* windows = nullptr;
            if (program_type == 0) {
                windows = input_is_e ? &e_windows : &txt_windows;
            }
            entry = validate_entry(program, program_type == 0, !input_is_e,
                                   windows, false);
        }
        if (!entry.ok) {
            print_entry_validation(context.err, "exe", entry);
            return 3;
        }
    }
    // S6a-RT：RT_VERSION 的工程字符串（不含 `-ver` 数字）。字段为空时资源
    // 构造回退默认文案，与 ECL 一致；`-ver` 只覆盖 4 段版本号。
    window_version.file_description = project_meta.description;
    window_version.product_name = project_meta.name;
    window_version.company_name = project_meta.author;
    if (std::getenv("ECXX_STAGE_TRACE") != nullptr) {
        std::fprintf(stderr,
                     "stage-trace: exe-phase load-program(total) %.1fms\n",
                     std::chrono::duration<double, std::milli>(
                         std::chrono::steady_clock::now() - start)
                         .count());
    }
    auto exe_phase_clock = std::chrono::steady_clock::now();
    const auto exe_phase = [&exe_phase_clock]() {
        const auto now = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(
                              now - exe_phase_clock)
                              .count();
        exe_phase_clock = now;
        return ms;
    };
    codegen::trace_peak_memory("exe.load_program");
    if (!input_is_e) {
        auto libraries = codegen::load_static_libraries(
            program_library_names(program), input, target, allow_dynamic);
        if (!libraries.ok()) {
            context.err << kProgramName << ": exe: "
                        << libraries.status().to_string() << "\n";
            return 3;
        }
        static_libraries = libraries.take();
    }
    codegen::trace_peak_memory("exe.static_libs");
    if (std::getenv("ECXX_STAGE_TRACE") != nullptr) {
        std::fprintf(stderr, "stage-trace: exe-phase static-libs %.1fms\n",
                     exe_phase());
    }
    for (const std::string& warning : static_libraries.warnings) {
        context.err << "exe: warning: " << warning << "\n";
    }
    // txt 通路的窗口镜像：先按 t2e 同一渲染器把 form 模型写成 0x400 资源段
    // 字节，再解析回带原始条目字节的 WindowSet（build_window_launch 需要
    // self_entry/controls 的 raw_span），最后与 `.e` 通路共用
    // build_exe_window_image，保证 eform/typeinfos/启动包装口径一致。
    std::vector<std::uint8_t> txt_resource_bytes;
    if (!input_is_e && !txt_windows.windows.empty()) {
        auto rendered = writer::render_txt_resource_windows(txt_windows);
        if (!rendered.ok()) {
            context.err << kProgramName << ": exe: "
                        << rendered.status().to_string() << "\n";
            return 3;
        }
        txt_resource_bytes = rendered.take();
        auto resource = model::ResourceSegment::parse(txt_resource_bytes);
        if (!resource.ok()) {
            context.err << kProgramName << ": exe: 窗口资源段解析失败: "
                        << resource.status().to_string() << "\n";
            return 3;
        }
        auto parsed_windows = model::WindowSet::from_resource(
            resource.value(), txt_resource_bytes);
        if (!parsed_windows.ok()) {
            context.err << kProgramName << ": exe: 窗口解析失败: "
                        << parsed_windows.status().to_string() << "\n";
            return 3;
        }
        model::WindowSet launch_windows = parsed_windows.take();
        // 0x400 渲染/重解析只保留窗口模型，不携带来源信息，这里把
        // “前 N 个是工程自有窗口”恢复过来（启动窗口判定用）。
        launch_windows.project_window_count =
            txt_windows.project_window_count;
        model::restore_extension_source_flags(txt_windows, launch_windows);
        // 批 85（C85-1）：DLL 工程按导出/启动方法可达性裁剪窗口；
        // 空集合保持 form=4B（ECL noload/unreach）。
        std::vector<std::size_t> dll_embed_indices;
        const std::vector<std::size_t>* embed_indices = nullptr;
        if (program_type == 2) {
            dll_embed_indices = dll_window_embed_indices(
                program, launch_windows, txt_window_events,
                imported_method_tags, module_startup_tags);
            embed_indices = &dll_embed_indices;
        }
        if (auto status = build_exe_window_image(
                program, launch_windows, txt_window_events,
                &static_libraries, window_backend, context.err,
                &window_launch, &window_refs, embed_indices);
            !status.ok()) {
            context.err << kProgramName << ": exe: "
                        << status.to_string() << "\n";
            return 3;
        }
    }
    for (const std::string& warning : window_launch.warnings) {
        context.err << "exe: warning: " << warning << "\n";
    }
    // 批 3i：库常量与是否有窗口无关（无窗口工程同样可使用 #引号/#换行符/
    // #白色/#pi）；.e 与 txt 两条 exe 通路都在 codegen 前统一解析。
    (void)resolve_lib_constants(program, context.err);
    // 批 81（C81-1a）：独立编译资产集合按“全程序命令引用”裁剪。必须在
    // LinkPlan/prune 之前扫描（未调用子程序里的引用也算；epsilon 实测），
    // 在 load 已完成模块导入的 AST 上做（含已解析的模块方法体）。
    // 批 86（C86-1）：普通/独立编译的 LinkImage 库表 = krnln + “程序里
    // 存在命令引用”的声明库（ECL 默认与 `-d` 同规则）。两者都在 LinkPlan/
    // prune 之前扫描全程序引用。
    std::unordered_set<std::string> referenced_library_names;
    if (dynamic_mode != DynamicMode::kStatic) {
        referenced_library_names = referenced_library_short_names(program);
    }
    // 模块化 EPK（0x0C）：模块 `.ec` 声明/引用的库在 bind 阶段登记到
    // Program::module_libraries（消费者 0x0C 库表不扩展）。独立编译必须
    // 把这些库一并打包并列入 LinkImage 库表：它们可能只被模块的常量/
    // 窗口单元类型引用（例如 `const` 只有库常量），不会出现在
    // referenced_library_names 的 RefKind::Lib / 声明类型扫描里。普通/
    // 动态/静态模式不使用本集合，库表与 lib_id 保持原状。
    std::unordered_set<std::string> module_private_library_names;
    if (dynamic_mode == DynamicMode::kIndependent) {
        module_private_library_names.reserve(program.module_libraries.size());
        for (const ast::StringId id : program.module_libraries) {
            std::string name(ast::string_at(program, id));
            if (!name.empty()) {
                module_private_library_names.insert(std::move(name));
            }
        }
    }
    if (std::getenv("ECXX_STAGE_TRACE") != nullptr) {
        std::fprintf(stderr, "stage-trace: exe-phase lib-constants %.1fms\n",
                     exe_phase());
    }

    // ---- 批 74：DLL 工程（程序类型 2）----
    // ECL 输出真 PE32 DLL：DLL 位、Subsystem 2、ImageBase 0x10000000、
    // 公开普通方法导出（GBK 名、序号按 GBK 字节升序）。这里在 codegen/
    // link 之前完成全部门禁，避免生成“无导出/无初始化”的残缺 DLL。
    const bool dll_project = program_type == 2;
    // ECL RT_VERSION 的 dwFileType：DLL=2（VFT_DLL），其余=1（VFT_APP）。
    window_version.file_type = dll_project ? 2 : 1;
    // 批 80（C80-2）：DLL 工程默认（= `--dynamic`）走 ECL 同构的
    // LinkImage + loader DLL；只有显式 `--static` 继续批 74/75/78/79
    // 静态 COFF 通路。批 81（C81-2）：`--independent` 也走 loader DLL，
    // 但内嵌 krnln/引用库并在首次导出调用时解包到 %TEMP%。
    const bool dll_dynamic =
        dll_project && dynamic_mode != DynamicMode::kStatic;
    // 批 81（C81-1b）：非 DLL 工程的 `--independent` 走 ECL `-d` 同构的
    // LinkImage + loader exe（krnln 从 %TEMP% 加载，不链接 krnln_static.lib）。
    const bool independent_exe =
        !dll_project && dynamic_mode == DynamicMode::kIndependent;
    // 批 86（C86-1）：默认（不传模式）/显式 `--dynamic` 的非 DLL exe 也
    // 走 LinkImage + ECL 同构 loader：krnln 运行期从 exe 目录 `krnln.fnr`
    // 或注册表 `Software\FlySky\E\Install\Path` 加载，不链接
    // krnln_static.lib、不调用 link.exe。`--debug-build` 同一条路径。
    const bool external_link_image_exe =
        !dll_project && dynamic_mode == DynamicMode::kExternal;
    const bool link_image_exe = independent_exe || external_link_image_exe;
    std::vector<codegen::DllExportSpec> dll_export_specs;
    if (dll_project) {
        // 批 85（C85-1）：DLL 工程支持窗口/表单（动态默认、--static、
        // --independent）。窗口只在显式 `载入` 时创建；窗口数据写入
        // LinkImage form 记录（动态）或静态 eform（--static），不改
        // loader/DllMain。可达性裁剪见 dll_window_embed_indices。
        // 注意：`_启动子程序` 内的模态 `载入` 会阻塞首次导出调用（默认/
        // 独立，惰性初始化）或 DllMain（静态）；ECL 同构，保持不特判，
        // 见 docs/reference/b85-dll-window.md §6.1。
        // 至少一个公开普通方法（ECL 10109）。口径复用 LinkImage/EPK 的
        // module_export_method_tags：attr&8、排除 0x0C 导入、排除类程序集。
        // 批 78：发布编译无条件裁剪 `_临时子程序`，即使公开也不导出、也
        // 不计入 10109 的公开子程序数（ECL 实测，dll-export-types.md §5.3）。
        // 只在 DLL 调用处过滤；module_export_method_tags 被 LinkImage/EPK
        // 共用，不在共享函数里改语义。
        std::unordered_set<std::uint32_t> temporary_method_tags;
        for (const ast::Method& method : program.methods) {
            if (ast::string_at(program, method.name) == "_临时子程序") {
                temporary_method_tags.insert(method.tag);
            }
        }
        std::vector<std::uint32_t> export_tags =
            codegen::module_export_method_tags(program, &imported_method_tags);
        export_tags.erase(
            std::remove_if(
                export_tags.begin(), export_tags.end(),
                [&](std::uint32_t tag) {
                    return temporary_method_tags.find(tag) !=
                           temporary_method_tags.end();
                }),
            export_tags.end());
        if (export_tags.empty()) {
            context.err << kProgramName
                        << ": exe: error: 错误(10109): 编译动态链接库时至少"
                           "必须提供一个被公开的子程序。\n";
            return 3;
        }
        // `_启动子程序` 是 DLL 在 PROCESS_ATTACH 时调用的初始化入口。
        bool has_startup = false;
        for (const ast::Method& method : program.methods) {
            if (ast::string_at(program, method.name) == "_启动子程序") {
                has_startup = true;
                break;
            }
        }
        if (!has_startup) {
            context.err << kProgramName
                        << ": exe: error: DLL 工程缺少 `_启动子程序`"
                           "（动态链接库初始化子程序）\n";
            return 3;
        }
        // 导出 ABI 预检（阶段 2：整数族/长整数/小数/双精度/文本/无参）。
        struct PendingDllExport {
            std::uint32_t tag = 0;
            std::uint32_t arg_dwords = 0;
            std::string name;
            std::string name_gbk;
            codegen::DllExportKind return_kind =
                codegen::DllExportKind::kVoid;
            std::vector<codegen::DllExportKind> arg_kinds;
        };
        std::vector<PendingDllExport> pending;
        pending.reserve(export_tags.size());
        for (const std::uint32_t tag : export_tags) {
            const ast::Method* method = nullptr;
            for (const ast::Method& candidate : program.methods) {
                if (candidate.tag == tag) {
                    method = &candidate;
                    break;
                }
            }
            if (method == nullptr) continue;
            std::string name(ast::string_at(program, method->name));
            auto gbk = common::utf8_to_gbk(name);
            if (!gbk.ok()) {
                context.err << kProgramName << ": exe: error: DLL 导出方法 \""
                            << name << "\" 无法编码为 GBK\n";
                return 3;
            }
            codegen::DllExportKind return_kind =
                codegen::DllExportKind::kVoid;
            // 返回侧先于形参检查（ECL 实测：返回 10062 优先于参数 10060）。
            if (method->ret_type != 0) {
                if (dll_export_generic_type(method->ret_type)) {
                    context.err
                        << kProgramName << ": exe: error: DLL 导出方法 \""
                        << name
                        << "\" 的通用型返回不在支持范围：ECL 1.2.5.7 导出 "
                           "ABI 缺陷（调用方 4B/被调方 12B，导出 thunk 不"
                           "搬运实参），ecxx 不复刻（见 "
                           "docs/reference/dll-export-types.md §6.1）\n";
                    return 3;
                }
                if (!dll_export_return_kind(method->ret_type,
                                            return_kind)) {
                    context.err << kProgramName
                                << ": exe: error: 错误(10062): 被取地址的"
                                   "子程序“"
                                << name << "”不能返回非基本数据类型数据。\n";
                    return 3;
                }
            }
            if (method->params.begin + method->params.count >
                program.vars.size()) {
                context.err
                    << kProgramName << ": exe: error: DLL 导出方法 \"" << name
                    << "\" 的参数区间非法（方法 tag " << method->tag
                    << "）\n";
                return 3;
            }
            std::uint32_t arg_dwords = 0;
            std::vector<codegen::DllExportKind> arg_kinds;
            arg_kinds.reserve(method->params.count);
            for (std::uint32_t k = 0; k < method->params.count; ++k) {
                const ast::VarDecl& param =
                    program.vars[method->params.begin + k];
                // ECL 检查顺序：数组 10060 → 可空 10061 → 非基本/字节集
                // 10063 → 参考文本 10111（dll-export-types.md §2.2）。
                if (param.dims != 0 || (param.flags & 8u) != 0) {
                    context.err << kProgramName
                                << ": exe: error: 错误(10060): 被取地址的"
                                   "子程序“"
                                << name << "”的参数 " << (k + 1)
                                << " 不能为数组。\n";
                    return 3;
                }
                if ((param.flags & 4u) != 0) {
                    context.err << kProgramName
                                << ": exe: error: 错误(10061): 被取地址的"
                                   "子程序“"
                                << name << "”的参数 " << (k + 1)
                                << " 不能具有“可空”标志。\n";
                    return 3;
                }
                const bool is_reference = (param.flags & 2u) != 0;
                if (is_reference && dll_export_text_type(param.type)) {
                    context.err << kProgramName
                                << ": exe: error: 错误(10111): 被取地址的"
                                   "子程序“"
                                << name << "”的参数 " << (k + 1)
                                << " 由于是文本型因而不能具有“参考”标志。\n";
                    return 3;
                }
                // 值参通用型：ECL 1.2.5.7 导出 ABI 缺陷（调用方 4B/被调方
                // 12B，导出 thunk 不搬运实参），ecxx 不复刻。`参考 通用型`
                // 的 4B 指针语义与 ECL 同构，走 kRef 放行（批 84）。
                if (dll_export_generic_type(param.type) && !is_reference) {
                    context.err
                        << kProgramName << ": exe: error: DLL 导出方法 \""
                        << name << "\" 的参数 " << (k + 1)
                        << " 为通用型，不在支持范围：ECL 1.2.5.7 导出 ABI "
                           "缺陷（调用方 4B/被调方 12B，导出 thunk 不搬运"
                           "实参），ecxx 不复刻（见 "
                           "docs/reference/dll-export-types.md §6.1）\n";
                    return 3;
                }
                codegen::DllExportKind kind =
                    codegen::DllExportKind::kInt32;
                if (!dll_export_param_kind(param.type, is_reference,
                                           kind)) {
                    context.err << kProgramName
                                << ": exe: error: 错误(10063): 被取地址的"
                                   "子程序“"
                                << name << "”的参数 " << (k + 1)
                                << " 必须是基本数据类型，且不能为字节集。\n";
                    return 3;
                }
                arg_dwords += dll_export_kind_dwords(kind);
                arg_kinds.push_back(kind);
            }
            PendingDllExport item;
            item.tag = tag;
            item.arg_dwords = arg_dwords;
            item.name = std::move(name);
            item.name_gbk = gbk.take();
            item.return_kind = return_kind;
            item.arg_kinds = std::move(arg_kinds);
            pending.push_back(std::move(item));
        }
        // 导出序号按方法名 GBK 字节升序（与 ECL/EPK 一致，无符号比较）。
        // 注意 `std::string` 的 char 在 x86 上有符号：必须按无符号字节比较，
        // 否则 GBK 高位字节会被排到 ASCII 前面。
        std::sort(pending.begin(), pending.end(),
                  [](const PendingDllExport& left,
                     const PendingDllExport& right) {
                      return std::lexicographical_compare(
                          left.name_gbk.begin(), left.name_gbk.end(),
                          right.name_gbk.begin(), right.name_gbk.end(),
                          [](char a, char b) {
                              return static_cast<unsigned char>(a) <
                                     static_cast<unsigned char>(b);
                          });
                  });
        dll_export_specs.reserve(pending.size());
        for (PendingDllExport& item : pending) {
            codegen::DllExportSpec spec;
            spec.tag = item.tag;
            spec.arg_dwords = item.arg_dwords;
            spec.name = std::move(item.name);
            spec.return_kind = item.return_kind;
            spec.arg_kinds = std::move(item.arg_kinds);
            dll_export_specs.push_back(std::move(spec));
        }
    }

    // 普通/独立编译：工程存在 0x0D 外部易包方法时默认启用运行期派发
    // （ECL 普通编译即为 `import` 键 + 运行期加载 EPK）。是否真正启用
    // 取决于 LinkPlan 后是否存在“可达方法实际引用”的外部方法；静态
    // 编译与 --no-epk-dispatch 永不自动启用。
    // C9-3：普通编译（默认/--dynamic）自动启用 EPK 派发；批 82（C82-1）
    // 起 --independent 的 LinkImage 也具备 ECL import 记录 + help+0x34
    // 派发，因此同样自动启用。--static 保持 ECL 10148 硬错误。
    // --no-epk-dispatch 永远优先。
    const bool epk_dispatch_auto =
        !epk_dispatch && !epk_dispatch_disabled &&
        (dynamic_mode == DynamicMode::kExternal ||
         dynamic_mode == DynamicMode::kIndependent) &&
        !external_epk_methods.empty();
    std::unordered_set<std::uint32_t> reachable_epk_ref_tags;
    std::unordered_set<std::string> reachable_epk_ref_names;
    // R17-5b：发布版删除命令索引。可达性/派发目标按 trim 后的 AST 计算；
    // 否则被 release 删除的 `输出调试文本(add(...))` 仍会启用 EPK 运行期。
    const bind::ReleaseTrimTable release_trim_table =
        build_release_trim_table(program, debug_build);
    ReleaseTrimIndex release_trim_index;
    release_trim_index.build(program, &release_trim_table);

    // B104/T6：模块侧全局生命周期根裁剪集合。ECL 对 test3/C4 的 var
    // 记录只有 16B，不初始化导入模块的 48 个全局。两个来源：
    //   * 克隆/合成占位的导入全局：ModuleImportResult::preserved_tags
    //     （exe 路径经 imported_method_tags 带出）覆盖；
    //   * 消费者 `.e` 中 0x200 标记的模块全局声明桩（复用分支）。
    // 只有被可达方法/导出/事件引用的全局才由 keep_data_var 保留。
    std::unordered_set<std::uint32_t> imported_global_tag_set;
    if (!imported_method_tags.empty() && program.globals.count != 0 &&
        program.globals.begin + program.globals.count <= program.vars.size()) {
        const std::unordered_set<std::uint32_t> imported_tags(
            imported_method_tags.begin(), imported_method_tags.end());
        for (std::uint32_t i = 0; i < program.globals.count; ++i) {
            const ast::VarDecl& decl =
                program.vars[program.globals.begin + i];
            if (decl.tag == 0) continue;
            if (imported_tags.find(decl.tag) != imported_tags.end() ||
                (decl.flags & 0x200u) != 0) {
                imported_global_tag_set.insert(decl.tag);
            }
        }
    }
    // B104/T6：`ECXX_MODULE_STARTUP=0` 关闭模块启动方法（体积 A/B）。
    // ECL 对普通模块会调用启动方法（受控实验 stdout=42），默认必须保持
    // 调用；test3 精易模块的省略条件尚未闭合，不默认裁剪。关闭后既不加
    // 显式根，也不产生启动桩调用（ProgramObject 查不到 TAG 偏移）。
    if (const char* raw = std::getenv("ECXX_MODULE_STARTUP");
        raw != nullptr && std::strcmp(raw, "0") == 0) {
        module_startup_tags.clear();
    }

    // W34：内部简单链接器阶段 1——发射前统一计算可达性；普通编译与静态
    // 编译共用同一份 keep/skip。--no-prune 保持旧全量行为。
    codegen::LinkPlan link_plan;
    bool link_plan_active = false;
    if (!no_prune) {
        codegen::LinkPlanOptions plan_options;
        plan_options.window_image =
            window_launch.has_window ? &window_launch : nullptr;
        // C25-1：静态局部的发布期裁剪口径（是否为调试版/调试命令/
        // `_临时子程序`）。
        plan_options.debug_build = debug_build;
        // B104：普通编译不再把 0x0C 模块导入的方法（19B 声明桩/克隆体/
        // 按名填充体）当成公开导出根。ECL 对消费方 exe 按调用图 DCE；
        // 这些方法的实现属于模块、引用仍按原 TAG 解析，只有被本工程可达
        // 代码调用时才应保留。`ECXX_PRUNE_IMPORTED_STUBS=0` 回退旧行为，
        // 便于 A/B 对比（不影响退出码/产物格式）。
        if (const char* raw = std::getenv("ECXX_PRUNE_IMPORTED_STUBS");
            raw == nullptr || std::strcmp(raw, "0") != 0) {
            plan_options.excluded_method_tags = &imported_method_tags;
        }
        // B104/T6：合成启动不再无条件保留模块全局生命周期根。
        // `ECXX_PRUNE_MODULE_GLOBALS=0` 回退旧行为（A/B 与临时规避）。
        const char* prune_globals_raw =
            std::getenv("ECXX_PRUNE_MODULE_GLOBALS");
        const bool prune_module_globals =
            prune_globals_raw == nullptr ||
            std::strcmp(prune_globals_raw, "0") != 0;
        if (prune_module_globals && !imported_global_tag_set.empty()) {
            plan_options.imported_global_tags = &imported_global_tag_set;
        }
        // R15-8：类无动态方法取址时按可达性裁剪类方法。默认开启；
        // `ECXX_PRUNE_CLASS_METHODS=0` 回退到旧的“类被用到 ⇒ 整类保留”。
        if (const char* raw = std::getenv("ECXX_PRUNE_CLASS_METHODS");
            raw != nullptr && std::strcmp(raw, "0") == 0) {
            plan_options.prune_class_methods = false;
        }
        // C9-3：不再把全部声明式模块（0x0D 外部易包）方法作为 LinkPlan
        // 根。未引用方法的签名不参与派发（派发表本身也只登记可达引用），
        // 保留它们会多发射数百个 19B 声明桩（client +352 methods）。真正
        // 被引用的外部方法在首次 LinkPlan 之后补根（见下），以保证其签名
        // 类型/常量不被裁掉。
        std::vector<std::uint32_t> epk_external_roots;
        // W37-P0：调试版把 `_临时子程序` 作为显式导出根（精确名），保证
        // 即使无人调用也会发射方法体；与 --epk-dispatch 的根合并，不覆盖。
        // 无该方法属合法工程，静默跳过。
        if (debug_build) {
            for (const ast::Method& method : program.methods) {
                if (ast::string_at(program, method.name) == "_临时子程序") {
                    epk_external_roots.push_back(method.tag);
                }
            }
            // 易模块（1000）debug 按 exe 发射时，公开方法必须作为根保留，
            // 否则无人调用的模块 API 会被 LinkPlan 裁掉，模块不完整。
            if (source_program_type == 1000) {
                std::vector<std::uint32_t> module_roots =
                    codegen::module_export_method_tags(
                        program, imported_method_tags.empty()
                                     ? nullptr
                                     : &imported_method_tags);
                epk_external_roots.insert(epk_external_roots.end(),
                                          module_roots.begin(),
                                          module_roots.end());
                std::sort(epk_external_roots.begin(),
                          epk_external_roots.end());
                epk_external_roots.erase(
                    std::unique(epk_external_roots.begin(),
                                epk_external_roots.end()),
                    epk_external_roots.end());
            }
        }
        if (!epk_external_roots.empty()) {
            plan_options.explicit_exports = std::move(epk_external_roots);
        }
        // D1（2026-12-01）：普通 exe 不再把 `attr&8` 的公开普通子程序当根
        // （ECL b_dead_pub/w_dead_pub/mk_m1 实测裁掉）。DLL 工程的公开导出
        // 仍必须作为可达根——静态/动态/独立三条通路共用 `dll_export_specs`
        // （attr&8、排除 0x0C 导入与类程序集、发布版排除 `_临时子程序`），
        // 否则 `--static` DLL 的导出方法会被 D1 误裁。放在 epk 根赋值之后，
        // 避免调试版 `_临时子程序` 根覆盖 DLL 导出集合。
        if (dll_project) {
            for (const codegen::DllExportSpec& spec : dll_export_specs) {
                plan_options.explicit_exports.push_back(spec.tag);
            }
        }
        // C18-7：模块启动方法不是消费者代码可达的方法，必须作为显式根，
        // 否则 LinkPlan 会把它裁掉，启动桩无从调用。
        for (const std::uint32_t tag : module_startup_tags) {
            plan_options.explicit_exports.push_back(tag);
        }
        auto planned = codegen::build_link_plan(program, plan_options);
        if (!planned.ok()) {
            context.err << kProgramName << ": exe: "
                        << planned.status().to_string() << "\n";
            return 3;
        }
        link_plan = planned.take();
        link_plan_active = true;
        collect_reachable_epk_refs(program, &link_plan,
                                   reachable_epk_ref_tags,
                                   reachable_epk_ref_names,
                                   &release_trim_index);
        // 显式 --epk-dispatch 与普通模式自动派发共用同一过滤口径：只为
        // 被可达代码实际引用（调用/SubPtr/模块引用）的外部方法补根。
        if (epk_dispatch || epk_dispatch_auto) {
            bool any_referenced = false;
            std::vector<std::uint32_t> extra_roots;
            for (const bind::ExternalEpkMethod& external :
                 external_epk_methods) {
                if (!epk_external_referenced(external,
                                             reachable_epk_ref_tags,
                                             reachable_epk_ref_names)) {
                    continue;
                }
                any_referenced = true;
                // txt 通路的模块引用可能保留模块侧 TAG，声明桩本身未必
                // 被 keep；补根保证签名类型（返回/参数/结构字段）不被
                // LinkPlan 裁掉，避免签名哈希失败。
                if (external.consumer_tag != 0 &&
                    !link_plan.method_tag_kept(external.consumer_tag)) {
                    extra_roots.push_back(external.consumer_tag);
                }
            }
            if (any_referenced) epk_dispatch = true;
            if (!extra_roots.empty()) {
                plan_options.explicit_exports.insert(
                    plan_options.explicit_exports.end(),
                    extra_roots.begin(), extra_roots.end());
                auto replanned =
                    codegen::build_link_plan(program, plan_options);
                if (!replanned.ok()) {
                    context.err << kProgramName << ": exe: "
                                << replanned.status().to_string() << "\n";
                    return 3;
                }
                link_plan = replanned.take();
                context.out << "exe: epk-dispatch roots="
                            << extra_roots.size() << "\n";
            }
        }
        // 常量/类型/DLL 是编译期声明；不可达者从 AST 去掉，后续 codegen
        // 只看到保留集合。方法与全局分别由 keep 下标/数据布局过滤。
        codegen::prune_program_declarations(program, link_plan);
        for (const std::string& warning : link_plan.warnings) {
            context.err << "exe: warning: " << warning << "\n";
        }
        context.out << "exe: prune=on " << link_plan.summary() << "\n";
        if (std::getenv("ECXX_STAGE_TRACE") != nullptr &&
            !imported_global_tag_set.empty()) {
            std::size_t globals_kept = 0;
            for (const std::uint32_t tag : imported_global_tag_set) {
                if (link_plan.global_kept(tag)) ++globals_kept;
            }
            std::fprintf(stderr,
                         "stage-trace: imported module globals=%zu kept=%zu "
                         "skipped=%zu\n",
                         imported_global_tag_set.size(), globals_kept,
                         imported_global_tag_set.size() - globals_kept);
        }
        if (link_plan.prune_class_methods) {
            // R15-8：类方法按可达性裁剪的 keep/裁剪统计（便于 A/B）。
            // 该行刻意放在 prune=on 之后，避免影响既有 ` methods=` 解析。
            context.out << "exe: prune-class: class_methods="
                        << link_plan.counts.class_methods_kept << "/"
                        << link_plan.counts.class_methods << " pruned="
                        << (link_plan.counts.class_methods -
                            link_plan.counts.class_methods_kept)
                        << " dynamic_classes="
                        << link_plan.dynamic_class_count
                        << " helper_sites=" << link_plan.dynamic_helper_sites
                        << "\n";
        }
        // R15-5 调试：`ECXX_LAZY_KEEP_DUMP=1` 打印 LinkPlan 保留的方法
        // （限定名，不含 TAG），用于 eager/lazy A/B 的行为对拍。
        if (std::getenv("ECXX_LAZY_KEEP_DUMP") != nullptr) {
            std::unordered_map<std::uint32_t, std::string> owner_names;
            for (const ast::Assembly& assembly : program.assemblies) {
                owner_names.emplace(
                    assembly.tag,
                    std::string(ast::string_at(program, assembly.name)));
            }
            for (const ast::Method& method : program.methods) {
                if (!link_plan.method_tag_kept(method.tag)) continue;
                const auto owner = owner_names.find(method.owner);
                context.err << "lazy-keep: owner="
                            << (owner == owner_names.end() ? std::string()
                                                           : owner->second)
                            << " name="
                            << ast::string_at(program, method.name) << "\n";
            }
        }
        // 常规编译保持安静：可达根/裁剪明细（可达数百行）默认不输出；
        // 需要排查时显式设置 ECXX_PRUNE_DUMP=1 才打印原有明细。
        // 短汇总行 `prune=on <summary>` 与 `prune-class` 统计保留（机器
        // 可读计数），JSON 模式的 stats 也不受影响。
        if (const char* prune_dump = std::getenv("ECXX_PRUNE_DUMP");
            prune_dump != nullptr && std::string_view(prune_dump) == "1") {
            for (const std::string& root : link_plan.roots) {
                context.out << "exe: prune root: " << root << "\n";
            }
            constexpr std::size_t kMaxPruneReport = 20;
            // P4：LinkPlan 只保留前 20 条文本，总数在 removals_total。
            const std::size_t shown = std::min(kMaxPruneReport,
                                               link_plan.removals_total);
            for (std::size_t i = 0;
                 i < shown && i < link_plan.removals.size(); ++i) {
                context.out << "exe: prune removed: " << link_plan.removals[i]
                            << "\n";
            }
            if (link_plan.removals_total > shown) {
                context.out << "exe: prune removed: ... 其余 "
                            << (link_plan.removals_total - shown) << " 条\n";
            }
        }
    } else {
        collect_reachable_epk_refs(program, nullptr, reachable_epk_ref_tags,
                                   reachable_epk_ref_names,
                                   &release_trim_index);
        if (epk_dispatch_auto) {
            for (const bind::ExternalEpkMethod& external :
                 external_epk_methods) {
                if (epk_external_referenced(external, reachable_epk_ref_tags,
                                            reachable_epk_ref_names)) {
                    epk_dispatch = true;
                    break;
                }
            }
        }
        context.out << "exe: prune=off (full emit)\n";
    }
    if (std::getenv("ECXX_STAGE_TRACE") != nullptr) {
        std::fprintf(stderr, "stage-trace: exe-phase link-plan+prune %.1fms\n",
                     exe_phase());
    }
    // ECL 10148：静态编译下，可达代码调用了模块 0x0D 标记为外部易包的
    // 子程序。ECL 的错误位置是调用方（模块/程序集/子程序），不是 EPK
    // 方法；这里只在 caller 能映射到消费者方法且该 TAG 在 LinkPlan 可达
    // 集合内时报错，避免“模块声明了 EPK 方法但从未调用”的误报。
    // 动态/独立编译允许（运行期从 EPK 加载），汇总一条 warning。
    if (!external_epk_calls.empty()) {
        // 静态可达性：消费者可达声明桩 → 对应模块方法（entries）→ 沿模块
        // 内部调用边 BFS。默认配置会整份裁剪 EPK 模块，只有这条路径才能
        // 复现 ECL“模块内部 helper 调用 EPK 方法”的 10148 定位。
        std::unordered_map<std::size_t, std::unordered_set<std::uint32_t>>
            reachable_module_tags;
        if (dynamic_mode == DynamicMode::kStatic && link_plan_active) {
            for (const bind::ModuleEpkReachability& reach :
                 epk_reachability) {
                std::unordered_map<std::uint32_t, std::size_t> index_by_tag;
                index_by_tag.reserve(reach.method_tags.size() * 2 + 1);
                for (std::size_t i = 0; i < reach.method_tags.size(); ++i) {
                    index_by_tag.emplace(reach.method_tags[i], i);
                }
                std::unordered_set<std::uint32_t>& reached =
                    reachable_module_tags[reach.module_index];
                std::vector<std::uint32_t> stack;
                for (const auto& [consumer_tag, module_tag] : reach.entries) {
                    if (!link_plan.method_tag_kept(consumer_tag)) continue;
                    if (reached.insert(module_tag).second) {
                        stack.push_back(module_tag);
                    }
                }
                while (!stack.empty()) {
                    const std::uint32_t tag = stack.back();
                    stack.pop_back();
                    const auto index = index_by_tag.find(tag);
                    if (index == index_by_tag.end()) continue;
                    for (const std::uint32_t callee :
                         reach.callees[index->second]) {
                        if (reached.insert(callee).second) {
                            stack.push_back(callee);
                        }
                    }
                }
            }
        }
        std::size_t reachable_calls = 0;
        std::size_t unresolved_calls = 0;
        for (const bind::ExternalEpkCall& call : external_epk_calls) {
            // 普通/独立编译的汇总告警保持既有口径（只统计模块内部调用
            // 边）；声明桩直达边是本次新增的静态诊断信息。
            if (call.declared_direct &&
                dynamic_mode != DynamicMode::kStatic) {
                continue;
            }
            bool reachable = true;
            if (link_plan_active) {
                const auto module_reached =
                    reachable_module_tags.find(call.module_index);
                reachable =
                    (call.consumer_caller_tag != 0 &&
                     link_plan.method_tag_kept(call.consumer_caller_tag)) ||
                    (module_reached != reachable_module_tags.end() &&
                     module_reached->second.find(call.caller_method_tag) !=
                         module_reached->second.end());
            } else {
                // --no-prune：全量发射，只有能映射到消费者方法的边可证明
                // 可达；无法映射的边保守放行。
                reachable = call.consumer_caller_tag != 0;
            }
            if (!reachable) {
                if (call.consumer_caller_tag == 0) ++unresolved_calls;
                continue;
            }
            ++reachable_calls;
            if (dynamic_mode != DynamicMode::kStatic) continue;
            // ECL 静态编译只打印第一条可达边（模块方法表/调用点顺序），
            // 随后立即失败，不再逐条刷全部可达边。
            context.err << "错误所处位置: 模块:\"" << call.module_name
                        << "\"; 程序集:\"" << call.caller_assembly
                        << "\"; 子程序:\"" << call.caller_method << "\"\n";
            context.err << "错误(10148): 程序调用了处于外部易包中的子程序，"
                           "该方式不支持以静态模式编译。\n";
            return 3;
        }
        if (dynamic_mode == DynamicMode::kStatic) {
            if (unresolved_calls != 0 && !link_plan_active) {
                context.err << "exe: warning: " << unresolved_calls
                            << " 条外部易包调用边无法映射到消费者方法，"
                               "未参与静态检查\n";
            }
        } else {
            // 普通/独立编译的汇总告警保持既有口径：只统计模块内部调用
            // 边；只有声明桩直达边（本次新增）的模块不产生新告警。
            std::size_t internal_edges = 0;
            std::string epk_names;
            for (const bind::ExternalEpkCall& call : external_epk_calls) {
                if (call.declared_direct) continue;
                ++internal_edges;
                if (call.epk_name.empty()) continue;
                if (epk_names.find(call.epk_name) != std::string::npos) {
                    continue;
                }
                if (!epk_names.empty()) epk_names += ",";
                if (epk_names.size() > 120) {
                    epk_names += "…";
                    break;
                }
                epk_names += call.epk_name;
            }
            if (internal_edges != 0) {
                context.err << "exe: warning: 调用了外部易包中的子程序 "
                            << reachable_calls << "/" << internal_edges
                            << " 个（EPK: " << epk_names
                            << "）；当前模式允许，静态编译会报 10148\n";
            }
        }
    }
    // W13c：`.e` 输入的可达方法内伪装代码/非法块/缺循环尾直接报错，
    // 不再进入 codegen（txt 工程由 parse_txt/bind 的容错诊断处理）。
    const std::unordered_set<std::uint32_t> imported_tag_set(
        imported_method_tags.begin(), imported_method_tags.end());
    const std::size_t parse_errors =
        input_is_e
            ? check_e_parse_strict(program, link_plan, link_plan_active,
                                   strict_all, input,
                                   imported_tag_set.empty()
                                       ? nullptr
                                       : &imported_tag_set,
                                   context.err, context.err)
            : 0;
    if (parse_errors != 0) {
        return 3;
    }

    // W24a2 诊断：ECXX_DUMP_EFORM=<前缀> 时把运行期表原样落盘，
    // 便于与 ECL OBJ/参考 eform 对照（不参与正常编译）。
    if (const char* dump = std::getenv("ECXX_DUMP_EFORM");
        dump != nullptr && *dump != '\0' && window_launch.has_window) {
        (void)common::write_all(std::string(dump) + ".eform",
                                window_launch.eform);
        (void)common::write_all(std::string(dump) + ".eform_no_events",
                                window_launch.eform_no_events);
        (void)common::write_all(std::string(dump) + ".typeinfos",
                                window_launch.typeinfos);
        (void)common::write_all(std::string(dump) + ".typeinfos_extra",
                                window_launch.typeinfos_extra);
    }

    // W22a1：动态库不进入静态 libinfos/typeinfos，只在普通/--dynamic/
    // --independent 模式下出现；静态库仍按 W24a1 链接。
    // 批 81（C81-1a）：--independent 的资产表 = krnln 第一 + 按声明顺序
    // 仅打包“程序里存在命令引用”的声明库（prune 前扫描，见上；静态库
    // 条目 extract_only，只解包不加载）；--dynamic 保持原行为（全部声明
    // 动态库、外部定位）。
    std::vector<codegen::DynamicLibrarySpec> dynamic_libraries;
    std::vector<codegen::DynamicCallLibrary> dynamic_call_libraries;
    std::vector<codegen::StaticLibraryInfo> static_only_libraries;
    static_only_libraries.reserve(static_libraries.libraries.size());
    const bool independent_assets =
        dynamic_mode == DynamicMode::kIndependent;
    if (independent_assets) {
        const codegen::StaticLibraryInfo* kernel = nullptr;
        for (const codegen::StaticLibraryInfo& library :
             static_libraries.libraries) {
            if (!library.dynamic) static_only_libraries.push_back(library);
            if (library.is_krnln) kernel = &library;
        }
        if (kernel == nullptr) {
            context.err << kProgramName
                        << ": exe: error: 独立编译找不到核心支持库 krnln"
                           "的元数据\n";
            return 3;
        }
        // 独立打包的运行期文件搜索与编译期元数据共用统一 E 根：`.e`
        // 工程的配置目录 = 父目录；文本工程 = 工程目录本身（与上面
        // load_static_libraries 口径一致）。target 显式目录只追加兜底。
        const std::string runtime_project_dir =
            input_is_e ? project_directory(input) : input;
        const std::vector<std::string> runtime_file_dirs =
            common::support_library_dirs(runtime_project_dir,
                                         target.support_lib_search_dirs);
        RuntimeLibraryFile kernel_file;
        std::string searched_dirs;
        if (!locate_named_runtime_file("krnln", runtime_file_dirs,
                                       kernel_file, searched_dirs)) {
            context.err
                << kProgramName << ": exe: error: 独立编译需要 krnln.fnr 或 "
                   "krnln.fne（搜索目录 "
                << (searched_dirs.empty() ? std::string("(空)")
                                          : searched_dirs)
                << "），未找到；不能生成自包含的独立编译产物\n";
            return 3;
        }
        dynamic_libraries.push_back(
            make_independent_asset(*kernel, kernel_file, true));
        // 2026-12-05：独立 debug 需要核心库 `.fne` 给 spec `GetNewInf`。
        // loader 运行期仍加载 `.fnr`（上面的 kernel 资产）；这里额外打包
        // 同目录 `krnln.fne`（extract-only，不加载、不进 dynamic_call）。
        if (debug_build && kernel_file.file_name != "krnln.fne") {
            RuntimeLibraryFile kernel_fne;
            std::string fne_searched_dirs;
            if (!locate_exact_runtime_file(
                    common::parent_path(kernel_file.path), "krnln.fne",
                    runtime_file_dirs, kernel_fne, fne_searched_dirs)) {
                context.err
                    << kProgramName
                    << ": exe: error: 独立调试需要核心库 krnln.fne（供 spec "
                       "`调试输出` 的 GetNewInf 初始化；搜索目录 "
                    << (fne_searched_dirs.empty() ? std::string("(空)")
                                                  : fne_searched_dirs)
                    << "）。请安装完整易语言核心支持库后重试\n";
                return 3;
            }
            codegen::DynamicLibrarySpec kernel_fne_asset =
                make_independent_asset(*kernel, kernel_fne, true);
            kernel_fne_asset.short_name = "__krnln_fne";
            kernel_fne_asset.file_name = "krnln.fne";
            kernel_fne_asset.resource_name =
                std::string(codegen::kDynamicResourcePrefix) +
                "__krnln_fne_" + kernel_fne.sha8;
            kernel_fne_asset.allow_embedded = true;
            kernel_fne_asset.extract_only = true;
            dynamic_libraries.push_back(std::move(kernel_fne_asset));
        }
        // 资产集合与 ECL `-d` 一致：即使库在 ecxx 侧有 <短名>_static.lib
        // 并被静态链接，引用到的库仍按其运行期文件入包（alpha/spec 实测）；
        // 这类静态库条目标 extract_only，运行期桩只解包不加载。
        for (const codegen::StaticLibraryInfo& library :
             static_libraries.libraries) {
            if (library.is_krnln) continue;
            // 模块 `.ec` 声明/引用的库即使在主工程 AST 里没有命令引用
            // （只有常量或窗口单元类型）也必须打包：模块方法体按库短名
            // 运行期解析，缺文件会在目标机失败。
            const bool module_private =
                module_private_library_names.find(library.short_name) !=
                module_private_library_names.end();
            if (!module_private &&
                referenced_library_names.find(library.short_name) ==
                    referenced_library_names.end()) {
                continue;  // 声明但程序无命令引用：ECL `-d` 不打包
            }
            RuntimeLibraryFile file;
            if (library.dynamic) {
                file = runtime_file_for_dynamic(library);
            } else {
                std::string lib_searched_dirs;
                if (!locate_named_runtime_file(library.short_name,
                                               runtime_file_dirs, file,
                                               lib_searched_dirs)) {
                    context.err << "exe: warning: 独立编译未找到支持库 "
                                << library.short_name
                                << " 的 .fnr/.fne（已静态链接，产物不包含"
                                   "该运行期文件）\n";
                    continue;
                }
            }
            if (file.path.empty() || file.sha256.empty()) {
                context.err << kProgramName
                            << ": exe: error: 独立编译无法定位支持库 "
                            << library.short_name
                            << " 的 .fnr/.fne 运行期文件\n";
                return 3;
            }
            const bool extract_only = !library.dynamic;
            dynamic_libraries.push_back(make_independent_asset(
                library, file, extract_only));
            if (library.dynamic) {
                // W22a2：lib_id 必须与 ecxx_descs[] 的下标一致（独立模式
                // krnln 占 0，动态库排在其后）。
                codegen::DynamicCallLibrary target_library;
                target_library.short_name = library.short_name;
                target_library.path = library.dynamic_path;
                target_library.lib_id = static_cast<std::uint32_t>(
                    dynamic_libraries.size() - 1);
                dynamic_call_libraries.push_back(std::move(target_library));
            }
        }
    } else {
        for (const codegen::StaticLibraryInfo& library :
             static_libraries.libraries) {
            if (!library.dynamic) {
                static_only_libraries.push_back(library);
                continue;
            }
            codegen::DynamicLibrarySpec spec;
            spec.short_name = library.short_name;
            spec.guid = library.guid;
            spec.file_name = library.dynamic_file_name;
            spec.path = library.dynamic_path;
            spec.sha256 = library.dynamic_sha256;
            spec.sha8 = library.dynamic_sha8;
            spec.resource_name = library.dynamic_resource;
            spec.format_version = library.format_version;
            spec.major = library.major;
            spec.minor = library.minor;
            spec.build = library.build;
            spec.command_count = library.dynamic_command_count;
            spec.allow_embedded = false;
            // W22a2：lib_id 必须与 ecxx_descs[] 的下标一致。
            codegen::DynamicCallLibrary target_library;
            target_library.short_name = library.short_name;
            target_library.path = library.dynamic_path;
            target_library.lib_id = static_cast<std::uint32_t>(
                dynamic_libraries.size());
            dynamic_call_libraries.push_back(std::move(target_library));
            dynamic_libraries.push_back(std::move(spec));
        }
    }

    // G2：为消费者直接调用的声明式模块公开方法准备派发目标。
    // 键 = 模块侧 TAG（RefKind::Module 的 ref.tag）；签名取消费者声明桩
    // （方法名/返回/参数类型与 EPK 实现一致）重算 name@GUID。
    std::unordered_map<std::uint32_t, codegen::ExternalEpkDispatch>
        epk_dispatch_map;
    if (epk_dispatch) {
        // 方法名 → 模块侧 TAG。消费者 .e 的 lib=0xFFFE 引用 TAG 不一定
        // 等于模块方法 TAG（IDE 记录空间/声明桩 TAG 不同），因此除了按
        // 模块 TAG 建立映射外，还要按引用名回填实际 ref.tag。
        std::unordered_map<std::string, std::vector<std::uint32_t>>
            epk_targets_by_name;
        for (const bind::ExternalEpkMethod& external :
             external_epk_methods) {
            // ECL 普通编译只发出实际被调方法的 import 键：未被任何可达
            // 方法引用（调用/SubPtr）的外部方法不参与派发表，其签名无法
            // 解析也不得让整个工程失败。
            if (!epk_external_referenced(external, reachable_epk_ref_tags,
                                         reachable_epk_ref_names)) {
                continue;
            }
            const ast::Method* stub = nullptr;
            std::uint32_t stub_index = external.consumer_index;
            if (stub_index < program.methods.size() &&
                program.methods[stub_index].tag == external.consumer_tag) {
                stub = &program.methods[stub_index];
            } else {
                for (std::size_t i = 0; i < program.methods.size(); ++i) {
                    if (program.methods[i].tag == external.consumer_tag) {
                        stub = &program.methods[i];
                        stub_index = static_cast<std::uint32_t>(i);
                        break;
                    }
                }
            }
            if (stub == nullptr) {
                context.err << kProgramName << ": exe: epk-dispatch: 找不到"
                            << "方法 \"" << external.method_name
                            << "\" 的消费者声明桩（TAG "
                            << external.consumer_tag << "）\n";
                return 3;
            }
            // 真实 IDE 工程的模块声明桩名是 `__ecmodN_m_<TAG>` 匿名占位，
            // EPK export 键必须用模块实现的公开方法名（签名仍取声明桩，
            // 其返回/参数类型已由模块导入重映射到消费者空间）。
            auto key = codegen::epk_export_key_utf8(
                program, *stub, external.method_name);
            if (!key.ok()) {
                context.err << kProgramName << ": exe: epk-dispatch: 方法 \""
                            << external.method_name << "\" 签名哈希失败: "
                            << key.status().to_string() << "\n";
                return 3;
            }
            // 消费者 import 键对齐 ECL：`UPPER(EPK名).method@GUID`
            // （EPK 内部 export 键仍是 `method@GUID`，运行期桩查找时去前缀）。
            std::string import_key = external.epk_name;
            for (char& ch : import_key) {
                if (ch >= 'a' && ch <= 'z') {
                    ch = static_cast<char>(ch - 'a' + 'A');
                }
            }
            import_key.push_back('.');
            import_key += key.take();
            codegen::ExternalEpkDispatch target;
            target.epk_name = external.epk_name;
            target.key_utf8 = std::move(import_key);
            target.consumer_tag = external.consumer_tag;
            target.consumer_index = stub_index;
            if (!external.method_name.empty()) {
                epk_targets_by_name[external.method_name].push_back(
                    external.module_tag);
            }
            // 同一目标同时按模块 TAG 与消费者声明桩 TAG 登记：`.e` 消费者
            // 的模块引用用前者，txt 绑定后的方法引用用后者。
            if (external.consumer_tag != 0 &&
                epk_dispatch_map.find(external.consumer_tag) ==
                    epk_dispatch_map.end()) {
                epk_dispatch_map.emplace(external.consumer_tag, target);
            }
            epk_dispatch_map.emplace(external.module_tag, std::move(target));
        }
        // 回填消费者实际 ref.tag（优先唯一同名目标）。
        std::size_t name_mapped = 0;
        for (const ast::Ref& ref : program.arena.refs) {
            if (ref.kind != ast::RefKind::Module || ref.bound == 0 ||
                ref.tag == 0) {
                continue;
            }
            if (epk_dispatch_map.find(ref.tag) != epk_dispatch_map.end()) {
                continue;
            }
            const std::string name(ast::string_at(program, ref.name));
            const auto found = epk_targets_by_name.find(name);
            if (found == epk_targets_by_name.end() ||
                found->second.size() != 1) {
                continue;
            }
            const auto target = epk_dispatch_map.find(found->second.front());
            if (target == epk_dispatch_map.end()) continue;
            epk_dispatch_map.emplace(ref.tag, target->second);
            ++name_mapped;
        }
        if (!epk_dispatch_map.empty()) {
            context.out << "exe: epk-dispatch=on targets="
                        << epk_dispatch_map.size();
            if (name_mapped != 0) {
                context.out << " name_mapped=" << name_mapped;
            }
            context.out << "\n";
        } else if (epk_dispatch_explicit && !external_epk_methods.empty()) {
            // C39-3：显式请求派发、工程声明了模块、但没有可达外部方法。
            // 仍链接运行期桩并挂接 658/659（ECL 的载入名/启动桩语义）；
            // 不启用方法派发（空表），本地方法码保持普通 ABI。
            epk_runtime_enabled = true;
            context.out << "exe: epk-dispatch=on targets=0 (load-only)\n";
        } else {
            // 没有任何可达外部方法：不启用派发、不链接运行期桩，产物与
            // 纯本地工程一致。
            epk_dispatch = false;
            context.out << "exe: epk-dispatch=off (no reachable targets)\n";
        }
    } else if (!external_epk_methods.empty() &&
               dynamic_mode != DynamicMode::kStatic) {
        // R17-5b：流程早期就没有可达外部方法（典型：唯一调用点位于发布版
        // 删除命令的子树里，例如 `输出调试文本(add(2,3))`）。与 ECL 一致
        // 不启用派发；输出一行固定口径便于验收/诊断。
        context.out << "exe: epk-dispatch=off (no reachable targets)\n";
    }
    // R12-10c：显式关闭派发后，可达代码调用外部易包方法不得静默落成本地
    // 19B 空桩（ECL 会运行期派发/报错）。这是编译期硬错误。
    if (!epk_dispatch && epk_dispatch_disabled &&
        !external_epk_methods.empty()) {
        std::size_t referenced = 0;
        std::string first_target;
        for (const bind::ExternalEpkMethod& external :
             external_epk_methods) {
            if (!epk_external_referenced(external, reachable_epk_ref_tags,
                                         reachable_epk_ref_names)) {
                continue;
            }
            ++referenced;
            if (first_target.empty()) {
                first_target = external.epk_name + "." +
                               external.method_name;
            }
        }
        if (referenced != 0) {
            context.err << kProgramName
                        << ": exe: EPK 派发被显式关闭，但可达代码调用了外部"
                           "易包方法；请移除 --no-epk-dispatch";
            if (!first_target.empty()) {
                context.err << "（如 " << first_target << "）";
            }
            context.err << "\n";
            return 3;
        }
    }
    // R12-10c：模块公开方法只有 19B 声明桩且没有 0x0D 外部易包标记：可达
    // 调用必须编译期报错，绝不静默调用本地空实现。
    for (const bind::UnimplementedModuleMethod& method :
         unimplemented_module_methods) {
        const bool reachable =
            (method.consumer_tag != 0 &&
             reachable_epk_ref_tags.find(method.consumer_tag) !=
                 reachable_epk_ref_tags.end()) ||
            (method.module_tag != 0 &&
             reachable_epk_ref_tags.find(method.module_tag) !=
                 reachable_epk_ref_tags.end()) ||
            (!method.method_name.empty() &&
             reachable_epk_ref_names.find(method.method_name) !=
                 reachable_epk_ref_names.end());
        if (!reachable) continue;
        context.err << kProgramName << ": exe: 模块方法「"
                    << method.method_name
                    << "」无实现体且未声明为外部易包";
        if (!method.module_name.empty()) {
            context.err << "（模块 " << method.module_name << "）";
        }
        context.err << "\n";
        return 3;
    }
    codegen::ProgramObjectOptions options;
    // W18：krnln 静态库命令（标准输出/调试输出等 reserved==0）生成真实
    // 调用；仍不支持的语句/命令继续报 "codegen not implemented"（退出 6）。
    options.skip_call_statements = false;
    options.epk_dispatch = epk_dispatch ? &epk_dispatch_map : nullptr;
    options.epk_runtime_enabled = epk_runtime_enabled;
    // C9-3：EPK 返回跨库实例安全闸的静态链接库集合。只有静态链入的库
    // 会与 EPK 侧动态 .fne 实例分叉；krnln 的 help 向量直接复用宿主的
    // 静态 _krnl_* 实例（epk_runtime_stub），不存在分叉，故排除。
    std::unordered_set<std::string> static_library_short_names;
    for (const codegen::StaticLibraryInfo& library : static_only_libraries) {
        if (library.dynamic) continue;
        if (library.short_name == "krnln") continue;
        static_library_short_names.insert(library.short_name);
    }
    options.static_library_short_names =
        static_library_short_names.empty() ? nullptr
                                           : &static_library_short_names;
    // W23a：窗口工程。取第一个窗口作为启动窗口（窗口顺序即资源段顺序）。
    // 窗口统一使用核心库（krnln）后端；无窗口工程不会调用它。
    options.windows = std::move(window_refs);
    options.window_image =
        window_launch.has_window ? &window_launch : nullptr;
    options.window_backend = window_backend;
    options.libraries = static_only_libraries;
    options.dynamic_libraries = std::move(dynamic_call_libraries);
    options.dynamic_loader_entry = !dynamic_libraries.empty();
    options.head0 = head0;
    options.link_plan = link_plan_active ? &link_plan : nullptr;
    options.prune_methods = link_plan_active || !no_prune;
    // W37-P0：调试版语义（调试命令不裁剪、是否为调试版=真、临时子程序编译）。
    options.debug_build = debug_build;
    // --debug-build：收集语句范围写 `<out>.ecxxmap.json`；仅文本工程在
    // 语句入口记录预格式化源码位置，错误管理回调直接打印。`.e` 输入没有
    // SourceLoc，保持 0（与 ECL 一样只有 tag+offset）。
    options.debug_map = debug_build;
    options.debug_locations = debug_build && !input_is_e;
    // 批 74/80：DLL 工程模板（___eapp_info+4=1、_DllMain@12、导出 thunk）。
    // 批 80 动态 DLL 不生成 COFF 模板/thunk：LinkImage 发射器自带 DLL
    // 启动桩与导出 thunk。
    options.dll_output = dll_project && !dll_dynamic;
    // B104/T5：默认动态/独立 DLL 的全局析构延迟到 loader detach（FreeLibrary）
    // 执行；启动方法不内联析构，ProgramObject 生成 cleanup 片段由启动桩
    // 返回值注册。`--static` DLL 走 COFF 链路，不受影响。
    options.link_image_dll = dll_project && dll_dynamic;
    // W36b：静态 DLL 默认 VC6 → `_DllMain@12` 由 MFC dllmodul.obj 提供，
    // 本 OBJ 不再定义（否则 LNK2005）。显式 VC2010 profile 保留旧入口。
    options.emit_custom_dllmain =
        target.linker_family != link::LinkerFamily::kVc6;
    // B98-R6：ECL exe 启动桩在模块 `_启动子程序` 之前调用生成的全局/
    // 程序集初始化方法（c_order3/c_order4 实测）。默认/独立/`--static`
    // 统一生成 eager init 片段；DLL（动态/静态）保持原行为。
    options.eager_global_init = !dll_project;
    if (!dll_dynamic) {
        options.dll_exports = dll_export_specs;
    }
    // 批 80/81/86：动态 DLL、独立 exe 与默认/`--dynamic` exe 的方法码走
    // CallAbi::kLinkImage（help 向量）并保留 LinkImage 视图
    // （code/const/var/重定位）。
    // LinkImage 库表 = 完整工程库表（krnln 恒第一 + .e/模块声明的全部库，
    // 含“没有被命令引用”的库）。ECL 产物实测（`tmp/jd-run/jd-ecl.exe`
    // 支持库描述串 26 项、eform 控件类型码高字按该表定位）保留完整表：
    // 窗口单元的控件类型码高 16 位 = 库表下标 + 1，裁剪任一库都会让后续
    // 库下标整体前移，控件类型解析到错误的库（接单系统主窗口 0x000D0001
    // = 库#12 ExtMenu，裁剪后落到 TaskDialog_Ex，CreateWin 直接失败、窗口
    // 创建事件不派发）。因此这里不再按“命令引用”裁剪；未使用的库由 krnln
    // 在首次需要（如创建该库的控件）时按描述表按需加载。
    std::vector<std::string> link_image_library_names;
    std::vector<codegen::StaticLibraryInfo> link_image_libraries_info;
    if (dll_dynamic || link_image_exe) {
        options.export_link_image_data = true;
        link_image_libraries_info.reserve(
            static_libraries.libraries.size());
        link_image_library_names.reserve(static_libraries.libraries.size());
        for (const codegen::StaticLibraryInfo& library :
             static_libraries.libraries) {
            link_image_library_names.push_back(library.short_name);
            link_image_libraries_info.push_back(library);
        }
        options.link_image_libraries = &link_image_library_names;
    }
    // `--debug-build`：工程声明 spec 时，LinkImage loader 进入 krnln 前
    // 调一次 spec GetNewInf（`调试输出` 的函数表初始化）。发布版/无 spec
    // 工程不发射该调用，产物字节不变。
    const bool link_image_has_spec =
        std::find(link_image_library_names.begin(),
                  link_image_library_names.end(),
                  std::string_view("spec")) != link_image_library_names.end();
    // C10-3 / 批 101c：默认 ECL 行为；strict = 正确 ABI。
    options.strict_all_return = strict_all_return;
    // 窗口方法 codegen 失败默认硬错误（所有编译模式一致）；只有
    // “外部数据陈旧”保留 warning + 空实现，见 program_object.cpp。
    // 方案 B：0x0C 导入方法集合，供 codegen 识别 ECL 不急切校验的
    // 导入类方法（reachability-parity-plan.md §3）。
    options.imported_method_tags =
        imported_tag_set.empty() ? nullptr : &imported_tag_set;
    // C18-7：exe 启动桩在消费者启动方法前按 0x0C 顺序调用直接模块的
    // `_启动子程序`（ECL 实测；不递归依赖模块）。
    options.module_startup_tags = module_startup_tags;
    auto generated = codegen::generate_program_object(program, options);
    codegen::trace_peak_memory("exe.generate");
    if (std::getenv("ECXX_STAGE_TRACE") != nullptr) {
        std::fprintf(stderr, "stage-trace: exe-phase codegen %.1fms\n",
                     exe_phase());
    }
    // 窗口启动/事件/普通方法 codegen 失败在 generate_program_object 内直接
    // 硬错误（只有“外部数据陈旧”降级为 warning + 空实现）。这里返回
    // 失败状态，调用方不写 exe。
    if (!generated.ok()) {
        context.err << kProgramName << ": exe: "
                    << generated.status().to_string() << "\n";
        return status_is_codegen_not_implemented(generated.status()) ? 6 : 3;
    }
    codegen::ProgramObject& object = generated.value();
    if (const char* dump = std::getenv("ECXX_DUMP_ECODE");
        dump != nullptr && *dump != '\0' && !object.code.empty()) {
        (void)common::write_all(dump, object.code);
    }
    for (const std::string& warning : object.warnings) {
        context.err << "exe: warning: " << warning << "\n";
    }
    // 诊断（默认关闭）：ECXX_DIAG_EPK_DIR 下每个 .epk 的库描述表/import
    // 绑定与宿主 LinkImage 库表、import 键逐项对齐。缺库或导出键缺失在
    // 运行期表现为 NULL 描述符 AV / “无法找到子程序”，这里提前硬报错。
    {
        const std::string epk_dir = env_utf8(L"ECXX_DIAG_EPK_DIR");
        if (!epk_dir.empty()) {
            if (auto status = audit_epk_directory(
                    epk_dir, static_libraries.libraries,
                    &object.epk_import_keys, context.err);
                !status.ok()) {
                context.err << kProgramName << ": exe: "
                            << status.to_string() << "\n";
                return 3;
            }
        }
    }
    if (window_launch.skipped_events != 0) {
        context.err << "exe: warning: 窗口事件跳过 "
                    << window_launch.skipped_events
                    << " 条（目标/方法未解析）\n";
    }

    // ---- 批 80（C80-1）：动态 DLL = LinkImage + loader DLL ----
    // 不经过 link.exe；导出的公开方法由 LinkImage 内的 stdcall thunk 承接，
    // PE 外壳惰性加载 krnln.fnr/.fne（ECL 默认 DLL 同构）。
    if (dll_dynamic) {
        std::string output_directory;
        if (auto status = ensure_parent_directory(exe_path, output_directory);
            !status.ok()) {
            context.err << kProgramName << ": exe: " << status.to_string()
                        << "\n";
            return 5;
        }
        codegen::LinkImageOptions image_options;
        image_options.dll = true;
        image_options.libraries = static_libraries.libraries;
        image_options.dll_exports = dll_export_specs;
        // 批 98：0x0C 模块 +0x34 种子（仅全部 fresh 时精确对齐 ECL）。
        image_options.modules = link_modules;
        // 批 98（T18-A）：独立/动态 DLL 的 `--debug-build` 与非 DLL 一致：
        // 启动桩安装 krnln 642（回调 197 输出、非模态）。发布版置 false，
        // 产物字节不变。
        image_options.debug_build = debug_build;
        auto image =
            codegen::emit_link_image(program, object, image_options);
        if (!image.ok()) {
            context.err << kProgramName << ": exe: "
                        << image.status().to_string() << "\n";
            return 3;
        }
        for (const std::string& warning :
             image.value().summary.warnings) {
            context.err << "exe: warning: " << warning << "\n";
        }
        codegen::LoaderDllOptions loader_options;
        loader_options.image_base = 0x10000000;
        loader_options.exports.reserve(
            image.value().summary.dll_exports.size());
        for (const codegen::LinkImageDllExport& item :
             image.value().summary.dll_exports) {
            codegen::LoaderDllExport export_item;
            export_item.name_gbk = item.name_gbk;
            export_item.code_offset = item.code_offset;
            loader_options.exports.push_back(std::move(export_item));
        }
        const bool dll_independent =
            dynamic_mode == DynamicMode::kIndependent;
        // 批 86（C86-0b）同口径：默认（动态）loader 的失败路径在
        // --debug-build 下也走 stderr（不弹模态），故两种 DLL 模式都要传。
        loader_options.debug_build = debug_build;
        if (dll_independent) {
            // 批 81（C81-2）：资产集合/顺序与独立 exe 一致（krnln 第一 +
            // 按声明序的引用库）；DllMain 保存自身 HMODULE，首次导出调用
            // 解包到 %TEMP%\<outlibdir>。
            if (dynamic_libraries.empty()) {
                context.err << kProgramName
                            << ": exe: error: 独立编译 DLL 缺少内嵌资产\n";
                return 3;
            }
            loader_options.independent = true;
            loader_options.outlib_dir = outlibdir;
            loader_options.kernel_file_name =
                dynamic_libraries.front().file_name;
            loader_options.assets.reserve(dynamic_libraries.size());
            for (const codegen::DynamicLibrarySpec& library :
                 dynamic_libraries) {
                codegen::LoaderDllAsset asset;
                asset.resource_name = library.resource_name;
                asset.file_name = library.file_name;
                loader_options.assets.push_back(std::move(asset));
            }
        }
        auto dll = codegen::emit_loader_dll(image.value().bytes,
                                            loader_options);
        if (!dll.ok()) {
            context.err << kProgramName << ": exe: "
                        << dll.status().to_string() << "\n";
            return 3;
        }
        if (auto status =
                common::write_all(exe_path, dll.value().bytes);
            !status.ok()) {
            context.err << kProgramName << ": exe: 写入 DLL 失败: "
                        << status.to_string() << "\n";
            (void)common::remove_file(exe_path);
            return 3;
        }
        if (dll_independent) {
            auto embedded = codegen::embed_loader_dll_resources(
                exe_path, dynamic_libraries);
            if (!embedded.ok()) {
                context.err << kProgramName << ": exe: "
                            << embedded.to_string() << "\n";
                (void)common::remove_file(exe_path);
                return 3;
            }
        }
        // T4：ECL 默认/独立 DLL 的 .rsrc 含 RT_VERSION id 1 / lang 2052
        // （RT_STRING 缺本机黄金，暂不写，见 docs/backlog.md）。独立 DLL 在
        // RT_RCDATA 之后再次 BeginUpdateResourceW(FALSE) 只增改自身条目，
        // 不清空内嵌库资产（b104b 自测实测）。--static DLL 走 COFF 链接 +
        // embed_window_resources，不在此路径。
        {
            auto version_resources =
                window::embed_dll_resources(exe_path, window_version);
            if (!version_resources.ok()) {
                context.err << kProgramName << ": exe: warning: "
                            << version_resources.status().to_string() << "\n";
            } else {
                context.out << "exe: resources=version="
                            << (version_resources.value().version ? 1 : 0)
                            << " version_bytes="
                            << version_resources.value().version_bytes << "\n";
            }
        }
        context.out << "exe: dll="
                    << (dll_independent ? "independent" : "dynamic")
                    << " exports=" << loader_options.exports.size()
                    << " names=";
        for (std::size_t i = 0; i < dll_export_specs.size(); ++i) {
            if (i != 0) context.out << ',';
            context.out << dll_export_specs[i].name;
        }
        context.out << " image=" << image.value().bytes.size()
                    << " file=" << dll.value().bytes.size()
                    << " subsystem=windows\n";
        if (dll_independent) {
            context.out << "exe: outlibdir=" << outlibdir << "\n";
            context.out << "exe: embedded=";
            for (std::size_t i = 0; i < dynamic_libraries.size(); ++i) {
                if (i != 0) context.out << ',';
                context.out << dynamic_libraries[i].resource_name;
            }
            context.out << "\n";
        }
        context.out << "exe: exe=" << exe_path << "\n";
        write_debug_map_sidecar(context, program, object, exe_path,
                                debug_build, input_is_e, input);
        return 0;
    }

    // ---- 批 81（C81-1b）：独立编译 exe = ECL `-d` 同构 LinkImage + loader ----
    // 产物不再链接 krnln_static.lib：loader 解包内嵌 RT_RCDATA 到
    // %TEMP%\<outlibdir>，LoadLibraryW(krnln)，GetNewSock(1000) 后跳
    // LinkImage（ImageBase 0x400000，LinkImage VA 0x409000）。
    if (link_image_exe) {
        std::string output_directory;
        if (auto status = ensure_parent_directory(exe_path, output_directory);
            !status.ok()) {
            context.err << kProgramName << ": exe: " << status.to_string()
                        << "\n";
            return 5;
        }
        if (independent_exe && dynamic_libraries.empty()) {
            context.err << kProgramName
                        << ": exe: error: 独立编译缺少内嵌资产\n";
            return 3;
        }
        codegen::LinkImageOptions image_options;
        image_options.libraries = link_image_libraries_info;
        // 批 98（b98 §A）：0x0C 模块 +0x34 种子。
        image_options.modules = link_modules;
        // ECL 默认与 `-d` 的启动桩都以 MExitProcess(0) 有序退出
        // （动态库 cleanup/notify）。
        image_options.exit_process = true;
        // 批 86（C86-0b）：调试版自动安装 642 错误提示管理（非模态）。
        // 默认 false；发布版产物逐字节不变。
        image_options.debug_build = debug_build;
        auto image =
            codegen::emit_link_image(program, object, image_options);
        if (!image.ok()) {
            context.err << kProgramName << ": exe: "
                        << image.status().to_string() << "\n";
            return 3;
        }
        for (const std::string& warning :
             image.value().summary.warnings) {
            context.err << "exe: warning: " << warning << "\n";
        }
        codegen::LoaderExeOptions loader_options;
        loader_options.image_base = 0x400000;
        // ECL 默认 loader 的 LinkImage 在 .data 固定 RVA 0x3000；
        // `-d` 独立 loader 为 0x9000（ImageBase 0x400000）。
        loader_options.image_rva = independent_exe ? 0x9000 : 0x3000;
        // 程序类型 0 = Windows/GUI；其余按 console（与 R17-5a 一致）。
        // --debug-build 强制 console 子系统（窗口工程 console+窗口并存），
        // 使 stdout/stderr 与 DBWIN 转发的调试输出可见。
        loader_options.subsystem =
            (program_type == 0 && !debug_build) ? 2 : 3;
        loader_options.independent = independent_exe;
        // 默认：exe 目录 krnln.fnr → 注册表 Path\krnln.fne（ECL 行为）。
        loader_options.registry_fallback = true;
        loader_options.debug_build = debug_build;
        loader_options.init_spec = debug_build && link_image_has_spec;
        // 独立 loader 的 .text 只有 4KB；krnln 197 已改同步 stdout，
        // 不再合并 DBWIN 桩（默认 loader 仍保留，转发第三方库 ODS）。
        loader_options.dbwin_forward = !independent_exe;
        if (independent_exe) {
            loader_options.outlib_dir = outlibdir;
            loader_options.kernel_file_name =
                dynamic_libraries.front().file_name;
            loader_options.assets.reserve(dynamic_libraries.size());
            for (const codegen::DynamicLibrarySpec& library :
                 dynamic_libraries) {
                codegen::LoaderDllAsset asset;
                asset.resource_name = library.resource_name;
                asset.file_name = library.file_name;
                loader_options.assets.push_back(std::move(asset));
            }
        }
        auto exe = codegen::emit_loader_exe(image.value().bytes,
                                            loader_options);
        if (!exe.ok()) {
            context.err << kProgramName << ": exe: "
                        << exe.status().to_string() << "\n";
            return 3;
        }
        if (auto status = common::write_all(exe_path, exe.value().bytes);
            !status.ok()) {
            context.err << kProgramName << ": exe: 写入 exe 失败: "
                        << status.to_string() << "\n";
            (void)common::remove_file(exe_path);
            return 3;
        }
        if (independent_exe) {
            auto embedded = codegen::embed_loader_dll_resources(
                exe_path, dynamic_libraries);
            if (!embedded.ok()) {
                context.err << kProgramName << ": exe: "
                            << embedded.to_string() << "\n";
                (void)common::remove_file(exe_path);
                return 3;
            }
        }
        // 批 83（C83-1）：ECL `-d` 的 `.rsrc` 与默认 exe 相同（图标/清单/
        // 版本），在此追加。两次 BeginUpdateResourceW(FALSE) 只增改各自
        // 条目的资源，RT_RCDATA 库资产与窗口资源互不清空。失败只告警，
        // 不删除已生成 exe（默认通路同口径）。
        // LinkImage（默认/`--dynamic`/`--independent`）不合并静态库资源，
        // 运行期加载官方 krnln.fnr：其默认图标链按固定数字组 129 从主 exe
        // 取资源，因此这里必须写 129 + RT_ICON 从 1 起 + lang 2052，才能让
        // 窗口 WM_GETICON 非空（ECL 默认/`-d` 实测同布局，见
        // docs/reference/client-window-icon.md）。
        auto window_resources = window::embed_window_resources(
            exe_path, program_icon, window_version,
            window::GroupIconLayout::link_image());
        if (!window_resources.ok()) {
            context.err << "exe: warning: "
                        << window_resources.status().to_string() << "\n";
        } else {
            context.out << "exe: resources=icons:"
                        << window_resources.value().icon_count << " bytes="
                        << window_resources.value().icon_bytes << " default="
                        << (window_resources.value().used_default_icon ? 1 : 0)
                        << " manifest="
                        << (window_resources.value().manifest ? 1 : 0)
                        << " version="
                        << (window_resources.value().version ? 1 : 0)
                        << " version_bytes="
                        << window_resources.value().version_bytes << "\n";
        }
        context.out << "exe: startup=" << object.startup_method
                    << " ecode=" << object.method_code_size
                    << " region=" << object.ecode_region_size
                    << " startup_offset=" << object.startup_offset
                    << " methods=" << object.method_count
                    << " user_calls=" << object.user_calls
                    << " recursive_calls=" << object.recursive_calls
                    << " calls=" << object.library_calls
                    << " dynamic_calls=" << object.dynamic_calls
                    << " dynamic_text=" << object.dynamic_text_calls
                    << " texts=" << object.text_constant_count << "\n";
        if (window_launch.has_window) {
            std::size_t eform_windows = 0;
            if (window_launch.eform.size() >= 4) {
                eform_windows =
                    static_cast<std::size_t>(window_launch.eform[0]) |
                    (static_cast<std::size_t>(window_launch.eform[1]) << 8) |
                    (static_cast<std::size_t>(window_launch.eform[2]) << 16) |
                    (static_cast<std::size_t>(window_launch.eform[3]) << 24);
                eform_windows /= 8;
            }
            context.out << "exe: window=" << window_launch.name << " tag=0x"
                        << std::hex << std::uppercase
                        << window_launch.object_tag << std::dec
                        << " windows=" << eform_windows
                        << " eform=" << window_launch.eform.size()
                        << " controls=" << window_launch.control_count
                        << " menus=" << window_launch.menu_count
                        << " events=" << window_launch.event_count
                        << " subsystem="
                        << (debug_build ? "console" : "windows") << "\n";
        } else if (program_type == 0) {
            // 无窗口的 GUI 工程（程序类型 0）同样以 WINDOWS 子系统运行；
            // --debug-build 例外（强制 console）。
            context.out << "exe: subsystem="
                        << (debug_build ? "console" : "windows") << "\n";
        }
        if (independent_exe) {
            context.out << "exe: independent image="
                        << image.value().bytes.size()
                        << " file=" << exe.value().bytes.size()
                        << " subsystem="
                        << (loader_options.subsystem == 2 ? "windows"
                                                          : "console")
                        << "\n";
            context.out << "exe: outlibdir=" << outlibdir << "\n";
            context.out << "exe: embedded=";
            for (std::size_t i = 0; i < dynamic_libraries.size(); ++i) {
                if (i != 0) context.out << ',';
                context.out << dynamic_libraries[i].resource_name;
            }
            context.out << "\n";
        } else {
            context.out << "exe: default image=" << image.value().bytes.size()
                        << " file=" << exe.value().bytes.size()
                        << " subsystem="
                        << (loader_options.subsystem == 2 ? "windows"
                                                          : "console")
                        << "\n";
        }
        // LinkImage 库表短名（krnln 第一，声明序，仅含程序引用到的库）。
        context.out << "exe: dynamic_libs=";
        for (std::size_t i = 0; i < link_image_library_names.size(); ++i) {
            if (i != 0) context.out << ',';
            context.out << link_image_library_names[i];
        }
        context.out << "\n";
        if (debug_build) context.out << "exe: debug_build=on\n";
        context.out << "exe: exe=" << exe_path << "\n";
        context.out << "exe: total=" << std::fixed << std::setprecision(3)
                    << elapsed_ms(start, std::chrono::steady_clock::now())
                    << "ms\n";
        write_debug_map_sidecar(context, program, object, exe_path,
                                debug_build, input_is_e, input);
        return 0;
    }

    std::string output_directory;
    if (auto status = ensure_parent_directory(exe_path, output_directory);
        !status.ok()) {
        context.err << kProgramName << ": exe: " << status.to_string() << "\n";
        return 5;
    }

    const std::string temp = unique_temp_directory();
    if (temp.empty()) {
        context.err << kProgramName << ": exe: 无法创建临时目录\n";
        return 3;
    }
    const std::string object_path = common::path_join(temp, "app.obj");
    const std::string log_path = common::path_join(temp, "link.log");
    if (auto status = common::write_all(object_path, object.object);
        !status.ok()) {
        context.err << kProgramName << ": exe: 写入 OBJ 失败: "
                    << status.to_string() << "\n";
        (void)common::remove_file(object_path);
        remove_temp_directory(temp);
        return 3;
    }

    // W25 Phase 2：合并后的库资源可能已含 RT_ICON；工程图标的起始 id
    // 默认 3（krnln 固定占用 1/2），合并成功后按库资源最大 id 上调。
    std::uint16_t window_icon_id_base = 3;
    link::LinkRequest request;
    request.object_path = object_path;
    request.output_path = exe_path;
    request.log_path = log_path;
    // W31b：链接器路径/库目录/系统库/架构全部来自目标 profile。
    request.paths = link::make_link_paths(target);
    // W36b：默认 VC6 已是 VC6 库序，旧 VC2010→VC6 CRT 兼容重试仅在显式
    // VC2010 profile 下启用。
    request.allow_vc6_compat =
        target.linker_family == link::LinkerFamily::kVc2010 &&
        target.vc6_compat.enabled;
    request.force_mfc_dllmain =
        dll_project && target.linker_family == link::LinkerFamily::kVc6 &&
        target.dll_force_mfc_dllmain;
    // 批 74：DLL 链接参数（-DLL/-SUBSYSTEM:WINDOWS/-BASE，无 -ENTRY）与
    // 导出。默认 VC6 / `dll_use_def_file` 时导出统一走 `.def`（GBK 裸名），
    // 不再发 `/EXPORT:名=符号`（VC6 对 stdcall 装饰名语义不同，且同时给出
    // 会重复导出）。
    if (dll_project) {
        request.dll = true;
        request.exports.reserve(object.exports.size());
        for (const codegen::ProgramObject::ProgramExport& entry :
             object.exports) {
            link::LinkExport item;
            item.name = entry.name;
            item.symbol = entry.symbol;
            request.exports.push_back(std::move(item));
        }
        if (target.dll_use_def_file && !object.exports.empty()) {
            std::string def_text = "EXPORTS\r\n";
            for (const codegen::ProgramObject::ProgramExport& entry :
                 object.exports) {
                auto gbk = common::utf8_to_gbk(entry.name);
                if (!gbk.ok()) {
                    context.err << kProgramName << ": exe: 导出名 \""
                                << entry.name << "\" 转 GBK 失败: "
                                << gbk.status().to_string() << "\n";
                    remove_temp_directory(temp);
                    return 3;
                }
                // 外部 GBK 名 = 本 OBJ 的导出 thunk 符号（ecxx_exp_N）。
                // `.def` 裸名会让 VC6 按 C 修饰规则找 `_<name>`，而 thunk
                // 符号无前导下划线，必须显式给出内部名。
                def_text.push_back('\t');
                def_text.append(gbk.value());
                def_text.push_back('=');
                def_text.append(entry.symbol);
                def_text.append("\r\n");
            }
            const std::string def_path =
                common::path_join(temp, "app.def");
            if (auto status = common::write_all(
                    def_path,
                    std::span<const std::uint8_t>(
                        reinterpret_cast<const std::uint8_t*>(def_text.data()),
                        def_text.size()));
                !status.ok()) {
                context.err << kProgramName << ": exe: 写入 .def 失败: "
                            << status.to_string() << "\n";
                remove_temp_directory(temp);
                return 3;
            }
            request.def_path = def_path;
            context.out << "exe: def=" << common::file_name(def_path)
                        << " exports=" << object.exports.size() << "\n";
        }
    }
    // G2：--epk-dispatch 时加入 EPK 运行期桩 OBJ（加载/注册表/派发器）。
    // C39-3：显式请求 + 仅载入场景（load-only）也链接桩与命令表。
    if (epk_dispatch || epk_runtime_enabled) {
        const std::string runtime_object =
            common::path_join(temp, "epk_runtime.obj");
        auto runtime = codegen::compile_epk_runtime(runtime_object);
        if (!runtime.ok()) {
            context.err << kProgramName << ": exe: "
                        << runtime.status().to_string() << "\n";
            remove_temp_directory(temp);
            return 3;
        }
        request.extra_objects.push_back(runtime.value());
        context.out << "exe: epk_runtime="
                    << common::file_name(runtime.value()) << "\n";
        // G3：krnln 运行期命令表（help+0x0c）。表项来自本机 krnln.fne
        // 元数据 + krnln_static.lib 符号，随 app.obj 一起链接。
        const std::string table_object =
            common::path_join(temp, "epk_krnln_table.obj");
        auto table =
            codegen::compile_epk_krnln_table(table_object, debug_build);
        if (!table.ok()) {
            context.err << kProgramName << ": exe: "
                        << table.status().to_string() << "\n";
            remove_temp_directory(temp);
            return 3;
        }
        request.extra_objects.push_back(table.value());
        context.out << "exe: epk_krnln_table="
                    << common::file_name(table.value()) << "\n";
    }
    // W37-P1：调试版无论动态/静态/独立模式都链接调试运行期桩
    // （输出改道 + 错误管理器 + UEF）。发布版不生成、不链接。
    if (debug_build) {
        const std::string runtime_object =
            common::path_join(temp, "debug_runtime.obj");
        auto runtime = codegen::compile_debug_runtime(runtime_object);
        if (!runtime.ok()) {
            context.err << kProgramName << ": exe: "
                        << runtime.status().to_string() << "\n";
            remove_temp_directory(temp);
            return 3;
        }
        request.extra_objects.push_back(runtime.value());
        context.out << "exe: debug_runtime="
                    << common::file_name(runtime.value()) << "\n";
    }
    // W22a1：有动态库时生成运行期桩 OBJ，与主 OBJ 一起链接。
    if (!dynamic_libraries.empty()) {
        const std::string runtime_object = common::path_join(
            temp, target.runtime_stub.object_name);
        codegen::DynamicStubOptions stub_options;
        if (dynamic_mode == DynamicMode::kIndependent) {
            stub_options.independent = true;
            const auto wide = common::utf8_to_wide(outlibdir);
            if (!wide.ok()) {
                context.err << kProgramName
                            << ": exe: error: 独立编译解包目录名转换失败\n";
                remove_temp_directory(temp);
                return 3;
            }
            stub_options.outlib_dir = wide.value();
            stub_options.debug_build = debug_build;
        }
        auto runtime = codegen::compile_dynamic_runtime(
            dynamic_libraries, runtime_object, target.runtime_stub,
            stub_options);
        if (!runtime.ok()) {
            context.err << kProgramName << ": exe: "
                        << runtime.status().to_string() << "\n";
            remove_temp_directory(temp);
            return 3;
        }
        request.extra_objects.push_back(runtime.value());
        context.out << "exe: dynamic_libs=";
        for (std::size_t i = 0; i < dynamic_libraries.size(); ++i) {
            if (i != 0) context.out << ',';
            context.out << dynamic_libraries[i].short_name;
        }
        context.out << "\n";
        if (dynamic_mode == DynamicMode::kIndependent) {
            context.out << "exe: outlibdir=" << outlibdir << "\n";
        }
    }
    for (const codegen::StaticLibraryInfo& library :
         static_only_libraries) {
        if (library.is_krnln || library.static_lib_path.empty()) continue;
        request.extra_libraries.push_back(library.static_lib_path);
    }
    if (!request.extra_libraries.empty()) {
        context.out << "exe: static_libs=";
        for (std::size_t i = 0; i < request.extra_libraries.size(); ++i) {
            if (i != 0) context.out << ',';
            context.out << common::file_name(request.extra_libraries[i]);
        }
        context.out << "\n";
    }
    // 手册 §2 notify 16：依赖静态库已由 load_static_libraries 解析并去重
    // （系统库已排除），这里追加到链接命令；link 层再做一次去重。
    if (!static_libraries.dependent_libraries.empty()) {
        context.out << "exe: static_deps=";
        for (std::size_t i = 0;
             i < static_libraries.dependent_libraries.size(); ++i) {
            if (i != 0) context.out << ',';
            context.out << common::file_name(
                static_libraries.dependent_libraries[i]);
        }
        context.out << "\n";
        for (const std::string& dependency :
             static_libraries.dependent_libraries) {
            request.extra_libraries.push_back(dependency);
        }
    }
    // W25 Phase 2：ECL 静态编译把每个实际链接静态库的同名 `.res` 合并成
    // 单个 `<target>.res` 交给 link.exe（动态/普通与独立编译不添加）。
    // 收集顺序与 ECL 一致：krnln → 声明库 → notify 16 依赖库。
    if (dynamic_mode == DynamicMode::kStatic) {
        std::unordered_set<std::string> seen_resources;
        std::vector<std::string> library_resources;
        auto add_resource = [&](const std::string& path) {
            if (path.empty()) return;
            // 同一 `.res` 只合并一次（Windows 路径大小写不敏感）。
            const std::string key = codegen::lowercase_short_name(path);
            if (seen_resources.insert(key).second) {
                library_resources.push_back(path);
            }
        };
        bool krnln_resource_found = false;
        for (const codegen::StaticLibraryInfo& library :
             static_only_libraries) {
            if (!library.is_krnln) continue;
            if (!library.static_res_path.empty()) krnln_resource_found = true;
            add_resource(library.static_res_path);
        }
        if (!krnln_resource_found) {
            context.err
                << "exe: warning: 静态编译未找到核心库配套资源 "
                   "krnln_static.res（应与 krnln_static.lib 同目录），"
                   "产物将缺少库资源\n";
        }
        for (const codegen::StaticLibraryInfo& library :
             static_only_libraries) {
            if (!library.is_krnln) add_resource(library.static_res_path);
        }
        for (const std::string& dependency :
             static_libraries.dependent_libraries) {
            add_resource(codegen::static_resource_path(dependency));
        }
        if (library_resources.size() >= 2) {
            // 多库资源必须先合并并重排 RT_CURSOR；直接叠加会因 id 重叠
            // 触发 link.exe CVT1100。合并文件随临时目录一起清理。
            const std::string merged_resource =
                common::path_join(temp, "lib_resources.res");
            auto merged = window::merge_library_resource_files_to_file(
                library_resources, merged_resource);
            if (!merged.ok()) {
                context.err << kProgramName << ": exe: error: "
                            << merged.status().to_string() << "\n";
                remove_temp_directory(temp);
                return 3;
            }
            for (const std::string& warning : merged.value().warnings) {
                context.err << "exe: warning: " << warning << "\n";
            }
            request.resource_files.push_back(merged_resource);
            // 工程图标从库资源已有最大 RT_ICON id + 1 开始（ECL 规则），
            // 避免覆盖 Figures/eOALib 等库自带的图标。
            if (merged.value().max_icon_id >= 3) {
                window_icon_id_base = static_cast<std::uint16_t>(
                    merged.value().max_icon_id + 1);
            }
            context.out << "exe: lib_resource_inputs=";
            for (std::size_t i = 0; i < library_resources.size(); ++i) {
                if (i != 0) context.out << ',';
                context.out << common::file_name(library_resources[i]);
            }
            context.out << "\n";
        } else {
            // 少于两个库资源时保持 Phase 1 的直传行为。
            request.resource_files = std::move(library_resources);
        }
        if (!request.resource_files.empty()) {
            context.out << "exe: lib_resources=";
            for (std::size_t i = 0; i < request.resource_files.size(); ++i) {
                if (i != 0) context.out << ',';
                context.out << common::file_name(request.resource_files[i]);
            }
            context.out << "\n";
        }
    }
    codegen::trace_peak_memory("exe.obj_written");
    link::LinkResult result = link::link_object(request);
    codegen::trace_peak_memory("exe.link_done");
    // G2c：历史改名命令（如 GetHexText→Hex）由 notify 14 给出真实函数名，
    // 但 codegen 的 egName 推导会生成静态库不存在的符号。首次链接失败且
    // 未解析符号命中别名表时，生成极小的 COFF jmp thunk 后重链一次。
    bool used_static_alias = false;
    if (!result.timed_out && (!result.started || result.exit_code != 0) &&
        !static_libraries.libraries.empty()) {
        const std::vector<std::string> unresolved =
            link::unresolved_symbol_names(result.output);
        const std::vector<codegen::StaticSymbolAlias> aliases =
            codegen::match_static_symbol_aliases(static_libraries, unresolved);
        if (!aliases.empty()) {
            auto alias_object =
                codegen::build_static_symbol_alias_object(aliases);
            if (!alias_object.ok()) {
                context.err << "exe: warning: 生成静态命令别名对象失败: "
                            << alias_object.status().to_string() << "\n";
            } else {
                const std::string alias_path =
                    common::path_join(temp, "static_symbol_aliases.obj");
                if (auto status =
                        common::write_all(alias_path, alias_object.value());
                    !status.ok()) {
                    context.err << "exe: warning: 写入静态命令别名对象失败: "
                                << status.to_string() << "\n";
                } else {
                    request.extra_objects.push_back(alias_path);
                    context.out << "exe: static_aliases=";
                    for (std::size_t i = 0; i < aliases.size(); ++i) {
                        if (i != 0) context.out << ',';
                        context.out << aliases[i].symbol;
                    }
                    context.out << "\n";
                    result = link::link_object(request);
                    used_static_alias = true;
                }
            }
        }
    }
    // W24a1：多支持库工程的扩展静态库为 VC6 产物，VC2010 链接器缺少旧版
    // 静态 C++ 运行库符号。首次失败时用 VC6 链接器重试一次（不改核心工程）。
    bool used_vc6_fallback = false;
    if (!result.timed_out &&
        (!result.started || result.exit_code != 0) &&
        !request.extra_libraries.empty() && target.vc6_compat.enabled &&
        target.linker_family == link::LinkerFamily::kVc2010 &&
        common::path_exists(target.vc6_compat.linker_path)) {
        link::LinkRequest fallback = request;
        fallback.paths.linker = target.vc6_compat.linker_path;
        fallback.paths.vc_lib_dir = target.vc6_compat.lib_dir;
        fallback.paths.mfc_lib_dir = target.vc6_compat.mfc_lib_dir;
        fallback.extra_arguments = target.vc6_compat.arguments;
        // G2c：仅当失败信息里确有 VC6 C++ std:: 符号未解析时才补
        // libcpmt，避免无谓拉入 delop.obj 与 nafxcw 冲突。
        if (link::needs_vc6_cpp_runtime(
                link::unresolved_symbol_names(result.output)) &&
            common::path_exists(common::path_join(
                target.vc6_compat.lib_dir, "libcpmt.lib"))) {
            fallback.extra_arguments.push_back("libcpmt.lib");
        }
        link::LinkResult retry = link::link_object(fallback);
        if (retry.started && retry.exit_code == 0) {
            result = std::move(retry);
            used_vc6_fallback = true;
            context.err
                << "exe: warning: VC2010 链接失败，已用 VC6 链接器兼容链接"
                   "（旧扩展静态库）\n";
        }
    }

    context.out << "exe: startup=" << object.startup_method
                << " ecode=" << object.method_code_size
                << " region=" << object.ecode_region_size
                << " startup_offset=" << object.startup_offset
                << " methods=" << object.method_count
                << " user_calls=" << object.user_calls
                << " recursive_calls=" << object.recursive_calls
                << " calls=" << object.library_calls
                << " dynamic_calls=" << object.dynamic_calls
                << " dynamic_text=" << object.dynamic_text_calls
                << " texts=" << object.text_constant_count << "\n";
    if (window_launch.has_window) {
        std::size_t eform_windows = 0;
        if (window_launch.eform.size() >= 4) {
            eform_windows =
                static_cast<std::size_t>(window_launch.eform[0]) |
                (static_cast<std::size_t>(window_launch.eform[1]) << 8) |
                (static_cast<std::size_t>(window_launch.eform[2]) << 16) |
                (static_cast<std::size_t>(window_launch.eform[3]) << 24);
            eform_windows /= 8;
        }
        context.out << "exe: window=" << window_launch.name << " tag=0x"
                    << std::hex << std::uppercase << window_launch.object_tag
                    << std::dec << " windows=" << eform_windows
                    << " eform=" << window_launch.eform.size()
                    << " controls=" << window_launch.control_count
                    << " menus=" << window_launch.menu_count
                    << " events=" << window_launch.event_count
                    << " subsystem="
                    << ((program_type == 0 && debug_build) ? "console"
                                                           : "windows")
                    << "\n";
    }
    if (std::getenv("ECXX_STAGE_TRACE") != nullptr) {
        std::fprintf(stderr, "stage-trace: exe-phase link %.1fms\n",
                     exe_phase());
    }
    context.out << "exe: obj=" << object_path << "\n";
    context.out << "exe: exe=" << exe_path << "\n";
    context.out << "exe: link_exit=" << result.exit_code
                << " unresolved=" << result.unresolved_symbols << " elapsed="
                << std::fixed << std::setprecision(3) << result.elapsed_ms
                << "ms"
                << " linker="
                << (target.linker_family == link::LinkerFamily::kVc6
                        ? "vc6"
                        : "vc2010")
                << (used_vc6_fallback ? " retry=1" : "")
                << (used_static_alias ? " static_alias=1" : "") << "\n";
    context.out << "exe: command=" << result.command_line << "\n";

    const bool failed = !result.started || result.exit_code != 0;
    if (failed && !result.output.empty()) {
        context.err << "exe: 最后 20 行链接输出:\n"
                    << last_lines(result.output, 20) << "\n";
    }
    // 批 74：DLL 导出名 GBK 回写。VC2010 link.exe 把非 ASCII `/EXPORT`
    // 名称写成 UTF-8，ECL 产物是 GBK；在资源嵌入/时间戳固定前原地改写
    // （GBK 不会更长，剩余字节补 NUL）。
    if (!failed && dll_project) {
        // W36b：`.def` 已按 GBK 写盘，VC6 是 ANSI 链接器，产物导出名直接
        // 为 GBK；仅 legacy `/EXPORT`（VC2010 UTF-8）才需要回写。
        if (request.def_path.empty()) {
            std::string name_error;
            if (!link::rewrite_pe_export_names_to_gbk(exe_path, &name_error)) {
                context.err << "exe: warning: DLL 导出名 GBK 回写失败: "
                            << name_error << "\n";
            }
        }
        context.out << "exe: dll=on exports=" << object.exports.size();
        if (!object.exports.empty()) {
            context.out << " names=";
            for (std::size_t i = 0; i < object.exports.size(); ++i) {
                if (i != 0) context.out << ',';
                context.out << object.exports[i].name;
            }
        }
        context.out << " subsystem=windows\n";
    }
    // W23a/R17-5a：程序类型 0（Windows 图形界面程序）链接后把 PE 子系统
    // 改为 WINDOWS。不只是窗口工程：test4.e 这类无窗口但类型为 0 的工程
    // 也必须以 GUI 子系统运行（否则会多出控制台窗口）。控制台类型 1 保持
    // 链接器的 CONSOLE(3)；DLL/易模块/Linux 不走此路径。入口不变。
    const bool want_gui = program_type == 0;
    // --debug-build：GUI 工程保持链接器的 CONSOLE(3)，让调试输出/运行错误
    // 有控制台可见；窗口创建与消息循环不变。发布版仍 patch 为 WINDOWS(2)。
    if (!failed && want_gui && !debug_build) {
        if (!patch_pe_subsystem(exe_path, 2)) {
            context.err << "exe: warning: 无法把 PE 子系统改为 WINDOWS\n";
        }
    }
    if (!failed && want_gui && !window_launch.has_window) {
        // 无窗口的 GUI 工程没有 window= 行，这里补子系统口径。
        context.out << "exe: subsystem="
                    << (debug_build ? "console" : "windows") << "\n";
    }
    // 所有 PE 产物（console/dll/窗口）都写入 ECL 对齐的资源：图标
    // （RT_GROUP_ICON DEFAULT_ICON + RT_ICON）、Common Controls v6 清单
    // （RT_MANIFEST id 1）与 RT_VERSION。没有自定义 `图标.ico` 时使用
    // 默认三张图（icons:3 default=1）。exe 通路只链接 PE32（Linux ELF
    // 走独立 `linux` 命令，不会到这里）；BeginUpdateResourceW 对非 PE
    // 只失败告警，不会破坏产物。失败只告警，不破坏已生成的 exe。
    if (!failed) {
        // 静态 COFF：与 ECL `-s` 一致——字符串组名 DEFAULT_ICON、RT_ICON
        // 从 max(库 RT_ICON)+1（无库图标时 3）起、组/图标/清单 lang 0。
        window::GroupIconLayout layout =
            window::GroupIconLayout::static_coff();
        layout.icon_id_base = window_icon_id_base;
        auto resources = window::embed_window_resources(
            exe_path, program_icon, window_version, layout);
        if (!resources.ok()) {
            context.err << "exe: warning: " << resources.status().to_string()
                        << "\n";
        } else {
            context.out << "exe: resources=icons:"
                        << resources.value().icon_count << " bytes="
                        << resources.value().icon_bytes << " default="
                        << (resources.value().used_default_icon ? 1 : 0)
                        << " manifest="
                        << (resources.value().manifest ? 1 : 0)
                        << " version="
                        << (resources.value().version ? 1 : 0)
                        << " version_bytes="
                        << resources.value().version_bytes << "\n";
        }
    }
    // W22a1：仅 --independent 把动态 .fne 作为 RT_RCDATA 嵌入 exe；
    // --dynamic 绝不写内嵌资源。
    bool embed_failed = false;
    if (!failed && dynamic_mode == DynamicMode::kIndependent &&
        !dynamic_libraries.empty()) {
        auto embedded =
            codegen::embed_dynamic_resources(exe_path, dynamic_libraries);
        if (!embedded.ok()) {
            context.err << kProgramName << ": exe: "
                        << embedded.to_string() << "\n";
            embed_failed = true;
        } else {
            context.out << "exe: embedded=";
            for (std::size_t i = 0; i < dynamic_libraries.size(); ++i) {
                if (i != 0) context.out << ',';
                context.out << dynamic_libraries[i].resource_name;
            }
            context.out << "\n";
        }
    }
    // 确定性产物：链接与所有链接后资源写入完成后，把 PE COFF
    // TimeDateStamp 固定为 0（link.exe 默认写当前秒，导致同源多次编译
    // sha256 不同）。仅改时间戳；非法 PE 不改并告警。
    if (!failed && !embed_failed) {
        std::string stamp_error;
        if (!link::make_pe_timestamp_deterministic(exe_path, &stamp_error)) {
            context.err << "exe: warning: 无法固定 PE TimeDateStamp: "
                        << stamp_error << "\n";
        }
    }
    // W37-P0：仅成功构建时报告调试版；发布版输出保持原样。
    if (!failed && !embed_failed && debug_build) {
        context.out << "exe: debug_build=on\n";
    }
    const double total_ms =
        elapsed_ms(start, std::chrono::steady_clock::now());
    context.out << "exe: total=" << std::fixed << std::setprecision(3)
                << total_ms << "ms\n";

    (void)common::remove_file(object_path);
    (void)common::remove_file(log_path);
    remove_temp_directory(temp);
    if (!failed && !embed_failed) {
        write_debug_map_sidecar(context, program, object, exe_path,
                                debug_build, input_is_e, input);
    }
    return (failed || embed_failed) ? 5 : 0;
}


// ---------- exe 输出模式包装：--quiet / --json（R30-C30-3a） ----------

std::string exe_json_diagnostic_code(std::string_view line, bool warning,
                                     int exit_code) {
    static constexpr std::string_view kKnownCodes[] = {
        "STATIC_LIB_MISSING",
        "MODULE_NOT_FOUND",
        "BIND_NOT_FOUND",
        "BIND_TAG_RANGE",
        "PARSE_DISGUISED_CODE",
        "OUTPUT_WRITE_FAILED",
        "ENTRY_NOT_FOUND",
        "ENTRY_AMBIGUOUS",
        "EXE_MODULE_PROJECT",
        "STATIC_DEBUG_UNSUPPORTED",
    };
    for (const std::string_view code : kKnownCodes) {
        if (line.find(code) != std::string_view::npos) {
            return std::string(code);
        }
    }
    // 链接器原生码（LNK1104 等）原样保留，便于调用方区分链接失败原因。
    const std::size_t lnk = line.find("LNK");
    if (lnk != std::string_view::npos) {
        std::size_t end = lnk + 3;
        while (end < line.size() && line[end] >= '0' && line[end] <= '9') {
            ++end;
        }
        if (end > lnk + 3) return std::string(line.substr(lnk, end - lnk));
    }
    // 易语言诊断 `错误(10148)` → `ECL_10148`。
    const std::size_t ecl = line.find("错误(");
    if (ecl != std::string_view::npos) {
        std::size_t end = ecl + 7;  // "错误(" 的 UTF-8 字节数
        const std::size_t digits = end;
        while (end < line.size() && line[end] >= '0' && line[end] <= '9') {
            ++end;
        }
        if (end > digits && end < line.size() && line[end] == ')') {
            return "ECL_" + std::string(line.substr(digits, end - digits));
        }
    }
    if (warning) return "EXE_WARNING";
    return exit_code == 5 ? "LINK_FAILED" : "EXE_ERROR";
}


// 从 `key=123`/`key= 123` 形式的单行统计里取第一个无符号整数。
std::uint64_t exe_json_uint_field(std::string_view text,
                                  std::string_view key) {
    const std::size_t at = text.find(key);
    if (at == std::string_view::npos) return 0;
    std::size_t pos = at + key.size();
    while (pos < text.size() &&
           (text[pos] == ' ' || text[pos] == '=' || text[pos] == ':')) {
        ++pos;
    }
    std::uint64_t value = 0;
    bool any = false;
    while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') {
        any = true;
        value = value * 10 + static_cast<std::uint64_t>(text[pos] - '0');
        ++pos;
    }
    return any ? value : 0;
}


int exe_command(CommandContext& context) {
    bool quiet = false;
    bool json_output = false;
    for (const std::string_view argument : context.args) {
        if (argument == "--quiet") {
            quiet = true;
        } else if (argument == "--json") {
            json_output = true;  // --json 隐含 --quiet。
            quiet = true;
        }
    }
    if (!json_output) {
        if (!quiet) return exe_command_impl(context);
        std::ostringstream sink;
        CommandContext quiet_context{context.name, context.args, sink,
                                     context.err};
        return exe_command_impl(quiet_context);
    }

    // JSON 模式：把实现的所有 stdout/stderr 截获，stdout 最终只输出一个
    // `ecxx-cli/1` 对象；编译/链接结果与产物字节不受影响。
    std::ostringstream captured_out;
    std::ostringstream captured_err;
    CommandContext json_context{context.name, context.args, captured_out,
                                captured_err};
    const auto start = std::chrono::steady_clock::now();
    const int exit_code = exe_command_impl(json_context);
    const double total_ms =
        elapsed_ms(start, std::chrono::steady_clock::now());
    const std::string out_text = captured_out.str();
    const std::string err_text = captured_err.str();

    // 位置参数（跳过选项及其值），与原命令解析口径一致。
    std::vector<std::string> positional;
    bool expect_value = false;
    for (const std::string_view argument : context.args) {
        if (expect_value) {
            expect_value = false;
            continue;
        }
        if (argument == "--target-profile" ||
            argument == "--recover-constants" || argument == "-ver" ||
            argument == "--ver" || argument == "--module-dir") {
            expect_value = true;
            continue;
        }
        if (!argument.empty() && argument.front() == '-') continue;
        positional.emplace_back(argument);
    }

    using common::json::Value;
    Value root = Value::object();
    root.set("schema", Value::string("ecxx-cli/1"));
    root.set("ok", Value::boolean(exit_code == 0));
    root.set("command", Value::string("exe"));

    Value inputs = Value::array();
    if (!positional.empty()) {
        inputs.push(Value::string(absolute_path(positional[0])));
    }
    root.set("inputs", std::move(inputs));

    // outputs 只报告真实存在的普通文件；失败时输出路径若恰是目录
    // （LNK1104 样例）不得伪装成产物。
    Value outputs = Value::array();
    std::uint64_t output_bytes = 0;
    if (positional.size() >= 2) {
        const std::string output = absolute_path(positional[1]);
        auto size = common::file_size(output);
        if (size.ok()) {
            output_bytes = size.value();
            outputs.push(Value::string(output));
        }
    }
    root.set("outputs", std::move(outputs));

    root.set("exit_code", Value::integer(exit_code));

    Value diagnostics = Value::array();
    // 错误块合并：块首行带稳定 code（ENTRY_*/STATIC_DEBUG_UNSUPPORTED/
    // EXE_MODULE_PROJECT/LNK*/ECL_* 等）时，把后续续行（修复示例等）并入
    // 同一条 diagnostic；没有块首的独立行才用 EXE_ERROR。避免一条多行
    // 错误被拆成多条 EXE_ERROR。
    std::string current_code;
    std::string current_message;
    bool has_current = false;
    const auto flush_block = [&]() {
        if (!has_current) return;
        Value item = Value::object();
        item.set("severity", Value::string("error"));
        item.set("code", Value::string(current_code));
        item.set("message", Value::string(current_message));
        diagnostics.push(std::move(item));
        current_code.clear();
        current_message.clear();
        has_current = false;
    };
    std::size_t line_begin = 0;
    while (line_begin <= err_text.size()) {
        const std::size_t line_end = err_text.find('\n', line_begin);
        const std::size_t stop =
            line_end == std::string::npos ? err_text.size() : line_end;
        std::string_view line(err_text.data() + line_begin, stop - line_begin);
        while (!line.empty() &&
               (line.back() == '\r' || line.back() == ' ' ||
                line.back() == '\t')) {
            line.remove_suffix(1);
        }
        while (!line.empty() &&
               (line.front() == ' ' || line.front() == '\t')) {
            line.remove_prefix(1);
        }
        if (line.empty()) {
            flush_block();
        } else {
            const bool warning =
                line.find("warning") != std::string_view::npos ||
                line.find("警告") != std::string_view::npos;
            const std::string code =
                exe_json_diagnostic_code(line, warning, exit_code);
            const bool block_head =
                !warning && code != "EXE_ERROR" && code != "EXE_WARNING" &&
                code != "LINK_FAILED";
            if (warning) {
                flush_block();
                Value item = Value::object();
                item.set("severity", Value::string("warning"));
                item.set("code", Value::string(code));
                item.set("message", Value::string(std::string(line)));
                diagnostics.push(std::move(item));
            } else if (block_head) {
                flush_block();
                current_code = code;
                current_message = std::string(line);
                has_current = true;
            } else if (has_current) {
                current_message += "\n";
                current_message += line;
            } else {
                Value item = Value::object();
                item.set("severity", Value::string("error"));
                item.set("code", Value::string(code));
                item.set("message", Value::string(std::string(line)));
                diagnostics.push(std::move(item));
            }
        }
        if (line_end == std::string::npos) break;
        line_begin = line_end + 1;
    }
    flush_block();
    root.set("diagnostics", std::move(diagnostics));

    Value timing = Value::object();
    timing.set("total", Value::number(total_ms));
    root.set("timing_ms", std::move(timing));

    Value stats = Value::object();
    stats.set("bytes", Value::integer(static_cast<std::int64_t>(output_bytes)));
    stats.set("methods", Value::integer(static_cast<std::int64_t>(
                             exe_json_uint_field(out_text, " methods="))));
    root.set("stats", std::move(stats));

    const bool vc6_linker = out_text.find("linker=vc6") != std::string::npos;
    const bool vc6_retry =
        out_text.find("retry=1") != std::string::npos ||
        out_text.find("static_alias=1") != std::string::npos ||
        err_text.find("VC6 链接器兼容链接") != std::string::npos ||
        err_text.find("静态命令别名") != std::string::npos;
    Value linker = Value::object();
    linker.set("name", Value::string(vc6_linker ? "vc6" : "vc2010"));
    linker.set("retry", Value::boolean(vc6_retry));
    root.set("linker", std::move(linker));

    context.out << common::json::serialize(root, 2) << "\n";
    return exit_code;
}


std::vector<ast::Ref> collect_static_window_load_refs(
    const ast::Program& program, ast::StmtId body) {
    StartupWindowScan scan(program);
    scan.visit_stmt(body);
    return std::move(scan.load_refs);
}
}  // namespace ecxx::cli
