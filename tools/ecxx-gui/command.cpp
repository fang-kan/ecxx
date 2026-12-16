#include "command.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cwchar>
#include <utility>

namespace ecxxgui {
namespace {

std::size_t root_length(const std::wstring& path) {
    if (path.size() >= 2 && path[1] == L':') {
        if (path.size() >= 3 && (path[2] == L'\\' || path[2] == L'/')) {
            return 3;
        }
        return 2;
    }
    if (!path.empty() && (path[0] == L'\\' || path[0] == L'/')) return 1;
    return 0;
}

// 去掉尾部斜杠，但保留根（"C:\"、"/"）。
std::wstring strip_trailing_separators(const std::wstring& path) {
    const std::size_t root = root_length(path);
    std::size_t end = path.size();
    while (end > root && (path[end - 1] == L'\\' || path[end - 1] == L'/')) {
        --end;
    }
    return path.substr(0, end);
}

CommandPlan make_error(std::wstring message) {
    CommandPlan plan;
    plan.error = std::move(message);
    return plan;
}

void fill_plan(CommandPlan& plan, const std::wstring& ecxx,
               std::vector<std::wstring> args, const std::wstring& output,
               const std::wstring& working_dir) {
    plan.ecxx_path = ecxx;
    plan.args = std::move(args);
    plan.output_path = output;
    plan.working_dir = working_dir;
    plan.command_line = build_command_line(ecxx, plan.args);
    plan.ok = true;
}

constexpr wchar_t kEcxxMissing[] =
    L"未找到 ecxx.exe：请把 ecxx.exe 放到本程序同目录、"
    L"开发树 build 目录，或加入 PATH。";

}  // namespace

std::wstring make_absolute(const std::wstring& path) {
    if (path.empty()) return path;
    const DWORD needed =
        GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    if (needed == 0) return path;
    std::wstring buffer(needed, L'\0');
    const DWORD written = GetFullPathNameW(path.c_str(), needed,
                                           buffer.data(), nullptr);
    if (written == 0 || written >= needed) return path;
    buffer.resize(written);
    return buffer;
}

std::wstring path_join(const std::wstring& directory,
                       const std::wstring& name) {
    if (directory.empty()) return name;
    if (name.empty()) return directory;
    const wchar_t last = directory.back();
    if (last == L'\\' || last == L'/') return directory + name;
    return directory + L'\\' + name;
}

std::wstring parent_directory(const std::wstring& path) {
    const std::wstring p = strip_trailing_separators(path);
    if (p.empty()) return L".";
    const std::size_t root = root_length(p);
    const std::size_t position = p.find_last_of(L"\\/");
    if (position == std::wstring::npos) return L".";
    if (position + 1 == root) return p.substr(0, root);
    if (position < root) return p.substr(0, root);
    return p.substr(0, position);
}

std::wstring file_name(const std::wstring& path) {
    const std::wstring p = strip_trailing_separators(path);
    const std::size_t root = root_length(p);
    if (p.size() <= root) return L"";
    const std::size_t position = p.find_last_of(L"\\/");
    if (position == std::wstring::npos) return p;
    return p.substr(position + 1);
}

std::wstring file_stem(const std::wstring& path) {
    const std::wstring name = file_name(path);
    if (name.empty()) return name;
    const std::size_t dot = name.rfind(L'.');
    if (dot == std::wstring::npos || dot == 0) return name;
    return name.substr(0, dot);
}

namespace {

bool extension_equals(const std::wstring& path, const wchar_t* extension) {
    const std::wstring name = file_name(path);
    const std::size_t dot = name.rfind(L'.');
    if (dot == std::wstring::npos) return false;
    return _wcsicmp(name.c_str() + dot, extension) == 0;
}

// 文本工程编译产物命名：目录名/词干以 .txt 结尾时去掉该后缀。
// 例：`工程.txt`、`工程.txt.e` 都输出 `工程.exe`。大小写不敏感；
// 只剩 ".txt" 本身时保留原名，避免生成空词干。
std::wstring strip_txt_suffix(std::wstring name) {
    constexpr std::size_t kTxtLength = 4;  // L".txt"
    if (name.size() > kTxtLength &&
        _wcsicmp(name.c_str() + name.size() - kTxtLength, L".txt") == 0) {
        name.resize(name.size() - kTxtLength);
    }
    return name;
}

}  // namespace

bool is_e_file_name(const std::wstring& path) {
    return extension_equals(path, L".e");
}

bool is_ec_file_name(const std::wstring& path) {
    return extension_equals(path, L".ec");
}

TargetKind classify_kind(const std::wstring& path, bool exists,
                         bool is_directory) {
    if (!exists) return TargetKind::Missing;
    if (is_directory) return TargetKind::Directory;
    if (is_e_file_name(path)) return TargetKind::EFile;
    if (is_ec_file_name(path)) return TargetKind::EcFile;
    return TargetKind::OtherFile;
}

TargetInfo make_target_info(const std::wstring& path, TargetKind kind) {
    TargetInfo info;
    info.kind = kind;
    info.path = make_absolute(path);
    info.name = file_name(info.path);
    info.stem = (kind == TargetKind::Directory) ? info.name
                                                : file_stem(info.path);
    info.parent = parent_directory(info.path);
    return info;
}

TargetInfo classify_target(const std::wstring& path) {
    const std::wstring absolute = make_absolute(path);
    const DWORD attributes = GetFileAttributesW(absolute.c_str());
    const bool exists = attributes != INVALID_FILE_ATTRIBUTES;
    const bool is_directory =
        exists && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    return make_target_info(
        path, classify_kind(absolute, exists, is_directory));
}

bool path_exists(const std::wstring& path) {
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool is_directory_path(const std::wstring& path) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES &&
           (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

std::wstring default_e2t_output(const std::wstring& e_path) {
    return path_join(parent_directory(e_path), file_stem(e_path) + L".txt");
}

std::wstring default_t2e_output(const std::wstring& project_dir) {
    // 输出放在工程目录的上一层（父目录），文件名取工程目录最后一级。
    std::wstring name = file_name(project_dir);
    if (name.empty()) {
        // 驱动器/共享根没有最后一级目录名；退回在根内写 project.e。
        return path_join(project_dir, L"project.e");
    }
    return path_join(parent_directory(project_dir), name + L".e");
}

namespace {

bool is_space_w(wchar_t ch) {
    return ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n';
}

bool is_digit_w(wchar_t ch) { return ch >= L'0' && ch <= L'9'; }

// 配置文本优先按 UTF-8（严格）解码，失败退回系统 ANSI 代码页。
std::wstring decode_config_bytes(const std::string& bytes, std::size_t offset) {
    if (offset >= bytes.size()) return std::wstring();
    const char* data = bytes.data() + offset;
    const int length = static_cast<int>(bytes.size() - offset);
    int needed = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, data,
                                     length, nullptr, 0);
    UINT code_page = CP_UTF8;
    DWORD flags = MB_ERR_INVALID_CHARS;
    if (needed <= 0) {
        code_page = CP_ACP;
        flags = 0;
        needed = MultiByteToWideChar(code_page, flags, data, length, nullptr, 0);
    }
    if (needed <= 0) return std::wstring();
    std::wstring text(static_cast<std::size_t>(needed), L'\0');
    if (MultiByteToWideChar(code_page, flags, data, length, text.data(),
                            needed) <= 0) {
        return std::wstring();
    }
    return text;
}

}  // namespace

std::optional<int> parse_program_type(const std::wstring& config_text) {
    const std::wstring key = L"\"程序类型\"";
    std::size_t search = 0;
    while ((search = config_text.find(key, search)) != std::wstring::npos) {
        // 仅接受对象成员位置（前一个非空白字符为 '{' 或 ','），避免命中
        // 描述等字符串值里的同名文本。
        std::size_t previous = search;
        while (previous > 0 && is_space_w(config_text[previous - 1])) {
            --previous;
        }
        const bool key_context =
            previous > 0 && (config_text[previous - 1] == L'{' ||
                             config_text[previous - 1] == L',');
        if (key_context) {
            std::size_t cursor = search + key.size();
            while (cursor < config_text.size() &&
                   is_space_w(config_text[cursor])) {
                ++cursor;
            }
            if (cursor < config_text.size() && config_text[cursor] == L':') {
                ++cursor;
                while (cursor < config_text.size() &&
                       is_space_w(config_text[cursor])) {
                    ++cursor;
                }
                bool negative = false;
                if (cursor < config_text.size() &&
                    config_text[cursor] == L'-') {
                    negative = true;
                    ++cursor;
                }
                if (cursor < config_text.size() &&
                    is_digit_w(config_text[cursor])) {
                    long long value = 0;
                    while (cursor < config_text.size() &&
                           is_digit_w(config_text[cursor])) {
                        value = value * 10 + (config_text[cursor] - L'0');
                        if (value > 100000000LL) return std::nullopt;
                        ++cursor;
                    }
                    return static_cast<int>(negative ? -value : value);
                }
                return std::nullopt;
            }
        }
        search += key.size();
    }
    return std::nullopt;
}

std::optional<int> read_project_program_type(const std::wstring& project_dir) {
    if (project_dir.empty()) return std::nullopt;
    const std::wstring path = path_join(project_dir, kProjectConfigFileName);
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return std::nullopt;
    LARGE_INTEGER size{};
    std::string bytes;
    bool ok = GetFileSizeEx(file, &size) != 0 && size.QuadPart > 0 &&
              size.QuadPart <= (1 << 20);
    if (ok) {
        bytes.resize(static_cast<std::size_t>(size.QuadPart));
        DWORD read = 0;
        ok = ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()),
                      &read, nullptr) != 0 &&
             read == static_cast<DWORD>(bytes.size());
    }
    CloseHandle(file);
    if (!ok) return std::nullopt;
    // 跳过 UTF-8 BOM（易语言 e2t 生成的配置带 BOM）。
    std::size_t offset = 0;
    if (bytes.size() >= 3 &&
        static_cast<unsigned char>(bytes[0]) == 0xEF &&
        static_cast<unsigned char>(bytes[1]) == 0xBB &&
        static_cast<unsigned char>(bytes[2]) == 0xBF) {
        offset = 3;
    }
    return parse_program_type(decode_config_bytes(bytes, offset));
}

