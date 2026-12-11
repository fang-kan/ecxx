// ecxx — 目标平台配置实现（W31b，G6 下移到 link）
#include "link/target_profile.h"

#include "common/encoding.h"
#include "common/file_io.h"
#include "common/json.h"
#include "common/library_env.h"
#include "common/text_util.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ecxx::link {
namespace {

std::string trim_ascii(std::string_view text) {
    return common::trim_ascii_copy(text, common::TrimAscii::kSpaceTabCrLf);
}

std::vector<std::string> split_semicolon(std::string_view text) {
    std::vector<std::string> parts;
    std::size_t position = 0;
    while (position <= text.size()) {
        std::size_t end = text.find(';', position);
        if (end == std::string_view::npos) end = text.size();
        std::string part = trim_ascii(text.substr(position, end - position));
        if (!part.empty()) parts.push_back(std::move(part));
        if (end == text.size()) break;
        position = end + 1;
    }
    return parts;
}

void append_unique_dir(std::vector<std::string>& dirs, std::string dir) {
    const std::string trimmed = trim_ascii(dir);
    if (trimmed.empty()) return;
    const std::string lowered = common::ascii_lower_copy(trimmed);
    for (const std::string& existing : dirs) {
        if (common::ascii_lower_copy(existing) == lowered) return;
    }
    dirs.push_back(trimmed);
}

// 读取 `;` 分隔的目录环境变量。
void append_env_dirs(std::vector<std::string>& dirs, const wchar_t* name) {
    std::wstring buffer(32768, L'\0');
    const DWORD length =
        GetEnvironmentVariableW(name, buffer.data(),
                                static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size()) return;
    auto utf8 =
        common::wide_to_utf8(std::wstring_view(buffer.data(), length));
    if (!utf8.ok()) return;
    for (const std::string& dir : split_semicolon(utf8.value())) {
        append_unique_dir(dirs, dir);
    }
}

common::Status read_string(const common::json::Value& root,
                           std::string_view key, std::string& out) {
    const common::json::Value* value = root.find(key);
    if (value == nullptr) return {};
    if (!value->is_string()) {
        return common::Status::failure("target profile 字段 \"" +
                                       std::string(key) + "\" 必须是字符串");
    }
    out = value->as_string();
    return {};
}

common::Status read_bool(const common::json::Value& root,
                         std::string_view key, bool& out) {
    const common::json::Value* value = root.find(key);
    if (value == nullptr) return {};
    if (!value->is_bool()) {
        return common::Status::failure("target profile 字段 \"" +
                                       std::string(key) + "\" 必须是布尔值");
    }
    out = value->as_bool();
    return {};
}

common::Status read_linker_family(const common::json::Value& root,
                                  LinkerFamily& out) {
    const common::json::Value* value = root.find("linker_family");
    if (value == nullptr) return {};
    if (!value->is_string()) {
        return common::Status::failure(
            "target profile 字段 \"linker_family\" 必须是字符串");
    }
    const std::string lowered = common::ascii_lower_copy(value->as_string());
    if (lowered == "vc6") {
        out = LinkerFamily::kVc6;
        return {};
    }
    if (lowered == "vc2010" || lowered == "vc10" || lowered == "vc2010linker") {
        out = LinkerFamily::kVc2010;
        return {};
    }
    return common::Status::failure(
        "target profile 不支持的 linker_family \"" + value->as_string() +
        "\"（支持 vc6/vc2010）");
}

common::Status read_string_array(const common::json::Value& root,
                                 std::string_view key,
                                 std::vector<std::string>& out) {
    const common::json::Value* value = root.find(key);
    if (value == nullptr) return {};
    if (!value->is_array()) {
        return common::Status::failure("target profile 字段 \"" +
                                       std::string(key) + "\" 必须是字符串数组");
    }
    std::vector<std::string> items;
    items.reserve(value->items().size());
    for (const common::json::Value& item : value->items()) {
        if (!item.is_string()) {
            return common::Status::failure(
                "target profile 字段 \"" + std::string(key) +
                "\" 必须是字符串数组");
        }
        items.push_back(item.as_string());
    }
    out = std::move(items);
    return {};
}

common::Status read_runtime_stub(const common::json::Value& root,
                                 RuntimeStubProfile& stub) {
    const common::json::Value* value = root.find("runtime_stub");
    if (value == nullptr) return {};
    if (value->is_string()) {
        stub.object_path = value->as_string();
        return {};
    }
    if (value->is_object()) {
        if (auto status = read_string(*value, "object_name", stub.object_name);
            !status.ok()) {
            return status;
        }
        if (auto status = read_string(*value, "section", stub.section);
            !status.ok()) {
            return status;
        }
        return read_string(*value, "object_path", stub.object_path);
    }
    return common::Status::failure(
        "target profile 字段 \"runtime_stub\" 必须是字符串或对象");
}

common::Status read_vc6_compat(const common::json::Value& root,
                               Vc6CompatProfile& vc6) {
    const common::json::Value* value = root.find("vc6_compat");
    if (value == nullptr) return {};
    if (value->is_bool()) {
        vc6.enabled = value->as_bool();
        return {};
    }
    if (!value->is_object()) {
        return common::Status::failure(
            "target profile 字段 \"vc6_compat\" 必须是布尔值或对象");
    }
    if (auto status = read_bool(*value, "enabled", vc6.enabled);
        !status.ok()) {
        return status;
    }
    if (auto status = read_string(*value, "linker_path", vc6.linker_path);
        !status.ok()) {
        return status;
    }
    if (auto status = read_string(*value, "lib_dir", vc6.lib_dir);
        !status.ok()) {
        return status;
    }
    if (auto status = read_string(*value, "mfc_lib_dir", vc6.mfc_lib_dir);
        !status.ok()) {
        return status;
    }
    return read_string_array(*value, "arguments", vc6.arguments);
}

}  // namespace

