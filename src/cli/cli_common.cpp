#include "cli/cli_internal.h"

namespace ecxx::cli {

std::string debug_exe_output_path(std::string_view path) {
    std::filesystem::path native = utf8_native_path(path);
    if (native.empty()) return std::string(path) + ".exe";
    std::string extension = utf8_native_string(native.extension());
    for (char& ch : extension) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    if (extension == ".ec" || extension == ".epk") {
        native.replace_extension(".exe");
    } else {
        native += ".exe";
    }
    return utf8_native_string(native);
}

void fill_window_text_code_bindings(const model::WindowSet& windows,
                                    bind::BindOptions& options) {
    using ComponentRef = bind::BindOptions::WindowComponentRef;
    using ObjectRef = bind::BindOptions::WindowObjectRef;
    // 同窗口重名组件：置 tag=0 表示歧义，预绑定跳过该名（宁可报错不错绑）。
    const auto add_component = [&options](std::uint32_t asm_tag,
                                          const std::string& name,
                                          std::uint32_t tag,
                                          std::uint32_t type_code,
                                          bool is_menu) {
        if (tag == 0 || name.empty() || asm_tag == 0) return;
        auto& table = options.window_components[asm_tag];
        const auto found = table.find(name);
        if (found == table.end()) {
            table.emplace(name, ComponentRef{tag, type_code, is_menu});
            return;
        }
        if (found->second.tag != tag) {
            found->second = ComponentRef{};  // 歧义：tag=0 → 跳过
        }
    };
    for (const model::WindowModel& window : windows.windows) {
        // 同名判重需要窗口边界（同一窗口内控件重名、窗口名互相重名）；
        // 与 window_components 的“按程序集聚合”索引分开保存。
        bind::BindOptions::WindowComponentGroup group;
        group.window_name = window.name;
        group.asm_tag = window.asm_tag;
        group.object_tag = window.object_tag;
        group.components.reserve(window.controls.size() + window.menus.size());
        for (const model::Control& control : window.controls) {
            if (!control.name.empty()) {
                group.components.push_back({control.name, false});
            }
        }
        for (const model::Menu& menu : window.menus) {
            if (!menu.name.empty()) {
                group.components.push_back({menu.name, true});
            }
        }
        options.window_component_groups.push_back(std::move(group));
        if (!window.name.empty() && window.asm_tag != 0) {
            const auto inserted = options.window_objects.emplace(
                window.name,
                ObjectRef{window.self_tag, window.object_tag,
                          window.asm_tag});
            if (!inserted.second) {
                // 同名窗口：工程级对象名歧义 → 不预绑定。
                inserted.first->second = ObjectRef{};
            }
        }
        // control_types 供 binder/checker 解析接收者类型；即使窗口没有
        // 程序集 TAG（asm_tag==0）也要登记，保持原有 check 口径。
        for (const model::Control& control : window.controls) {
            if (control.tag != 0) {
                options.control_types.emplace(control.tag,
                                              control.type_code);
            }
        }
        for (const model::Menu& menu : window.menus) {
            if (menu.tag != 0) {
                options.control_types.emplace(menu.tag, menu.type_code);
            }
        }
        if (window.asm_tag == 0) continue;
        std::vector<std::string>& names =
            options.window_component_names[window.asm_tag];
        if (!window.name.empty()) names.push_back(window.name);
        for (const model::Control& control : window.controls) {
            if (control.name.empty()) continue;
            names.push_back(control.name);
            add_component(window.asm_tag, control.name, control.tag,
                          control.type_code, false);
        }
        for (const model::Menu& menu : window.menus) {
            if (menu.name.empty()) continue;
            names.push_back(menu.name);
            add_component(window.asm_tag, menu.name, menu.tag,
                          menu.type_code, true);
        }
    }
}


std::string hex_u32(std::uint32_t value) {
    return common::format_hex_u32(value, 8, "0x");
}


// TSV 字段不能含制表符/换行；控制字节替换为 '?'，其余 UTF-8 原样保留。
std::string tsv_field(std::string_view text) {
    std::string result(text);
    for (char& ch : result) {
        const auto byte = static_cast<unsigned char>(ch);
        if (byte < 0x20 || byte == 0x7F) ch = '?';
    }
    return result;
}


double elapsed_ms(std::chrono::steady_clock::time_point from,
                  std::chrono::steady_clock::time_point to) {
    return std::chrono::duration<double, std::milli>(to - from).count();
}


std::size_t first_difference(std::span<const std::uint8_t> original,
                             std::span<const std::uint8_t> rebuilt) {
    const std::size_t common =
        original.size() < rebuilt.size() ? original.size() : rebuilt.size();
    if (common != 0 && std::memcmp(original.data(), rebuilt.data(), common) != 0) {
        for (std::size_t i = 0; i < common; ++i) {
            if (original[i] != rebuilt[i]) return i;
        }
    }
    return original.size() == rebuilt.size() ? kNoDifference : common;
}


// ---------- lib-info：支持库元数据（W7a1） ----------

common::json::Value json_uint(std::uint32_t value) {
    return common::json::Value::integer(static_cast<std::int64_t>(value));
}


// ---------- link-probe：模板 OBJ → link.exe → PE32 ----------

std::string absolute_path(std::string_view path) {
    auto wide = common::utf8_to_wide(path);
    if (!wide.ok()) return std::string(path);
    const DWORD length =
        GetFullPathNameW(wide.value().c_str(), 0, nullptr, nullptr);
    if (length == 0) return std::string(path);
    std::wstring buffer(length, L'\0');
    const DWORD written = GetFullPathNameW(wide.value().c_str(), length,
                                           buffer.data(), nullptr);
    if (written == 0 || written >= length) return std::string(path);
    buffer.resize(written);
    auto utf8 = common::wide_to_utf8(buffer);
    return utf8.ok() ? utf8.take() : std::string(path);
}


// 输入 `.e` 的工程目录。裸文件名（`edge配置.e`）没有分隔符时
// `common::parent_path` 返回空串；这里必须按当前工作目录 `.` 解释，
// 否则模块回退（含绝对路径失效回退）、支持库搜索与源码行加载都不会
// 查 CWD。绝对路径/带目录的相对路径行为不变。
std::string project_directory(std::string_view path) {
    std::string directory = common::parent_path(path);
    if (directory.empty() && !path.empty()) directory = ".";
    return directory;
}


// 自动创建输出文件的父目录（UTF-8 -> UTF-16 -> std::filesystem）。
// 已存在目录视为成功；失败返回带目录与错误码的 Status。
common::Status ensure_parent_directory(std::string_view file_path,
                                       std::string& directory) {
    directory = common::parent_path(file_path);
    if (directory.empty()) return {};
    auto wide = common::utf8_to_wide(directory);
    if (!wide.ok()) {
        return common::Status::failure("输出目录不是合法 UTF-8 路径: " +
                                       directory);
    }
    const std::filesystem::path native(wide.value());
    std::error_code error;
    std::filesystem::create_directories(native, error);
    if (error) {
        return common::Status::failure(
            "无法创建输出目录 " + directory + "（error " +
            std::to_string(error.value()) + "）");
    }
    error.clear();
    if (!std::filesystem::is_directory(native, error) || error) {
        return common::Status::failure("输出路径不是目录: " + directory);
    }
    return {};
}


// ecxx.exe 所在目录（UTF-16）；失败返回空。
std::wstring executable_directory() {
    std::wstring buffer(MAX_PATH + 1, L'\0');
    for (;;) {
        const DWORD written =
            GetModuleFileNameW(nullptr, buffer.data(),
                               static_cast<DWORD>(buffer.size()));
        if (written == 0) return {};
        if (written < buffer.size()) {
            buffer.resize(written);
            break;
        }
        buffer.resize(buffer.size() * 2);
    }
    const std::size_t slash = buffer.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return {};
    return buffer.substr(0, slash);
}


// 递归创建目录；已存在目录视为成功。
bool ensure_directory_w(const std::wstring& path) {
    if (path.empty()) return false;
    std::error_code error;
    const std::filesystem::path native(path);
    std::filesystem::create_directories(native, error);
    error.clear();
    return std::filesystem::is_directory(native, error);
}


std::string unique_temp_directory() {
    // R30-C30-1d：编译器临时目录不再默认写 %TEMP%（本机杀毒会隔离生成
    // 的 exe / 返回 225）。优先 ECXX_TMP；否则 ecxx.exe 同级的
    // `../tmp/cli`（仓库 tmp/cli）；两者都不可用才退回 GetTempPathW。
    std::vector<std::wstring> bases;
    if (const char* env = std::getenv("ECXX_TMP");
        env != nullptr && *env != '\0') {
        if (auto wide = common::utf8_to_wide(env); wide.ok()) {
            bases.push_back(wide.value());
        }
    }
    const std::wstring exe_dir = executable_directory();
    if (!exe_dir.empty()) {
        bases.push_back(exe_dir + L"\\..\\tmp\\cli");
    }
    for (const std::wstring& base : bases) {
        if (!ensure_directory_w(base)) continue;
        for (unsigned attempt = 0; attempt < 100; ++attempt) {
            std::wstring name = base;
            if (!name.empty() && name.back() != L'\\' && name.back() != L'/') {
                name += L'\\';
            }
            name += L"ecxx_link_";
            name += std::to_wstring(GetCurrentProcessId());
            name += L"_";
            name += std::to_wstring(GetTickCount());
            name += L"_";
            name += std::to_wstring(attempt);
            if (CreateDirectoryW(name.c_str(), nullptr) != 0) {
                auto utf8 = common::wide_to_utf8(name);
                return utf8.ok() ? utf8.take() : std::string();
            }
            if (GetLastError() != ERROR_ALREADY_EXISTS) break;
        }
    }
    // 最后回退：系统临时目录（杀毒环境可能不可靠，但不阻断编译）。
    wchar_t base_buffer[MAX_PATH + 1] = {};
    const DWORD length = GetTempPathW(MAX_PATH, base_buffer);
    if (length == 0 || length >= MAX_PATH) return {};
    const std::wstring base(base_buffer, length);
    for (unsigned attempt = 0; attempt < 100; ++attempt) {
        std::wstring name = base;
        name += L"ecxx_link_";
        name += std::to_wstring(GetCurrentProcessId());
        name += L"_";
        name += std::to_wstring(GetTickCount());
        name += L"_";
        name += std::to_wstring(attempt);
        if (CreateDirectoryW(name.c_str(), nullptr) != 0) {
            auto utf8 = common::wide_to_utf8(name);
            return utf8.ok() ? utf8.take() : std::string();
        }
        if (GetLastError() != ERROR_ALREADY_EXISTS) return {};
    }
    return {};
}


void remove_temp_directory(std::string_view directory) {
    auto wide = common::utf8_to_wide(directory);
    if (!wide.ok()) return;
    (void)RemoveDirectoryW(wide.value().c_str());
}


// ---------- R30-R4 T2：--module-dir 解析 ----------

bool module_dir_is_directory(std::string_view path) {
    auto wide = common::utf8_to_wide(path);
    if (!wide.ok()) return false;
    std::error_code error;
    const std::filesystem::path native(wide.value());
    return std::filesystem::is_directory(native, error) && !error;
}


// 解析 `--module-dir <dir>` / `--module-dir=<dir>`（可重复，命令行顺序）。
// want_value 由调用方保存，用于跨参数等待目录值。目录不存在/缺值 → kError
// （已向 err 写出用法，调用方返回 2）。
ModuleDirParse parse_module_dir_argument(
    std::string_view argument, bool& want_value,
    std::vector<std::string>& directories, std::ostream& err,
    std::string_view command, std::string_view usage) {
    const auto accept = [&](std::string_view value) {
        if (value.empty() || !module_dir_is_directory(value)) {
            err << kProgramName << ": " << command
                << ": --module-dir 需要已存在的目录: " << value
                << "\n用法: " << usage << "\n";
            return false;
        }
        directories.push_back(absolute_path(value));
        return true;
    };
    if (want_value) {
        want_value = false;
        return accept(argument) ? ModuleDirParse::kConsumed : ModuleDirParse::kError;
    }
    if (argument == "--module-dir") {
        want_value = true;
        return ModuleDirParse::kConsumed;
    }
    constexpr std::string_view kAssign = "--module-dir=";
    if (argument.rfind(kAssign, 0) == 0) {
        return accept(argument.substr(kAssign.size())) ? ModuleDirParse::kConsumed
                                                       : ModuleDirParse::kError;
    }
    return ModuleDirParse::kNotOption;
}


// 选项在参数末尾仍缺值时输出用法并返回 2 的前置判断。
int report_missing_module_dir_value(std::ostream& err, std::string_view command,
                                    std::string_view usage) {
    return report_usage_error(err, command, "--module-dir 需要目录参数", usage);
}

int report_usage_error(std::ostream& err, std::string_view command,
                       std::string_view detail, std::string_view usage) {
    err << kProgramName << ": " << command << ": " << detail << "\n"
        << "用法: " << kProgramName << " " << usage << "\n";
    return 2;
}

int report_unknown_option(std::ostream& err, std::string_view command,
                          std::string_view option, std::string_view usage) {
    std::string detail = "未知选项「";
    detail += option;
    detail += "」";
    return report_usage_error(err, command, detail, usage);
}

int report_positional_count(std::ostream& err, std::string_view command,
                            std::string_view usage,
                            std::span<const std::string> positional,
                            std::span<const std::string_view> names) {
    const std::size_t expected = names.size();
    const std::size_t actual = positional.size();
    std::string detail;
    if (actual < expected) {
        detail = "缺少 ";
        for (std::size_t i = actual; i < expected; ++i) {
            if (i != actual) detail += " 或 ";
            detail += names[i];
        }
    } else {
        detail = "多余的位置参数";
        for (std::size_t i = expected; i < actual; ++i) {
            detail += "「";
            detail += positional[i];
            detail += "」";
        }
    }
    detail += "（需要 ";
    detail += std::to_string(expected);
    detail += " 个位置参数，实际 ";
    detail += std::to_string(actual);
    detail += "）";
    return report_usage_error(err, command, detail, usage);
}


std::size_t count_named_methods(const ast::Program& program,
                                std::string_view name) {
    std::size_t count = 0;
    for (const ast::Method& method : program.methods) {
        if (ast::string_at(program, method.name) == name) ++count;
    }
    return count;
}

std::string last_lines(std::string_view text, std::size_t max_lines) {
    std::vector<std::string_view> lines;
    std::size_t position = 0;
    while (position <= text.size()) {
        std::size_t end = text.find('\n', position);
        if (end == std::string_view::npos) end = text.size();
        std::string_view line = text.substr(position, end - position);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        lines.push_back(line);
        if (end == text.size()) break;
        position = end + 1;
    }
    while (!lines.empty() && lines.back().empty()) lines.pop_back();
    const std::size_t first =
        lines.size() > max_lines ? lines.size() - max_lines : 0;
    std::string result;
    for (std::size_t i = first; i < lines.size(); ++i) {
        if (i != first) result.push_back('\n');
        result.append(lines[i]);
    }
    return result;
}


// ---------- ast：段 5 + 六段 → AST（W9） ----------

std::size_t find_segment(const container::Container& parsed,
                         std::uint32_t type_tag) {
    for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
        if (parsed.segments()[i].type_tag == type_tag) return i;
    }
    return parsed.segment_count();
}


