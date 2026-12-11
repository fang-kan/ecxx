#include "libmeta/view.h"

#include <utility>

namespace ecxx::libmeta {
namespace {

const std::string* non_empty(const std::string& value) {
    return value.empty() ? nullptr : &value;
}

}  // namespace

const std::string& LibMetadata::short_name() const {
    static const std::string kEmpty;
    return info != nullptr ? info->short_name : kEmpty;
}

std::size_t LibMetadata::command_count() const {
    return info != nullptr ? info->commands.size() : 0;
}

std::size_t LibMetadata::type_count() const {
    return info != nullptr ? info->types.size() : 0;
}

std::size_t LibMetadata::constant_count() const {
    return info != nullptr ? info->constants.size() : 0;
}

const libmeta::CommandInfo* LibMetadata::command(std::uint32_t index) const {
    if (info == nullptr || index >= info->commands.size()) return nullptr;
    return &info->commands[index];
}

const std::string* LibMetadata::command_name(std::uint32_t index) const {
    const libmeta::CommandInfo* entry = command(index);
    return entry != nullptr ? non_empty(entry->name) : nullptr;
}

const std::string* LibMetadata::command_eg_name(std::uint32_t index) const {
    const libmeta::CommandInfo* entry = command(index);
    return entry != nullptr ? non_empty(entry->eg_name) : nullptr;
}

std::uint16_t LibMetadata::command_reserved(std::uint32_t index) const {
    const libmeta::CommandInfo* entry = command(index);
    return entry != nullptr ? entry->reserved : 0;
}

std::uint32_t LibMetadata::command_return_type(std::uint32_t index) const {
    const libmeta::CommandInfo* entry = command(index);
    return entry != nullptr ? entry->ret_type : 0;
}

std::int32_t LibMetadata::command_arg_count(std::uint32_t index) const {
    const libmeta::CommandInfo* entry = command(index);
    return entry != nullptr ? entry->arg_count : 0;
}

const std::vector<libmeta::ArgInfo>* LibMetadata::command_args(
    std::uint32_t index) const {
    const libmeta::CommandInfo* entry = command(index);
    return entry != nullptr ? &entry->args : nullptr;
}

bool LibMetadata::is_member(std::uint32_t index) const {
    const libmeta::CommandInfo* entry = command(index);
    return entry != nullptr && entry->is_member();
}

const std::string* LibMetadata::type_name(std::uint32_t index) const {
    if (info == nullptr || index >= info->types.size()) return nullptr;
    return non_empty(info->types[index].name);
}

const std::string* LibMetadata::constant_name(std::uint32_t index) const {
    if (info == nullptr || index >= info->constants.size()) return nullptr;
    return non_empty(info->constants[index].name);
}

const std::string* LibMetadata::type_event_name(
    std::uint32_t type_index, std::uint32_t event_index) const {
    if (info == nullptr || type_index >= info->types.size()) return nullptr;
    const std::vector<libmeta::EventInfo>& events =
        info->types[type_index].events;
    if (event_index >= events.size()) return nullptr;
    return non_empty(events[event_index].name);
}

std::size_t LibMetadata::type_event_count(std::uint32_t type_index) const {
    if (info == nullptr || type_index >= info->types.size()) return 0;
    return info->types[type_index].events.size();
}

const std::string* LibMetadata::type_element_name(
    std::uint32_t type_index, std::uint32_t element_index) const {
    if (info == nullptr || type_index >= info->types.size()) return nullptr;
    const std::vector<libmeta::DataTypeElementInfo>& elements =
        info->types[type_index].elements;
    if (element_index >= elements.size()) return nullptr;
    if (const std::string* name = non_empty(elements[element_index].name)) {
        return name;
    }
    return non_empty(elements[element_index].eg_name);
}

const std::string* LibMetadata::type_property_name(
    std::uint32_t type_index, std::uint32_t property_index) const {
    if (info == nullptr || type_index >= info->types.size()) return nullptr;
    const std::vector<libmeta::DataTypePropertyInfo>& properties =
        info->types[type_index].properties;
    if (property_index >= properties.size()) return nullptr;
    if (const std::string* name = non_empty(properties[property_index].name)) {
        return name;
    }
    return non_empty(properties[property_index].eg_name);
}

bool LibMetadataSet::load(std::string_view short_name,
                          std::string_view project_dir) {
    if (short_name.empty()) return false;
    const std::string name(short_name);
    if (libs.find(name) != libs.end()) return true;

    libmeta::LoadOptions load_options;
    load_options.project_dir = std::string(project_dir);
    auto result = libmeta::load_library(name, load_options);
    if (!result.ok()) {
        ++missing;
        if (!warning.empty()) warning += "; ";
        warning += "支持库元数据不可用: " + name + "（" +
                   result.status().to_string() + "），回退 " + name + ":索引";
        return false;
    }

    LibMetadata metadata;
    metadata.info = result.take();
    libs.emplace(name, std::move(metadata));
    ++loaded;
    return true;
}

const LibMetadata* LibMetadataSet::find(std::string_view short_name) const {
    const auto found = libs.find(std::string(short_name));
    return found == libs.end() ? nullptr : &found->second;
}

LibMetadata* LibMetadataSet::find(std::string_view short_name) {
    const auto found = libs.find(std::string(short_name));
    return found == libs.end() ? nullptr : &found->second;
}

}  // namespace ecxx::libmeta
