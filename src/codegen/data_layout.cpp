// ecxx — 全局/程序集成员变量与自定义类型结构布局（W17/W20c1）实现
#include "codegen/data_layout.h"

#include "common/hex.h"
#include "libmeta/reader.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

namespace ecxx::codegen {
namespace {

constexpr std::uint32_t kTypeBool = 0x80000002u;
constexpr std::uint32_t kTypeText = 0x80000004u;
constexpr std::uint32_t kTypeBinary = 0x80000005u;
constexpr std::uint32_t kTypeDouble = 0x80000601u;
constexpr std::uint32_t kTypeByte = 0x80000101u;
constexpr std::uint32_t kTypeShort = 0x80000201u;
constexpr std::uint32_t kTypeDate = 0x80000003u;
constexpr std::uint32_t kTypeInt64 = 0x80000401u;
// C90-1a：语句型 / 条件语句型（不透明 8B，EDX:EAX）。
constexpr std::uint32_t kTypeStatement = 0x80000008u;
// W20c1：小数型 = IEEE-754 float32，4B 存储（ECL 实测 `1.5 → 00 00 C0 3F`）。
constexpr std::uint32_t kTypeFloat = 0x80000501u;

std::uint32_t align4(std::uint32_t value) noexcept {
    return (value + 3u) & ~3u;
}

std::string hex_tag_suffix(std::uint32_t tag) {
    static const char kHex[] = "0123456789ABCDEF";
    std::string name;
    name.reserve(8);
    for (int shift = 28; shift >= 0; shift -= 4) {
        name.push_back(kHex[(tag >> static_cast<unsigned>(shift)) & 0x0Fu]);
    }
    return name;
}

std::string symbol_for_tag(std::uint32_t tag) {
    return "__ecxx_v_" + hex_tag_suffix(tag);
}

// W20c3a：静态局部变量落在进程级数据区，符号与普通全局/成员区分。
std::string static_symbol_for_tag(std::uint32_t tag) {
    return "__ecxx_static_" + hex_tag_suffix(tag);
}

std::string hex_tag(std::uint32_t tag) {
    return common::format_hex_u32(tag, 8, "0x");
}

// 类型 TAG 是否为内置/库类型；小整数 TAG 落在这里说明是未声明的自定义类型。
bool scalar_known(std::uint32_t type_code) noexcept {
    if (type_code == 0) return true;
    if (type_code >= 0x00010000u) return true;  // 库类型/对象等，按 4B 兜底
    switch (type_code) {
        case kTypeByte:
        case kTypeShort:
        case kTypeDate:
        case kTypeInt64:
        case kTypeDouble:
        case kTypeBool:
        case kTypeText:
        case 0x80000000u:  // 通用型
        case 0x80000001u:  // 整数型
        case 0x80000005u:  // 字节集
        case 0x80000006u:  // 子程序指针
        case 0x80000008u:  // 语句型
        case kTypeFloat:   // 小数型
            return true;
        default:
            return false;
    }
}

}  // namespace

ValueType value_type_from_code(std::uint32_t type_code) noexcept {
    // W20c1 槽位审计：ECL 日期时间型内部就是 8B 双精度（天数，
    // 1900-01-01 起），不是整数；按 8B 浮点读写才能保住完整值。
    if (type_code == kTypeDouble || type_code == kTypeDate) {
        return ValueType::Double;
    }
    // 小数型是 float32（4B），不是整数；赋值/传参/返回都不能截断。
    if (type_code == kTypeFloat) return ValueType::Float;
    if (type_code == kTypeBool) return ValueType::Bool;
    if (type_code == kTypeText) return ValueType::Text;
    if (type_code == kTypeBinary) return ValueType::Binary;
    // 批 3d：长整数 8B 值；变体型（0x00010031）是按 4B 指针建模的
    // 16B COM VARIANT 块（见 data_layout.h）。
    if (type_code == kTypeInt64) return ValueType::Long;
    // C90-1a：语句型按不透明 8B 值建模，不能落到 Int（否则读写只搬 4B）。
    if (type_code == kTypeStatement) return ValueType::Statement;
    if (type_code == 0x00010031u) return ValueType::Variant;
    // 内建 `对象`（ComObject 0x00010030，可为数组标志位）：4B 槽 → 独立
    // 8B 块（ECL OBJ 实测，tmp/r-unblocked/varrret/ecl.dis）。这是内建
    // COM 对象，不是支持库元素型/组件型对象句柄。
    if ((type_code & ~0x20000000u) == 0x00010030u) return ValueType::Object;
    return ValueType::Int;
}

std::uint32_t value_type_size(ValueType type) noexcept {
    // Float/Variant 与 Int 同为 4B；Long/Double/Statement 8B。
    // Text/Binary/Struct 由调用方另算（Variant 只是 16B 块的 4B 指针）。
    return (type == ValueType::Double || type == ValueType::Long ||
            type == ValueType::Statement)
               ? 8u
               : 4u;
}

std::uint32_t scalar_type_size(std::uint32_t type_code) noexcept {
    switch (type_code) {
        case kTypeByte:
            return 1u;
        case kTypeShort:
            return 2u;
        case kTypeDouble:
        case kTypeDate:
        case kTypeInt64:
        case kTypeStatement:  // C90-1a：不透明 8B，数组元素步长 8B
            return 8u;
        case kTypeFloat:
            return 4u;  // float32 紧凑宽度
        default:
            return 4u;
    }
}

std::uint32_t member_slot_size(std::uint32_t type_code) noexcept {
    switch (type_code) {
        case kTypeDouble:
        case kTypeDate:
        case kTypeInt64:
        case kTypeStatement:  // C90-1a：结构/类成员槽 8B（ECL 实测）
            return 8u;
        case kTypeFloat:
            return 4u;
        default:
            return 4u;
    }
}

bool is_builtin_type_code(std::uint32_t type_code) noexcept {
    return scalar_known(type_code);
}

namespace {

// W20b2 阶段 1/2c：成员数组元素类型白名单与维长解析。
// 支持字节型(1)/短整数型(2)/整数型(4)/逻辑型(4)/小数型(4)/双精度(8)/
// 文本(4 指针)；其余（长整数/日期/字节集/结构/类）保留 4B 占位并打
// array_unsupported 标记，真正访问/构造处再明确报错，禁止静默按 4B 处理。
// 不含程序上下文的类型码显示（元素型支持库对象的元素没有 StringId 名）。
std::string bare_type_code_display(std::uint32_t type_code) {
    switch (type_code) {
        case kTypeByte: return "字节型";
        case kTypeShort: return "短整数型";
        case kTypeDate: return "日期型";
        case kTypeInt64: return "长整数型";
        case kTypeStatement: return "语句型";
        case kTypeDouble: return "双精度";
        case kTypeBool: return "逻辑型";
        case kTypeText: return "文本型";
        case kTypeBinary: return "字节集";
        case 0x80000000u: return "通用型";
        case 0x80000001u: return "整数型";
        case 0x80000301u: return "整数型";
        case 0x80000501u: return "小数型";
        case 0x80000006u: return "子程序指针";
        default: return hex_tag(type_code);
    }
}

std::string type_code_display(const ast::Program& program,
                              std::uint32_t type_code,
                              const StructLayout* nested_struct,
                              const ClassLayout* nested_class) {
    if (nested_struct != nullptr) {
        return std::string(ast::string_at(program, nested_struct->name));
    }
    if (nested_class != nullptr) {
        return std::string(ast::string_at(program, nested_class->name));
    }
    return bare_type_code_display(type_code);
}

// 阶段 2c 元素类型白名单：窄元素（字节 1B / 短整数 2B）按紧凑宽度，
// 其余宽元素 4B/8B。返回 false 表示布局保留 4B 占位并打
// array_unsupported 标记；真正的诊断延迟到访问/整体赋值/构造时。
bool member_array_element_supported(std::uint32_t element_code,
                                    ValueType& type,
                                    std::uint32_t& size) noexcept {
    switch (element_code) {
        case 0x80000301u:  // 整数型
            type = ValueType::Int;
            size = 4;
            return true;
        case kTypeByte:
            type = ValueType::Int;
            size = 1;
            return true;
        case kTypeShort:
            type = ValueType::Int;
            size = 2;
            return true;
        case kTypeBool:
            type = ValueType::Bool;
            size = 4;
            return true;
        case kTypeDouble:
            type = ValueType::Double;
            size = 8;
            return true;
        case kTypeStatement:
            // C90-1a：语句型成员数组元素是不透明 8B 值（ECL 实测步长 8B，
            // `shl eax,3`）。纯值、无所有权，构造/析构无需逐元素处理。
            type = ValueType::Statement;
            size = 8;
            return true;
        case kTypeFloat:
            // 小数型元素 = 4B float32（ECL 实测成员数组元素 4B）。
            type = ValueType::Float;
            size = 4;
            return true;
        case kTypeText:
            type = ValueType::Text;
            size = 4;
            return true;
        case kTypeBinary:
            // 字节集元素与文本元素同为 4B 指针；元素深拷贝/释放走
            // emit_clone_array_block_eax / emit_free_array_block 的 Binary
            // 分支（ECL 实测允许字节集元素成员数组）。
            type = ValueType::Binary;
            size = 4;
            return true;
        case 0x00010030u:
            // 内建 `对象` 元素：4B 槽 → 独立 8B 块（每元素一个，
            // 构造期 MMalloc(8)+清零，析构期 ObjClear+MFree）。
            type = ValueType::Object;
            size = 4;
            return true;
        case 0x00010031u:
            // krnln 变体型元素（LIBTYPE:Variant）：4B 槽 → 独立 16B
            // VARIANT 块（与 T21 局部变体型数组一致）。构造期
            // MMalloc(16)+清零+vt=VT_I4，赋值 VariantCopy 深拷贝，析构期
            // VariantClear+MFree。ECL 实测：结构定长 / 类动态/定长变体型
            // 成员数组接受并可运行（docs/reference/ecl-variant-probes.md §3）。
            type = ValueType::Variant;
            size = 4;
            return true;
        default:
            return false;
    }
}

// 解析成员数组声明的维长并计算定长块元数据。复用全局数组的校验口径：
// 维长越界 / 元素总数溢出 / 块大小溢出都返回明确错误。
common::Status fill_member_array_layout(const ast::Program& program,
                                        const char* owner_kind,
                                        ast::StringId owner_name,
                                        const ast::VarDecl& member,
                                        StructField& field) {
    const std::string member_name =
        std::string(ast::string_at(program, member.name));
    if (member.dims != 0 &&
        member.dim_lens.begin + member.dim_lens.count >
            program.arena.dim_lens.size()) {
        return common::Status::failure(
            "codegen: " + std::string(owner_kind) + " \"" +
            std::string(ast::string_at(program, owner_name)) +
            "\" 的成员数组 \"" + member_name + "\" 维长越界");
    }
    std::uint32_t elements = 1;
    bool has_zero_dim = member.dims == 0;
    field.array_dim_lens.reserve(member.dims);
    for (std::uint32_t d = 0; d < member.dims; ++d) {
        const std::uint32_t length =
            program.arena.dim_lens[member.dim_lens.begin + d];
        if (length == 0) has_zero_dim = true;
        if (length != 0 && elements > 0xFFFFFFFFu / length) {
            return common::Status::failure(
                "codegen: " + std::string(owner_kind) + " \"" +
                std::string(ast::string_at(program, owner_name)) +
                "\" 的成员数组 \"" + member_name + "\" 元素总数溢出");
        }
        elements *= length;
        field.array_dim_lens.push_back(length);
    }
    field.array_data_offset = 4u + 4u * member.dims;
    if (has_zero_dim) {
        // 阶段 2b：动态成员数组构造期不分配块（槽为 0，初值 0）；
        // 运行期由 重定义数组/加入成员/整赋值 分配，块头随之改变。
        field.is_dynamic = true;
        field.array_element_count = 0;
        return {};
    }
    if (elements != 0 &&
        field.array_element_size >
            (0xFFFFFFFFu - field.array_data_offset) / elements) {
        return common::Status::failure(
            "codegen: " + std::string(owner_kind) + " \"" +
            std::string(ast::string_at(program, owner_name)) +
            "\" 的成员数组 \"" + member_name + "\" 块大小溢出");
    }
    field.array_element_count = elements;
    return {};
}

// ---------- 支持库对象类型（元素型/组件型） ----------
//
// 支持库对象的分类依据 LIB_DATA_TYPE_INFO：
//   state bit6 (LDT_WIN_UNIT) → 组件型（8B {obj,unit} 槽，属性走
//       MRead/MWriteProperty）；
//   state bit22 (LDT_ENUM)    → 枚举，不是对象；
//   element_count > 0         → 元素型（4B 块指针槽，成员直接内存访问）。
// 元素型对象首版只支持全 4B 元素（ECL 实测 eGridButton 7×4=28B）；混合
// 8B（double/date/int64）/数组/嵌套元素明确报错，不静默按 4B 处理。
enum class SupportObjectKind : std::uint8_t {
    None = 0,
    Element = 1,
    Component = 2,
    Enum = 3,
};

struct SupportTypeEntry {
    SupportObjectKind kind = SupportObjectKind::None;
    std::shared_ptr<const libmeta::LibraryInfo> library;
    const libmeta::DataTypeInfo* type = nullptr;
};

// 模块导入时消费者库表外的库用 `0x4000 + 内部库下标`（0 基）编码进类型码
// 高 16 位（见 bind/module_import.cpp remap_type_library）。该编码只存在于
// 合并后的内部 AST，不写回 `.e`/txt；0x4000 区间避开消费者库下标、数组
// 标志 0x2000 与 ECL 系统类型 0x8000。
constexpr std::uint32_t kModuleLibTypeBase = 0x4000u;
constexpr std::uint32_t kTypeArrayFlag = 0x20000000u;

std::string program_library_short_name(const ast::Program& program,
                                       std::uint32_t one_based_index) {
    // 高 16 位可能叠加数组标志（0x20000000 → 高 16 位 0x2000）。
    const std::uint32_t index = one_based_index & ~0x2000u;
    if (index >= kModuleLibTypeBase && index < 0x8000u) {
        const std::size_t at = index - kModuleLibTypeBase;
        if (at < program.module_libraries.size()) {
            return std::string(ast::string_at(
                program, program.module_libraries[at]));
        }
        return {};
    }
    if (index == 0 || index - 1 >= program.libraries.size()) {
        return {};
    }
    return std::string(ast::string_at(program, program.libraries[index - 1]));
}

common::Result<SupportTypeEntry> load_support_type(
    const ast::Program& program, std::uint32_t type_code) {
    const std::uint32_t high =
        ((type_code & ~kTypeArrayFlag) >> 16) & 0xFFFFu;
    const std::uint32_t low = type_code & 0xFFFFu;
    if (high == 0 || low == 0) return SupportTypeEntry{};
    std::string short_name = program_library_short_name(program, high);
    if (short_name.empty()) short_name = high == 1u ? "krnln" : "";
    if (short_name.empty()) {
        return common::Status::failure(
            "codegen: 支持库对象类型 " + hex_tag(type_code) +
            " 的支持库下标越界（工程声明 " +
            std::to_string(program.libraries.size()) + " 个库）");
    }
    auto loaded = libmeta::load_library(short_name);
    if (!loaded.ok()) {
        return common::Status::failure(
            "codegen: 支持库对象类型 " + hex_tag(type_code) +
            " 无法读取支持库 \"" + short_name + "\" 元数据：" +
            loaded.status().to_string());
    }
    const auto& library = loaded.value();
    const std::uint32_t type_index = low - 1u;
    if (type_index >= library->types.size()) {
        return common::Status::failure(
            "codegen: 支持库对象类型 " + hex_tag(type_code) +
            " 的类型下标越界（库 \"" + short_name + "\" 只有 " +
            std::to_string(library->types.size()) + " 个类型）");
    }
    SupportTypeEntry entry;
    entry.library = library;
    entry.type = &library->types[type_index];
    entry.kind = SupportObjectKind::None;
    // krnln「菜单」= 0x00010003：state 无 LDT_WIN_UNIT bit6，但 ECL 值语义
    // 是 8B {obj,unit}。与 is_component_support_field / support_object_kind
    // 的特判保持一致，菜单型变量/参数槽宽也必须是 8B。
    if (high == 1u && low == 3u) {
        entry.kind = SupportObjectKind::Component;
    } else if ((entry.type->state & (1u << 22)) != 0) {
        entry.kind = SupportObjectKind::Enum;
    } else if ((entry.type->state & 0x40u) != 0) {
        entry.kind = SupportObjectKind::Component;
    } else if (entry.type->element_count > 0 ||
               !entry.type->elements.empty()) {
        entry.kind = SupportObjectKind::Element;
    }
    return entry;
}

// 结构/类字段里的组件型对象（LDT_WIN_UNIT，含 krnln 高 16 位=1 的
// 窗口/控件/非可视组件类型）按 ECL 实测占 8B {obj,unit} 槽；这里按需
// 读取库元数据判定 state bit6，不做库名/类型 TAG 特判。
// ECL OBJ 实测（tmp/r21-r3/probe3/probe4）：krnln 组合框 0x0001000E 的
// 结构字段 +4..+11、类成员 +8..+15，成员数组元素步长 8B；此前 `high < 2`
// 排除 krnln 导致这些字段按 4B 标量排布，与 ECL 不一致。
bool is_component_support_field(const ast::Program& program,
                                std::uint32_t type_code) {
    const std::uint32_t high =
        ((type_code & ~kTypeArrayFlag) >> 16) & 0xFFFFu;
    const std::uint32_t low = type_code & 0xFFFFu;
    // krnln「菜单」= 0x00010003（类型下标 2）：state 没有 LDT_WIN_UNIT
    // bit6，但 ECL OBJ 实测结构字段/变量占 8B {obj,unit}
    // （docs/reference/remaining-codegen-abi.md §4.2）。保留特例。
    if (high == 1u && low == 3u) return true;
    const bool known_library =
        high <= 0x100u ||
        (high >= kModuleLibTypeBase && high < 0x8000u);
    if (!known_library || low == 0) return false;
    auto loaded = load_support_type(program, type_code);
    return loaded.ok() &&
           loaded.value().kind == SupportObjectKind::Component;
}

// 元素型对象 → 合成 StructLayout。元素槽宽按 ECL 块布局（4B 默认、
// 双精度/日期/长整数 8B），顺序排列、无对齐填充；成员 TAG = 元素下标+1
// （ECL 实测；`发布文件信息` 52B 块含 int64/date，见
// docs/reference/support-object-lifecycle-plan.md §2.1）。
common::Result<StructLayout> synthesize_element_struct(
    const std::string& short_name, const libmeta::DataTypeInfo& type,
    bool allow_text_default = false) {
    StructLayout layout;
    const std::uint32_t count = static_cast<std::uint32_t>(
        type.elements.size());
    if (count == 0) {
        return common::Status::failure(
            "codegen: 元素型支持库对象 \"" + type.name + "\"（" +
            short_name + "）没有可合成元素");
    }
    if (count > 4096u) {
        return common::Status::failure(
            "codegen: 元素型支持库对象 \"" + type.name + "\"（" +
            short_name + "）元素数量异常: " + std::to_string(count));
    }
    layout.type_code = 0;
    layout.from_support_element = true;
    layout.fields.reserve(count);
    std::uint32_t cursor = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        const libmeta::DataTypeElementInfo& element = type.elements[i];
        // 数组元素：ECL 元素块里只占 4B 指针槽，元素数组块另行分配
        // （support-object-lifecycle-plan.md §2.1 的 52B 块求和已证明
        // 数组元素/8B 标量都按各自槽宽排列）。这里只放宽**布局**；
        // 真正访问数组元素由 StructField::array_unsupported 在求址/读写
        // 处给出明确诊断（懒拒绝），不静默按 4B 处理。
        std::uint32_t slot_size = 4u;
        if (!element.is_array) {
            // 8B 标量（双精度/日期/长整数）：ECL 元素块按成员槽宽排列，
            // 默认零初始化覆盖整块，读写由 StructField::type 决定宽度。
            slot_size = member_slot_size(element.type);
        }
        // 文本元素的 m_nDefault 指向支持库内的 GBK 默认串。字体
        // （0x00010004）的 FontName 有默认值 "宋体"，ECL 构造字体块时
        // 会 MMalloc(len+1) 并复制该串（OBJ：p_font 的 MMalloc(5)+rep
        // movsb），析构时随文本字段 MFree。其它含文本默认值的元素型
        // 对象仍按未支持处理（未取证）。
        if (!element.default_text.empty() && !allow_text_default &&
            layout.support_unsupported_reason.empty()) {
            layout.support_unsupported_reason =
                "元素型支持库对象 \"" + type.name + "\"（" + short_name +
                "）的文本元素 \"" + element.name +
                "\" 含非空默认值；阶段 1 未支持";
        }
        if (!element.default_text.empty() && allow_text_default &&
            !element.is_array) {
            layout.text_defaults.push_back(
                StructTextDefault{cursor, element.default_text});
        }
        StructField field;
        field.tag = i + 1u;
        field.name = 0;
        field.type_code = element.type;
        field.type = value_type_from_code(element.type);
        field.size = slot_size;
        field.offset = cursor;
        if (element.is_array) {
            field.is_array = true;
            field.array_unsupported = true;
            field.array_element_size = 4;
            field.type = ValueType::Int;
            field.array_unsupported_type =
                element.name.empty() ? bare_type_code_display(element.type)
                                     : element.name;
        }
        cursor += slot_size;
        layout.fields.push_back(field);
        if (element.has_default() && element.default_value != 0 &&
            !field.is_array && field.type != ValueType::Text &&
            layout.support_unsupported_reason.empty()) {
            layout.defaults.push_back(StructDefault{
                field.offset,
                static_cast<std::uint32_t>(element.default_value),
                field.size});
        }
    }
    layout.size = cursor;
    return layout;
}

// 采集 program.vars 里出现的支持库对象类型码（首次出现顺序），读取元数据
// 并合成元素型布局。组件型只记录分类，由 place() 安排 8B 槽/8B 数组元素。
//
// krnln（高 16 位 1）只收集 LDT_WIN_UNIT（state bit6）类型，例如
// `程序集变量 EditBox, 编辑框`：ECL 实测这类变量是 8B `{obj,unit}` 槽，
// 数组元素同样是 8B `{obj,unit}`（docs/reference/support-object-array-layout.md）。
// 窗口类型 0x00010001 仍跳过，窗口/控件全局对象继续走既有 TAG 路径。
// 数组声明也纳入收集：没有同名标量声明时，元素类型分类仍需可用。
struct SupportTypeCache {
    std::unordered_map<std::uint32_t, SupportTypeEntry> by_code;
    std::vector<StructLayout> element_structs;