// ---------- B102：ec/epk 同名 `.ec` 覆盖硬保护 ----------

ExistingEcTarget inspect_existing_ec(std::string_view utf8_path) {
    ExistingEcTarget target;
    if (!common::path_exists(utf8_path)) {
        target.kind = ExistingEcKind::kMissing;
        return target;
    }
    auto bytes = common::read_all(utf8_path);
    if (!bytes.ok()) {
        target.kind = ExistingEcKind::kUnknown;
        target.detail = "读取失败: " + bytes.status().to_string();
        return target;
    }
    container::Container parsed;
    if (auto status = parsed.parse_buffer(bytes.take()); !status.ok()) {
        target.kind = ExistingEcKind::kUnknown;
        target.detail = "不是合法的 CNWTEPRG 容器: " + status.to_string();
        return target;
    }
    const std::size_t program_index =
        find_segment(parsed, model::kProgramSegmentTypeTag);
    if (program_index == parsed.segment_count()) {
        target.kind = ExistingEcKind::kUnknown;
        target.detail = "缺少程序段 0x300";
        return target;
    }
    auto program = model::ProgramSegment::parse(parsed.data(program_index));
    if (!program.ok()) {
        target.kind = ExistingEcKind::kUnknown;
        target.detail = "程序段 0x300 解析失败: " +
                        program.status().to_string();
        return target;
    }
    if (program.value().methods.empty()) {
        target.kind = ExistingEcKind::kDeclarationStub;
        return target;
    }
    // 声明桩的每个方法只有 seg5 的 19B 空桩字节码；实现模块的 seg0..seg4
    // 至少有一段非空（代码/常量/数据等）。只读一次目标文件，方法数为 O(n)。
    for (const model::Method& method : program.value().methods) {
        for (std::size_t segment = 0; segment < 5; ++segment) {
            if (method.sections.length(segment) != 0) {
                target.kind = ExistingEcKind::kImplementation;
                return target;
            }
        }
    }
    target.kind = ExistingEcKind::kDeclarationStub;
    return target;
}


