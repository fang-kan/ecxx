// 支持库 GetNewInf 原生布局，三处共用。
#pragma once

#include <cstddef>
#include <cstdint>

namespace ecxx::libmeta::native {

// LIB_PROPERTY_INFO（lib2.h，20B）：窗口单元类型的属性。
struct NativePropertyInfo {
    std::uint32_t name;
    std::uint32_t eg_name;
    std::uint32_t explain;
    std::int16_t type;
    std::uint16_t state;
    std::uint32_t pick;
};
static_assert(sizeof(NativePropertyInfo) == 20,
              "LIB_PROPERTY_INFO must be 20 bytes");
static_assert(offsetof(NativePropertyInfo, type) == 12,
              "property.type offset");
static_assert(offsetof(NativePropertyInfo, state) == 14,
              "property.state offset");

// LIB_DATA_TYPE_INFO（lib2.h，56B）：数据类型/窗口单元类型。
struct NativeDataTypeInfo {
    std::uint32_t name;
    std::uint32_t eg_name;
    std::uint32_t explain;
    std::int32_t cmd_count;
    std::uint32_t cmd_indices;
    std::uint32_t state;
    std::uint32_t unit_bmp_id;
    std::int32_t event_count;
    std::uint32_t events;
    std::int32_t property_count;
    std::uint32_t properties;
    std::uint32_t get_interface;
    std::int32_t element_count;
    std::uint32_t elements;
};
static_assert(sizeof(NativeDataTypeInfo) == 56,
              "LIB_DATA_TYPE_INFO must be 56 bytes");
static_assert(offsetof(NativeDataTypeInfo, cmd_count) == 12,
              "type.cmd_count offset");
static_assert(offsetof(NativeDataTypeInfo, property_count) == 36,
              "type.property_count offset");
static_assert(offsetof(NativeDataTypeInfo, properties) == 40,
              "type.properties offset");
static_assert(offsetof(NativeDataTypeInfo, get_interface) == 44,
              "type.iface offset");

// LIB_INFO（lib2.h，144B）：支持库信息。
struct NativeLibInfo {
    std::uint32_t format_version;
    std::uint32_t guid;
    std::int32_t major_version;
    std::int32_t minor_version;
    std::int32_t build_number;
    std::int32_t req_sys_major;
    std::int32_t req_sys_minor;
    std::int32_t req_krnl_major;
    std::int32_t req_krnl_minor;
    std::uint32_t name;
    std::int32_t language;
    std::uint32_t explain;
    std::uint32_t state;
    std::uint32_t author;
    std::uint32_t zip_code;
    std::uint32_t address;
    std::uint32_t photo;
    std::uint32_t fax;
    std::uint32_t email;
    std::uint32_t homepage;
    std::uint32_t other;
    std::int32_t datatype_count;
    std::uint32_t datatypes;
    std::int32_t category_count;
    std::uint32_t categories;
    std::int32_t cmd_count;
    std::uint32_t cmd_infos;
    std::uint32_t cmd_funcs;
    std::uint32_t run_addin_fn;
    std::uint32_t addin_info;
    std::uint32_t notify;
    std::uint32_t super_template;
    std::uint32_t super_template_info;
    std::int32_t const_count;
    std::uint32_t constants;
    std::uint32_t depend_files;
};
static_assert(sizeof(NativeLibInfo) == 0x90, "LIB_INFO must be 144 bytes");
static_assert(offsetof(NativeLibInfo, datatype_count) == 0x54,
              "LIB_INFO.datatype_count offset");
static_assert(offsetof(NativeLibInfo, datatypes) == 0x58,
              "LIB_INFO.datatypes offset");
static_assert(offsetof(NativeLibInfo, cmd_count) == 0x64,
              "LIB_INFO.cmd_count offset");
static_assert(offsetof(NativeLibInfo, cmd_infos) == 0x68,
              "LIB_INFO.cmd_infos offset");
static_assert(offsetof(NativeLibInfo, cmd_funcs) == 0x6C,
              "LIB_INFO.cmd_funcs offset");
static_assert(offsetof(NativeLibInfo, const_count) == 0x84,
              "LIB_INFO.const_count offset");
static_assert(offsetof(NativeLibInfo, constants) == 0x88,
              "LIB_INFO.constants offset");

}  // namespace ecxx::libmeta::native