T2eOutputChoice choose_t2e_output(
    const std::wstring& base_path,
    const std::function<bool(const std::wstring&)>& exists,
    unsigned max_suffix) {
    T2eOutputChoice choice;
    if (base_path.empty()) return choice;
    if (!exists(base_path)) {
        choice.path = base_path;
        return choice;
    }
    const std::wstring name = file_name(base_path);
    const std::wstring stem = file_stem(base_path);
    std::wstring extension;
    if (name.size() > stem.size()) {
        extension = name.substr(stem.size());
    }
    const std::wstring parent = parent_directory(base_path);
    for (unsigned suffix = 1; suffix <= max_suffix; ++suffix) {
        const std::wstring candidate =
            path_join(parent, stem + L"(" + std::to_wstring(suffix) + L")" +
                                   extension);
        if (!exists(candidate)) {
            choice.path = candidate;
            choice.suffix = suffix;
            return choice;
        }
    }
    choice.limit_hit = true;
    return choice;
}

const wchar_t* compile_extension(CompileKind kind) {
    switch (kind) {
        case CompileKind::Exe: return L".exe";
        case CompileKind::Dll: return L".dll";
        case CompileKind::Ec: return L".ec";
        case CompileKind::Epk: return L".epk";
    }
    return L".exe";
}