int guard_ec_target_overwrite(std::ostream& err, std::string_view command,
                              std::string_view target_path,
                              bool writing_declaration_stub, bool force) {
    if (force) return 0;
    const ExistingEcTarget target = inspect_existing_ec(target_path);
    switch (target.kind) {
    case ExistingEcKind::kMissing:
        return 0;
    case ExistingEcKind::kDeclarationStub:
        if (!writing_declaration_stub) {
            err << kProgramName << ": " << command
                << ": 目标 .ec 是声明桩（方法体为空）: " << target_path
                << "；为防止误把 EPK 声明桩路径当作实现输出，已拒绝写出。"
                   "如确需覆盖，请加 --force。\n";
            return 3;
        }
        return 0;
    case ExistingEcKind::kImplementation:
        if (writing_declaration_stub) {
            err << kProgramName << ": " << command
                << ": 目标 .ec 是将被声明桩覆盖的带实现模块: " << target_path
                << "；已取消写出 EPK 与声明 .ec。如确需覆盖，请加 --force。\n";
            return 3;
        }
        return 0;
    case ExistingEcKind::kUnknown:
        err << kProgramName << ": " << command
            << ": 已存在的目标 .ec 无法解析: " << target_path << "（"
            << target.detail << "）；为避免覆盖未知内容，已拒绝写出。"
               "如确需覆盖，请加 --force。\n";
        return 3;
    }
    return 0;
}