    SupportObjectKind kind_of(std::uint32_t type_code) const noexcept {
        const auto found = by_code.find(type_code);
        return found == by_code.end() ? SupportObjectKind::None
                                      : found->second.kind;
    }

    const SupportTypeEntry* find(std::uint32_t type_code) const noexcept {
        const auto found = by_code.find(type_code);
        return found == by_code.end() ? nullptr : &found->second;
    }
};

// 收集方法体里库命令的元素型返回类型码。声明变量里没有同型变量时
// （例如 eGrid `取单元格矩形` 的结果直接丢弃/赋给同类型局部），结构返回
// 仍需要 StructLayout 才能做复制/析构；否则 emit_library_call 无法确定
// 块大小。只线性扫描 arena.exprs，按 (库短名, 命令下标) 去重后读元数据。
void collect_library_return_codes(const ast::Program& program,
                                  std::unordered_set<std::uint32_t>& seen,
                                  std::vector<std::uint32_t>& codes) {
    struct PendingCommand {
        std::string short_name;
        std::uint32_t high = 0;
        std::uint32_t tag = 0;
    };
    std::vector<PendingCommand> pending;
    std::unordered_set<std::uint64_t> commands_seen;
    for (const ast::Expr& expr : program.arena.exprs) {
        if (expr.kind != ast::ExprKind::CallExpr || expr.ref == 0) continue;
        const ast::Ref* ref = ast::ref_at(program, expr.ref);
        if (ref == nullptr ||
            (ref->kind != ast::RefKind::Core &&
             ref->kind != ast::RefKind::Lib)) {
            continue;
        }
        PendingCommand item;
        if (ref->kind == ast::RefKind::Core) {
            item.high = 1;
            item.short_name = "krnln";
        } else if (ref->module_lib != ast::kNoModuleLibrary &&
                   ref->module_lib < program.module_libraries.size()) {
            item.high = kModuleLibTypeBase + ref->module_lib;
            item.short_name = std::string(ast::string_at(
                program, program.module_libraries[ref->module_lib]));
        } else if (ref->lib < program.libraries.size()) {
            item.high = static_cast<std::uint32_t>(ref->lib) + 1u;
            item.short_name = program_library_short_name(program, item.high);
        } else {
            continue;
        }
        // 与 resolve_library_command 的 Struct 返回限制一致：只放行
        // 第三方库/模块库（high >= 2），krnln 的系统类型保持既有语义。
        if (item.high < 2u || item.short_name.empty()) continue;
        item.tag = ref->tag;
        const std::uint64_t key =
            (static_cast<std::uint64_t>(item.high) << 32) | item.tag;
        if (!commands_seen.insert(key).second) continue;
        pending.push_back(std::move(item));
    }
    if (pending.empty()) return;
    // 每个库只加载一次（load_library 内部有缓存，但 locate/stamp 有开销）。
    std::unordered_map<std::string, std::shared_ptr<const libmeta::LibraryInfo>>
        libraries;
    for (const PendingCommand& item : pending) {
        auto found = libraries.find(item.short_name);
        if (found == libraries.end()) {
            auto loaded = libmeta::load_library(item.short_name);
            if (!loaded.ok()) {
                libraries.emplace(item.short_name, nullptr);
                continue;
            }
            found = libraries
                        .emplace(item.short_name, std::move(loaded.value()))
                        .first;
        }
        const std::shared_ptr<const libmeta::LibraryInfo>& info = found->second;
        if (info == nullptr || item.tag >= info->commands.size()) continue;
        const std::uint32_t ret = info->commands[item.tag].ret_type;
        if (ret == 0 || ret > info->types.size()) continue;
        const libmeta::DataTypeInfo& type = info->types[ret - 1u];
        if ((type.state & (1u << 22)) != 0 || (type.state & 0x40u) != 0) {
            continue;  // 枚举/组件型有各自语义，不是元素块
        }
        if (type.element_count <= 0 && type.elements.empty()) continue;
        const std::uint32_t type_code = (item.high << 16) | ret;
        if (seen.insert(type_code).second) codes.push_back(type_code);
    }
}

common::Result<SupportTypeCache> load_support_types(
    const ast::Program& program) {
    SupportTypeCache cache;
    std::vector<std::uint32_t> codes;
    std::unordered_set<std::uint32_t> seen;
    for (const ast::VarDecl& decl : program.vars) {
        const std::uint32_t type_code = decl.type & ~0x20000000u;
        const std::uint32_t high = (type_code >> 16) & 0xFFFFu;
        const std::uint32_t low = type_code & 0xFFFFu;
        const bool known_library =
            high != 0 && (high <= 0x100u ||
                          (high >= kModuleLibTypeBase && high < 0x8000u));
        if (!known_library || low == 0) continue;
        // 窗口类型（0x00010001）同样是 LDT_WIN_UNIT 组件型对象：ECL 的
        // 全局 `窗口` 变量是 8B `{obj@+0,unit@+4}` 数据槽（p_winglob2
        // OBJ 实测）。模块导入的模块全局窗口变量也必须按 8B 槽放置，
        // 否则成员命令接收者会被当成 4B 标量拒绝。这里不再跳过。
        if (seen.insert(type_code).second) codes.push_back(type_code);
    }
    // 方法体里库命令的元素型返回（如 eGrid 取单元格矩形）可能没有同型
    // 声明变量（结果直接丢弃或整体赋值给同型局部），仍需合成布局。
    collect_library_return_codes(program, seen, codes);
    // krnln `字体`（0x00010004）可能只通过控件属性 UD_FONT(1013) 出现，
    // 没有字体型变量；预置该类型，保证 `控件.字体.字号` 嵌套属性布局
    // 可用。类型表仍从本机 .fne 的 GetNewInf 读取。
    for (const ast::StringId library : program.libraries) {
        if (ast::string_at(program, library) == "krnln") {
            if (seen.insert(0x00010004u).second) {
                codes.push_back(0x00010004u);
            }
            break;
        }
    }
    if (codes.empty()) return cache;
    for (const std::uint32_t code : codes) {
        const std::uint32_t code_high = (code >> 16) & 0xFFFFu;
        auto loaded = load_support_type(program, code);
        if (!loaded.ok()) {
            // krnln 类型加载失败时保持旧行为（4B 标量兜底）；第三方类型码
            // 可能是模块类/未声明类型，同样不阻断整个工程，真正当支持库
            // 对象访问时再给出明确错误。
            if (code_high != 1u) {
                cache.by_code.emplace(code, SupportTypeEntry{});
            }
            continue;
        }
        SupportTypeEntry entry = std::move(loaded.value());
        if (entry.kind == SupportObjectKind::Element) {
            // krnln 高 16 位=1 的系统类型里只有 `字体`（0x00010004）按
            // 合成块布局处理。其它类型（对象 0x10030、变体型 0x10031、
            // 字段信息、打印设置等）在 ecxx 里已有各自语义（4B 句柄/指针、
            // 库命令返回值），不能变成结构变量/结构返回，否则同类型库命令
            // 调用会被误判为结构表达式。Variant 数组由 build_layout/place
            // 单独按“4B 指针元素 + 16B 独立块”放行，不需要 StructLayout。
            if (code_high == 1u && code != 0x00010004u) continue;
            // 元素型支持库对象（含 krnln `字体` 0x00010004）合成全 4B
            // 元素布局：槽宽 4B、顺序排列、成员 TAG = 元素下标+1。
            // krnln 以前只保留 LDT_WIN_UNIT 组件型，`字体` 因此没有布局，
            // `选择字体`/`编辑框.字体.字号` 只能降级；这里与第三方库走同一
            // 套合成逻辑（get 元素表来自本机 .fne，不依赖预生成元数据）。
            std::uint32_t lifecycle_ctor = kNoLifecycleCommand;
            std::uint32_t lifecycle_dtor = kNoLifecycleCommand;
            std::uint32_t lifecycle_copy = kNoLifecycleCommand;
            if (entry.type->cmd_count > 0) {
                for (const std::uint32_t command_index :
                     entry.type->cmd_indices) {
                    if (command_index >= entry.library->commands.size()) {
                        continue;
                    }
                    const std::uint16_t state =
                        entry.library->commands[command_index].state;
                    // CMD_INFO.state bit9/bit8 = 对象构造/析构命令
                    // （docs/reference/krnln-abi.md §4.2）。
                    if (lifecycle_ctor == kNoLifecycleCommand &&
                        (state & 0x200u) != 0) {
                        lifecycle_ctor = command_index;
                    }
                    if (lifecycle_dtor == kNoLifecycleCommand &&
                        (state & 0x100u) != 0) {
                        lifecycle_dtor = command_index;
                    }
                    // bit7 = 对象复制命令（CT_IS_OBJ_COPY_CMD）。ECL 克隆
                    // 元素型对象时调用它做深拷贝（clone-ownership-probe
                    // §2.2：BmpOperate 位图 idx2 复制构造函数）。
                    if (lifecycle_copy == kNoLifecycleCommand &&
                        (state & 0x0080u) != 0) {
                        lifecycle_copy = command_index;
                    }
                }
            }
            // 元素型对象的文本元素非空默认值（krnln 字体 FontName "宋体"、
            // iext2 字符格式 字体名称 "宋体"）由 emit_struct_defaults 在构造
            // 时复制为独立堆块、析构随文本字段 MFree（ECL 1.2.5.7 实测
            // 两库一致）；对所有元素型类型统一启用，不再按具体类型码特判。
            auto synthesized = synthesize_element_struct(
                entry.library->short_name, *entry.type, true);
            if (!synthesized.ok()) {
                if (code_high == 1u) {
                    // krnln 合成失败时保持旧行为（4B 标量兜底），避免阻断
                    // 整个工程。
                    continue;
                }
                return synthesized.status();
            }
            StructLayout layout = std::move(synthesized.value());
            layout.type_code = code;
            layout.lifecycle_ctor = lifecycle_ctor;
            layout.lifecycle_dtor = lifecycle_dtor;
            layout.lifecycle_copy = lifecycle_copy;
            if (code_high == 1u &&
                !layout.support_unsupported_reason.empty()) {
                // krnln 的混合 8B/数组/默认值元素（如 `对象`）保持旧路径，
                // 不把布局变成硬错误；本批只用 `字体` 的 7×4B 全标量布局。
                continue;
            }
            cache.element_structs.push_back(std::move(layout));
            cache.by_code.emplace(code, std::move(entry));
            continue;
        }
        if (code_high == 1u) {
            // krnln：LDT_WIN_UNIT 组件型（编辑框/按钮等）需要 8B 槽；
            // 菜单/窗口等其它类型继续按旧路径处理。
            if (entry.kind == SupportObjectKind::Component) {
                cache.by_code.emplace(code, std::move(entry));
            }
            continue;
        }
        cache.by_code.emplace(code, std::move(entry));
    }
    return cache;
}

// 计算全部 TypeDecl 的紧凑布局；自定义类型引用递归求大小并检测环。
common::Status build_struct_layouts(const ast::Program& program,
                                    ProgramDataLayout& layout,
                                    const std::vector<StructLayout>&
                                        support_structs) {
    const std::size_t count = program.types.size();
    if (count == 0 && support_structs.empty()) return {};

    std::unordered_map<std::uint32_t, std::size_t> by_tag;
    by_tag.reserve(count * 2 + 1);
    for (std::size_t i = 0; i < count; ++i) {
        const std::uint32_t tag = program.types[i].tag;
        if (tag == 0) {
            return common::Status::failure(
                "codegen: struct type declaration has zero tag");
        }
        const auto inserted = by_tag.emplace(tag, i);
        if (!inserted.second) {
            return common::Status::failure(
                "codegen: duplicate struct type tag " + hex_tag(tag));
        }
    }

    layout.structs.assign(count, StructLayout{});
    for (std::size_t i = 0; i < count; ++i) {
        layout.structs[i].type_code = program.types[i].tag;
        layout.structs[i].name = program.types[i].name;
    }
    // 支持库元素型对象：追加合成布局，使结构/类字段、全局/局部/参数都能
    // 复用既有结构机制（4B 指针槽 + 块构造/析构）。
    for (const StructLayout& extra : support_structs) {
        if (by_tag.find(extra.type_code) != by_tag.end()) {
            return common::Status::failure(
                "codegen: 支持库对象类型与自定义类型 TAG 重复: " +
                hex_tag(extra.type_code));
        }
        by_tag.emplace(extra.type_code, layout.structs.size());
        layout.structs.push_back(extra);
    }
    layout.struct_by_code = by_tag;

    std::vector<std::uint8_t> state(layout.structs.size(),
                                    0);  // 0=未算 1=计算中 2=完成
    for (std::size_t i = count; i < layout.structs.size(); ++i) {
        state[i] = 2;  // 合成布局已就绪
    }
    std::function<common::Result<std::uint32_t>(std::size_t)> build =
        [&](std::size_t index) -> common::Result<std::uint32_t> {
        if (state[index] == 2) return layout.structs[index].size;
        if (state[index] == 1) {
            return common::Status::failure(
                "codegen: recursive struct type " +
                std::string(ast::string_at(
                    program, program.types[index].name)));
        }
        state[index] = 1;
        const ast::TypeDecl& decl = program.types[index];
        if (decl.members.count == 0) {
            // ECL 1.2.5.7 实测：错误(10013) 自定义数据类型“空”无成员变量。
            // 空结构没有可定义的块布局，嵌套指针槽的分配/解引用语义无定义。
            return common::Status::failure(
                "codegen: 自定义数据类型“" +
                std::string(ast::string_at(program, decl.name)) +
                "”无成员变量 (错误(10013))");
        }
        if (decl.members.begin + decl.members.count > program.vars.size()) {
            return common::Status::failure(
                "codegen: struct member index out of range");
        }
        StructLayout& result = layout.structs[index];
        result.fields.clear();
        result.fields.reserve(decl.members.count);
        std::uint32_t cursor = 0;
        for (std::uint32_t i = 0; i < decl.members.count; ++i) {
            const ast::VarDecl& member = program.vars[decl.members.begin + i];
            StructField field;
            field.tag = member.tag;
            field.name = member.name;
            field.type_code = member.type;
            const bool is_array = member.dims != 0 || (member.flags & 8u) != 0;
            if (is_array) {
                // W20b2：ECL 结构内的数组成员是 4B 块指针；块布局与
                // 全局定长数组一致。阶段 1 只支持宽元素（4B/8B/文本）。
                field.is_array = true;
                field.size = 4;
                const std::uint32_t element_code =
                    member.type & ~0x20000000u;
                field.type_code = element_code;
                const auto nested = by_tag.find(element_code);
                const StructLayout* nested_struct =
                    nested == by_tag.end() ? nullptr
                                           : &layout.structs[nested->second];
                ValueType element_type = ValueType::Int;
                std::uint32_t element_size = 4;
                if (nested_struct != nullptr) {
                    // 阶段 2（D25）：结构元素数组，元素槽是 4B 指针，指向
                    // 独立的结构元素块。递归求元素块大小（同时检测环）。
                    auto nested_size = build(nested->second);
                    if (!nested_size.ok()) return nested_size.status();
                    field.type = ValueType::Struct;
                    field.array_element_is_struct = true;
                    field.array_element_struct_size = nested_size.value();
                    field.array_element_size = 4;
                } else if (is_component_support_field(program, element_code)) {
                    // 组件型对象元素（LDT_WIN_UNIT）：元素步长 8B
                    // {obj,unit}，整块零初始化，无逐元素构造/析构。
                    field.type = ValueType::Int;
                    field.array_element_is_component = true;
                    field.array_element_size = 8;
                } else if (member_array_element_supported(
                               element_code, element_type, element_size)) {
                    field.type = element_type;
                    field.array_element_size = element_size;
                } else {
                    // 延迟诊断：布局保留 4B 占位，访问/构造处再报错。
                    field.array_unsupported = true;
                    field.type = ValueType::Int;
                    field.array_element_size = 4;
                    field.array_unsupported_type = type_code_display(
                        program, element_code, nested_struct, nullptr);
                }
                if (auto status = fill_member_array_layout(
                        program, "结构", decl.name, member, field);
                    !status.ok()) {
                    return status;
                }
                if (field.is_dynamic) {
                    // ECL 1.2.5.7 实测：错误(10019) 自定义数据类型中数组
                    // 成员的成员数目不能为 0。整数/文本/字节集等标量元素与
                    // 结构元素一致（tmp/dynmember-probe、tmp/binmember-probe
                    // 对拍），故这里不再按元素类型豁免；类程序集成员数组
                    // 允许 0（ECL 实测，见 build_class_layouts）。
                    return common::Status::failure(
                        "codegen: 自定义数据类型中数组成员 \"" +
                        std::string(ast::string_at(program, member.name)) +
                        "\" 的成员数目不能为 0 (错误(10019))");
                }
            } else {
                const auto nested = by_tag.find(member.type);
                if (nested != by_tag.end()) {
                    auto size = build(nested->second);
                    if (!size.ok()) return size.status();
                    // 阶段 1：嵌套结构成员是 4B 指针槽，指向独立嵌套块。
                    field.is_struct = true;
                    field.type = ValueType::Struct;
                    field.size = 4;
                    field.struct_size = size.value();
                } else if (is_component_support_field(program, member.type)) {
                    // ECL 1.2.5.7 反汇编实测（field_probe/p9_iext）：组件型
                    // 字段是 8B {obj,unit}，按 4B 紧凑排布、无 8B 填充；
                    // 零初始化，不自动创建/析构，整体赋值按 8B 浅拷贝。
                    field.is_component = true;
                    field.type = ValueType::Int;
                    field.size = 8;
                } else {
                    if (!scalar_known(member.type)) {
                        return common::Status::failure(
                            "codegen: struct " +
                            std::string(ast::string_at(program, decl.name)) +
                            " member " +
                            std::string(ast::string_at(program, member.name)) +
                            " has unknown type tag " +
                            hex_tag(member.type));
                    }
                    field.type = value_type_from_code(member.type);
                    // ECL 内部结构布局：标量成员按槽宽（4B/8B），
                    // 字节/短整数也占满 4B 槽。
                    field.size = member_slot_size(member.type);
                }
            }
            field.offset = cursor;
            if (field.size > 0xFFFFFFFFu - cursor) {
                return common::Status::failure(
                    "codegen: struct is too large");
            }
            cursor += field.size;
            result.fields.push_back(std::move(field));
        }
        result.size = cursor;
        state[index] = 2;
        return cursor;
    };

    for (std::size_t i = 0; i < count; ++i) {
        auto size = build(i);
        if (!size.ok()) return size.status();
    }
    return {};
}

// W20c2a：类程序集判定。真实 .e 的类程序集 TAG 空间为 0x49；
// CLI 会把文本工程的类程序集提升到同一空间。
bool is_class_assembly(const ast::Assembly& assembly) noexcept {
    return (assembly.tag >> 24) == 0x49u;
}

// 计算全部类程序集的对象块布局（W20c2b 单继承）。
// 对象块：+0 运行期类编号；+4 起基类成员在前、派生类新增成员在后。
// 字段 offset 已含 +4 头，继承时直接复用基类字段偏移。
common::Status build_class_layouts(const ast::Program& program,
                                   ProgramDataLayout& layout) {
    std::unordered_map<std::uint32_t, std::size_t> class_tag_index;
    for (std::size_t i = 0; i < program.assemblies.size(); ++i) {
        if (is_class_assembly(program.assemblies[i])) {
            class_tag_index.emplace(program.assemblies[i].tag, i);
        }
    }
    if (class_tag_index.empty()) return {};

    // CLASS-MODEL 2b-1：模块导入侧表 / 方法 TAG → Program.methods 下标 /
    // owner → 本类方法下标（一次建索引，避免类×方法 O(n²)）。
    std::unordered_map<std::uint32_t,
                       const std::vector<ast::ClassMethodOrderEntry>*>
        method_order_by_class;
    method_order_by_class.reserve(program.class_method_order.size());
    for (const auto& entry : program.class_method_order) {
        method_order_by_class.emplace(entry.first, &entry.second);
    }
    std::unordered_map<std::uint32_t, std::uint32_t> method_index_by_tag;
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>>
        owner_methods;
    method_index_by_tag.reserve(program.methods.size());
    for (std::size_t i = 0; i < program.methods.size(); ++i) {
        const ast::Method& method = program.methods[i];
        method_index_by_tag.emplace(method.tag, static_cast<std::uint32_t>(i));
        owner_methods[method.owner].push_back(static_cast<std::uint32_t>(i));
    }

    // 按程序集声明顺序建类，运行期编号稳定（1 基）。
    layout.classes.reserve(class_tag_index.size());
    for (std::size_t index = 0; index < program.assemblies.size(); ++index) {
        const ast::Assembly& assembly = program.assemblies[index];
        if (!is_class_assembly(assembly)) continue;
        ClassLayout cls;
        cls.type_code = assembly.tag;
        cls.assembly_index = static_cast<std::uint32_t>(index);
        cls.name = assembly.name;
        cls.runtime_id =
            static_cast<std::uint32_t>(layout.classes.size() + 1);
        layout.class_by_code.emplace(cls.type_code, layout.classes.size());
        layout.classes.push_back(std::move(cls));
    }

    std::vector<std::uint8_t> state(layout.classes.size(), 0);
    std::function<common::Status(std::size_t)> build =
        [&](std::size_t index) -> common::Status {
        if (state[index] == 2) return {};
        if (state[index] == 1) {
            return common::Status::failure(
                "codegen: recursive class inheritance");
        }
        state[index] = 1;
        ClassLayout& cls = layout.classes[index];
        const ast::Assembly& assembly =
            program.assemblies[cls.assembly_index];

        std::uint32_t cursor = 4;  // 运行期类编号头
        const std::uint32_t base_code = assembly.base;
        if (base_code != 0 && base_code != 0xFFFFFFFFu) {
            const auto base_found = layout.class_by_code.find(base_code);
            if (base_found != layout.class_by_code.end()) {
                if (auto status = build(base_found->second); !status.ok()) {
                    return status;
                }
                const ClassLayout& base =
                    layout.classes[base_found->second];
                cls.base_type_code = base_code;
                cls.fields = base.fields;  // 基类成员在前
                cls.virtual_methods = base.virtual_methods;
                cls.vtable_methods = base.vtable_methods;
                cls.chain = base.chain;
                cursor = base.size;
            }
        }
        cls.chain.insert(cls.chain.begin(), cls.type_code);

        if (assembly.members.begin + assembly.members.count >
            program.vars.size()) {
            return common::Status::failure(
                "codegen: class member index out of range");
        }
        cls.fields.reserve(cls.fields.size() + assembly.members.count);
        for (std::uint32_t i = 0; i < assembly.members.count; ++i) {
            const ast::VarDecl& member =
                program.vars[assembly.members.begin + i];
            StructField field;
            field.tag = member.tag;
            field.name = member.name;
            field.type_code = member.type;
            const bool is_array =
                member.dims != 0 || (member.flags & 8u) != 0;
            if (is_array) {
                // W20b2：类成员数组槽恒为 4B 块指针，与结构成员一致。
                field.is_array = true;
                field.size = 4;
                const std::uint32_t element_code =
                    member.type & ~0x20000000u;
                field.type_code = element_code;
                const StructLayout* nested_struct =
                    layout.find_struct(element_code);
                const ClassLayout* nested_class_layout = nullptr;
                if (class_tag_index.find(element_code) !=
                    class_tag_index.end()) {
                    const auto class_index =
                        layout.class_by_code.find(element_code);
                    if (class_index != layout.class_by_code.end()) {
                        nested_class_layout =
                            &layout.classes[class_index->second];
                    }
                }
                ValueType element_type = ValueType::Int;
                std::uint32_t element_size = 4;
                if (nested_struct != nullptr) {
                    // 阶段 2（D25）：类内结构元素数组，元素槽 4B 指针。
                    field.type = ValueType::Struct;
                    field.array_element_is_struct = true;
                    field.array_element_struct_size = nested_struct->size;
                    field.array_element_size = 4;
                } else if (nested_class_layout != nullptr) {
                    // W20c2c：类元素成员数组。元素槽 4B 指针 → 独立类对象
                    // 块；对象块大小/构造/析构由 ClassLayout 决定。
                    field.type = ValueType::Int;
                    field.array_element_is_class = true;
                    field.array_element_size = 4;
                } else if (is_component_support_field(program, element_code)) {
                    // 组件型对象元素（LDT_WIN_UNIT）：元素步长 8B
                    // {obj,unit}，整块零初始化，无逐元素构造/析构。
                    field.type = ValueType::Int;
                    field.array_element_is_component = true;
                    field.array_element_size = 8;
                } else if (member_array_element_supported(
                               element_code, element_type, element_size)) {
                    field.type = element_type;
                    field.array_element_size = element_size;
                } else {
                    field.array_unsupported = true;
                    field.type = ValueType::Int;
                    field.array_element_size = 4;
                    field.array_unsupported_type = type_code_display(
                        program, element_code, nested_struct,
                        nested_class_layout);
                }
                if (auto status = fill_member_array_layout(
                        program, "类", cls.name, member, field);
                    !status.ok()) {
                    return status;
                }
                // ECL 1.2.5.7 实测（member_array_class_struct）：类程序集
                // 变量的自定义类型动态成员数组（`"0"`）允许，由 加入成员
                // 扩容，复用结构元素成员数组路径。10019 只作用于
                // `.数据类型`（结构）成员（build_struct_layouts 保持）。
            } else if (const StructLayout* nested =
                           layout.find_struct(member.type);
                       nested != nullptr) {
                // 阶段 1：类内嵌结构同样是 4B 指针槽。
                field.is_struct = true;
                field.type = ValueType::Struct;
                field.size = 4;
                field.struct_size = nested->size;
            } else if (class_tag_index.find(member.type) !=
                       class_tag_index.end()) {
                field.is_class = true;
                field.type = ValueType::Int;
                field.size = 4;
            } else if (is_component_support_field(program, member.type)) {
                // ECL 1.2.5.7 反汇编实测（p7_class）：类实例 +0 是 4B
                // 运行期头，组件型成员占 8B {obj,unit}，无 8B 填充；
                // 零初始化、不自动创建/析构、整体赋值按 8B 浅拷贝。
                field.is_component = true;
                field.type = ValueType::Int;
                field.size = 8;
            } else {
                if (!scalar_known(member.type)) {
                    return common::Status::failure(
                        "codegen: class " +
                        std::string(ast::string_at(program, cls.name)) +
                        " member " +
                        std::string(ast::string_at(program, member.name)) +
                        " has unknown type tag " + hex_tag(member.type));
                }
                field.type = value_type_from_code(member.type);
                // 与结构成员一致：ECL 类成员也按槽宽排布（4B/8B）。
                field.size = member_slot_size(member.type);
            }
            field.offset = cursor;
            if (field.size > 0xFFFFFFFFu - cursor) {
                return common::Status::failure(
                    "codegen: class is too large");
            }
            cursor += field.size;
            cls.fields.push_back(std::move(field));
        }
        cls.size = cursor;

        if (assembly.methods.begin + assembly.methods.count >
            program.methods.size()) {
            return common::Status::failure(
                "codegen: class method index out of range");
        }
        // CLASS-MODEL 2b-1：ECL 槽序。
        //   base.vtable_methods（完整基类槽，含私有）
        //   → 自身方法按声明序：覆盖按名在位替换，新增追加
        //   → 排除 `_初始化/_销毁`；attr&0x40 的消费者别名空桩不占槽
        // 模块类优先用 side table（模块源码完整声明序）；用户类退回
        // assembly.methods 顺序。
        std::unordered_map<ast::StringId, std::size_t> slot_by_name;
        std::unordered_set<std::uint32_t> tag_in_vtable;
        slot_by_name.reserve(cls.vtable_methods.size() * 2 + 8);
        for (std::size_t i = 0; i < cls.vtable_methods.size(); ++i) {
            if (cls.vtable_methods[i].name != 0) {
                slot_by_name.emplace(cls.vtable_methods[i].name, i);
            }
            if (cls.vtable_methods[i].method_tag != 0) {
                tag_in_vtable.insert(cls.vtable_methods[i].method_tag);
            }
        }
        cls.ctor_tag = 0;
        cls.dtor_tag = 0;
        const auto method_attr = [&](std::uint32_t tag) -> std::uint32_t {
            const auto found = method_index_by_tag.find(tag);
            if (found == method_index_by_tag.end()) return 0;
            return program.methods[found->second].attr;
        };
        const auto add_vtable_entry = [&](ast::StringId name,
                                          std::uint32_t tag) {
            if (tag != 0) {
                if ((method_attr(tag) & 0x40u) != 0) return;  // 别名空桩
                if (tag_in_vtable.find(tag) != tag_in_vtable.end()) return;
            }
            const std::string_view text = ast::string_at(program, name);
            if (text == "_初始化") {
                if (tag != 0) cls.ctor_tag = tag;
                return;
            }
            if (text == "_销毁") {
                if (tag != 0) cls.dtor_tag = tag;
                return;
            }
            const auto existing = slot_by_name.find(name);
            if (existing != slot_by_name.end()) {
                if (tag != 0) {
                    cls.vtable_methods[existing->second].method_tag = tag;
                    tag_in_vtable.insert(tag);
                }
                return;
            }
            slot_by_name.emplace(name, cls.vtable_methods.size());
            cls.vtable_methods.push_back(VTableSlot{name, tag});
            if (tag != 0) tag_in_vtable.insert(tag);
        };
        const auto order = method_order_by_class.find(cls.type_code);
        if (order != method_order_by_class.end()) {
            for (const ast::ClassMethodOrderEntry& entry : *order->second) {
                add_vtable_entry(entry.name, entry.tag);
            }
        } else if (!assembly.method_decl_tags.empty()) {
            // 消费者/非模块类：同样按 .e 程序集方法表的声明序建槽。
            // 未列入声明表的方法由下方 owner_methods 兜底追加。
            for (const std::uint32_t decl_tag :
                 assembly.method_decl_tags) {
                const auto found = method_index_by_tag.find(decl_tag);
                if (found == method_index_by_tag.end()) continue;
                const ast::Method& method =
                    program.methods[found->second];
                if (method.owner != cls.type_code) continue;
                add_vtable_entry(method.name, method.tag);
            }
        } else {
            for (std::uint32_t i = 0; i < assembly.methods.count; ++i) {
                const ast::Method& method =
                    program.methods[assembly.methods.begin + i];
                add_vtable_entry(method.name, method.tag);
            }
        }
        // 消费者独有 / 未在模块声明序中的本类方法：按 Program.methods
        // 中 owner 顺序补到末尾；已在槽表里的 TAG 不重复占槽。
        const auto owned = owner_methods.find(cls.type_code);
        if (owned != owner_methods.end()) {
            for (const std::uint32_t method_index : owned->second) {
                const ast::Method& method = program.methods[method_index];
                add_vtable_entry(method.name, method.tag);
            }
        }
        // 用最终槽序同步 virtual_methods（键 = 程序方法名；模块私有方法
        // 的导入内部名也在此登记，虚调用候选链按该名匹配）。
        for (const VTableSlot& slot : cls.vtable_methods) {
            if (slot.method_tag == 0) continue;
            const auto found = method_index_by_tag.find(slot.method_tag);
            if (found == method_index_by_tag.end()) continue;
            cls.virtual_methods[program.methods[found->second].name] =
                slot.method_tag;
        }
        state[index] = 2;
        return {};
    };

    for (std::size_t i = 0; i < layout.classes.size(); ++i) {
        if (auto status = build(i); !status.ok()) return status;
    }

    // 基类型变量可能持有派生对象：栈上按整条派生树的最大对象块预留。
    for (ClassLayout& cls : layout.classes) cls.storage_size = cls.size;
    for (const ClassLayout& derived : layout.classes) {
        for (const std::uint32_t ancestor : derived.chain) {
            const auto found = layout.class_by_code.find(ancestor);
            if (found == layout.class_by_code.end()) continue;
            ClassLayout& target = layout.classes[found->second];
            if (derived.size > target.storage_size) {
                target.storage_size = derived.size;
            }
        }
    }
    return {};
}

// W20c2：类型定义递归嵌套检测。类/结构通过“类字段 / 类元素数组 /
// 结构字段 / 结构元素数组”互相引用形成环时，构造、析构、克隆的静态展开
// 会无限递归（旧实现直接栈溢出崩溃）。ECL 1.2.5.7 实测：
//   自定义类“自环”的私有成员形成数据类型定义递归嵌套。错误(10113)
// 因此这里在布局阶段直接报错，与 ECL 一致，不做静默跳过。
common::Status check_type_definition_recursion(
    const ast::Program& program, const ProgramDataLayout& layout) {
    // 0/缺省=未访问，1=正在展开（命中即环），2=已完成。
    std::unordered_map<std::uint32_t, std::uint8_t> state;
    state.reserve((layout.classes.size() + layout.structs.size()) * 2 + 1);

    std::function<common::Status(std::uint32_t)> visit =
        [&](std::uint32_t type_code) -> common::Status {
        const auto found = state.find(type_code);
        if (found != state.end()) {
            if (found->second == 1) {
                const ClassLayout* cls = layout.find_class(type_code);
                const StructLayout* structure =
                    cls == nullptr ? layout.find_struct(type_code) : nullptr;
                const std::string name =
                    cls != nullptr
                        ? std::string(ast::string_at(program, cls->name))
                        : (structure != nullptr
                               ? std::string(
                                     ast::string_at(program, structure->name))
                               : hex_tag(type_code));
                const char* kind =
                    cls != nullptr ? "自定义类" : "自定义数据类型";
                return common::Status::failure(
                    std::string("codegen: ") + kind + "“" + name +
                    "”的私有成员形成数据类型定义递归嵌套 (错误(10113))");
            }
            if (found->second == 2) return {};
        }
        const ClassLayout* cls = layout.find_class(type_code);
        const StructLayout* structure =
            cls == nullptr ? layout.find_struct(type_code) : nullptr;
        if (cls == nullptr && structure == nullptr) {
            state[type_code] = 2;  // 标量/未知类型：无子节点。
            return {};
        }
        state[type_code] = 1;
        const std::vector<StructField>& fields =
            cls != nullptr ? cls->fields : structure->fields;
        for (const StructField& field : fields) {
            // is_class/is_struct 的 type_code 是目标类型 TAG；数组字段的
            // type_code 已在布局阶段归一到元素类型码。
            if (field.is_class || field.is_struct) {
                if (auto status = visit(field.type_code); !status.ok()) {
                    return status;
                }
            }
            if (field.is_array &&
                (field.array_element_is_class ||
                 field.array_element_is_struct)) {
                if (auto status = visit(field.type_code); !status.ok()) {
                    return status;
                }
            }
        }
        state[type_code] = 2;
        return {};
    };

    // 按类声明顺序检测；环上至少有一个类，故从类出发即可覆盖。
    for (const ClassLayout& cls : layout.classes) {
        if (auto status = visit(cls.type_code); !status.ok()) return status;
    }
    return {};
}

}  // namespace