const wchar_t* compile_mode_name(CompileMode mode) {
    switch (mode) {
        case CompileMode::Independent: return L"独立编译";
        case CompileMode::Static: return L"静态编译";
        default: return L"普通编译";
    }
}

const wchar_t* compile_mode_flag(CompileMode mode) {
    switch (mode) {
        case CompileMode::Independent: return L"--independent";
        case CompileMode::Static: return L"--static";
        default: return L"";
    }
}

std::wstring compile_output_path(const std::wstring& input,
                                 bool input_is_directory,
                                 CompileKind kind) {
    const std::wstring extension = compile_extension(kind);
    if (input_is_directory) {
        // 文本工程目录编译：与 t2e 一致，输出放在工程目录的上一层，
        // 文件名取工程目录最后一级（避免产物写回工程目录）。
        std::wstring name = file_name(input);
        if (name.empty()) {
            // 驱动器/共享根没有最后一级目录名；退回在根内写 output。
            return path_join(input, L"output" + extension);
        }
        // 文本工程目录常以 .txt 结尾（e2t 产物）；去掉后再拼扩展，
        // 避免生成 `工程.txt.exe` 这类应用会拒绝启动的名字。
        name = strip_txt_suffix(std::move(name));
        return path_join(parent_directory(input), name + extension);
    }
    std::wstring name = file_stem(input);
    if (name.empty()) name = L"output";
    // `.txt.e`（t2e 产物）的词干仍是 `.txt` 结尾：同样去掉后再拼扩展。
    name = strip_txt_suffix(std::move(name));
    return path_join(parent_directory(input), name + extension);
}

std::wstring quote_argument(const std::wstring& argument) {
    const bool needs_quotes =
        argument.empty() ||
        argument.find_first_of(L" \t\n\v\"") != std::wstring::npos;
    if (!needs_quotes) return argument;

    std::wstring out;
    out.reserve(argument.size() + 2);
    out.push_back(L'"');
    std::size_t index = 0;
    while (index < argument.size()) {
        std::size_t backslashes = 0;
        while (index < argument.size() && argument[index] == L'\\') {
            ++index;
            ++backslashes;
        }
        if (index == argument.size()) {
            // 尾部反斜杠必须加倍，避免转义收尾引号。
            out.append(backslashes * 2, L'\\');
            break;
        }
        if (argument[index] == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
            ++index;
        } else {
            out.append(backslashes, L'\\');
            out.push_back(argument[index]);
            ++index;
        }
    }
    out.push_back(L'"');
    return out;
}