bool path_is_directory(std::string_view path) {
    auto wide = common::utf8_to_wide(path);
    if (!wide.ok()) return false;
    std::error_code error;
    const std::filesystem::path native(wide.value());
    return std::filesystem::is_directory(native, error) && !error;
}


std::string bind_location(const bind::BindDiagnostic& diagnostic) {
    if (!diagnostic.file.empty() && diagnostic.line != 0) {
        std::string location = diagnostic.file + ":" +
                               std::to_string(diagnostic.line);
        if (diagnostic.column != 0) {
            location += ":" + std::to_string(diagnostic.column);
        }
        return location;
    }
    if (diagnostic.method_tag != 0) {
        std::string location = "method[" + hex_u32(diagnostic.method_tag) + "]@" +
                               std::to_string(diagnostic.code_offset);
        if (!diagnostic.file.empty()) location = diagnostic.file + ": " + location;
        return location;
    }
    return diagnostic.file;
}


std::vector<const bind::BindDiagnostic*> sorted_diagnostics(
    const bind::BindResult& result) {
    std::vector<const bind::BindDiagnostic*> ordered;
    ordered.reserve(result.diagnostics.size());
    for (const bind::BindDiagnostic& diagnostic : result.diagnostics) {
        ordered.push_back(&diagnostic);
    }
    std::stable_sort(ordered.begin(), ordered.end(),
                     [](const auto* a, const auto* b) {
                         if (a->file != b->file) return a->file < b->file;
                         if (a->line != b->line) return a->line < b->line;
                         if (a->column != b->column) return a->column < b->column;
                         if (a->code != b->code) return a->code < b->code;
                         return a->name < b->name;
                     });
    return ordered;
}