bool find_support_box_info(const ast::Program& program,
                           std::uint32_t type_code, SupportBoxInfo* out) {
    if (out == nullptr) return false;
    const std::uint32_t code = type_code & ~kTypeArrayFlag;
    const std::uint32_t high = (code >> 16) & 0xFFFFu;
    const std::uint32_t low = code & 0xFFFFu;
    // 与 load_support_types 的 known_library 判定一致，且只处理第三方/
    // 模块库（high>=2；krnln high==1 的系统类型走各自既有语义）。
    const bool known_library =
        high >= 2u &&
        (high <= 0x100u || (high >= kModuleLibTypeBase && high < 0x8000u));
    if (!known_library || low == 0) return false;
    auto loaded = load_support_type(program, code);
    if (!loaded.ok()) return false;
    const SupportTypeEntry& entry = loaded.value();
    if (entry.kind != SupportObjectKind::None || entry.library == nullptr ||
        entry.type == nullptr) {
        return false;
    }
    std::uint32_t ctor = kNoLifecycleCommand;
    std::uint32_t dtor = kNoLifecycleCommand;
    std::uint32_t copy = kNoLifecycleCommand;
    for (const std::uint32_t command_index : entry.type->cmd_indices) {
        if (command_index >= entry.library->commands.size()) continue;
        const std::uint16_t state =
            entry.library->commands[command_index].state;
        // CMD_INFO.state bit9/bit8 = 对象构造/析构命令（krnln-abi §4.2）；
        // bit7 = 对象复制/克隆命令（CT_IS_OBJ_COPY_CMD）。
        if (ctor == kNoLifecycleCommand && (state & 0x200u) != 0) {
            ctor = command_index;
        }
        if (dtor == kNoLifecycleCommand && (state & 0x100u) != 0) {
            dtor = command_index;
        }
        if (copy == kNoLifecycleCommand && (state & 0x80u) != 0) {
            copy = command_index;
        }
    }
    if (ctor == kNoLifecycleCommand) return false;
    out->type_code = code;
    out->ctor = ctor;
    out->dtor = dtor;
    out->copy = copy;
    return true;
}