std::wstring build_command_line(const std::wstring& application,
                                const std::vector<std::wstring>& args) {
    std::wstring line = quote_argument(application);
    for (const std::wstring& argument : args) {
        line.push_back(L' ');
        line += quote_argument(argument);
    }
    return line;
}

std::vector<std::wstring> split_path_list(const std::wstring& path_env) {
    std::vector<std::wstring> entries;
    std::size_t start = 0;
    while (start <= path_env.size()) {
        std::size_t end = path_env.find(L';', start);
        if (end == std::wstring::npos) end = path_env.size();
        std::wstring entry = path_env.substr(start, end - start);
        if (entry.size() >= 2 && entry.front() == L'"' &&
            entry.back() == L'"') {
            entry = entry.substr(1, entry.size() - 2);
        }
        if (!entry.empty()) entries.push_back(std::move(entry));
        if (end == path_env.size()) break;
        start = end + 1;
    }
    return entries;
}

CommandPlan make_e2t_plan(const std::wstring& ecxx, const TargetInfo& target) {
    if (ecxx.empty()) return make_error(kEcxxMissing);
    if (target.kind != TargetKind::EFile) {
        return make_error(L"e2t 只接受单个 .e 文件；请拖入 .e 文件。");
    }
    CommandPlan plan;
    const std::wstring output = default_e2t_output(target.path);
    // GUI 的 e2t 总是生成干净目录：先清空 <e 词干>.txt，再写新文本工程。
    // 这样旧文件不会残留并参与后续 t2e/编译（有手工修改需自行备份）。
    fill_plan(plan, ecxx, {L"e2t", L"--clean", target.path, output}, output,
              target.parent);
    return plan;
}

CommandPlan make_t2e_plan(const std::wstring& ecxx, const TargetInfo& target,
                          const std::wstring& output_path,
                          std::optional<int> program_type) {
    if (ecxx.empty()) return make_error(kEcxxMissing);
    if (target.kind != TargetKind::Directory) {
        return make_error(L"t2e 只接受文本工程目录；请拖入文件夹。");
    }
    const std::wstring output = output_path.empty()
                                    ? default_t2e_output(target.path)
                                    : output_path;
    std::vector<std::wstring> args{L"t2e", target.path, output};
    // 易模块工程：只写依赖模块的公开声明桩（0x0C 导入 + 19B 声明），
    // 避免默认 t2e 把私有实现全部内联导致易语言加载卡死。
    if (program_type && *program_type == kProgramTypeModule) {
        args.emplace_back(L"--module-decls");
    }
    CommandPlan plan;
    fill_plan(plan, ecxx, std::move(args), output,
              parent_directory(target.path));
    return plan;
}

CommandPlan make_compile_plan(const std::wstring& ecxx,
                              const TargetInfo& target, CompileKind kind,
                              bool debug_build, CompileMode mode) {
    if (ecxx.empty()) return make_error(kEcxxMissing);
    const bool is_directory = target.kind == TargetKind::Directory;
    if (kind == CompileKind::Epk) {
        // epk 输入为模块 .e 文件、模块工程目录或 .ec 文件。程序类型（易模块
        // 1000）校验交给 CLI：`ecxx epk` 对非模块 .e 报 EXE_MODULE_PROJECT。
        if (target.kind != TargetKind::EFile &&
            target.kind != TargetKind::EcFile && !is_directory) {
            return make_error(
                L"EPK 只接受易模块 `.e`、模块工程目录或 `.ec` 文件。");
        }
    } else if (target.kind != TargetKind::EFile && !is_directory) {
        return make_error(L"编译只接受 .e 文件或文本工程目录。");
    }
    // 静态编译不支持调试模式（与 CLI `STATIC_DEBUG_UNSUPPORTED` 对齐）。
    if (debug_build && mode == CompileMode::Static &&
        (kind == CompileKind::Exe || kind == CompileKind::Dll)) {
        return make_error(
            L"静态编译不支持调试模式：`--static` 与 `--debug-build` 互斥；"
            L"请去掉调试模式，或改用默认/独立编译。");
    }
    const std::wstring output =
        compile_output_path(target.path, is_directory, kind);
    const wchar_t* command = L"exe";
    if (kind == CompileKind::Ec) command = L"ec";
    if (kind == CompileKind::Epk) command = L"epk";

    std::vector<std::wstring> args;
    args.emplace_back(command);
    // 编译方式只对 EXE/DLL（exe 子命令）生效；EC/EPK 忽略。
    if (kind == CompileKind::Exe || kind == CompileKind::Dll) {
        const wchar_t* mode_flag = compile_mode_flag(mode);
        if (mode_flag[0] != L'\0') args.emplace_back(mode_flag);
    }
    // 调试标志对 EXE/DLL/EC/EPK 全部生效。
    if (debug_build) args.emplace_back(L"--debug-build");
    args.push_back(target.path);
    args.push_back(output);

    CommandPlan plan;
    fill_plan(plan, ecxx, std::move(args), output, target.parent);
    return plan;
}

