// ecxx — 文件读写与路径工具（UTF-8 路径，内部转 UTF-16 调用 Win32）
#pragma once

#include "common/result.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::common {

// 读取整个文件。不存在、目录、权限不足等返回 Status（含系统错误文本）。
Result<std::vector<std::uint8_t>> read_all(std::string_view utf8_path);

// 查询文件大小（字节），不读取文件内容。不存在/目录/查询失败返回 Status。
// 用于 0x0C 模块记录的大小校验等只需元数据的路径。
Result<std::uint64_t> file_size(std::string_view utf8_path);

// 查询文件最后写入时间（Windows FILETIME，100ns since 1601，等价
// `((HIGH<<32)|LOW)`），不读取文件内容。用于 0x0C 模块记录的时间提示。
Result<std::uint64_t> file_time(std::string_view utf8_path);

// 写入整个文件（覆盖）。内部按块写，不复制调用方缓冲。
Status write_all(std::string_view utf8_path, std::span<const std::uint8_t> data);

// 删除文件；失败（含不存在）返回 Status。
Status remove_file(std::string_view utf8_path);

// 路径是否存在（文件或目录）。非法/空路径返回 false。
bool path_exists(std::string_view utf8_path);

// 路径工具（仅做字符串处理，不访问文件系统；Windows 分隔符）。
// path_join 在必要时补一个反斜杠。
std::string path_join(std::string_view base, std::string_view child);
std::string parent_path(std::string_view path);
std::string file_name(std::string_view path);
// 含点，如 ".gz"；无扩展名返回空。
std::string extension(std::string_view path);
// 文件名去掉最后一个扩展名。
std::string stem(std::string_view path);

}  // namespace ecxx::common
