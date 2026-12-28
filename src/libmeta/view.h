// ecxx — 支持库元数据适配层（W7a2）
//
// 只做 `libmeta::reader` 之上的轻量视图：按短名加载本机已安装的
// `<短名>.fne`（优先）或 `.fnr`，进程内复用 reader 的缓存。**不读取
// `tools/libmeta/*.json`，也没有任何默认 JSON 路径。**
//
// 找不到库时**不失败**：加载方追加 warning，调用方按
// `短名:索引` 回退显示（e2t / parse-txt 的容错要求）。
#pragma once

#include "libmeta/reader.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ecxx::libmeta {

// 一个已加载支持库的只读视图。`info` 指向 reader 进程内缓存对象，
// 其生命周期覆盖整个进程，因此这里不再复制命令/类型/常量表。
struct LibMetadata {
    std::shared_ptr<const libmeta::LibraryInfo> info;

    bool valid() const noexcept { return info != nullptr; }
    const std::string& short_name() const;

    std::size_t command_count() const;
    std::size_t type_count() const;
    std::size_t constant_count() const;
    const libmeta::CommandInfo* command(std::uint32_t index) const;
    const std::string* command_name(std::uint32_t index) const;
    const std::string* command_eg_name(std::uint32_t index) const;
    std::uint16_t command_reserved(std::uint32_t index) const;
    std::uint32_t command_return_type(std::uint32_t index) const;
    std::int32_t command_arg_count(std::uint32_t index) const;
    const std::vector<libmeta::ArgInfo>* command_args(
        std::uint32_t index) const;
    bool is_member(std::uint32_t index) const;

    // 类型/常量下标均为 0 基（与 reader 的 index 字段一致）。
    const std::string* type_name(std::uint32_t index) const;
    const std::string* constant_name(std::uint32_t index) const;
    // 类型事件名（EVENT_INFO2 表下标，0 基）；缺失返回 nullptr。
    const std::string* type_event_name(std::uint32_t type_index,
                                       std::uint32_t event_index) const;
    std::size_t type_event_count(std::uint32_t type_index) const;
    // 元素型类型的数据成员名（LIB_DATA_TYPE_ELEMENT 表下标，0 基）。
    // name 优先、eg_name 兜底；缺失返回 nullptr。成员 TAG = 下标 + 1。
    const std::string* type_element_name(std::uint32_t type_index,
                                         std::uint32_t element_index) const;
    // 窗口单元类型的属性名（LIB_PROPERTY_INFO 表下标，0 基）。
    // name 优先、eg_name 兜底；缺失返回 nullptr。属性 TAG = 下标 + 1。
    const std::string* type_property_name(std::uint32_t type_index,
                                          std::uint32_t property_index) const;
};

// 透明哈希/相等：支持按 string_view 查 libs，避免高频 find 构造临时 string。
struct LibNameHash {
    using is_transparent = void;
    std::size_t operator()(std::string_view name) const noexcept {
        return std::hash<std::string_view>{}(name);
    }
    std::size_t operator()(const std::string& name) const noexcept {
        return operator()(std::string_view(name));
    }
};

struct LibNameEqual {
    using is_transparent = void;
    bool operator()(std::string_view left, std::string_view right)
        const noexcept {
        return left == right;
    }
};

struct LibMetadataSet {
    std::unordered_map<std::string, LibMetadata, LibNameHash, LibNameEqual>
        libs;
    std::string warning;   // 所有加载失败的汇总；空表示全部成功
    std::size_t loaded = 0;
    std::size_t missing = 0;

    // 按短名加载；工程目录可选（用于在本工程目录下查找 .fne/.fnr）。
    // 失败不返回错误，只累计 warning/missing；重复加载命中本集合缓存。
    bool load(std::string_view short_name, std::string_view project_dir = {});

    const LibMetadata* find(std::string_view short_name) const;
    LibMetadata* find(std::string_view short_name);
};

}  // namespace ecxx::libmeta