const TargetProfile& default_target_profile() {
    static const TargetProfile profile;
    return profile;
}

const char* target_arch_name(TargetArch arch) noexcept {
    return arch == TargetArch::kX86 ? "x86" : "x64";
}

const char* target_machine_name(TargetArch arch) noexcept {
    return arch == TargetArch::kX86 ? "X86" : "X64";
}

const char* linker_family_name(LinkerFamily family) noexcept {
    return family == LinkerFamily::kVc6 ? "vc6" : "vc2010";
}

const char* target_machine_name(TargetArch arch,
                                LinkerFamily family) noexcept {
    if (family == LinkerFamily::kVc6) {
        return arch == TargetArch::kX86 ? "I386" : "X64";
    }
    return target_machine_name(arch);
}

common::Result<TargetProfile> parse_target_profile(
    std::string_view json_text) {
    auto parsed = common::json::parse(json_text);
    if (!parsed.ok()) return parsed.status();
    const common::json::Value& root = parsed.value();
    if (!root.is_object()) {
        return common::Status::failure("target profile 顶层必须是 JSON 对象");
    }

    TargetProfile profile = default_target_profile();
    if (auto status = read_string(root, "name", profile.name); !status.ok()) {
        return status;
    }
    if (const common::json::Value* arch = root.find("arch");
        arch != nullptr) {
        if (!arch->is_string()) {
            return common::Status::failure(
                "target profile 字段 \"arch\" 必须是字符串");
        }
        const std::string lowered = common::ascii_lower_copy(arch->as_string());
        if (lowered == "x86" || lowered == "i386" || lowered == "i686" ||
            lowered == "x86_32") {
            profile.arch = TargetArch::kX86;
        } else if (lowered == "x64" || lowered == "amd64" ||
                   lowered == "x86_64") {
            profile.arch = TargetArch::kX64;
        } else {
            return common::Status::failure(
                "target profile 不支持的目标架构 \"" + arch->as_string() +
                "\"（支持 x86/x64）");
        }
    }
    if (auto status = read_linker_family(root, profile.linker_family);
        !status.ok()) {
        return status;
    }
    // 显式 VC2010 profile 未给 machine 时沿用旧口径 X86；VC6 默认 I386。
    const bool machine_given = root.find("machine") != nullptr;
    if (!machine_given && profile.linker_family == LinkerFamily::kVc2010) {
        profile.machine = target_machine_name(profile.arch);
    }
    if (auto status = read_string(root, "machine", profile.machine);
        !status.ok()) {
        return status;
    }
    if (auto status = read_string(root, "linker_path", profile.linker_path);
        !status.ok()) {
        return status;
    }
    if (auto status = read_string(root, "vc_lib_dir", profile.vc_lib_dir);
        !status.ok()) {
        return status;
    }
    if (auto status = read_string(root, "mfc_lib_dir", profile.mfc_lib_dir);
        !status.ok()) {
        return status;
    }
    std::vector<std::string> static_dirs;
    if (auto status =
            read_string_array(root, "static_lib_dirs", static_dirs);
        !status.ok()) {
        return status;
    }
    if (root.find("static_lib_dirs") != nullptr) {
        if (static_dirs.empty()) {
            return common::Status::failure(
                "target profile 字段 \"static_lib_dirs\" 不能为空");
        }
        profile.static_lib_dirs = std::move(static_dirs);
    }
    if (auto status =
            read_string(root, "krnln_static_name", profile.krnln_static_name);
        !status.ok()) {
        return status;
    }
    if (auto status = read_string_array(root, "system_libs",
                                        profile.system_libs);
        !status.ok()) {
        return status;
    }
    if (auto status = read_string_array(root, "default_link_arguments",
                                        profile.default_link_arguments);
        !status.ok()) {
        return status;
    }
    if (auto status =
            read_bool(root, "dll_force_mfc_dllmain",
                      profile.dll_force_mfc_dllmain);
        !status.ok()) {
        return status;
    }
    if (auto status =
            read_bool(root, "dll_use_def_file", profile.dll_use_def_file);
        !status.ok()) {
        return status;
    }
    if (auto status = read_bool(root, "dll_manifest", profile.dll_manifest);
        !status.ok()) {
        return status;
    }
    if (auto status = read_runtime_stub(root, profile.runtime_stub);
        !status.ok()) {
        return status;
    }
    if (auto status = read_string_array(root, "support_lib_search_dirs",
                                        profile.support_lib_search_dirs);
        !status.ok()) {
        return status;
    }
    if (auto status = read_vc6_compat(root, profile.vc6_compat);
        !status.ok()) {
        return status;
    }
    if (auto status = read_string(root, "subsystem", profile.subsystem);
        !status.ok()) {
        return status;
    }
    if (auto status = read_string(root, "entry_point", profile.entry_point);
        !status.ok()) {
        return status;
    }
    return profile;
}