// 0x500 符号名类型别名：把 alias code 指向已声明类型的同一布局，使
// infer_expr/成员访问按目标类型解析（不改变原 TypeDecl/程序集 TAG）。
// 目标类型必须已存在；别名不覆盖真实声明，也不参与序列化。
void register_type_code_aliases(const ast::Program& program,
                                ProgramDataLayout& layout) {
    for (const auto& [alias_code, target_code] : program.type_code_aliases) {
        if (alias_code == 0 || target_code == 0 ||
            alias_code == target_code) {
            continue;
        }
        if (layout.struct_by_code.find(alias_code) !=
            layout.struct_by_code.end()) {
            continue;
        }
        if (layout.class_by_code.find(alias_code) !=
            layout.class_by_code.end()) {
            continue;
        }
        const auto target_struct = layout.struct_by_code.find(target_code);
        if (target_struct != layout.struct_by_code.end()) {
            layout.struct_by_code.emplace(alias_code, target_struct->second);
            continue;
        }
        const auto target_class = layout.class_by_code.find(target_code);
        if (target_class != layout.class_by_code.end()) {
            layout.class_by_code.emplace(alias_code, target_class->second);
        }
    }
}

common::Result<ProgramDataLayout> build_program_data_layout(
    const ast::Program& program,
    const std::unordered_set<std::uint32_t>* keep_tags,
    const std::unordered_set<std::uint32_t>* suppress_lifecycle_tags) {
    ProgramDataLayout layout;

    auto support_loaded = load_support_types(program);
    if (!support_loaded.ok()) return support_loaded.status();
    SupportTypeCache& support = support_loaded.value();

    if (auto status = build_struct_layouts(program, layout,
                                           support.element_structs);
        !status.ok()) {
        return status;
    }
    if (auto status = build_class_layouts(program, layout); !status.ok()) {
        return status;
    }
    register_type_code_aliases(program, layout);

    // W20c2c：结构布局先于类布局计算，结构内的“类元素数组”当时未知类
    // 信息，只能按 array_unsupported 占位。类布局建立后回填为类元素数组
    // （元素槽 4B、动态/定长均由成员数组引擎处理）。ECL 实测结构内的类
    // 元素数组可编译并正常构造/析构，动态维长同样允许。
    for (StructLayout& structure : layout.structs) {
        for (StructField& field : structure.fields) {
            if (!field.is_array || !field.array_unsupported) continue;
            if (layout.find_class(field.type_code) == nullptr) continue;
            if (field.is_dynamic) {
                // ECL 1.2.5.7 实测：自定义数据类型内的类元素数组成员同样
                // 报 错误(10019)（与结构元素数组一致）；类程序集成员数组
                // 的动态维长则允许（p6 实测）。
                return common::Status::failure(
                    "codegen: 自定义数据类型中数组成员 \"" +
                    std::string(ast::string_at(program, field.name)) +
                    "\" 的成员数目不能为 0 (错误(10019))");
            }
            field.array_unsupported = false;
            field.array_unsupported_type.clear();
            field.array_element_is_class = true;
            field.array_element_size = 4;
            field.type = ValueType::Int;
            field.array_element_struct_size = 0;
        }
    }

    // W20c：结构布局在类布局之前计算，成员若是类类型当时只能按 4B 标量
    // 兜底。类布局建立后回填 is_class，使结构整体赋值/析构按类字段处理
    // （槽宽仍是 4B 指针，偏移不变）。
    for (StructLayout& structure : layout.structs) {
        for (StructField& field : structure.fields) {
            if (field.is_array || field.is_struct || field.is_class) continue;
            if (layout.find_class(field.type_code) != nullptr) {
                field.is_class = true;
                field.type = ValueType::Int;
                field.size = 4;
            }
        }
    }

    // W20c2：类/结构布局与回填完成后检测类型定义递归嵌套（错误(10113)）。
    if (auto status = check_type_definition_recursion(program, layout);
        !status.ok()) {
        return status;
    }

    layout.variables.reserve(program.vars.size());
    std::uint32_t cursor = 0;
    // T41（S6a-T31）：普通 ALL 全局/成员按 ECL **0B 占位**（游标不前进，
    // 相邻变量重叠），但读取仍按 `[符号+0/4/8]` 12B。用 all_read_tail 记录
    // 所有 ALL 的读尾（offset+12），最终保证 .data 至少覆盖到该尾。
    std::uint32_t all_read_tail = 0;

    const auto place = [&layout, &cursor, &program, &support,
                        keep_tags,
                        suppress_lifecycle_tags,
                        &all_read_tail](const ast::VarDecl& decl,
                                        std::uint32_t assembly_tag,
                                        bool is_static)
        -> common::Status {
        if (decl.tag == 0) return {};
        if (keep_tags != nullptr &&
            keep_tags->find(decl.tag) == keep_tags->end()) {
            return {};
        }
        if (layout.by_tag.find(decl.tag) != layout.by_tag.end()) {
            return common::Status::failure(
                "codegen: duplicate data variable tag");
        }
        DataVariable variable;
        variable.tag = decl.tag;
        // C25-1：死分支引用的静态局部仍占数据槽（符号可解析），但由
        // 启动构造/退出清理跳过。
        variable.suppress_lifecycle =
            is_static && suppress_lifecycle_tags != nullptr &&
            suppress_lifecycle_tags->find(decl.tag) !=
                suppress_lifecycle_tags->end();
        variable.type = value_type_from_code(decl.type);
        variable.type_code = decl.type;
        // T41（S6a-T31）：普通 `通用型` 全局/成员按 ECL **0B 占位**——
        // 不占用 .data 游标（相邻变量重叠），读取仍按 12B `[符号+0/4/8]`。
        // .data 由 all_read_tail 保证末尾可读（见函数尾）。
        variable.is_all = (decl.type & ~0x20000000u) == 0x80000000u;
        variable.size = variable.is_all ? 0u
                                        : value_type_size(variable.type);
        const bool array_flag = decl.dims != 0 || (decl.flags & 8u) != 0;
        if (array_flag) {
            // W20c3b：全局/程序集成员数组。槽 + 所有权标志 + 定长块。
            if (decl.dim_lens.begin + decl.dim_lens.count >
                program.arena.dim_lens.size()) {
                return common::Status::failure(
                    "codegen: array dimension lengths out of range");
            }
            const std::uint32_t array_element_code =
                decl.type & ~0x20000000u;
            const SupportObjectKind array_element_kind =
                support.kind_of(array_element_code);
            if (array_element_kind == SupportObjectKind::Element) {
                // 元素型（4B 元素块指针 + 独立元素块）复用结构元素数组
                // 机制；含库生命周期命令的合成布局仍拒绝。
                const StructLayout* element_layout =
                    layout.find_struct(array_element_code);
                const std::uint32_t element_high =
                    (array_element_code >> 16) & 0xFFFFu;
                // krnln 系统元素类型（如 Variant 0x00010031）没有合成
                // StructLayout，按 4B 指针元素/独立 16B VARIANT 块处理
                // （support-object-lifecycle-plan §5.4）。
                const bool krnln_system_element =
                    element_high == 1u && element_layout == nullptr;
                if (!krnln_system_element &&
                    (element_layout == nullptr ||
                     !element_layout->support_unsupported_reason.empty())) {
                    return common::Status::failure(
                        "codegen: 支持库对象数组 \"" +
                        std::string(ast::string_at(program, decl.name)) +
                        "\" 的元素类型不受支持：" +
                        (element_layout != nullptr
                             ? element_layout->support_unsupported_reason
                             : std::string("元素块布局缺失")));
                }
            }
            const bool component_element =
                array_element_kind == SupportObjectKind::Component;
            variable.is_array = true;
            // C90-1a：去掉数组标志位后再映射元素类型（语句型/长整数
            // 数组若带 0x20000000 会落到 Int，按 4B 读元素）。
            variable.element_type =
                value_type_from_code(decl.type & ~0x20000000u);
            variable.type = variable.element_type;
            variable.size = 4;
            variable.array_element_is_component = component_element;
            variable.offset = align4(cursor);
            variable.array_owned_offset = 4;  // 符号相对
            std::uint32_t after = variable.offset + 8;
            std::uint32_t elements = 1;
            bool has_zero_dim = decl.dims == 0;
            variable.array_dim_lens.reserve(decl.dims);
            for (std::uint32_t d = 0; d < decl.dims; ++d) {
                const std::uint32_t length =
                    program.arena.dim_lens[decl.dim_lens.begin + d];
                if (length == 0) has_zero_dim = true;
                if (length != 0 && elements > 0xFFFFFFFFu / length) {
                    return common::Status::failure(
                        "codegen: array is too large");
                }
                elements *= length;
                variable.array_dim_lens.push_back(length);
            }
            if (has_zero_dim) {
                variable.is_dynamic = true;
                variable.array_data_offset = 4u + 4u * decl.dims;
            } else {
                // 阶段 2c：元素按 ECL 紧凑宽度（字节 1、短整数 2、其余
                // 4/8）；不使用 value_type_size（它把窄元素也当 4B）。
                // 组件型对象数组元素恒为 8B {obj,unit}。
                const std::uint32_t element_size =
                    component_element
                        ? 8u
                        : scalar_type_size(decl.type & ~0x20000000u);
                const std::uint32_t data_offset = 4u + 4u * decl.dims;
                if (elements != 0 && element_size >
                                          (0xFFFFFFFFu - data_offset) /
                                              elements) {
                    return common::Status::failure(
                        "codegen: array is too large");
                }
                variable.array_element_count = elements;
                variable.array_data_offset = data_offset;
                const std::uint32_t block_absolute = align4(after);
                // 符号相对偏移（槽在符号+0，所有权标志在 +4）。
                variable.array_block_offset =
                    block_absolute - variable.offset;
                variable.array_block_size =
                    align4(data_offset + elements * element_size);
                after = block_absolute + variable.array_block_size;
            }
            variable.offset = align4(variable.offset);
            cursor = after;
            variable.symbol = is_static ? static_symbol_for_tag(decl.tag)
                                        : symbol_for_tag(decl.tag);
            variable.assembly_tag = assembly_tag;
            layout.by_tag.emplace(variable.tag, layout.variables.size());
            layout.variables.push_back(std::move(variable));
            return {};
        }
        if (support.kind_of(decl.type & ~0x20000000u) ==
                SupportObjectKind::Component &&
            decl.dims == 0 && (decl.flags & 8u) == 0) {
            // 组件型支持库对象（LDT_WIN_UNIT）：.data 中 8B 槽 {obj,unit}，
            // 零初始化；进程不自动创建/析构对象，属性走 MRead/MWriteProperty。
            variable.is_component = true;
            variable.type = ValueType::Int;
            variable.size = 8;
        } else if (const StructLayout* structure = layout.find_struct(decl.type);
                   structure != nullptr &&
                   decl.dims == 0 && (decl.flags & 8u) == 0) {
            // 阶段 3：顶层结构变量也是 4B 指针槽；块由启动序言
            // _krnl_MMalloc 并递归构造（全局/程序集成员同规则）。
            if (!structure->support_unsupported_reason.empty()) {
                return common::Status::failure(
                    "codegen: 变量 \"" +
                    std::string(ast::string_at(program, decl.name)) +
                    "\" 的类型不受支持：" +
                    structure->support_unsupported_reason);
            }
            variable.is_struct = true;
            variable.type = ValueType::Struct;
            variable.size = 4;
            variable.struct_size = structure->size;
        } else if (const ClassLayout* klass = layout.find_class(decl.type);
                   klass != nullptr &&
                   decl.dims == 0 && (decl.flags & 8u) == 0) {
            // W20c2d：全局/程序集成员类变量同样是 4B 对象块指针槽。
            // 对象块在启动序言分配（按整条派生树最大尺寸预留），启动
            // 方法退出前 `_销毁` 并释放。
            variable.is_class = true;
            variable.type = ValueType::Int;
            variable.size = 4;
            variable.class_type = decl.type;
            variable.class_block_size =
                klass->storage_size != 0 ? klass->storage_size
                                         : klass->size;
        } else if (decl.dims == 0 && (decl.flags & 8u) == 0) {
            // 第三方/模块库「盒式对象」（元素/组件之外的库类型，如 e2ee
            // `原子操作对象`）：4B 槽存放对象块指针，启动序言按类型构造
            // 命令创建对象块（ECL 实测，见 DataVariable::is_library_box）。
            // krnln（high==1）系统类型保持既有语义，不在此自动构造。
            const std::uint32_t code = decl.type & ~0x20000000u;
            const std::uint32_t high = (code >> 16) & 0xFFFFu;
            if (high >= 2u) {
                if (const SupportTypeEntry* entry = support.find(code);
                    entry != nullptr && entry->library != nullptr &&
                    entry->type != nullptr &&
                    entry->kind == SupportObjectKind::None) {
                    std::uint32_t ctor = kNoLifecycleCommand;
                    std::uint32_t dtor = kNoLifecycleCommand;
                    for (const std::uint32_t command_index :
                         entry->type->cmd_indices) {
                        if (command_index >=
                            entry->library->commands.size()) {
                            continue;
                        }
                        const std::uint16_t state =
                            entry->library->commands[command_index].state;
                        // CMD_INFO.state bit9/bit8 = 对象构造/析构命令
                        // （docs/reference/krnln-abi.md §4.2）。
                        if (ctor == kNoLifecycleCommand &&
                            (state & 0x200u) != 0) {
                            ctor = command_index;
                        }
                        if (dtor == kNoLifecycleCommand &&
                            (state & 0x100u) != 0) {
                            dtor = command_index;
                        }
                    }
                    if (ctor != kNoLifecycleCommand) {
                        variable.is_library_box = true;
                        variable.box_type_code = code;
                        variable.box_ctor = ctor;
                        variable.box_dtor = dtor;
                        variable.type = ValueType::Int;
                        variable.size = 4;
                    }
                }
            }
        }
        variable.offset = align4(cursor);
        cursor = variable.offset + variable.size;
        if (variable.is_all) {
            // 0B 占位但读取 12B：记录读尾（ECL D_ALL尾 同口径）。
            all_read_tail =
                std::max(all_read_tail, variable.offset + 12u);
        }
        variable.symbol = is_static ? static_symbol_for_tag(decl.tag)
                                    : symbol_for_tag(decl.tag);
        variable.assembly_tag = assembly_tag;
        layout.by_tag.emplace(variable.tag, layout.variables.size());
        layout.variables.push_back(std::move(variable));
        return {};
    };

    const ast::Range globals = program.globals;
    for (std::uint32_t i = 0; i < globals.count; ++i) {
        const std::uint32_t index = globals.begin + i;
        if (index >= program.vars.size()) {
            return common::Status::failure(
                "codegen: global variable index out of range");
        }
        if (auto status = place(program.vars[index], 0, false);
            !status.ok()) {
            return status;
        }
    }

    for (const ast::Assembly& assembly : program.assemblies) {
        // 每个程序集一块：块首按 4 字节对齐（当前无块头）。
        cursor = align4(cursor);
        // W20c2a：类程序集的成员属于每个实例对象块，不是进程级数据。
        if (is_class_assembly(assembly)) continue;
        for (std::uint32_t i = 0; i < assembly.members.count; ++i) {
            const std::uint32_t index = assembly.members.begin + i;
            if (index >= program.vars.size()) {
                return common::Status::failure(
                    "codegen: assembly member index out of range");
            }
            if (auto status =
                    place(program.vars[index], assembly.tag, false);
                !status.ok()) {
                return status;
            }
        }
    }

    // W20c3a：静态局部变量（flags bit0）是进程级数据，加载即零初始化，
    // 跨调用保持。标量占 4B/8B 槽；W20c3（本批）静态结构局部同样放
    // .data：槽内是 4B 堆块指针，方法序言首次进入时幂等分配并构造。
    // 动态数组（声明维长含 0）也放 .data：槽 0 + 所有权标志，首次
    // 重定义/加入成员时分配，跨调用保持。
    // 类静态局部变量与全局类变量同语义（ECL 实测：启动序言分配对象块并
    // 调用 `_初始化`，进程退出前 `_销毁` 并释放），同样按 .data 的 4B
    // 对象块指针槽放置，由启动方法的全局容器构造/析构统一处理。
    // 定长静态数组仍由 codegen 明确报未实现，这里不占数据区。
    for (const ast::Method& method : program.methods) {
        for (std::uint32_t i = 0; i < method.locals.count; ++i) {
            const std::uint32_t index = method.locals.begin + i;
            if (index >= program.vars.size()) {
                return common::Status::failure(
                    "codegen: static local index out of range");
            }
            const ast::VarDecl& decl = program.vars[index];
            if ((decl.flags & 1u) == 0 || decl.tag == 0) continue;
            const bool array_flag =
                decl.dims != 0 || (decl.flags & 8u) != 0;
            bool dynamic_array = false;
            if (array_flag) {
                dynamic_array = decl.dims == 0;
                if (!dynamic_array &&
                    decl.dim_lens.begin + decl.dim_lens.count <=
                        program.arena.dim_lens.size()) {
                    for (std::uint32_t d = 0; d < decl.dims; ++d) {
                        if (program.arena.dim_lens[
                                decl.dim_lens.begin + d] == 0) {
                            dynamic_array = true;
                            break;
                        }
                    }
                }
                // 定长静态数组：组件型对象整块零初始化；元素型对象（含
                // krnln 系统元素 Variant）与用户自定义结构/类元素同全局
                // 定长数组路径（启动期逐元素分配/构造，退出析构；ECL 实测
                // 静态结构数组在 _EStartup 里 MMalloc 块头 + 逐元素块）。
                // 其余不支持的元素类型仍留给 codegen 报错。
                if (!dynamic_array) {
                    const std::uint32_t element_code =
                        decl.type & ~0x20000000u;
                    const SupportObjectKind kind =
                        support.kind_of(element_code);
                    bool supported_element = kind == SupportObjectKind::Component;
                    if (!supported_element &&
                        kind == SupportObjectKind::Element) {
                        const StructLayout* element_layout =
                            layout.find_struct(element_code);
                        const std::uint32_t element_high =
                            (element_code >> 16) & 0xFFFFu;
                        supported_element =
                            element_high == 1u ||
                            (element_layout != nullptr &&
                             element_layout->support_unsupported_reason.empty());
                    }
                    if (!supported_element) {
                        // 用户自定义结构 / 类元素：D25（4B 元素块指针数组），
                        // 复用全局结构/类数组的构造/析构路径。
                        const StructLayout* element_struct =
                            layout.find_struct(element_code);
                        const ClassLayout* element_class =
                            layout.find_class(element_code);
                        if (element_struct != nullptr) {
                            supported_element =
                                element_struct->support_unsupported_reason.empty();
                        } else if (element_class != nullptr) {
                            supported_element = true;
                        }
                    }
                    if (!supported_element) continue;
                }
            }
            if (auto status = place(decl, 0, true); !status.ok()) {
                return status;
            }
        }
    }

    // T41：0B ALL 数据仍按 12B 读取，保证 .data 末尾可读（ECL D_ALL尾）。
    if (all_read_tail > cursor) cursor = all_read_tail;
    layout.data.assign(align4(cursor), 0);
    return layout;
}

}  // namespace ecxx::codegen