// 调试 exe 与发布编译同层（源码所在层）：.e 放同目录，文本工程目录放其
// 上一层；易语言 runtime 启动时把当前目录设为 exe 所在目录，因此调试 exe
// 的目录就是运行目录（程序可读取同层依赖文件）。
std::wstring default_debug_output(const TargetInfo& target) {
    const bool is_directory = target.kind == TargetKind::Directory;
    std::wstring name = is_directory ? file_name(target.path)
                                     : file_stem(target.path);
    if (name.empty()) name = L"output";
    name = strip_txt_suffix(std::move(name));
    return path_join(parent_directory(target.path), name + L"_debug.exe");
}

CommandPlan make_test_plan(const std::wstring& ecxx, const TargetInfo& target,
                           unsigned timeout_seconds) {
    if (ecxx.empty()) return make_error(kEcxxMissing);
    if (target.kind != TargetKind::EFile &&
        target.kind != TargetKind::Directory) {
        return make_error(
            L"测试只接受 .e 文件或文本工程目录；请拖入 .e 文件或文件夹。");
    }
    const std::wstring output = default_debug_output(target);
    CommandPlan plan;
    fill_plan(plan, ecxx,
              {L"test", L"--timeout", std::to_wstring(timeout_seconds),
               L"--out", output, target.path},
              output, target.parent);
    return plan;
}

CommandPlan plan_e2t(const std::wstring& ecxx, const std::wstring& path) {
    return make_e2t_plan(ecxx, classify_target(path));
}

CommandPlan plan_t2e(const std::wstring& ecxx, const std::wstring& path) {
    const TargetInfo target = classify_target(path);
    if (target.kind != TargetKind::Directory) {
        return make_t2e_plan(ecxx, target);
    }
    const std::wstring base = default_t2e_output(target.path);
    const T2eOutputChoice choice = choose_t2e_output(
        base, [](const std::wstring& candidate) {
            return path_exists(candidate);
        });
    if (choice.path.empty()) {
        return make_error(
            L"t2e 输出副本名已达上限（" +
            std::to_wstring(kT2eMaxSuffix) + L"），请清理已有文件。");
    }
    return make_t2e_plan(ecxx, target, choice.path,
                         read_project_program_type(target.path));
}

CommandPlan plan_compile(const std::wstring& ecxx, const std::wstring& path,
                         CompileKind kind, bool debug_build,
                         CompileMode mode) {
    return make_compile_plan(ecxx, classify_target(path), kind, debug_build,
                             mode);
}

CommandPlan plan_test(const std::wstring& ecxx, const std::wstring& path) {
    return make_test_plan(ecxx, classify_target(path));
}

std::wstring locate_ecxx_with(
    const std::wstring& exe_dir, const std::wstring& path_env,
    const std::function<bool(const std::wstring&)>& exists) {
    std::vector<std::wstring> candidates;
    const std::wstring base =
        make_absolute(exe_dir.empty() ? std::wstring(L".") : exe_dir);
    candidates.push_back(path_join(base, L"ecxx.exe"));
    candidates.push_back(make_absolute(
        path_join(path_join(base, L"..\\..\\build"), L"ecxx.exe")));
    for (const std::wstring& entry : split_path_list(path_env)) {
        candidates.push_back(path_join(entry, L"ecxx.exe"));
    }
    for (const std::wstring& candidate : candidates) {
        const std::wstring absolute = make_absolute(candidate);
        if (exists(absolute)) return absolute;
    }
    return std::wstring();
}

std::wstring locate_ecxx(const std::wstring& exe_dir,
                         const std::wstring& path_env) {
    return locate_ecxx_with(
        exe_dir, path_env, [](const std::wstring& path) {
            const DWORD attributes = GetFileAttributesW(path.c_str());
            return attributes != INVALID_FILE_ATTRIBUTES &&
                   (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
        });
}

}  // namespace ecxxgui
