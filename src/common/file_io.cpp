#include "common/file_io.h"

#include "common/encoding.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <limits>
#include <string>
#include <utility>

namespace ecxx::common {
namespace {

constexpr std::size_t kChunkSize = 1u << 20;  // 1 MiB

struct HandleGuard {
    HANDLE handle = INVALID_HANDLE_VALUE;
    explicit HandleGuard(HANDLE value) : handle(value) {}
    ~HandleGuard() {
        if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
    }
    HandleGuard(const HandleGuard&) = delete;
    HandleGuard& operator=(const HandleGuard&) = delete;
};

std::string win32_error_text(DWORD error) {
    LPWSTR buffer = nullptr;
    const DWORD length = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
            FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, error, 0, reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
    std::string text;
    if (length > 0 && buffer != nullptr) {
        auto converted = wide_to_utf8(std::wstring_view(buffer, length));
        if (converted.ok()) text = converted.take();
        LocalFree(buffer);
    }
    while (!text.empty()) {
        const char last = text.back();
        if (last != '\r' && last != '\n' && last != ' ' && last != '\t') break;
        text.pop_back();
    }
    if (text.empty()) {
        text = "Windows error ";
        text += std::to_string(static_cast<unsigned long>(error));
    }
    return text;
}

Status path_failure(std::string_view action, std::string_view path, DWORD error) {
    std::string message(action);
    message += " failed for '";
    message += path;
    message += "': ";
    message += win32_error_text(error);
    message += " (error ";
    message += std::to_string(static_cast<unsigned long>(error));
    message += ")";
    return Status::failure(std::move(message));
}

Result<std::wstring> to_wide_path(std::string_view path) {
    if (path.empty()) return Status::failure("path is empty");
    if (path.find('\0') != std::string_view::npos) {
        return Status::failure("path contains embedded NUL");
    }
    auto wide = utf8_to_wide(path);
    if (!wide.ok()) {
        return Status::failure("invalid UTF-8 path: " + wide.status().to_string());
    }
    return wide;
}

bool is_separator(char value) {
    return value == '/' || value == '\\';
}

}  // namespace

Result<std::vector<std::uint8_t>> read_all(std::string_view utf8_path) {
    auto wide = to_wide_path(utf8_path);
    if (!wide.ok()) return wide.status();

    const DWORD attributes = GetFileAttributesW(wide.value().c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        return path_failure("open", utf8_path, GetLastError());
    }
    if ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return Status::failure("read failed for '" + std::string(utf8_path) +
                               "': is a directory");
    }

    HandleGuard file(CreateFileW(wide.value().c_str(), GENERIC_READ,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                 nullptr, OPEN_EXISTING,
                                 FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
                                 nullptr));
    if (file.handle == INVALID_HANDLE_VALUE) {
        return path_failure("open", utf8_path, GetLastError());
    }

    LARGE_INTEGER file_size{};
    if (!GetFileSizeEx(file.handle, &file_size)) {
        return path_failure("size query", utf8_path, GetLastError());
    }
    if (file_size.QuadPart < 0 ||
        static_cast<unsigned long long>(file_size.QuadPart) >
            static_cast<unsigned long long>(std::numeric_limits<std::size_t>::max())) {
        return Status::failure("read failed for '" + std::string(utf8_path) +
                               "': file is too large");
    }

    std::vector<std::uint8_t> data(static_cast<std::size_t>(file_size.QuadPart));
    std::size_t offset = 0;
    while (offset < data.size()) {
        const std::size_t request = std::min(kChunkSize, data.size() - offset);
        DWORD received = 0;
        if (!ReadFile(file.handle, data.data() + offset, static_cast<DWORD>(request),
                      &received, nullptr)) {
            return path_failure("read", utf8_path, GetLastError());
        }
        if (received == 0) {
            return Status::failure("read failed for '" + std::string(utf8_path) +
                                   "': unexpected end of file");
        }
        offset += received;
    }
    return data;
}