common::Result<TargetProfile> load_target_profile(std::string_view path) {
    auto data = common::read_all(path);
    if (!data.ok()) return data.status();
    const std::string_view text(
        reinterpret_cast<const char*>(data.value().data()), data.value().size());
    return parse_target_profile(text);
}

TargetProfile resolved_target_profile(TargetProfile base) {
    std::vector<std::string> env_dirs;
    append_env_dirs(env_dirs, L"ECXX_STATIC_LIB_DIR");
    append_env_dirs(env_dirs, L"ET_STATIC_LIB");
    // 顺序：环境变量（前插，语义不变）→ profile 自带（默认 D:\e\static_lib
    // 或 --target-profile 显式值，不被覆盖/前插）→ 统一降级层（E 根派生
    // static_lib + 旧硬编码 D:\e/C:\e，仅追加）。
    std::vector<std::string> merged;
    merged.reserve(env_dirs.size() + base.static_lib_dirs.size() + 4);
    for (const std::string& dir : env_dirs) append_unique_dir(merged, dir);
    for (const std::string& dir : base.static_lib_dirs) {
        append_unique_dir(merged, dir);
    }
    for (const std::string& dir : common::static_lib_install_dirs()) {
        append_unique_dir(merged, dir);
    }
    base.static_lib_dirs = std::move(merged);
    return base;
}

TargetProfile resolved_target_profile() {
    return resolved_target_profile(default_target_profile());
}

std::string effective_linker_path(const TargetProfile& profile) {
    std::wstring buffer(32768, L'\0');
    const DWORD length = GetEnvironmentVariableW(
        L"ECXX_LINK", buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length > 0 && length < buffer.size()) {
        auto utf8 =
            common::wide_to_utf8(std::wstring_view(buffer.data(), length));
        if (utf8.ok() && !utf8.value().empty()) return utf8.take();
    }
    return profile.linker_path;
}

}  // namespace ecxx::link