void print_bind_diagnostics(const bind::BindResult& result, std::ostream& out) {
    for (const bind::BindDiagnostic* item : sorted_diagnostics(result)) {
        const bind::BindDiagnostic& diagnostic = *item;
        const std::string location = bind_location(diagnostic);
        bool prefixed = false;
        if (!location.empty()) {
            out << location;
            prefixed = true;
        }
        if (!diagnostic.path.empty()) {
            out << (prefixed ? " " : "") << "[" << diagnostic.path << "]";
            prefixed = true;
        }
        if (prefixed) out << ": ";
        out << (diagnostic.severity == bind::Severity::Error ? "error "
                                                           : "warning ")
            << diagnostic.code << ": " << diagnostic.message << "\n";
        for (const bind::Candidate& candidate : diagnostic.candidates) {
            out << "  candidate: kind=" << candidate.kind
                << " name=" << tsv_field(candidate.name)
                << " tag=" << hex_u32(candidate.tag)
                << " lib=" << candidate.lib
                << " owner=" << tsv_field(candidate.owner)
                << " detail=" << tsv_field(candidate.detail) << "\n";
        }
    }
}


// ---------- exe：真实 AST → 方法机器码 → 模板 OBJ → link.exe → PE32（W16） ----------

bool status_is_codegen_not_implemented(const common::Status& status) {
    return status.message().rfind("codegen not implemented", 0) == 0;
}
}  // namespace ecxx::cli