Result<std::uint64_t> file_size(std::string_view utf8_path) {
    auto wide = to_wide_path(utf8_path);
    if (!wide.ok()) return wide.status();

    WIN32_FILE_ATTRIBUTE_DATA attributes{};
    if (!GetFileAttributesExW(wide.value().c_str(), GetFileExInfoStandard,
                              &attributes)) {
        return path_failure("size query", utf8_path, GetLastError());
    }
    if ((attributes.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return Status::failure("size query failed for '" +
                               std::string(utf8_path) + "': is a directory");
    }
    return (static_cast<std::uint64_t>(attributes.nFileSizeHigh) << 32) |
           static_cast<std::uint64_t>(attributes.nFileSizeLow);
}

Result<std::uint64_t> file_time(std::string_view utf8_path) {
    auto wide = to_wide_path(utf8_path);
    if (!wide.ok()) return wide.status();

    WIN32_FILE_ATTRIBUTE_DATA attributes{};
    if (!GetFileAttributesExW(wide.value().c_str(), GetFileExInfoStandard,
                              &attributes)) {
        return path_failure("time query", utf8_path, GetLastError());
    }
    if ((attributes.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return Status::failure("time query failed for '" +
                               std::string(utf8_path) + "': is a directory");
    }
    return (static_cast<std::uint64_t>(attributes.ftLastWriteTime.dwHighDateTime)
            << 32) |
           static_cast<std::uint64_t>(
               attributes.ftLastWriteTime.dwLowDateTime);
}

Status write_all(std::string_view utf8_path, std::span<const std::uint8_t> data) {
    auto wide = to_wide_path(utf8_path);
    if (!wide.ok()) return wide.status();

    HandleGuard file(CreateFileW(wide.value().c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                                 nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (file.handle == INVALID_HANDLE_VALUE) {
        return path_failure("create", utf8_path, GetLastError());
    }

    std::size_t offset = 0;
    while (offset < data.size()) {
        const std::size_t request = std::min(kChunkSize, data.size() - offset);
        DWORD written = 0;
        if (!WriteFile(file.handle, data.data() + offset, static_cast<DWORD>(request),
                       &written, nullptr)) {
            return path_failure("write", utf8_path, GetLastError());
        }
        if (written == 0) {
            return Status::failure("write failed for '" + std::string(utf8_path) +
                                   "': wrote 0 bytes");
        }
        offset += written;
    }
    return {};
}

Status remove_file(std::string_view utf8_path) {
    auto wide = to_wide_path(utf8_path);
    if (!wide.ok()) return wide.status();
    if (!DeleteFileW(wide.value().c_str())) {
        return path_failure("delete", utf8_path, GetLastError());
    }
    return {};
}

bool path_exists(std::string_view utf8_path) {
    auto wide = to_wide_path(utf8_path);
    if (!wide.ok()) return false;
    return GetFileAttributesW(wide.value().c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::string path_join(std::string_view base, std::string_view child) {
    if (base.empty()) return std::string(child);
    if (child.empty()) return std::string(base);
    std::string result(base);
    if (!is_separator(base.back()) && !is_separator(child.front())) {
        result.push_back('\\');
    }
    result.append(child);
    return result;
}

std::string parent_path(std::string_view path) {
    if (path.empty()) return {};
    std::size_t end = path.size();
    while (end > 0 && is_separator(path[end - 1])) --end;
    if (end == 0) return {};
    const std::size_t separator = path.find_last_of("/\\", end - 1);
    if (separator == std::string_view::npos) return {};
    if (separator == 0) return std::string(path.substr(0, 1));
    return std::string(path.substr(0, separator));
}

std::string file_name(std::string_view path) {
    if (path.empty()) return {};
    const std::size_t separator = path.find_last_of("/\\");
    if (separator == std::string_view::npos) return std::string(path);
    return std::string(path.substr(separator + 1));
}

std::string extension(std::string_view path) {
    const std::string name = file_name(path);
    const std::size_t dot = name.find_last_of('.');
    if (dot == std::string::npos || dot == 0) return {};
    return name.substr(dot);
}

std::string stem(std::string_view path) {
    const std::string name = file_name(path);
    const std::string suffix = extension(name);
    if (suffix.empty()) return name;
    return name.substr(0, name.size() - suffix.size());
}

}  // namespace ecxx::common
