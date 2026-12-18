// ecxx — LinkImage 发射器实现（W35）
#include "codegen/link_image.h"

#include "codegen/method_codegen_internal.h"
#include "codegen/static_libs.h"
#include "common/bytes.h"
#include "common/encoding.h"
#include "common/file_io.h"
#include "common/hash.h"
#include "common/hex.h"
#include "libmeta/reader.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ecxx::codegen {
namespace {

constexpr std::uint32_t kHeaderSize = 0x58;
constexpr std::uint32_t kRecordHeaderSize = 0x38;
constexpr std::uint32_t kNoOffset = 0xFFFFFFFFu;
constexpr std::uint32_t kCodeFlag = 5;
constexpr std::uint32_t kVarFlag = 0x13;
constexpr std::uint32_t kExportFlag = 9;
constexpr std::uint32_t kNormalFlag = 1;
constexpr std::uint16_t kRelDir32 = 0x0006;
constexpr std::uint16_t kRelRel32 = 0x0014;

// `__ecxx_help_0xNN` → help 槽位偏移（0x00..0x30）。
std::optional<std::uint32_t> help_offset_of(std::string_view symbol) {
    const std::string_view prefix = kLinkImageHelpSymbolPrefix;
    if (symbol.rfind(prefix, 0) != 0) return std::nullopt;
    const std::string_view digits = symbol.substr(prefix.size());
    if (digits.empty()) return std::nullopt;
    std::uint32_t value = 0;
    for (const char ch : digits) {
        std::uint32_t digit = 0;
        if (ch >= '0' && ch <= '9') {
            digit = static_cast<std::uint32_t>(ch - '0');
        } else if (ch >= 'a' && ch <= 'f') {
            digit = static_cast<std::uint32_t>(ch - 'a' + 10);
        } else if (ch >= 'A' && ch <= 'F') {
            digit = static_cast<std::uint32_t>(ch - 'A' + 10);
        } else {
            return std::nullopt;
        }
        value = (value << 4) | digit;
    }
    return value;
}

std::uint32_t read_u32(const std::vector<std::uint8_t>& bytes,
                       std::size_t offset) {
    std::uint32_t value = 0;
    for (int i = 3; i >= 0; --i) {
        value = (value << 8) | bytes[offset + static_cast<std::size_t>(i)];
    }
    return value;
}

void put_u32(std::vector<std::uint8_t>& bytes, std::size_t offset,
             std::uint32_t value) {
    // 调用方保证 offset + 4 <= bytes.size()（内部布局计算）。
    bytes[offset] = static_cast<std::uint8_t>(value & 0xFF);
    bytes[offset + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
    bytes[offset + 2] = static_cast<std::uint8_t>((value >> 16) & 0xFF);
    bytes[offset + 3] = static_cast<std::uint8_t>((value >> 24) & 0xFF);
}

void append_u32(std::vector<std::uint8_t>& bytes, std::uint32_t value) {
    bytes.push_back(static_cast<std::uint8_t>(value & 0xFF));
    bytes.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFF));
    bytes.push_back(static_cast<std::uint8_t>((value >> 16) & 0xFF));
    bytes.push_back(static_cast<std::uint8_t>((value >> 24) & 0xFF));
}

bool is_class_assembly_tag(const ast::Program& program,
                           std::uint32_t owner) {
    for (const ast::Assembly& assembly : program.assemblies) {
        if (assembly.tag == owner) {
            return (assembly.tag >> 24) == 0x49u;
        }
    }
    return false;
}

std::vector<std::uint8_t> to_gbk_bytes(std::string_view utf8) {
    auto converted = common::utf8_to_gbk(utf8);
    if (converted.ok()) {
        const std::string& text = converted.value();
        return std::vector<std::uint8_t>(text.begin(), text.end());
    }
    return std::vector<std::uint8_t>(utf8.begin(), utf8.end());
}

void append_text_bytes(std::vector<std::uint8_t>& output,
                       std::string_view utf8) {
    std::vector<std::uint8_t> bytes = to_gbk_bytes(utf8);
    output.insert(output.end(), bytes.begin(), bytes.end());
}

// EPK 签名里的内置类型显示名（docs/reference/epk-dispatch-plan.md §1.2，
// ECL 1.2.5.7 实测）。返回 nullopt 表示不是内置码，需要继续查类型/库表。
std::optional<std::string_view> epk_builtin_type_name(
    std::uint32_t type_code) {
    switch (type_code & ~0x20000000u) {
        case 0x80000000u: return "通用型";
        case 0x80000001u: return "整数型";  // 旧编码，ECL 按整数型
        case 0x80000002u: return "逻辑型";
        case 0x80000003u: return "日期时间型";
        case 0x80000004u: return "文本型";
        case 0x80000005u: return "字节集";
        case 0x80000006u: return "子程序指针";
        // C88：语句型的 IDE/EPK 签名名是 `条件语句型`（b83 §0/§5）
        case 0x80000008u: return "条件语句型";
        case 0x80000101u: return "字节型";
        case 0x80000201u: return "短整数型";
        case 0x80000301u: return "整数型";
        case 0x80000401u: return "长整数型";
        case 0x80000501u: return "小数型";
        case 0x80000601u: return "双精度小数型";
        case 0x00010031u: return "变体型";
        default: return std::nullopt;
    }
}

// 支持库类型码 → 库短名（与 data_layout.cpp 的 program_library_short_name
// 同口径：0x4xxx 为模块内部库下标，0x0001.. 为工程库表下标）。
std::string program_library_short_name(const ast::Program& program,
                                       std::uint32_t one_based_index) {
    const std::uint32_t index = one_based_index & ~0x2000u;
    constexpr std::uint32_t kModuleLibTypeBase = 0x4000u;
    if (index >= kModuleLibTypeBase && index < 0x8000u) {
        const std::size_t at = index - kModuleLibTypeBase;
        if (at < program.module_libraries.size()) {
            return std::string(
                ast::string_at(program, program.module_libraries[at]));
        }
        return {};
    }
    if (index == 0 || index - 1 >= program.libraries.size()) return {};
    return std::string(ast::string_at(program, program.libraries[index - 1]));
}

// 支持库对象类型的签名名 = 对象类型显示名（如 krnln `字体`），
// 复用 libmeta 的类型表，不按 type_code 硬编码。
common::Result<std::string> support_type_display_name(
    const ast::Program& program, std::uint32_t type_code) {
    const std::uint32_t high =
        ((type_code & ~0x20000000u) >> 16) & 0xFFFFu;
    const std::uint32_t low = type_code & 0xFFFFu;
    if (high == 0 || low == 0) {
        return common::Status::failure("不是支持库对象类型码");
    }
    std::string short_name = program_library_short_name(program, high);
    if (short_name.empty() && high == 1u) short_name = "krnln";
    if (short_name.empty()) {
        return common::Status::failure(
            "支持库下标 " + std::to_string(high) + " 越界（工程声明 " +
            std::to_string(program.libraries.size()) + " 个库）");
    }
    auto loaded = libmeta::load_library(short_name);
    if (!loaded.ok()) {
        return common::Status::failure(
            "无法读取支持库 \"" + short_name + "\" 元数据：" +
            loaded.status().to_string());
    }
    const std::uint32_t type_index = low - 1u;
    if (type_index >= loaded.value()->types.size()) {
        return common::Status::failure(
            "支持库 \"" + short_name + "\" 的类型下标 " +
            std::to_string(low) + " 越界（共 " +
            std::to_string(loaded.value()->types.size()) + " 个类型）");
    }
    return loaded.value()->types[type_index].name;
}

// 类型码 → EPK 签名类型显示名。顺序：内置码 → 用户数据类型/类名 →
// 支持库对象显示名；未知码报错，不用 hex 占位（否则会生成错误的 export 键）。
common::Result<std::string> epk_type_display_name(
    const ast::Program& program, std::uint32_t type_code) {
    const std::uint32_t code = type_code & ~0x20000000u;
    // B99：ECL `-p` 把窗口事件方法的空 `this` 类型 0 归一化为整数型
    // （edge.ec 形参 0x00000000 → 0x80000301；edge.epk GUID
    // A4DA5842…/E28EED58… = MD5(GBK(name@void/整数型/整数型))，b99 §2.5）。
    // 返回类型 0 已在 epk_signature_bytes 按 void 处理，不经过这里。
    if (code == 0) return std::string("整数型");
    if (const auto builtin = epk_builtin_type_name(code);
        builtin.has_value()) {
        return std::string(*builtin);
    }
    for (const ast::TypeDecl& type : program.types) {
        if (type.tag != code) continue;
        const std::string_view name = ast::string_at(program, type.name);
        if (name.empty()) break;
        return std::string(name);
    }
    // 类类型码是类程序集 TAG（0x49xxxxxx）；ECL 签名使用类名。
    for (const ast::Assembly& assembly : program.assemblies) {
        if (assembly.tag != code) continue;
        const std::string_view name = ast::string_at(program, assembly.name);
        if (name.empty()) break;
        return std::string(name);
    }
    auto support = support_type_display_name(program, code);
    if (support.ok()) return support.take();
    // C91-0(c)：0x49 类类型码在声明 `.ec` 中无类程序集时给出专用诊断。
    // ECL `-p` 对类签名直接 10150 拒绝，声明不会导出类元数据；消费旧版/
    // 人工声明时不能退化为“无法解析 <数字>”（b90-epk-class-return §5.2）。
    if ((code >> 24) == 0x49u) {
        char hex[16];
        std::snprintf(hex, sizeof(hex), "0x%08X", code);
        return common::Status::failure(
            std::string("类类型 ") + hex +
            " 未在声明 .ec 中导出（缺少类程序集声明；ECL -p 不支持类签名，"
            "10150）；请用 ECL/ecxx 重新生成声明，或删除该外部 EPK 方法引用");
    }
    return common::Status::failure(
        "无法解析公开方法签名类型 " + std::to_string(code) +
        "（既非内置类型，也不在类型/程序集/支持库表中）");
}

// EPK export 键的哈希输入（GBK 字节）：
//   GBK(方法名) "@" GBK(返回类型名) Σ("/" GBK(参数类型名))
// 无返回类型 → ASCII `void`；数组/参考/可空修饰、维数与参数名不参与。
common::Result<std::vector<std::uint8_t>> epk_signature_bytes(
    const ast::Program& program, const ast::Method& method,
    std::string_view name_override = {}) {
    // C90-1b：语句型公开方法已支持。签名类型名用 IDE/EPK 名 `条件语句型`
    // （epk_builtin_type_name 0x80000008），export 键 MD5 与 ECL 逐字节一致
    // （b83 §5）。内部 8B 布局与导出 thunk 见 C90-1a/C90-1b。
    std::vector<std::uint8_t> signature;
    if (name_override.empty()) {
        append_text_bytes(signature, ast::string_at(program, method.name));
    } else {
        append_text_bytes(signature, name_override);
    }
    signature.push_back('@');
    if ((method.ret_type & ~0x20000000u) == 0) {
        const char* text = "void";
        signature.insert(signature.end(), text, text + 4);
    } else {
        auto name = epk_type_display_name(program, method.ret_type);
        if (!name.ok()) return name.status();
        append_text_bytes(signature, name.value());
    }
    for (std::uint32_t i = 0; i < method.params.count; ++i) {
        const std::uint32_t index = method.params.begin + i;
        if (index >= program.vars.size()) {
            return common::Status::failure("参数声明下标越界");
        }
        auto name = epk_type_display_name(program, program.vars[index].type);
        if (!name.ok()) return name.status();
        signature.push_back('/');
        append_text_bytes(signature, name.value());
    }
    return signature;
}

struct RecordSpec {
    std::string name;
    std::uint32_t flag = kNormalFlag;
    std::vector<std::uint8_t> table;  // n×u32
    std::vector<std::uint8_t> data;
    bool has_data = true;
    std::uint32_t size = 0;
    std::uint32_t size2 = 0;
    std::uint32_t offset = 0;
    std::uint32_t data_offset = 0;
    std::uint32_t count = 0;
};

struct ExportTarget {
    std::string name;                    // UTF-8
    std::vector<std::uint8_t> name_gbk;  // 排序键（ECL 按名字字典序）
    std::string guid;
    std::vector<std::uint8_t> signature;  // GBK 签名串（哈希输入）
    std::uint32_t method_offset = 0;
    std::uint32_t entry = 0;  // 布局后回填
};

void add_library_descriptions(
    const std::vector<StaticLibraryInfo>& libraries,
    std::vector<std::uint8_t>& output, LinkImageSummary& summary) {
    std::vector<const StaticLibraryInfo*> ordered;
    ordered.reserve(libraries.size() + 1);
    for (const StaticLibraryInfo& library : libraries) {
        if (library.short_name == "krnln") {
            ordered.insert(ordered.begin(), &library);
        } else {
            ordered.push_back(&library);
        }
    }
    StaticLibraryInfo fallback;
    if (ordered.empty() ||
        (ordered.front()->short_name != "krnln")) {
        fallback = default_krnln_library();
        ordered.insert(ordered.begin(), &fallback);
    }
    for (const StaticLibraryInfo* library : ordered) {
        output.insert(output.end(), library->short_name.begin(),
                      library->short_name.end());
        output.push_back('\r');
        const std::string& guid = library->guid;
        output.insert(output.end(), guid.begin(), guid.end());
        output.push_back('\r');
        const std::string major = std::to_string(library->major);
        output.insert(output.end(), major.begin(), major.end());
        output.push_back('\r');
        const std::string minor = std::to_string(library->minor);
        output.insert(output.end(), minor.begin(), minor.end());
        output.push_back('\r');
        std::vector<std::uint8_t> display =
            to_gbk_bytes(library->display_name);
        output.insert(output.end(), display.begin(), display.end());
        output.push_back(0);
        summary.libraries.push_back(library->short_name);
    }
    // ECL 实测：库描述串整体以额外一个 NUL 收尾（spec 样本 116B =
    // desc1 58B + desc2 57B + 1B；krnln-only 59B = desc 58B + 1B）。
    output.push_back(0);
}

}  // namespace

common::Result<LinkImage> emit_link_image(
    const ast::Program& program, const ProgramObject& object,
    const LinkImageOptions& options) {
    LinkImage result;
    LinkImageSummary& summary = result.summary;
    summary.flags = object.head0;
    // ECL 实测：模块工程含类程序集（0x49）时，EPK 头 +0x34 会额外 OR 3
    // （modtestC/I 源 0x300[0]=0，产物为 3；无类模块保持不变）。
    if (options.module) {
        for (const ast::Assembly& assembly : program.assemblies) {
            if ((assembly.tag >> 24) == 0x49u) {
                summary.flags |= 3u;
                break;
            }
        }
    }
    // 批 98（b98 §A.3/A.4）：0x0C 模块 + 文件与记录全部一致时，ECL 把
    // `2 * Σ((Σ space.count + 1))` **加到** head0（不是 OR）。fresh 只比
    // size + LastWriteTime FILETIME；任一模块陈旧时 ECL 会混入 `.e` 记录
    // 之外的实现体权重（真实工程实测偏差），无法由 `.e` 复现，故保持
    // head0 并给出诊断，不硬套 fresh 公式。
    if (!options.modules.empty()) {
        std::uint64_t add = 0;
        std::size_t stale = 0;
        for (const LinkImageModuleFeature& module : options.modules) {
            const common::Result<std::uint64_t> actual_size =
                common::file_size(module.file_path);
            const common::Result<std::uint64_t> actual_time =
                common::file_time(module.file_path);
            const bool fresh =
                actual_size.ok() && actual_time.ok() &&
                actual_size.value() == module.record_file_size &&
                actual_time.value() == module.record_file_time;
            if (!fresh) {
                ++stale;
                continue;
            }
            add += static_cast<std::uint64_t>(module.space_count) + 1u;
        }
        if (stale == 0) {
            summary.flags =
                object.head0 + static_cast<std::uint32_t>(2u * add);
        } else {
            summary.warnings.push_back(
                "0x0C 模块存在陈旧 .ec（" + std::to_string(stale) + "/" +
                std::to_string(options.modules.size()) +
                " 个文件大小或 LastWriteTime 与记录不符）：LinkImage 头 "
                "+0x34 无法精确对齐 ECL（保持 head0=0x" +
                common::format_hex_u32(object.head0, 8) + "）");
        }
    }

    // ---- const 池 + DLL 导入表 ----
    std::vector<std::uint8_t> const_data = object.const_data;
    std::unordered_map<std::string, std::uint32_t> const_offsets;
    const_offsets.reserve(object.constants.size() * 2 + 1);
    for (const ProgramConstantEntry& entry : object.constants) {
        const_offsets[entry.symbol] = entry.offset;
    }

    struct ImportPair {
        std::uint32_t dll_offset = 0;
        std::uint32_t func_offset = 0;
    };
    std::vector<ImportPair> imports;
    std::unordered_map<std::string, std::uint32_t> dll_name_offsets;
    std::unordered_map<std::string, std::uint32_t> func_name_offsets;
    const auto intern_name =
        [&const_data](std::unordered_map<std::string, std::uint32_t>& cache,
                      const std::string& name) {
            const auto found = cache.find(name);
            if (found != cache.end()) return found->second;
            const std::uint32_t offset =
                static_cast<std::uint32_t>(const_data.size());
            std::vector<std::uint8_t> bytes = to_gbk_bytes(name);
            const_data.insert(const_data.end(), bytes.begin(), bytes.end());
            const_data.push_back(0);
            cache.emplace(name, offset);
            return offset;
        };
    for (const DllCallEntry& call : object.dll_imports) {
        // ECL 实测允许 DLL 名为空（如 MultiByteToWideChar/
        // SHGetSpecialFolderPathA）：导入表仍占一项，DLL 名偏移指向
        // const 池中的空串（pdfprint: offset 20 → ""），由宿主按
        // kernel32 → user32 → shell32 → ole32 → msvcrt 顺序解析。
        // 绝不能跳过——跳过会改变后续所有 import index 与 @reloc1 表 2。
        std::string func_name = call.func_name;
        // 易语言 DLL 命令名约定：
        //   "@abs"  → 前导 '@' 表示 cdecl，导入名是 "abs"；
        //   "CN_Tun_Init@8" → 末尾 '@数字' 是 stdcall 修饰，ECL 原样保留
        //   为 GetProcAddress 的名字（导出表里就是修饰名）。
        // 旧实现从首个 '@' 截断，会把 "@_wtoi64" 变成空名（PDFPrint 实测
        // ECL 写入 ntdll.dll!​_wtoi64，ecxx 曾写成空字符串）；后半段
        // 截断 '@数字' 同样错：ECL 编译 master_1217_zhhy.e 的 DLL 命令表
        // 写入 `CN_Tun_Init@8`（tun_client.dll 导出名带修饰），ecxx 截成
        // `CN_Tun_Init` 导致运行期报“无法找到…输出命令 CN_Tun_Init”。
        if (!func_name.empty() && func_name.front() == '@') {
            func_name.erase(func_name.begin());
        }
        ImportPair pair;
        pair.dll_offset = intern_name(dll_name_offsets, call.dll_name);
        pair.func_offset = intern_name(func_name_offsets, func_name);
        imports.push_back(pair);
    }
    summary.import_count = static_cast<std::uint32_t>(imports.size());

    std::vector<std::uint8_t> library_text;
    add_library_descriptions(options.libraries, library_text, summary);

    // ---- code 数据：用户方法 + 两个 C3 桩 + 启动桩 + help thunk ----
    std::vector<std::uint8_t> code = object.code;
    const std::uint32_t first_c3 = static_cast<std::uint32_t>(code.size());
    code.push_back(0xC3);
    const std::uint32_t second_c3 = static_cast<std::uint32_t>(code.size());
    code.push_back(0xC3);
    // 模块模式：`用户方法 | C3 C3 | init 片段 | cleanup 片段 | 启动桩 |
    // help thunk`。ProgramObject 已按同一布局回填片段内的方法 REL32，并把
    // 其余重定位换算成 code 记录绝对偏移。
    std::uint32_t init_fragment_offset = kNoOffset;
    if (!object.init_fragment.empty()) {
        init_fragment_offset = static_cast<std::uint32_t>(code.size());
        if (object.init_fragment_offset != 0 &&
            object.init_fragment_offset != init_fragment_offset) {
            summary.warnings.push_back(
                "全局初始化片段偏移不一致: object=" +
                std::to_string(object.init_fragment_offset) + " link-image=" +
                std::to_string(init_fragment_offset));
        }
        code.insert(code.end(), object.init_fragment.begin(),
                    object.init_fragment.end());
    }
    summary.init_fragment_offset = init_fragment_offset;
    summary.init_fragment_size =
        static_cast<std::uint32_t>(object.init_fragment.size());
    // C90-2：全局清理片段紧随 init；启动桩 `push <cleanup 偏移>` 由
    // MOtherHelp(3) 注册，模块卸载/进程退出时执行。没有需要清理的全局
    // 容器时保持第二个 C3 桩（与原行为一致）。
    std::uint32_t cleanup_fragment_offset = kNoOffset;
    if (!object.cleanup_fragment.empty()) {
        cleanup_fragment_offset = static_cast<std::uint32_t>(code.size());
        if (object.cleanup_fragment_offset != 0 &&
            object.cleanup_fragment_offset != cleanup_fragment_offset) {
            summary.warnings.push_back(
                "全局清理片段偏移不一致: object=" +
                std::to_string(object.cleanup_fragment_offset) +
                " link-image=" + std::to_string(cleanup_fragment_offset));
        }
        code.insert(code.end(), object.cleanup_fragment.begin(),
                    object.cleanup_fragment.end());
    }
    summary.cleanup_fragment_offset = cleanup_fragment_offset;
    summary.cleanup_fragment_size =
        static_cast<std::uint32_t>(object.cleanup_fragment.size());
    const std::uint32_t startup_offset = static_cast<std::uint32_t>(code.size());
    summary.startup_offset = startup_offset;

    // 批 80：动态 DLL 导出 thunk 的 code 内偏移与返回槽。
    // 偏移在 code 记录数据布局确定后再换算成映像内偏移。
    std::vector<LinkImageDllExport> dll_export_targets;
    // B98-3：每个文本/字节集返回导出一个独立 4B 返回槽，追加在 var 尾
    // （全部全局与 `&方法` 槽之后）。ECL 动态 DLL 实测 `var+4*i`；thunk
    // 只释放/保存自己的槽，detach 清理片段逐槽释放。
    std::vector<std::uint32_t> dll_export_ret_offsets;
    std::uint32_t dll_var_extra = 0;
    if (options.dll && !options.dll_exports.empty()) {
        // 布局：[全局 data_size][`&方法`槽 4*S][DLL 导出返回槽 4*N]
        // （C96-1：与既有全局/返回槽不重叠）。
        dll_export_ret_offsets.assign(options.dll_exports.size(), kNoOffset);
        const std::uint32_t base = static_cast<std::uint32_t>(
            object.data_size +
            4u * object.subptr_return_slot_symbols.size());
        std::uint32_t count = 0;
        for (std::size_t i = 0; i < options.dll_exports.size(); ++i) {
            const DllExportSpec& spec = options.dll_exports[i];
            if (spec.return_kind != DllExportKind::kText &&
                spec.return_kind != DllExportKind::kBinary) {
                continue;
            }
            dll_export_ret_offsets[i] = base + 4u * count;
            ++count;
        }
        dll_var_extra = 4u * count;
    }
    const std::uint32_t subptr_ret_var_extra = static_cast<std::uint32_t>(
        4u * object.subptr_return_slot_symbols.size());
    // LinkImage 的 642 回调 text 为空（错误行由 krnln 直出），无法查表；
    // debug-only 全局指针 `_ecxx_dbg_location` 放在 var 尾部槽。
    const bool debug_location_slot = options.debug_build && !options.module;
    const std::uint32_t debug_location_offset =
        static_cast<std::uint32_t>(object.data_size) +
        subptr_ret_var_extra + dll_var_extra;
    // 批 86（C86-0b）：调试版 642 安装序列里 `push <lo>` 的 imm32 操作数
    // （fixup kind3）。回调 blob 在启动桩之后发射，这里先记位置后回填。
    std::uint32_t debug_callback_operand = kNoOffset;

    std::vector<LinkImageFixup> fixups;
    // 2b-4：const 记录表项（vtable 槽 kind3），排序后写入记录表。
    std::vector<ProgramConstantFixup> const_fixups;
    std::vector<std::uint32_t> reloc1_table1;
    std::vector<std::uint32_t> reloc1_table2;
    std::vector<std::uint32_t> reloc1_table3;
    // 批 82（C82-1）：EPK import。epk_import_keys 的 index 是
    // `mov eax,<index>` 立即数；epk_import_sites 记录这些立即数在 code
    // 数据内的偏移（升序），供 import 记录的 imm_image_offset 使用。
    const std::vector<std::string>& epk_import_keys =
        options.epk_import_keys != nullptr ? *options.epk_import_keys
                                           : object.epk_import_keys;
    std::vector<std::uint32_t> epk_import_sites;

    // W35：方法码 LinkImage ABI 的 help thunk 调用与 @reloc1 表 2 操作数。
    // 方法码由 CallAbi::kLinkImage 生成时，call 目标是
    // `__ecxx_help_0xNN`（REL32），`mov eax,<import index>` 的立即数带
    // `__ecxx_reloc1_index`（DIR32）标记；两者在此统一解析。
    struct HelpCallPatch {
        std::uint32_t operand = 0;
        std::uint32_t help = 0;
    };
    std::vector<HelpCallPatch> method_help_calls;

    enum class CallTarget {
        kFirstStub,
        kMethodZero,
        kInitFragment,
        kMethodOffset,  // C19-3：模块启动方法（target_offset 为 code 内偏移）
        kHelpThunk
    };
    struct CallPatch {
        std::uint32_t operand = 0;
        CallTarget target = CallTarget::kFirstStub;
        std::uint32_t help_offset = 0;
        std::uint32_t target_offset = 0;
    };
    std::vector<CallPatch> patches;
    std::vector<std::uint32_t> thunk_order;

    // 批 81（C81-1b）：窗口合成启动包装里的 `_krnl_MLoadBeginWin` /
    // `_krnl_MMessageLoop` 以 COFF 符号名携带重定位；LinkImage 语义下同样
    // 应走 help 向量（0x2C/0x28），不能静默跳过成 call +0。
    const auto link_help_offset =
        [](std::string_view symbol) -> std::optional<std::uint32_t> {
        if (const auto direct = help_offset_of(symbol); direct.has_value()) {
            return direct;
        }
        return detail::help_offset_for_symbol(symbol);
    };
    for (const ProgramRelocation& relocation : object.relocations) {
        if (relocation.type == kRelRel32) {
            const auto help = link_help_offset(relocation.symbol);
            if (!help.has_value()) continue;
            if (static_cast<std::uint64_t>(relocation.offset) + 4 >
                code.size()) {
                summary.warnings.push_back(
                    "LinkImage help 调用越界: " + relocation.symbol + " @code+" +
                    std::to_string(relocation.offset));
                continue;
            }
            method_help_calls.push_back({relocation.offset, *help});
            if (std::find(thunk_order.begin(), thunk_order.end(), *help) ==
                thunk_order.end()) {
                thunk_order.push_back(*help);
            }
            continue;
        }
        if (relocation.type == kRelDir32 &&
            relocation.symbol == kLinkImageReloc1IndexSymbol) {
            if (static_cast<std::uint64_t>(relocation.offset) + 4 <=
                code.size()) {
                reloc1_table2.push_back(relocation.offset);
            } else {
                summary.warnings.push_back(
                    "@reloc1 表 2 操作数越界 @code+" +
                    std::to_string(relocation.offset));
            }
        }
        // ECL `@reloc1` 表 3：`MCallLibCmd` 的 `mov eax,<库下标>` 立即数。
        // EPK 载入时运行期库下标与编译期不同，loader 按此表改写。
        if (relocation.type == kRelDir32 &&
            relocation.symbol == kLinkImageReloc1LibIndexSymbol) {
            if (static_cast<std::uint64_t>(relocation.offset) + 4 <=
                code.size()) {
                reloc1_table3.push_back(relocation.offset);
            } else {
                summary.warnings.push_back(
                    "@reloc1 表 3 操作数越界 @code+" +
                    std::to_string(relocation.offset));
            }
        }
        // 批 82（C82-1）：EPK import 的 `mov eax,<index>` 操作数。校验
        // index 在键表内，记录 code 内偏移；不进 code fixup / @reloc1。
        if (relocation.type == kRelDir32 &&
            relocation.symbol == kLinkImageEpkImportIndexSymbol) {
            if (static_cast<std::uint64_t>(relocation.offset) + 4 >
                code.size()) {
                return common::Status::failure(
                    "link-image: EPK import index 操作数越界 @code+" +
                    std::to_string(relocation.offset));
            }
            const std::uint32_t index = read_u32(code, relocation.offset);
            if (index >= epk_import_keys.size()) {
                return common::Status::failure(
                    "link-image: EPK import index " +
                    std::to_string(index) + " 超出键表 " +
                    std::to_string(epk_import_keys.size()) + " @code+" +
                    std::to_string(relocation.offset));
            }
            epk_import_sites.push_back(relocation.offset);
        }
    }
    std::sort(epk_import_sites.begin(), epk_import_sites.end());
    // 注：头 +0x34 原样透传 object.head0（R82-1b 实测：同版本消费者可为
    // 0x0/0x4/0x7/0x8，且 EPK 派发不依赖该位；这里不得硬编码 |= 8）。

    const auto emit_call = [&](CallTarget target, std::uint32_t help,
                               std::uint32_t target_offset = 0) {
        code.push_back(0xE8);
        CallPatch patch;
        patch.operand = static_cast<std::uint32_t>(code.size());
        patch.target = target;
        patch.help_offset = help;
        patch.target_offset = target_offset;
        patches.push_back(patch);
        code.insert(code.end(), 4, 0);
        if (target == CallTarget::kHelpThunk &&
            std::find(thunk_order.begin(), thunk_order.end(), help) ==
                thunk_order.end()) {
            thunk_order.push_back(help);
        }
    };

    const bool explicit_startup =
        object.startup_method == "_启动子程序" ||
        object.startup_method == "启动子程序";
    // C96-1：每方法返回槽的释放链。非 DLL（默认/独立/EPK）注册给
    // MOtherHelp(3)；DLL 由启动桩返回值交给 loader 作为 detach cleanup
    // （与 ECL 默认动态 DLL 实测一致：`mov eax,<cleanup>; ret`）。
    // 片段在启动桩后才发射，这里先记下立即数操作数的位置，稍后回填
    // （fixup kind3 已登记在 push/mov 操作数上）。
    const bool subptr_slot_cleanup =
        !object.subptr_return_slot_symbols.empty();
    // B98-3：DLL 导出返回槽同样需要在 detach cleanup 逐槽释放。
    const bool dll_slot_cleanup = dll_var_extra != 0;
    const bool slot_cleanup = subptr_slot_cleanup || dll_slot_cleanup;
    std::uint32_t slot_cleanup_push_operand = kNoOffset;
    std::uint32_t slot_cleanup_mov_operand = kNoOffset;
    code.push_back(0xFC);  // cld
    code.push_back(0xDB);  // fninit
    code.push_back(0xE3);
    emit_call(CallTarget::kFirstStub, 0);
    // ECL 顺序：cld; fninit; call C3; call <init 片段>; push C3; ...
    // 只有存在需要运行期构造的全局容器时才出现片段调用。
    if (init_fragment_offset != kNoOffset) {
        emit_call(CallTarget::kInitFragment, 0);
    }
    if (options.dll) {
        // 批 80：ECL 默认动态 DLL 的 LinkImage 启动桩（dll-modes.md §2.2
        // 与 tmp/rG-dllmodes/default/*.dll 反汇编）：
        //   cld; fninit; call C3; [init 片段]; call _启动子程序;
        //   mov eax,<second_c3>; ret
        // 无 MOtherHelp(3)、无 MMessageLoop、无 MLoadBeginWin；返回值
        // （无槽时为 second C3 空桩，有槽时为槽清理片段）由 krnln 入口
        // 存为 detach 清理回调。
        // 批 98（T18-A）：`--debug-build` 的独立/动态 DLL 与同模式非 DLL
        // 一致，在 `_启动子程序` 之前安装 krnln 642 错误提示管理（非模态）。
        // 加载器在建 DllMain 之前已 LoadLibrary(krnln) 并 GetNewSock(1002/
        // 1003)，因此 help 向量在 entry 执行时可用。发布版不受影响。
        if (options.debug_build) {
            code.push_back(0x68);
            append_u32(code, 0x80000006u);  // dt = 子程序指针
            code.push_back(0x68);
            append_u32(code, 0u);          // hi
            code.push_back(0x68);
            debug_callback_operand = static_cast<std::uint32_t>(code.size());
            fixups.push_back({debug_callback_operand, 3});
            append_u32(code, 0u);          // lo（回调 code 内偏移，稍后回填）
            code.push_back(0x6A);
            code.push_back(0x01);          // argc = 1
            code.push_back(0xBB);
            append_u32(code, 642 * 4);     // mov ebx, 642*4
            emit_call(CallTarget::kHelpThunk, 0x0C);  // MCallKrnlLibCmd
            code.push_back(0x83);
            code.push_back(0xC4);
            code.push_back(0x10);          // add esp, 16
        }
        emit_call(CallTarget::kMethodZero, 0);
        code.push_back(0xB8);  // mov eax, cleanup（kind3 = + code 基址）
        // C96-1：有返回槽时返回槽清理片段（loader 存为 detach 回调并调用；
        // 该片段已先 `call <global cleanup>`）。B104/T5：无返回槽但有全局
        // cleanup 片段时，启动桩返回 cleanup 片段偏移；两者都没有时保持
        // 空 second_c3（既有产物字节不变）。
        if (slot_cleanup) {
            slot_cleanup_mov_operand =
                static_cast<std::uint32_t>(code.size());
        }
        fixups.push_back({static_cast<std::uint32_t>(code.size()), 3});
        append_u32(code, slot_cleanup
                             ? 0u
                             : (cleanup_fragment_offset != kNoOffset
                                    ? cleanup_fragment_offset
                                    : second_c3));
        code.push_back(0xC3);
    } else {
    code.push_back(0x68);
    fixups.push_back({static_cast<std::uint32_t>(code.size()), 3});
    // C90-2：有全局清理片段时 MOtherHelp(3) 注册真实清理体，否则保持
    // 第二个 C3 空桩（无全局容器的模块/既有产物字节不变）。
    // C96-1：有返回槽释放链时先写 0，片段发射后再回填其 code 内偏移。
    if (slot_cleanup) {
        slot_cleanup_push_operand = static_cast<std::uint32_t>(code.size());
    }
    append_u32(code, slot_cleanup
                         ? 0u
                         : (cleanup_fragment_offset != kNoOffset
                                ? cleanup_fragment_offset
                                : second_c3));
    code.push_back(0xB8);
    append_u32(code, 3);
    emit_call(CallTarget::kHelpThunk, 0x30);  // MOtherHelp(3, ...)
    code.push_back(0x83);
    code.push_back(0xC4);
    code.push_back(0x04);
    // 批 86（C86-0b）：调试版在 MOtherHelp(3) 之后、任何模块/用户启动
    // 方法之前安装 krnln 642 `置错误提示管理`（与 ECL 字节同构）：
    //   push dt=0x80000006; push hi=0; push lo=<回调 code 偏移>;
    //   push argc=1; mov ebx,642*4; call help+0x0C; add esp,0x10
    // lo 登记 kind3 fixup，装载时由 krnln 加 code 数据基址；真实值在
    // 回调 blob 发射后回填（前向引用）。
    if (options.debug_build && !options.dll && !options.module) {
        code.push_back(0x68);
        append_u32(code, 0x80000006u);  // dt = 子程序指针
        code.push_back(0x68);
        append_u32(code, 0u);          // hi
        code.push_back(0x68);
        debug_callback_operand = static_cast<std::uint32_t>(code.size());
        fixups.push_back({debug_callback_operand, 3});
        append_u32(code, 0u);          // lo（回调 code 内偏移，稍后回填）
        code.push_back(0x6A);
        code.push_back(0x01);          // argc = 1
        code.push_back(0xBB);
        append_u32(code, 642 * 4);     // mov ebx, 642*4
        emit_call(CallTarget::kHelpThunk, 0x0C);  // MCallKrnlLibCmd
        code.push_back(0x83);
        code.push_back(0xC4);
        code.push_back(0x10);          // add esp, 16
    }
    // C19-3：直接引入模块的启动方法（ECL 顺序：MOtherHelp(3) 之后、消费者
    // 启动方法/自动桩/MLoadBeginWin 之前）。C90-2：EPK/易模块实测 ECL 按
    // 0x0C 表**逆序**调用（b90-module-init.md §2.1：A,B → B,A），普通 exe
    // 路径保持传入顺序不变。不递归模块依赖；偏移相对 code 数据
    // （= ecode 用户方法区），与 COFF `_EStartup` 的 module_startup_offsets
    // 同源，直接作为 E8 rel32 目标。
    const std::size_t module_startup_count =
        object.module_startup_offsets.size();
    for (std::size_t index = 0; index < module_startup_count; ++index) {
        const std::size_t at = options.module
                                   ? module_startup_count - 1 - index
                                   : index;
        const std::uint32_t offset = object.module_startup_offsets[at];
        if (offset >= object.code.size()) {
            summary.warnings.push_back(
                "模块启动方法偏移越界: code+" + std::to_string(offset));
            continue;
        }
        emit_call(CallTarget::kMethodOffset, 0, offset);
    }
    if (explicit_startup) {
        // ECL 实测：有用户 `_启动子程序` 时启动桩为
        //   call 方法0; call help+0x28; ret
        // 没有 `push 0; call help+0x24; add esp,4`（epk-dispatch-plan §3.1
        // G1.5；fixup 由 4 降为 3）。
        emit_call(CallTarget::kMethodZero, 0);
        // 批 81（C81-1b）：无显式启动方法的窗口工程，方法 0 是合成包装
        // （内含 MLoadBeginWin + MMessageLoop，窗口关闭后才返回）；再调用
        // MMessageLoop 会重复进入消息循环。与 COFF 模板 skip_message_loop
        // 同口径。
        if (!object.synthetic_startup) {
            emit_call(CallTarget::kHelpThunk, 0x28);
        }
    } else if (options.module && !object.window_project) {
        // 无 `_启动子程序` 且无窗口的 EPK/易模块：自动桩只做
        //   cld; fninit; call C3; call <init>; push C3; MOtherHelp(3);
        //   MMessageLoop; ret
        // 不得调用 MLoadBeginWin(NULL)：模块没有注册窗口时 krnln 会弹
        // “运行时出错”模态框（ecxx 派发消费者/el.exe 实测均挂起）。
        emit_call(CallTarget::kHelpThunk, 0x28);
    } else {
        code.push_back(0x68);
        reloc1_table1.push_back(static_cast<std::uint32_t>(code.size()));
        append_u32(code, 0);  // MLoadBeginWin(NULL)
        emit_call(CallTarget::kHelpThunk, 0x2C);
        code.push_back(0x83);
        code.push_back(0xC4);
        code.push_back(0x04);
        emit_call(CallTarget::kHelpThunk, 0x28);
    }
    // 批 81（C81-1b）：ECL 普通/独立 exe 的启动桩以
    // `push 0; call help+0x24 (MExitProcess); add esp,4; ret` 结束——
    // 走 krnln 的有序退出（库 cleanup/notify）。直接 kernel32
    // ExitProcess 会让动态库 detach 阶段访问未清理状态（rocket_support
    // 实测 SIGSEGV）。模块（EPK/易模块）由宿主管理生命周期，保持 ret。
    if (options.exit_process && !options.dll && !options.module) {
        code.push_back(0x6A);  // push 0
        code.push_back(0x00);
        emit_call(CallTarget::kHelpThunk, 0x24);
        code.push_back(0x83);  // add esp,4（cdecl）
        code.push_back(0xC4);
        code.push_back(0x04);
    }
    code.push_back(0xC3);
    }

    // 批 86（C86-0b）：错误提示管理回调 blob（约 55B，位于启动桩之后、
    // help thunk 之前）。外部 ABI 由 krnln ReportError 决定：
    //   [ebp+8]=错误码, [ebp+0xC]=文本 char*, 被调方 `ret 8`。
    // 保存 callee-saved → 197 `输出调试文本`（12B MDATA Text）→ 返回 1
    // （抑制消息框，由 krnln 走 MExitProcess(-1)）。不在管理器内调用
    // MExitProcess（R86-2 实测 AV）。
    // 批 98（T18-A）：DLL 调试版同样需要回调 blob（642 的 lo 指向它）。
    if (options.debug_build && !options.module) {
        const std::uint32_t callback_offset =
            static_cast<std::uint32_t>(code.size());
        if (debug_callback_operand != kNoOffset) {
            put_u32(code, debug_callback_operand, callback_offset);
        }
        code.push_back(0x55);              // push ebp
        code.push_back(0x8B);
        code.push_back(0xEC);              // mov ebp,esp
        code.push_back(0x53);              // push ebx
        code.push_back(0x56);              // push esi
        code.push_back(0x57);              // push edi
        code.push_back(0x83);
        code.push_back(0xEC);
        code.push_back(0x10);              // sub esp,16（MDATA + 查表 best）
        code.push_back(0x8B);
        code.push_back(0x45);
        code.push_back(0x0C);              // mov eax,[ebp+0xC]（文本 char*）
        code.push_back(0x89);
        code.push_back(0x04);
        code.push_back(0x24);              // mov [esp],eax（lo）
        code.push_back(0xC7);
        code.push_back(0x44);
        code.push_back(0x24);
        code.push_back(0x04);
        append_u32(code, 0u);              // mov dword [esp+4],0（hi）
        code.push_back(0xC7);
        code.push_back(0x44);
        code.push_back(0x24);
        code.push_back(0x08);
        append_u32(code, 0x80000004u);     // mov dword [esp+8],Text（dt）
        code.push_back(0x6A);
        code.push_back(0x01);              // push 1（argc）
        code.push_back(0xBB);
        append_u32(code, 197 * 4);         // mov ebx,197*4
        emit_call(CallTarget::kHelpThunk, 0x0C);  // MCallKrnlLibCmd
        code.push_back(0x83);
        code.push_back(0xC4);
        code.push_back(0x14);              // add esp,20（16 局部 + argc）
        // LinkImage 的 642 回调 text 为空（错误行由 krnln 直出），不能像
        // COFF 那样解析 tag/offset。LinkImage 使用 debug-only 全局指针
        // `_ecxx_dbg_location`（语句入口写入）；随后直接跳到统一的
        // skip_location，下面的查表解析代码在该模式下不再执行。
        std::vector<std::uint32_t> skip_location_patches;
        const auto emit_jcc_skip = [&](std::uint8_t cc) {
            code.push_back(0x0F);
            code.push_back(static_cast<std::uint8_t>(0x80 | cc));
            const std::uint32_t operand =
                static_cast<std::uint32_t>(code.size());
            append_u32(code, 0);
            skip_location_patches.push_back(operand);
        };
        code.push_back(0xA1);              // mov eax,[_ecxx_dbg_location]
        const std::uint32_t link_loc_operand =
            static_cast<std::uint32_t>(code.size());
        append_u32(code, debug_location_offset);  // kind2 addend = var 偏移
        fixups.push_back({link_loc_operand, 2});  // kind2: + var 基址
        code.push_back(0x85);              // test eax,eax
        code.push_back(0xC0);
        emit_jcc_skip(0x84);               // 占位；emit_jcc_skip 稍后定义
        code.push_back(0x89);              // mov edi,eax
        code.push_back(0xC7);
        code.push_back(0x83);              // sub esp,12
        code.push_back(0xEC);
        code.push_back(0x0C);
        code.push_back(0x89);              // mov [esp],edi
        code.push_back(0x3C);
        code.push_back(0x24);
        code.push_back(0xC7);              // mov dword [esp+4],0
        code.push_back(0x44);
        code.push_back(0x24);
        code.push_back(0x04);
        append_u32(code, 0u);
        code.push_back(0xC7);              // mov dword [esp+8],Text
        code.push_back(0x44);
        code.push_back(0x24);
        code.push_back(0x08);
        append_u32(code, 0x80000004u);
        code.push_back(0x6A);              // push 1
        code.push_back(0x01);
        code.push_back(0xBB);              // mov ebx,197*4
        append_u32(code, 197 * 4);
        emit_call(CallTarget::kHelpThunk, 0x0C);
        code.push_back(0x83);              // add esp,16
        code.push_back(0xC4);
        code.push_back(0x10);
        code.push_back(0xE9);              // jmp skip_location（前向）
        const std::uint32_t leave_location_operand =
            static_cast<std::uint32_t>(code.size());
        append_u32(code, 0);
        // 以下为 COFF 式查表实现；LinkImage 当前不可达（text 为空）。
        // 调试源码位置查表：错误 text 的最后一行是 `tag, offset`；解析后
        // 扫描内嵌只读表（最后匹配 = 最内层语句）。
        std::uint32_t table_base_operand = 0;
        std::uint32_t table_count_operand = 0;
        const auto patch_to = [&](std::uint32_t operand, std::size_t target) {
            put_u32(code, operand,
                    static_cast<std::uint32_t>(
                        static_cast<std::int64_t>(target) -
                        static_cast<std::int64_t>(operand + 4)));
        };
        const auto emit_jmp32 = [&](std::size_t target) {
            code.push_back(0xE9);
            const std::size_t operand = code.size();
            append_u32(code, static_cast<std::uint32_t>(
                                 static_cast<std::int64_t>(target) -
                                 static_cast<std::int64_t>(operand + 4)));
        };
        // best = 0
        code.push_back(0xC7);
        code.push_back(0x45);
        code.push_back(0xF0);
        append_u32(code, 0);
        code.push_back(0x8B);              // mov ebx,[ebp+0xC]（text）
        code.push_back(0x5D);
        code.push_back(0x0C);
        code.push_back(0x85);              // test ebx,ebx
        code.push_back(0xDB);
        emit_jcc_skip(0x84);               // jz skip
        const auto emit_jcc_fwd = [&](std::uint8_t cc) {
            code.push_back(0x0F);
            code.push_back(static_cast<std::uint8_t>(0x80 | cc));
            const std::uint32_t operand =
                static_cast<std::uint32_t>(code.size());
            append_u32(code, 0);
            return operand;
        };
        // edx = NUL；跳过末尾 CR/LF/空白，再取该行起点（文本通常以
        // `\r\n` 结尾，不能取最后一个 `\n` 后的空行）。
        code.push_back(0x89);              // mov edx,ebx
        code.push_back(0xDA);
        const std::size_t find_end_loop = code.size();
        code.push_back(0x8A);              // mov al,[edx]
        code.push_back(0x02);
        code.push_back(0x84);              // test al,al
        code.push_back(0xC0);
        const std::uint32_t find_end_done_operand = emit_jcc_fwd(0x84);
        code.push_back(0x83);              // add edx,1
        code.push_back(0xC2);
        code.push_back(0x01);
        emit_jmp32(find_end_loop);
        const std::size_t trim_start = code.size();
        patch_to(find_end_done_operand, trim_start);
        code.push_back(0x39);              // cmp edx,ebx
        code.push_back(0xDA);
        const std::uint32_t trim_empty_operand = emit_jcc_fwd(0x86);
        skip_location_patches.push_back(trim_empty_operand);
        const std::size_t trim_loop = code.size();
        code.push_back(0x8A);              // mov al,[edx-1]
        code.push_back(0x42);
        code.push_back(0xFF);
        code.push_back(0x3C);              // cmp al,10
        code.push_back(0x0A);
        const std::uint32_t trim_lf_operand = emit_jcc_fwd(0x84);
        code.push_back(0x3C);              // cmp al,13
        code.push_back(0x0D);
        const std::uint32_t trim_cr_operand = emit_jcc_fwd(0x84);
        code.push_back(0x3C);              // cmp al,0x20
        code.push_back(0x20);
        const std::uint32_t trim_space_operand = emit_jcc_fwd(0x84);
        code.push_back(0x3C);              // cmp al,9
        code.push_back(0x09);
        const std::uint32_t trim_tab_operand = emit_jcc_fwd(0x84);
        const std::size_t trim_done = code.size();
        (void)trim_done;
        code.push_back(0xE9);              // jmp line_start（前向）
        const std::uint32_t trim_to_line_operand =
            static_cast<std::uint32_t>(code.size());
        append_u32(code, 0);
        const std::size_t trim_dec = code.size();
        code.push_back(0x83);              // sub edx,1
        code.push_back(0xEA);
        code.push_back(0x01);
        emit_jmp32(trim_loop);
        const std::size_t line_start = code.size();
        patch_to(trim_to_line_operand, line_start);
        patch_to(trim_lf_operand, trim_dec);
        patch_to(trim_cr_operand, trim_dec);
        patch_to(trim_space_operand, trim_dec);
        patch_to(trim_tab_operand, trim_dec);
        // 从 edx 向左找行首
        code.push_back(0x89);              // mov esi,edx
        code.push_back(0xD6);
        const std::size_t line_scan_loop = code.size();
        code.push_back(0x39);              // cmp esi,ebx
        code.push_back(0xDE);
        const std::uint32_t line_scan_empty_operand = emit_jcc_fwd(0x86);
        code.push_back(0x8A);              // mov al,[esi-1]
        code.push_back(0x46);
        code.push_back(0xFF);
        code.push_back(0x3C);              // cmp al,10
        code.push_back(0x0A);
        const std::uint32_t line_scan_found_operand = emit_jcc_fwd(0x84);
        code.push_back(0x83);              // sub esi,1
        code.push_back(0xEE);
        code.push_back(0x01);
        emit_jmp32(line_scan_loop);
        const std::size_t line_found = code.size();
        patch_to(line_scan_empty_operand, line_found);
        patch_to(line_scan_found_operand, line_found);
        code.push_back(0x89);              // mov edx,esi（行首）
        code.push_back(0xF2);
        // 跳过空白后解析 tag
        const std::size_t skip_tag_space = code.size();
        code.push_back(0x8A);              // mov al,[edx]
        code.push_back(0x02);
        code.push_back(0x3C);              // cmp al,0x20
        code.push_back(0x20);
        const std::size_t tag_space_retry_cc = code.size();
        code.push_back(0x0F);
        code.push_back(0x84);
        const std::size_t tag_space_retry_operand = code.size();
        append_u32(code, 0);
        code.push_back(0x3C);              // cmp al,9
        code.push_back(0x09);
        const std::size_t tag_tab_retry_cc = code.size();
        code.push_back(0x0F);
        code.push_back(0x84);
        const std::size_t tag_tab_retry_operand = code.size();
        append_u32(code, 0);
        code.push_back(0x3C);              // cmp al,13
        code.push_back(0x0D);
        const std::size_t tag_cr_retry_cc = code.size();
        code.push_back(0x0F);
        code.push_back(0x84);
        const std::size_t tag_cr_retry_operand = code.size();
        append_u32(code, 0);
        code.push_back(0xE9);              // jmp parse_tag（前向）
        const std::uint32_t parse_tag_jump_operand =
            static_cast<std::uint32_t>(code.size());
        append_u32(code, 0);
        const std::size_t tag_advance = code.size();
        code.push_back(0x83);              // add edx,1
        code.push_back(0xC2);
        code.push_back(0x01);
        emit_jmp32(skip_tag_space);
        patch_to(static_cast<std::uint32_t>(tag_space_retry_operand),
                 tag_advance);
        patch_to(static_cast<std::uint32_t>(tag_tab_retry_operand),
                 tag_advance);
        patch_to(static_cast<std::uint32_t>(tag_cr_retry_operand),
                 tag_advance);
        (void)tag_space_retry_cc;
        (void)tag_tab_retry_cc;
        (void)tag_cr_retry_cc;
        const std::size_t parse_tag_start = code.size();
        patch_to(parse_tag_jump_operand, parse_tag_start);
        // edi=tag, ecx=digit count
        code.push_back(0x31);              // xor edi,edi
        code.push_back(0xFF);
        code.push_back(0x31);              // xor ecx,ecx
        code.push_back(0xC9);
        const std::size_t tag_loop = code.size();
        code.push_back(0x8A);              // mov al,[edx]
        code.push_back(0x02);
        code.push_back(0x3C);              // cmp al,'0'
        code.push_back(0x30);
        const std::size_t tag_done_lo_cc = code.size();
        code.push_back(0x0F);
        code.push_back(0x82);
        const std::size_t tag_done_lo_operand = code.size();
        append_u32(code, 0);
        code.push_back(0x3C);              // cmp al,'9'
        code.push_back(0x39);
        const std::size_t tag_done_hi_cc = code.size();
        code.push_back(0x0F);
        code.push_back(0x87);
        const std::size_t tag_done_hi_operand = code.size();
        append_u32(code, 0);
        code.push_back(0x6B);              // imul edi,edi,10
        code.push_back(0xFF);
        code.push_back(0x0A);
        code.push_back(0x0F);              // movzx eax,al
        code.push_back(0xB6);
        code.push_back(0xC0);
        code.push_back(0x83);              // sub eax,'0'
        code.push_back(0xE8);
        code.push_back(0x30);
        code.push_back(0x01);              // add edi,eax
        code.push_back(0xC7);
        code.push_back(0x83);              // add edx,1
        code.push_back(0xC2);
        code.push_back(0x01);
        code.push_back(0x83);              // add ecx,1
        code.push_back(0xC1);
        code.push_back(0x01);
        emit_jmp32(tag_loop);
        const std::size_t tag_done = code.size();
        patch_to(static_cast<std::uint32_t>(tag_done_lo_operand), tag_done);
        patch_to(static_cast<std::uint32_t>(tag_done_hi_operand), tag_done);
        (void)tag_done_lo_cc;
        (void)tag_done_hi_cc;
        code.push_back(0x85);              // test ecx,ecx
        code.push_back(0xC9);
        emit_jcc_skip(0x84);               // jz skip
        code.push_back(0x3C);              // cmp al,','
        code.push_back(0x2C);
        emit_jcc_skip(0x85);               // jne skip
        code.push_back(0x83);              // add edx,1
        code.push_back(0xC2);
        code.push_back(0x01);
        const std::size_t skip_offset_space = code.size();
        code.push_back(0x8A);              // mov al,[edx]
        code.push_back(0x02);
        code.push_back(0x3C);              // cmp al,0x20
        code.push_back(0x20);
        const std::size_t off_space_cc = code.size();
        code.push_back(0x0F);
        code.push_back(0x84);
        const std::size_t off_space_operand = code.size();
        append_u32(code, 0);
        code.push_back(0x3C);              // cmp al,9
        code.push_back(0x09);
        const std::size_t off_tab_cc = code.size();
        code.push_back(0x0F);
        code.push_back(0x84);
        const std::size_t off_tab_operand = code.size();
        append_u32(code, 0);
        code.push_back(0xE9);              // jmp parse_offset（前向）
        const std::uint32_t parse_offset_jump_operand =
            static_cast<std::uint32_t>(code.size());
        append_u32(code, 0);
        const std::size_t offset_advance = code.size();
        code.push_back(0x83);
        code.push_back(0xC2);
        code.push_back(0x01);
        emit_jmp32(skip_offset_space);
        patch_to(static_cast<std::uint32_t>(off_space_operand),
                 offset_advance);
        patch_to(static_cast<std::uint32_t>(off_tab_operand), offset_advance);
        (void)off_space_cc;
        (void)off_tab_cc;
        const std::size_t parse_offset_start = code.size();
        patch_to(parse_offset_jump_operand, parse_offset_start);
        // ebx=offset, ecx=digit count
        code.push_back(0x31);              // xor ebx,ebx
        code.push_back(0xDB);
        code.push_back(0x31);              // xor ecx,ecx
        code.push_back(0xC9);
        const std::size_t offset_loop = code.size();
        code.push_back(0x8A);              // mov al,[edx]
        code.push_back(0x02);
        code.push_back(0x3C);              // cmp al,'0'
        code.push_back(0x30);
        const std::size_t off_done_lo_cc = code.size();
        code.push_back(0x0F);
        code.push_back(0x82);
        const std::size_t off_done_lo_operand = code.size();
        append_u32(code, 0);
        code.push_back(0x3C);              // cmp al,'9'
        code.push_back(0x39);
        const std::size_t off_done_hi_cc = code.size();
        code.push_back(0x0F);
        code.push_back(0x87);
        const std::size_t off_done_hi_operand = code.size();
        append_u32(code, 0);
        code.push_back(0x6B);              // imul ebx,ebx,10
        code.push_back(0xDB);
        code.push_back(0x0A);
        code.push_back(0x0F);              // movzx eax,al
        code.push_back(0xB6);
        code.push_back(0xC0);
        code.push_back(0x83);              // sub eax,'0'
        code.push_back(0xE8);
        code.push_back(0x30);
        code.push_back(0x01);              // add ebx,eax
        code.push_back(0xC3);
        code.push_back(0x83);              // add edx,1
        code.push_back(0xC2);
        code.push_back(0x01);
        code.push_back(0x83);              // add ecx,1
        code.push_back(0xC1);
        code.push_back(0x01);
        emit_jmp32(offset_loop);
        const std::size_t off_done = code.size();
        patch_to(static_cast<std::uint32_t>(off_done_lo_operand), off_done);
        patch_to(static_cast<std::uint32_t>(off_done_hi_operand), off_done);
        (void)off_done_lo_cc;
        (void)off_done_hi_cc;
        code.push_back(0x85);              // test ecx,ecx
        code.push_back(0xC9);
        emit_jcc_skip(0x84);
        // 表扫描：esi=table, ecx=count, [ebp-16]=best
        code.push_back(0xBE);              // mov esi,<table>（kind3 回填）
        table_base_operand = static_cast<std::uint32_t>(code.size());
        append_u32(code, 0);
        code.push_back(0xB9);              // mov ecx,<count>
        table_count_operand = static_cast<std::uint32_t>(code.size());
        append_u32(code, 0);
        const std::size_t scan_loop = code.size();
        code.push_back(0x85);              // test ecx,ecx
        code.push_back(0xC9);
        const std::size_t scan_done_cc = code.size();
        code.push_back(0x0F);
        code.push_back(0x84);
        const std::size_t scan_done_operand = code.size();
        append_u32(code, 0);
        code.push_back(0x39);              // cmp [esi],edi
        code.push_back(0x3E);
        const std::size_t next_rec_tag_cc = code.size();
        code.push_back(0x0F);
        code.push_back(0x85);
        const std::size_t next_rec_tag_operand = code.size();
        append_u32(code, 0);
        code.push_back(0x3B);              // cmp ebx,[esi+4]
        code.push_back(0x5E);
        code.push_back(0x04);
        const std::size_t next_rec_lo_cc = code.size();
        code.push_back(0x0F);
        code.push_back(0x82);
        const std::size_t next_rec_lo_operand = code.size();
        append_u32(code, 0);
        code.push_back(0x3B);              // cmp ebx,[esi+8]
        code.push_back(0x5E);
        code.push_back(0x08);
        const std::size_t next_rec_hi_cc = code.size();
        code.push_back(0x0F);
        code.push_back(0x83);
        const std::size_t next_rec_hi_operand = code.size();
        append_u32(code, 0);
        code.push_back(0x8B);              // mov edx,[esi+12]
        code.push_back(0x56);
        code.push_back(0x0C);
        code.push_back(0x8D);              // lea eax,[esi+edx]
        code.push_back(0x04);
        code.push_back(0x16);
        code.push_back(0x89);              // mov [ebp-16],eax
        code.push_back(0x45);
        code.push_back(0xF0);
        const std::size_t next_rec = code.size();
        patch_to(static_cast<std::uint32_t>(next_rec_tag_operand), next_rec);
        patch_to(static_cast<std::uint32_t>(next_rec_lo_operand), next_rec);
        patch_to(static_cast<std::uint32_t>(next_rec_hi_operand), next_rec);
        (void)next_rec_tag_cc;
        (void)next_rec_lo_cc;
        (void)next_rec_hi_cc;
        code.push_back(0x83);              // add esi,16
        code.push_back(0xC6);
        code.push_back(0x10);
        code.push_back(0x49);              // dec ecx
        emit_jmp32(scan_loop);
        const std::size_t scan_done = code.size();
        patch_to(static_cast<std::uint32_t>(scan_done_operand), scan_done);
        (void)scan_done_cc;
        code.push_back(0x8B);              // mov eax,[ebp-16]
        code.push_back(0x45);
        code.push_back(0xF0);
        code.push_back(0x85);              // test eax,eax
        code.push_back(0xC0);
        emit_jcc_skip(0x84);
        code.push_back(0x89);              // mov edi,eax
        code.push_back(0xC7);
        code.push_back(0x83);              // sub esp,12（MDATA）
        code.push_back(0xEC);
        code.push_back(0x0C);
        code.push_back(0x89);              // mov [esp],edi（lo）
        code.push_back(0x3C);
        code.push_back(0x24);
        code.push_back(0xC7);              // mov dword [esp+4],0
        code.push_back(0x44);
        code.push_back(0x24);
        code.push_back(0x04);
        append_u32(code, 0u);
        code.push_back(0xC7);              // mov dword [esp+8],Text
        code.push_back(0x44);
        code.push_back(0x24);
        code.push_back(0x08);
        append_u32(code, 0x80000004u);
        code.push_back(0x6A);              // push 1
        code.push_back(0x01);
        code.push_back(0xBB);              // mov ebx,197*4
        append_u32(code, 197 * 4);
        emit_call(CallTarget::kHelpThunk, 0x0C);
        code.push_back(0x83);              // add esp,16
        code.push_back(0xC4);
        code.push_back(0x10);
        const std::size_t skip_location = code.size();
        for (const std::uint32_t operand : skip_location_patches) {
            patch_to(operand, skip_location);
        }
        patch_to(leave_location_operand, skip_location);
        code.push_back(0x5F);              // pop edi
        code.push_back(0x5E);              // pop esi
        code.push_back(0x5B);              // pop ebx
        code.push_back(0x5D);              // pop ebp
        code.push_back(0xB8);
        append_u32(code, 1u);              // mov eax,1（已处理）
        code.push_back(0xC2);
        code.push_back(0x08);
        code.push_back(0x00);              // ret 8
        // 内嵌只读表（callback 以 ret 结束，不会顺序执行到这里）：
        //   u32 count; record* {tag,start,end,loc_offset}; GBK 串。
        std::vector<const DebugStatementInfo*> located;
        for (const DebugStatementInfo& info : object.debug_statements) {
            if (!info.location_text.empty()) located.push_back(&info);
        }
        std::stable_sort(located.begin(), located.end(),
                         [](const DebugStatementInfo* left,
                            const DebugStatementInfo* right) {
                             if (left->method_tag != right->method_tag) {
                                 return left->method_tag < right->method_tag;
                             }
                             if (left->start != right->start) {
                                 return left->start < right->start;
                             }
                             return left->end > right->end;
                         });
        const std::uint32_t table_offset =
            static_cast<std::uint32_t>(code.size());
        put_u32(code, table_base_operand, table_offset);
        fixups.push_back({table_base_operand, 3});  // + code 基址
        put_u32(code, table_count_operand,
                static_cast<std::uint32_t>(located.size()));
        append_u32(code, static_cast<std::uint32_t>(located.size()));
        const std::size_t record_start = code.size();
        for (std::size_t i = 0; i < located.size(); ++i) {
            append_u32(code, located[i]->method_tag);
            append_u32(code, located[i]->start);
            append_u32(code, located[i]->end);
            append_u32(code, 0);  // loc_offset 回填
        }
        for (std::size_t i = 0; i < located.size(); ++i) {
            const std::size_t record_offset = record_start + 16 * i;
            const std::uint32_t loc_offset = static_cast<std::uint32_t>(
                code.size() - record_offset);
            put_u32(code, static_cast<std::uint32_t>(record_offset + 12),
                    loc_offset);
            const std::string& text = located[i]->location_text;
            code.insert(code.end(), text.begin(), text.end());
            code.push_back(0);
        }
        if (std::getenv("ECXX_DEBUG_MAP_TRACE") != nullptr) {
            std::fprintf(stderr,
                         "link-image-debug-table: table=0x%X count=%zu "
                         "base_operand=0x%X\n",
                         table_offset, located.size(), table_base_operand);
        }
    }

    // ---- 批 80：动态 DLL 导出 stdcall 适配 thunk ----
    // 语义与批 79 COFF thunk 一致（文本形参复制/调用后释放槽/上次文本
    // 返回全局/raw-ret 扣减/float ST0/date EDX:EAX/binary block+8），但：
    //   * 目标方法是 CallAbi::kLinkImage 的 callee-clean `ret N`，调用后
    //     实参已被被调方弹出，thunk 只清槽区（raw-ret 时补未弹部分）；
    //   * `_krnl_MMalloc/_krnl_MFree` 走 help 向量（help+0x18/0x20）；
    //   * 文本形参副本的 NULL 分支指向 const 池 1B 空串（kind1）；
    //   * 文本/字节集返回槽每导出独立，追加在 var 区尾部（kind2）。
    if (options.dll && !options.dll_exports.empty()) {
        std::unordered_map<std::uint32_t, const ProgramMethodInfo*>
            method_by_tag;
        method_by_tag.reserve(object.methods.size() * 2 + 1);
        for (const ProgramMethodInfo& info : object.methods) {
            method_by_tag.emplace(info.tag, &info);
        }
        bool dll_text_param_used = false;
        for (const DllExportSpec& spec : options.dll_exports) {
            for (const DllExportKind kind : spec.arg_kinds) {
                if (kind == DllExportKind::kText) {
                    dll_text_param_used = true;
                    break;
                }
            }
            if (dll_text_param_used) break;
        }
        std::uint32_t dll_empty_text_offset = kNoOffset;
        if (dll_text_param_used) {
            dll_empty_text_offset =
                static_cast<std::uint32_t>(const_data.size());
            const_data.push_back(0);
        }
        const auto emit_rel8 = [&](std::uint8_t opcode) {
            const std::size_t pos = code.size();
            code.push_back(opcode);
            code.push_back(0x00);
            return pos;
        };
        const auto patch_rel8_local = [&](std::size_t pos,
                                          std::size_t target) {
            const std::int64_t delta =
                static_cast<std::int64_t>(target) -
                static_cast<std::int64_t>(pos + 2);
            code[pos + 1] = static_cast<std::uint8_t>(
                static_cast<std::int8_t>(delta));
        };
        const auto emit_call_code = [&](std::uint32_t target) {
            const std::size_t opcode = code.size();
            const std::int64_t delta =
                static_cast<std::int64_t>(target) -
                static_cast<std::int64_t>(opcode + 5);
            code.push_back(0xE8);
            append_u32(code, static_cast<std::uint32_t>(
                                 static_cast<std::int32_t>(delta)));
        };
        // B8 imm32，操作数带 kind 修复（1=const 基址，2=var 基址）。
        const auto emit_eax_imm_fixup = [&](std::uint32_t value,
                                            std::uint8_t kind) {
            code.push_back(0xB8);
            fixups.push_back(
                {static_cast<std::uint32_t>(code.size()), kind});
            append_u32(code, value);
        };
        // A1/A3：mov eax,[abs] / mov [abs],eax（kind2 = var 基址）。
        const auto emit_store_eax_abs = [&](std::uint32_t offset) {
            code.push_back(0xA3);
            fixups.push_back(
                {static_cast<std::uint32_t>(code.size()), 2});
            append_u32(code, offset);
        };
        const auto add_esp_imm = [&](std::uint32_t bytes) {
            if (bytes == 0) return;
            if (bytes <= 0x7Fu) {
                code.push_back(0x83);
                code.push_back(0xC4);
                code.push_back(static_cast<std::uint8_t>(bytes));
            } else {
                code.push_back(0x81);
                code.push_back(0xC4);
                append_u32(code, bytes);
            }
        };
        const auto add_esi_imm = [&](std::uint32_t bytes) {
            if (bytes == 0) return;
            if (bytes <= 0x7Fu) {
                code.push_back(0x83);
                code.push_back(0xC6);
                code.push_back(static_cast<std::uint8_t>(bytes));
            } else {
                code.push_back(0x81);
                code.push_back(0xC6);
                append_u32(code, bytes);
            }
        };

        // 文本形参复制 helper（ECL dll_default.dll 0x10001216 形态）：
        // 入参 EAX = src，返回 EAX = 自有副本；NULL → econst 静态空串。
        //   test eax,eax; je null
        //   push esi/edi/ebx; push eax(src); ebx=src; 内联 strlen;
        //   lea eax,[len+1]; push eax; call MMalloc; pop ecx(len+1);
        //   pop esi(src); mov edi,eax; cld; rep movsb（含 NUL）
        std::uint32_t dll_text_copy_offset = 0;
        if (dll_text_param_used) {
            dll_text_copy_offset =
                static_cast<std::uint32_t>(code.size());
            code.push_back(0x85);  // test eax,eax
            code.push_back(0xC0);
            const std::size_t null_jump = emit_rel8(0x74);
            code.push_back(0x56);  // push esi
            code.push_back(0x57);  // push edi
            code.push_back(0x53);  // push ebx
            code.push_back(0x50);  // push eax（src）
            code.push_back(0x8B);  // mov ebx,eax
            code.push_back(0xD8);
            code.push_back(0x31);  // xor ecx,ecx
            code.push_back(0xC9);
            const std::size_t len_start = code.size();
            code.push_back(0x80);  // cmp byte [ebx+ecx],0
            code.push_back(0x3C);
            code.push_back(0x0B);
            code.push_back(0x00);
            const std::size_t len_done_jump = emit_rel8(0x74);
            code.push_back(0x41);  // inc ecx
            const std::size_t len_jump = emit_rel8(0xEB);
            patch_rel8_local(len_done_jump, code.size());
            code.push_back(0x8D);  // lea eax,[ecx+1]
            code.push_back(0x41);
            code.push_back(0x01);
            code.push_back(0x50);  // push eax（len+1）
            emit_call(CallTarget::kHelpThunk, 0x18);  // _krnl_MMalloc
            code.push_back(0x59);  // pop ecx（= len+1）
            code.push_back(0x5E);  // pop esi（= src）
            code.push_back(0x8B);  // mov edi,eax
            code.push_back(0xF8);
            code.push_back(0xFC);  // cld
            code.push_back(0xF3);  // rep movsb（连 NUL）
            code.push_back(0xA4);
            code.push_back(0x5B);  // pop ebx
            code.push_back(0x5F);  // pop edi
            code.push_back(0x5E);  // pop esi
            code.push_back(0xC3);  // ret
            patch_rel8_local(null_jump, code.size());
            emit_eax_imm_fixup(dll_empty_text_offset, 1);
            code.push_back(0xC3);  // ret
            patch_rel8_local(len_jump, len_start);
        }

        // B98-3：释放本导出自己的“上次文本/字节集返回”槽（kind2）。
        // ECL 形态为无条件 `push eax; push [var+off]; call MFree;
        // add esp,4; pop eax`（NULL/econst 由 krnln MFree 内部跳过），不再
        // 使用跨导出共享槽/共享子程序。
        const auto emit_push_abs_fixup = [&](std::uint32_t offset) {
            code.push_back(0xFF);  // push dword [abs]
            code.push_back(0x35);
            fixups.push_back(
                {static_cast<std::uint32_t>(code.size()), 2});
            append_u32(code, offset);
        };
        const auto emit_release_export_slot = [&](std::uint32_t slot_offset) {
            code.push_back(0x50);  // push eax（保护返回值）
            emit_push_abs_fixup(slot_offset);
            emit_call(CallTarget::kHelpThunk, 0x20);  // _krnl_MFree
            add_esp_imm(4);
            code.push_back(0x58);  // pop eax
        };

        for (std::size_t export_index = 0;
             export_index < options.dll_exports.size(); ++export_index) {
            const DllExportSpec& spec = options.dll_exports[export_index];
            const std::uint32_t ret_slot_offset =
                dll_export_ret_offsets[export_index];
            const auto found = method_by_tag.find(spec.tag);
            if (found == method_by_tag.end()) {
                return common::Status::failure(
                    "link-image: DLL 导出方法未发射: " + spec.name);
            }
            std::uint32_t raw_ret = 0;
            if (found->second->raw_ret_cleanup != 0xFFFFFFFFu) {
                raw_ret = found->second->raw_ret_cleanup;
            }
            std::vector<std::uint8_t> dword_is_text(spec.arg_dwords, 0);
            std::uint32_t text_slots = 0;
            std::uint32_t dword_total = 0;
            for (const DllExportKind kind : spec.arg_kinds) {
                const std::uint32_t width =
                    (kind == DllExportKind::kInt64 ||
                     kind == DllExportKind::kDouble ||
                     kind == DllExportKind::kDate ||
                     kind == DllExportKind::kStatement)
                        ? 2u
                        : 1u;
                if (kind == DllExportKind::kText) {
                    if (dword_total < dword_is_text.size()) {
                        dword_is_text[dword_total] = 1;
                    }
                    ++text_slots;
                }
                dword_total += width;
            }
            if (!spec.arg_kinds.empty() &&
                dword_total != spec.arg_dwords) {
                return common::Status::failure(
                    "link-image: DLL 导出 thunk 形参宽度不一致: " +
                    spec.name);
            }
            const std::uint32_t arg_bytes = spec.arg_dwords * 4u;
            const std::uint32_t slot_bytes = text_slots * 4u;
            if (raw_ret > arg_bytes) {
                return common::Status::failure(
                    "link-image: DLL 导出 raw ret 清理字节 " +
                    std::to_string(raw_ret) + " 大于调用方实参帧 " +
                    std::to_string(arg_bytes) + "（导出 " + spec.name +
                    "）");
            }
            const bool owned_return =
                spec.return_kind == DllExportKind::kText ||
                spec.return_kind == DllExportKind::kBinary;
            const std::uint32_t thunk_offset =
                static_cast<std::uint32_t>(code.size());
            if (owned_return && slot_bytes == 0) {
                emit_release_export_slot(ret_slot_offset);
            }
            // ECL 导出 thunk 形态（dll_default.dll add / probe2 thunk）：
            //   push esi; push edi; push ebx
            //   lea esi,[esp+0x10]        ; 调用方实参数组
            //   sub esp,4*NT; mov ebx,esp ; 文本槽区
            //   sub esp,4*AD; mov edi,esp ; 实参数组（= 方法调用帧）
            //   cld
            //   按声明序 lods/stos：文本形参复制后写槽、实参项写槽地址；
            //   其余 dword 原样搬运。
            //   call method               ; kLinkImage 方法 `ret N` 弹实参数组
            code.push_back(0x56);  // push esi
            code.push_back(0x57);  // push edi
            code.push_back(0x53);  // push ebx
            code.push_back(0x8D);  // lea esi,[esp+0x10]
            code.push_back(0x74);
            code.push_back(0x24);
            code.push_back(0x10);
            if (slot_bytes != 0) {
                if (slot_bytes <= 0x7Fu) {
                    code.push_back(0x83);
                    code.push_back(0xEC);
                    code.push_back(
                        static_cast<std::uint8_t>(slot_bytes));
                } else {
                    code.push_back(0x81);
                    code.push_back(0xEC);
                    append_u32(code, slot_bytes);
                }
            }
            code.push_back(0x8B);  // mov ebx,esp（槽基址）
            code.push_back(0xDC);
            if (arg_bytes != 0) {
                if (arg_bytes <= 0x7Fu) {
                    code.push_back(0x83);
                    code.push_back(0xEC);
                    code.push_back(
                        static_cast<std::uint8_t>(arg_bytes));
                } else {
                    code.push_back(0x81);
                    code.push_back(0xEC);
                    append_u32(code, arg_bytes);
                }
            }
            code.push_back(0x8B);  // mov edi,esp（实参数组）
            code.push_back(0xFC);
            code.push_back(0xFC);  // cld
            for (std::uint32_t d = 0; d < spec.arg_dwords; ++d) {
                if (d < dword_is_text.size() &&
                    dword_is_text[d] != 0) {
                    code.push_back(0xAD);  // lodsd（调用方文本指针）
                    emit_call_code(dll_text_copy_offset);
                    code.push_back(0x89);  // mov [ebx],eax（槽 = 副本）
                    code.push_back(0x03);
                    code.push_back(0x8B);  // mov eax,ebx（槽地址）
                    code.push_back(0xC3);
                    code.push_back(0x83);  // add ebx,4
                    code.push_back(0xC3);
                    code.push_back(0x04);
                    code.push_back(0xAB);  // stosd
                } else {
                    code.push_back(0xAD);  // lodsd
                    code.push_back(0xAB);  // stosd
                }
            }
            emit_call_code(found->second->offset);
            // kLinkImage 方法 callee-clean：正常 `ret N` 已弹实参；raw-ret
            // 时剩余 arg_bytes-raw_ret 仍在栈上，由 thunk 清理。
            const std::uint32_t remaining_args =
                raw_ret == 0 ? 0u : (arg_bytes - raw_ret);
            if (slot_bytes != 0) {
                code.push_back(0x8B);  // mov esi,esp
                code.push_back(0xF4);
                add_esi_imm(remaining_args);  // esi = 槽基址
                // C90-1b：语句型返回 EDX:EAX 成对，MFree 会改写 EDX。
                const bool protect_hi =
                    spec.return_kind == DllExportKind::kStatement;
                if (protect_hi) code.push_back(0x52);  // push edx
                code.push_back(0x50);          // push eax（保护返回值）
                for (std::uint32_t t = 0; t < text_slots; ++t) {
                    const std::uint32_t disp = 4u * t;
                    if (disp == 0) {
                        code.push_back(0x8B);  // mov eax,[esi]
                        code.push_back(0x06);
                    } else if (disp <= 0x7Fu) {
                        code.push_back(0x8B);
                        code.push_back(0x46);
                        code.push_back(
                            static_cast<std::uint8_t>(disp));
                    } else {
                        code.push_back(0x8B);
                        code.push_back(0x86);
                        append_u32(code, disp);
                    }
                    code.push_back(0x50);  // push eax
                    emit_call(CallTarget::kHelpThunk, 0x20);  // MFree
                    add_esp_imm(4);
                }
                code.push_back(0x58);  // pop eax
                if (protect_hi) code.push_back(0x5A);  // pop edx
            }
            add_esp_imm(slot_bytes + remaining_args);
            if (spec.return_kind == DllExportKind::kFloat) {
                code.push_back(0x89);  // mov [esp-4],eax
                code.push_back(0x44);
                code.push_back(0x24);
                code.push_back(0xFC);
                code.push_back(0xD9);  // fld DWORD [esp-4]
                code.push_back(0x44);
                code.push_back(0x24);
                code.push_back(0xFC);
            } else if (spec.return_kind == DllExportKind::kDate) {
                code.push_back(0xDD);  // fstp qword [esp-8]
                code.push_back(0x5C);
                code.push_back(0x24);
                code.push_back(0xF8);
                code.push_back(0x8B);  // mov eax,[esp-8]
                code.push_back(0x44);
                code.push_back(0x24);
                code.push_back(0xF8);
                code.push_back(0x8B);  // mov edx,[esp-4]
                code.push_back(0x54);
                code.push_back(0x24);
                code.push_back(0xFC);
            } else if (owned_return) {
                if (slot_bytes != 0) {
                    // 槽释放之后、保存新返回值之前（ECL 顺序）。
                    emit_release_export_slot(ret_slot_offset);
                }
                emit_store_eax_abs(ret_slot_offset);
                if (spec.return_kind == DllExportKind::kBinary) {
                    code.push_back(0x85);  // test eax,eax
                    code.push_back(0xC0);
                    const std::size_t skip = emit_rel8(0x74);
                    code.push_back(0x83);  // add eax,8
                    code.push_back(0xC0);
                    code.push_back(0x08);
                    patch_rel8_local(skip, code.size());
                }
            }
            code.push_back(0x5B);  // pop ebx（ECL 顺序）
            code.push_back(0x5F);  // pop edi
            code.push_back(0x5E);  // pop esi
            if (arg_bytes == 0) {
                code.push_back(0xC3);
            } else {
                code.push_back(0xC2);
                code.push_back(
                    static_cast<std::uint8_t>(arg_bytes & 0xFF));
                code.push_back(
                    static_cast<std::uint8_t>((arg_bytes >> 8) & 0xFF));
            }
            LinkImageDllExport target;
            const std::vector<std::uint8_t> name_bytes =
                to_gbk_bytes(spec.name);
            target.name_gbk.assign(name_bytes.begin(), name_bytes.end());
            target.code_offset = thunk_offset;
            dll_export_targets.push_back(std::move(target));
        }
    }

    // C96-1：每方法返回槽的退出清理链（b95 §2.3：逐槽 `mov eax,[slot];
    // test; je; push; MFree`）。非 DLL 注册给 MOtherHelp(3)；DLL 由启动桩
    // `mov eax,<fragment>` 返回（loader 在 PROCESS_DETACH 调用）。有模块
    // 全局清理片段时先调用它（全局容器在前，返回槽在后），再追加 `ret`。
    if (slot_cleanup) {
        const std::uint32_t fragment =
            static_cast<std::uint32_t>(code.size());
        if (options.dll) {
            put_u32(code, slot_cleanup_mov_operand, fragment);
        } else {
            put_u32(code, slot_cleanup_push_operand, fragment);
        }
        if (cleanup_fragment_offset != kNoOffset) {
            const std::size_t call_at = code.size();
            code.push_back(0xE8);
            const std::int64_t delta =
                static_cast<std::int64_t>(cleanup_fragment_offset) -
                static_cast<std::int64_t>(call_at + 5);
            append_u32(code, static_cast<std::uint32_t>(
                                 static_cast<std::int32_t>(delta)));
        }
        for (std::size_t i = 0;
             i < object.subptr_return_slot_symbols.size(); ++i) {
            code.push_back(0xA1);  // mov eax,[slot]（kind2 = var 基址）
            fixups.push_back({static_cast<std::uint32_t>(code.size()), 2});
            append_u32(code,
                       static_cast<std::uint32_t>(object.data_size) +
                           static_cast<std::uint32_t>(i * 4u));
            code.push_back(0x85);  // test eax,eax
            code.push_back(0xC0);
            const std::size_t skip_at = code.size();
            code.push_back(0x74);  // je .next
            code.push_back(0x00);
            code.push_back(0x50);  // push eax
            emit_call(CallTarget::kHelpThunk, 0x20);  // _krnl_MFree
            code.push_back(0x83);  // add esp,4
            code.push_back(0xC4);
            code.push_back(0x04);
            // 清零槽，使清理幂等（detach 与退出链可能各调一次）。
            code.push_back(0xC7);  // mov dword [var+off],0
            code.push_back(0x05);
            fixups.push_back(
                {static_cast<std::uint32_t>(code.size()), 2});
            append_u32(code, static_cast<std::uint32_t>(object.data_size) +
                                 static_cast<std::uint32_t>(i * 4u));
            append_u32(code, 0);
            code[skip_at + 1] = static_cast<std::uint8_t>(
                static_cast<std::int8_t>(static_cast<std::int64_t>(
                    code.size()) -
                    static_cast<std::int64_t>(skip_at + 2)));
        }
        // B98-3：DLL 导出返回槽逐槽释放（ECL 动态 DLL 清理片段同构：
        // `mov ebx,[var+off]; test; je; push; MFree; ...; ret`）。
        for (const std::uint32_t slot_offset : dll_export_ret_offsets) {
            if (slot_offset == kNoOffset) continue;
            code.push_back(0xA1);  // mov eax,[slot]（kind2 = var 基址）
            fixups.push_back({static_cast<std::uint32_t>(code.size()), 2});
            append_u32(code, slot_offset);
            code.push_back(0x85);  // test eax,eax
            code.push_back(0xC0);
            const std::size_t skip_at = code.size();
            code.push_back(0x74);  // je .next
            code.push_back(0x00);
            code.push_back(0x50);  // push eax
            emit_call(CallTarget::kHelpThunk, 0x20);  // _krnl_MFree
            code.push_back(0x83);  // add esp,4
            code.push_back(0xC4);
            code.push_back(0x04);
            // 清零槽，使清理幂等（detach 与退出链可能各调一次）。
            code.push_back(0xC7);  // mov dword [var+off],0
            code.push_back(0x05);
            fixups.push_back(
                {static_cast<std::uint32_t>(code.size()), 2});
            append_u32(code, slot_offset);
            append_u32(code, 0);
            code[skip_at + 1] = static_cast<std::uint8_t>(
                static_cast<std::int8_t>(static_cast<std::int64_t>(
                    code.size()) -
                    static_cast<std::int64_t>(skip_at + 2)));
        }
        code.push_back(0xC3);  // ret
    }

    // ECL 按 help 槽位升序排列 thunk（0x24/0x28/0x30…），而不是引用顺序；
    // 这样 call 位移与 FF25 操作数可与 ECL 逐字节一致。
    std::sort(thunk_order.begin(), thunk_order.end());
    std::unordered_map<std::uint32_t, std::uint32_t> thunk_starts;
    thunk_starts.reserve(thunk_order.size() * 2 + 1);
    for (const std::uint32_t help : thunk_order) {
        thunk_starts.emplace(help, static_cast<std::uint32_t>(code.size()));
        code.push_back(0xFF);
        code.push_back(0x25);
        fixups.push_back({static_cast<std::uint32_t>(code.size()), 0});
        append_u32(code, help);
    }
    for (const CallPatch& patch : patches) {
        std::uint32_t target = 0;
        if (patch.target == CallTarget::kFirstStub) {
            target = first_c3;
        } else if (patch.target == CallTarget::kMethodZero) {
            target = 0;
        } else if (patch.target == CallTarget::kInitFragment) {
            target = init_fragment_offset;
        } else if (patch.target == CallTarget::kMethodOffset) {
            target = patch.target_offset;
        } else {
            // -fno-exceptions（R13-5/P1）：显式检查替代 `.at()`。
            const auto thunk = thunk_starts.find(patch.help_offset);
            if (thunk == thunk_starts.end()) {
                summary.warnings.push_back(
                    "LinkImage help 调用缺 thunk: help+0x" +
                    std::to_string(patch.help_offset));
                continue;
            }
            target = thunk->second;
        }
        const std::int32_t displacement = static_cast<std::int32_t>(
            target - (patch.operand + 4));
        put_u32(code, patch.operand,
                static_cast<std::uint32_t>(displacement));
    }
    // 方法码里的 help 调用：位移指向同一个 thunk 表。
    for (const HelpCallPatch& patch : method_help_calls) {
        const auto thunk = thunk_starts.find(patch.help);
        if (thunk == thunk_starts.end()) {
            summary.warnings.push_back(
                "LinkImage 方法 help 调用缺 thunk: help+0x" +
                std::to_string(patch.help));
            continue;
        }
        const std::uint32_t target = thunk->second;
        const std::int32_t displacement = static_cast<std::int32_t>(
            target - (patch.operand + 4));
        put_u32(code, patch.operand,
                static_cast<std::uint32_t>(displacement));
    }

    // ---- 方法码重定位 → fixup kind 1/2/3 ----
    std::unordered_map<std::string, std::uint32_t> var_offsets;
    var_offsets.reserve(object.data_symbols.size() * 2 + 1);
    for (const ProgramDataSymbol& symbol : object.data_symbols) {
        var_offsets.emplace(symbol.symbol, symbol.offset);
    }
    if (debug_location_slot) {
        var_offsets.emplace("_ecxx_dbg_location", debug_location_offset);
    }
    std::unordered_map<std::string, std::uint32_t> method_offsets;
    method_offsets.reserve(object.methods.size() * 2 + 1);
    // 批 87（C87-0）：`&方法`（DIR32 方法符号 → kind3）必须指向 ECL 语义的
    // stdcall 适配 thunk，不是裸方法。ProgramObject 已按签名在 ecode 尾部
    // 生成 thunk；该符号在本通路只来自 `&方法` 物化（直接调用是 REL32），
    // 因此有 thunk 时用 thunk 的 code 内偏移作为 kind3 基址（装载时再加
    // code 数据基址）。
    std::unordered_map<std::uint32_t, std::uint32_t> subptr_thunk_offsets;
    subptr_thunk_offsets.reserve(object.subptr_thunks.size() * 2 + 1);
    for (const ProgramMethodInfo& thunk : object.subptr_thunks) {
        subptr_thunk_offsets.emplace(thunk.index, thunk.offset);
    }
    for (const ProgramMethodInfo& method : object.methods) {
        std::uint32_t offset = method.offset;
        const auto thunk = subptr_thunk_offsets.find(method.index);
        if (thunk != subptr_thunk_offsets.end()) offset = thunk->second;
        method_offsets.emplace("__ecxx_m_" + std::to_string(method.index),
                               offset);
    }
    // 临时诊断（2026-12-02 运行期定位）：打印方法码偏移/大小/名字，
    // 供 gdb 反查卡死地址。仅在设置 ECXX_METHOD_MAP=1 时输出，正常构建
    // 路径不受影响。定位完成后可移除。
    if (std::getenv("ECXX_METHOD_MAP") != nullptr) {
        for (const ProgramMethodInfo& method : object.methods) {
            std::fprintf(stderr,
                         "method-map: idx=%u off=0x%X size=0x%X tag=0x%X "
                         "name=%s\n",
                         method.index, method.offset, method.size,
                         method.tag, std::string(method.name).c_str());
        }
        std::fprintf(stderr, "method-map: code_bytes=0x%X\n",
                     static_cast<unsigned>(code.size()));
    }
    std::vector<std::string> unresolved;
    for (const ProgramRelocation& relocation : object.relocations) {
        // 上面已消费：help thunk 调用 / @reloc1 表 2 操作数。
        if (relocation.type == kRelRel32 &&
            link_help_offset(relocation.symbol).has_value()) {
            continue;
        }
        if (relocation.type == kRelDir32 &&
            relocation.symbol == kLinkImageReloc1IndexSymbol) {
            continue;
        }
        if (relocation.type == kRelDir32 &&
            relocation.symbol == kLinkImageReloc1LibIndexSymbol) {
            continue;
        }
        if (relocation.type == kRelDir32 &&
            relocation.symbol == kLinkImageEpkImportIndexSymbol) {
            continue;  // 批 82：import imm 已写入导入记录，保持 index 原值
        }
        if (relocation.type != kRelDir32) {
            // 批 81（C81-1b）：独立 exe 不能静默把未知 REL32 变成 call +0。
            // 兜底：`_krnln_fnLoadWin` 是 COFF 静态 helper，LinkImage 没有
            // 对应 help 槽。批 82（C82-3）已删除显式启动的自动载入包装
            // （按 ECL 不建窗），正常窗口工程不会命中；若仍出现说明有
            // 未清理的符号引用，必须显式失败（不是回退静态后端）。
            if (options.exit_process) {
                std::string hint;
                if (relocation.symbol.rfind("_krnln_fnLoadWin", 0) == 0) {
                    hint =
                        "（COFF 静态 helper 不应出现在 LinkImage；"
                        "显式启动自动载入包装已按 ECL 删除）";
                }
                return common::Status::failure(
                    "link-image: 独立 exe 无法解析 REL32 符号 " +
                    relocation.symbol + " @code+" +
                    std::to_string(relocation.offset) + hint);
            }
            summary.warnings.push_back(
                "暂不支持 REL32 重定位: " + relocation.symbol +
                " @code+" + std::to_string(relocation.offset));
            unresolved.push_back(relocation.symbol);
            continue;
        }
        if (relocation.offset + 4 > code.size()) {
            summary.warnings.push_back(
                "重定位越界: " + relocation.symbol + " @code+" +
                std::to_string(relocation.offset));
            continue;
        }
        std::uint32_t base = 0;
        std::uint8_t kind = 0;
        const auto constant = const_offsets.find(relocation.symbol);
        if (constant != const_offsets.end()) {
            base = constant->second;
            kind = 1;
        } else {
            const auto variable = var_offsets.find(relocation.symbol);
            if (variable != var_offsets.end()) {
                base = variable->second;
                kind = 2;
            } else {
                const auto method = method_offsets.find(relocation.symbol);
                if (method != method_offsets.end()) {
                    base = method->second;
                    kind = 3;
                }
            }
        }
        if (kind == 0) {
            // CLASS-MODEL 2b-4：`__ecxx_vt_*` 是对象头写入与类身份比较的
            // 唯一依据。未登记 const 常量会让 +0 静默变成 0（析构/克隆/
            // 覆盖分派全部走错分支），因此这里必须是硬错误而不是 warning。
            if (relocation.symbol.rfind("__ecxx_vt_", 0) == 0) {
                return common::Status::failure(
                    "link-image: 类 vtable 符号未解析（对象头/身份比较不能"
                    "静默为 0）: " + relocation.symbol + " @code+" +
                    std::to_string(relocation.offset));
            }
            // 方法码若仍是 COFF ABI，会引用 `_krnln_fn*` / `_krnl_*` 符号；
            // LinkImage 需要 MethodCodegenOptions::call_abi = kLinkImage。
            if (relocation.symbol.rfind("_krnln_fn", 0) == 0 ||
                relocation.symbol.rfind("_krnl_", 0) == 0) {
                summary.warnings.push_back(
                    "方法码为 COFF ABI（" + relocation.symbol +
                    "）；LinkImage 需要 CallAbi::kLinkImage");
            }
            unresolved.push_back(relocation.symbol);
            continue;
        }
        // COFF 语义 = 符号地址 + 已有 addend；LinkImage kind 只加节基址。
        const std::uint32_t addend =
            read_u32(code, static_cast<std::size_t>(relocation.offset));
        put_u32(code, relocation.offset, addend + base);
        fixups.push_back({relocation.offset, kind});
    }
    std::sort(fixups.begin(), fixups.end(),
              [](const LinkImageFixup& left, const LinkImageFixup& right) {
                  const std::uint64_t left_key =
                      (static_cast<std::uint64_t>(left.code_offset) << 3) |
                      left.kind;
                  const std::uint64_t right_key =
                      (static_cast<std::uint64_t>(right.code_offset) << 3) |
                      right.kind;
                  return left_key < right_key;
              });
    if (!unresolved.empty()) {
        std::sort(unresolved.begin(), unresolved.end());
        unresolved.erase(std::unique(unresolved.begin(), unresolved.end()),
                         unresolved.end());
        constexpr std::size_t kMaxReport = 12;
        for (std::size_t i = 0; i < unresolved.size() && i < kMaxReport; ++i) {
            summary.warnings.push_back(
                "符号无法映射到 LinkImage fixup: " + unresolved[i]);
        }
        if (unresolved.size() > kMaxReport) {
            summary.warnings.push_back(
                "另有 " + std::to_string(unresolved.size() - kMaxReport) +
                " 个未映射符号（已省略）");
        }
    }
    summary.unresolved_symbols = unresolved;
    if (object.data_has_initial_values) {
        summary.warnings.push_back(
            "var 段按 loader 约定零初始化，非零全局初值会丢失");
    }
    // 批 81（C81-1b）：exe/loader 通路的窗口模型（eform/typeinfos/事件
    // 偏移/启动包装）已由 ProgramObject 生成，form 记录直接拷贝即可。

    // ---- export（模块输出） ----
    std::vector<ExportTarget> export_targets;
    if (options.module) {
        std::unordered_set<std::uint32_t> imported_set;
        if (options.imported_method_tags != nullptr) {
            imported_set.insert(options.imported_method_tags->begin(),
                                options.imported_method_tags->end());
        }
        const auto is_imported = [&imported_set](std::uint32_t tag) {
            return imported_set.find(tag) != imported_set.end();
        };
        for (std::size_t i = 0; i < program.methods.size(); ++i) {
            const ast::Method& method = program.methods[i];
            // ECL `-p` 只导出本工程公开方法：0x0C 模块导入的声明桩/克隆
            // 方法（以及它们的私有类实现）不属于本模块接口。
            if (is_imported(method.tag)) continue;
            if ((method.attr & 8u) == 0) continue;
            if (is_class_assembly_tag(program, method.owner)) continue;
            const ProgramMethodInfo* info = nullptr;
            for (const ProgramMethodInfo& candidate : object.methods) {
                if (candidate.index == i) {
                    info = &candidate;
                    break;
                }
            }
            if (info == nullptr) {
                summary.warnings.push_back(
                    "公开方法未发射，无法写入 export: " +
                    std::string(ast::string_at(program, method.name)));
                continue;
            }
            auto signature = epk_signature_bytes(program, method);
            if (!signature.ok()) {
                return common::Status::failure(
                    "epk export \"" + std::string(
                        ast::string_at(program, method.name)) +
                    "\": " + signature.status().to_string());
            }
            ExportTarget target;
            target.name = std::string(ast::string_at(program, method.name));
            target.name_gbk = to_gbk_bytes(target.name);
            target.signature = signature.take();
            target.guid = common::md5_upper_hex(
                std::span<const std::uint8_t>(target.signature));
            target.method_offset = info->offset;
            export_targets.push_back(std::move(target));
        }
        // ECL 按**方法名字**的 GBK 字节字典序导出（big.epk 实测
        // `m0,m1,m10,m100,…,m109,m11,…`），不是程序段顺序。注意不能按完整
        // 签名排序：`m1@…` 的 '@'(0x40) 大于 `m10@…` 的 '0'(0x30)，会把
        // m10 排到 m1 前。字节比较按无符号（vector<uint8_t>），避免 GBK
        // 高位字节被 `char` 的有符号性排错。
        std::sort(export_targets.begin(), export_targets.end(),
                  [](const ExportTarget& left, const ExportTarget& right) {
                      return std::lexicographical_compare(
                          left.name_gbk.begin(), left.name_gbk.end(),
                          right.name_gbk.begin(), right.name_gbk.end());
                  });
    }
    std::vector<std::uint8_t> export_data;
    std::vector<std::size_t> export_entry_positions;
    for (const ExportTarget& target : export_targets) {
        std::vector<std::uint8_t> name = to_gbk_bytes(target.name);
        export_data.insert(export_data.end(), name.begin(), name.end());
        export_data.push_back('@');
        export_data.insert(export_data.end(), target.guid.begin(),
                           target.guid.end());
        export_data.push_back(0);
        export_entry_positions.push_back(export_data.size());
        append_u32(export_data, 0);
    }
    if (!export_targets.empty()) append_u32(export_data, 0);

    // ---- @reloc1（ECL 最多三表） ----
    // 表 1：const 引用/启动桩 `push 0` 等 4B 字段；表 2：`mov eax,<导入
    // index>` 的立即数位置（epk-generation-plan §2.5）；表 3：`MCallLibCmd`
    // 的 `mov eax,<库下标>` 立即数位置（epk-window-remaining §2.3）。
    std::vector<std::uint8_t> reloc1_data;
    if (!reloc1_table1.empty() || !reloc1_table2.empty() ||
        !reloc1_table3.empty()) {
        std::sort(reloc1_table1.begin(), reloc1_table1.end());
        append_u32(reloc1_data,
                   static_cast<std::uint32_t>(reloc1_table1.size()));
        for (const std::uint32_t offset : reloc1_table1) {
            append_u32(reloc1_data, offset);
        }
        std::sort(reloc1_table2.begin(), reloc1_table2.end());
        append_u32(reloc1_data,
                   static_cast<std::uint32_t>(reloc1_table2.size()));
        for (const std::uint32_t offset : reloc1_table2) {
            append_u32(reloc1_data, offset);
        }
        if (!reloc1_table3.empty()) {
            // ECL 最小样本（spec 模块）：`[n1=0][n2=0][n3=2]{offsets}`，
            // 记录 20B，表 3 之后没有额外尾槽。
            std::sort(reloc1_table3.begin(), reloc1_table3.end());
            append_u32(reloc1_data,
                       static_cast<std::uint32_t>(reloc1_table3.size()));
            for (const std::uint32_t offset : reloc1_table3) {
                append_u32(reloc1_data, offset);
            }
        } else {
            // ECL 实测 modtestA/declprobe（n2=0）与 modtestF（n2=1）都在
            // 两表之后保留一个 0 槽：记录 size 分别为 0x10 / 0x14。
            append_u32(reloc1_data, 0);
        }
    }

    // ---- EPK import（批 82，C82-1） ----
    // ECL 实测格式（docs/reference/b82-epk-import.md §2.1）：
    //   u32 调用点数
    //   调用点数 × u32 imm_image_offset（映像内偏移，按 code 偏移升序）
    //   唯一键 GBK NUL 串（index 顺序；无显式数量，空串终止扫描）
    //   u32 0（必需终止符）
    // imm 的具体值依赖 code 记录 data_offset，布局后回填。
    std::vector<std::uint8_t> import_data;
    if (!epk_import_sites.empty()) {
        append_u32(import_data,
                   static_cast<std::uint32_t>(epk_import_sites.size()));
        for (std::size_t i = 0; i < epk_import_sites.size(); ++i) {
            append_u32(import_data, 0);  // 占位，布局后写映像内偏移
        }
        for (const std::string& key : epk_import_keys) {
            std::vector<std::uint8_t> bytes = to_gbk_bytes(key);
            import_data.insert(import_data.end(), bytes.begin(), bytes.end());
            import_data.push_back(0);
        }
        append_u32(import_data, 0);
    }

    // ---- 记录表 ----
    std::vector<RecordSpec> records;
    records.reserve(8);
    if (!const_data.empty()) {
        RecordSpec record;
        record.name = "const";
        record.data = const_data;
        // CLASS-MODEL 2b-4：vtable 槽的 kind3 表项。表按
        // (const_off<<3)|kind 升序（ECL 实测升序，便于结构对拍）。
        const_fixups = object.const_fixups;
        std::sort(const_fixups.begin(), const_fixups.end(),
                  [](const ProgramConstantFixup& left,
                     const ProgramConstantFixup& right) {
                      const std::uint64_t left_key =
                          (static_cast<std::uint64_t>(left.offset) << 3) |
                          left.kind;
                      const std::uint64_t right_key =
                          (static_cast<std::uint64_t>(right.offset) << 3) |
                          right.kind;
                      return left_key < right_key;
                  });
        record.table.reserve(const_fixups.size() * 4);
        for (const ProgramConstantFixup& fixup : const_fixups) {
            if (fixup.kind > 3 ||
                static_cast<std::uint64_t>(fixup.offset) + 4 >
                    const_data.size()) {
                return common::Status::failure(
                    "link-image: 非法 const fixup off=0x" +
                    std::to_string(fixup.offset) + " kind=" +
                    std::to_string(fixup.kind));
            }
            append_u32(record.table, (fixup.offset << 3) | fixup.kind);
        }
        records.push_back(std::move(record));
    }
    {
        RecordSpec record;
        record.name = "form";
        // ECL 空工程/无窗口模块写 4B 0；窗口工程的真实 form 布局仍未解码，
        // 这里只在拿到 eform 时原样拷贝。
        record.data = object.eform.empty()
                          ? std::vector<std::uint8_t>{0x00, 0x00, 0x00, 0x00}
                          : object.eform;
        records.push_back(std::move(record));
    }
    {
        RecordSpec record;
        record.name = "help";
        record.data.assign(0x38, 0);
        records.push_back(std::move(record));
    }
    {
        RecordSpec record;
        record.name = "code";
        record.flag = kCodeFlag;
        record.data = code;
        record.table.reserve(fixups.size() * 4);
        for (const LinkImageFixup& fixup : fixups) {
            append_u32(record.table,
                       (fixup.code_offset << 3) | fixup.kind);
        }
        records.push_back(std::move(record));
    }
    {
        RecordSpec record;
        record.name = "var";
        record.flag = kVarFlag;
        record.has_data = false;
        // 批 80：动态 DLL 的“上次文本/字节集返回”槽追加在 var 区尾部，由
        // loader 零初始化（kind2 修复 = + var 基址）。B98-3：每个 owned
        // 返回导出一个 4B 槽（`dll_var_extra = 4*N`），与 ECL 动态 DLL 的
        // `var+4*i` 同构；detach 清理片段逐槽释放。
        // C96-1：`&方法`/vtable 的每方法返回槽同样追加（在全部全局之后、
        // DLL 返回槽之前），偏移见 ProgramObject::data_symbols。
        record.size = static_cast<std::uint32_t>(object.data_size) +
                      subptr_ret_var_extra + dll_var_extra +
                      (debug_location_slot ? 4u : 0u);
        record.size2 = 0;
        records.push_back(std::move(record));
        summary.var_size = static_cast<std::uint32_t>(object.data_size) +
                           subptr_ret_var_extra + dll_var_extra +
                           (debug_location_slot ? 4u : 0u);
    }
    if (!import_data.empty()) {
        RecordSpec record;
        record.name = "import";
        record.flag = 9;
        record.data = std::move(import_data);
        records.push_back(std::move(record));
    }
    if (!export_targets.empty()) {
        RecordSpec record;
        record.name = "export";
        record.flag = kExportFlag;
        record.data = export_data;
        records.push_back(std::move(record));
    }
    if (!reloc1_data.empty()) {
        RecordSpec record;
        record.name = "@reloc1";
        record.data = reloc1_data;
        records.push_back(std::move(record));
    }

    // 头部 + 导入表 + 库描述串之后就是第一条记录。
    std::uint32_t cursor =
        kHeaderSize + static_cast<std::uint32_t>(imports.size()) * 8 +
        static_cast<std::uint32_t>(library_text.size());
    summary.first_record = cursor;
    for (RecordSpec& record : records) {
        record.offset = cursor;
        record.count = static_cast<std::uint32_t>(record.table.size() / 4);
        if (record.has_data) {
            record.size = static_cast<std::uint32_t>(record.data.size());
            record.size2 = record.size;
            record.data_offset = cursor + kRecordHeaderSize +
                                 static_cast<std::uint32_t>(record.table.size());
            cursor = record.data_offset +
                     static_cast<std::uint32_t>(record.data.size());
        } else {
            record.data_offset = kNoOffset;
            cursor = record.offset + kRecordHeaderSize +
                     static_cast<std::uint32_t>(record.table.size());
        }
    }
    const std::uint32_t total = cursor;

    result.bytes.assign(total, 0);
    std::vector<std::uint8_t>& bytes = result.bytes;
    // 头部
    put_u32(bytes, 0x24, summary.first_record);
    put_u32(bytes, 0x28, 1);
    put_u32(bytes, 0x2C, 3);
    // 批 80：+0x30 = 1 是 ECL 默认 DLL 的 LinkImage 标记；+0x34 仍是 head0。
    put_u32(bytes, 0x30, options.dll ? 1u : 0u);
    put_u32(bytes, 0x34, summary.flags);
    put_u32(bytes, 0x38, summary.import_count);
    put_u32(bytes, 0x54, summary.first_record);
    // 导入表：两张并列数组（ECL 实测，docs/reference/epk-g3-plan.md §1.6）：
    //   0x58 + 0*4 .. 0x58+(n-1)*4   n × u32 DLL 名 const 偏移
    //   0x58 + n*4 .. 0x58+2n*4-1    n × u32 函数名 const 偏移
    // 旧实现按交替 pair 写；n=1 的 G1 样本无法暴露，n≥2 时 el.exe 会解析错。
    for (std::size_t i = 0; i < imports.size(); ++i) {
        put_u32(bytes, kHeaderSize + i * 4, imports[i].dll_offset);
        put_u32(bytes, kHeaderSize + imports.size() * 4 + i * 4,
                imports[i].func_offset);
    }
    // 库描述串
    std::memcpy(bytes.data() + kHeaderSize + imports.size() * 8,
                library_text.data(), library_text.size());

    std::uint32_t code_data_offset = kNoOffset;
    std::uint32_t export_data_offset = kNoOffset;
    std::uint32_t epk_import_data_offset = kNoOffset;
    std::uint32_t entry = 0;
    for (std::size_t i = 0; i < records.size(); ++i) {
        const RecordSpec& record = records[i];
        const std::uint32_t next =
            i + 1 < records.size() ? records[i + 1].offset : kNoOffset;
        put_u32(bytes, record.offset + 0x00,
                kRecordHeaderSize +
                    static_cast<std::uint32_t>(record.table.size()));
        put_u32(bytes, record.offset + 0x04, next);
        put_u32(bytes, record.offset + 0x08, record.flag);
        std::memcpy(bytes.data() + record.offset + 0x0C, record.name.data(),
                    std::min<std::size_t>(record.name.size(), 8));
        put_u32(bytes, record.offset + 0x24, record.size);
        put_u32(bytes, record.offset + 0x28, record.size2);
        put_u32(bytes, record.offset + 0x2C, record.data_offset);
        put_u32(bytes, record.offset + 0x30, record.count);
        put_u32(bytes, record.offset + 0x34, 0);
        if (!record.table.empty()) {
            std::memcpy(bytes.data() + record.offset + kRecordHeaderSize,
                        record.table.data(), record.table.size());
        }
        if (record.has_data && !record.data.empty()) {
            std::memcpy(bytes.data() + record.data_offset, record.data.data(),
                        record.data.size());
        }

        if (record.name == "const") summary.const_record = record.offset;
        if (record.name == "form") summary.form_record = record.offset;
        if (record.name == "help") summary.help_record = record.offset;
        if (record.name == "code") {
            summary.code_record = record.offset;
            code_data_offset = record.data_offset;
        }
        if (record.name == "var") summary.var_record = record.offset;
        if (record.name == "import") {
            summary.import_record = record.offset;
            summary.epk_import_count =
                static_cast<std::uint32_t>(epk_import_sites.size());
            epk_import_data_offset = record.data_offset;
        }
        if (record.name == "export") {
            summary.export_record = record.offset;
            export_data_offset = record.data_offset;
        }
        if (record.name == "@reloc1") summary.reloc1_record = record.offset;

        LinkImageRecordInfo info;
        info.name = record.name;
        info.offset = record.offset;
        info.header_size =
            kRecordHeaderSize + static_cast<std::uint32_t>(record.table.size());
        info.data_offset = record.data_offset;
        info.data_size = record.has_data ? record.size : 0;
        info.table_count = record.count;
        info.flag = record.flag;
        summary.records.push_back(std::move(info));
    }
    // 批 80：DLL 导出 thunk 的映像内偏移 = code 记录数据偏移 + code 内偏移。
    summary.dll_exports.reserve(dll_export_targets.size());
    for (const LinkImageDllExport& target : dll_export_targets) {
        LinkImageDllExport item;
        item.name_gbk = target.name_gbk;
        item.code_offset = code_data_offset + target.code_offset;
        summary.dll_exports.push_back(std::move(item));
    }

    // 批 82（C82-1）：回填 import 记录的 imm_image_offset（映像内偏移 =
    // code 记录 data_offset + code 内操作数偏移）。键串已在 import_data
    // 中按 index 顺序写好。
    if (summary.import_record != kNoOffset &&
        epk_import_data_offset != kNoOffset) {
        if (code_data_offset == kNoOffset) {
            return common::Status::failure(
                "link-image: EPK import 记录存在但缺少 code 记录");
        }
        summary.epk_import_sites.clear();
        summary.epk_import_sites.reserve(epk_import_sites.size());
        for (std::size_t i = 0; i < epk_import_sites.size(); ++i) {
            const std::uint32_t image_offset =
                code_data_offset + epk_import_sites[i];
            put_u32(bytes, epk_import_data_offset + 4 + i * 4,
                    image_offset);
            summary.epk_import_sites.push_back(image_offset);
        }
        summary.epk_import_keys.clear();
        for (const std::string& key : epk_import_keys) {
            std::vector<std::uint8_t> gbk = to_gbk_bytes(key);
            summary.epk_import_keys.emplace_back(gbk.begin(), gbk.end());
        }
    }

    entry = code_data_offset + startup_offset;
    put_u32(bytes, 0x3C, entry);
    put_u32(bytes, 0x40, summary.const_record);
    put_u32(bytes, 0x44, summary.form_record);
    put_u32(bytes, 0x48, summary.help_record);
    put_u32(bytes, 0x4C, summary.code_record);
    put_u32(bytes, 0x50, summary.var_record);
    summary.entry = entry;
    summary.fixups = fixups;
    summary.const_fixups.reserve(const_fixups.size());
    for (const ProgramConstantFixup& fixup : const_fixups) {
        summary.const_fixups.push_back({fixup.offset, fixup.kind});
    }

    for (std::size_t i = 0; i < export_targets.size(); ++i) {
        ExportTarget& target = export_targets[i];
        target.entry = code_data_offset + target.method_offset;
        if (export_data_offset != kNoOffset) {
            put_u32(bytes, export_data_offset + export_entry_positions[i],
                    target.entry);
        }
        LinkImageExport export_info;
        export_info.name = target.name;
        export_info.guid = target.guid;
        export_info.entry = target.entry;
        summary.exports.push_back(std::move(export_info));
    }

    summary.size = total;
    return result;
}

common::Result<std::string> epk_export_key_utf8(
    const ast::Program& program, const ast::Method& method,
    std::string_view name_override) {
    auto signature = epk_signature_bytes(program, method, name_override);
    if (!signature.ok()) return signature.status();
    const std::string guid = common::md5_upper_hex(
        std::span<const std::uint8_t>(signature.value()));
    std::string key(name_override.empty()
                        ? std::string(ast::string_at(program, method.name))
                        : std::string(name_override));
    key.push_back('@');
    key += guid;
    return key;
}

common::Result<LinkImageSummary> parse_link_image(
    std::span<const std::uint8_t> image) {
    if (image.size() < kHeaderSize) {
        return common::Status::failure("link-image: 映像小于 0x58 字节");
    }
    const std::vector<std::uint8_t> owned(image.begin(), image.end());
    LinkImageSummary summary;
    summary.size = static_cast<std::uint32_t>(image.size());
    summary.first_record = read_u32(owned, 0x24);
    summary.flags = read_u32(owned, 0x34);
    summary.import_count = read_u32(owned, 0x38);
    summary.entry = read_u32(owned, 0x3C);
    summary.const_record = read_u32(owned, 0x40);
    summary.form_record = read_u32(owned, 0x44);
    summary.help_record = read_u32(owned, 0x48);
    summary.code_record = read_u32(owned, 0x4C);
    summary.var_record = read_u32(owned, 0x50);
    if (summary.first_record < kHeaderSize ||
        summary.first_record >= image.size()) {
        return common::Status::failure(
            "link-image: 首记录偏移越界 " +
            std::to_string(summary.first_record));
    }
    if (summary.entry < kHeaderSize || summary.entry >= image.size()) {
        return common::Status::failure(
            "link-image: 入口偏移越界 " + std::to_string(summary.entry));
    }
    // 库描述串：导入表之后到首记录之间。
    if (summary.import_count >
        (image.size() - kHeaderSize) / 8) {
        return common::Status::failure("link-image: 导入项数越界");
    }
    const std::size_t library_start =
        kHeaderSize + static_cast<std::size_t>(summary.import_count) * 8;
    if (library_start > summary.first_record) {
        return common::Status::failure("link-image: 导入表长度越过首记录");
    }
    std::size_t position = library_start;
    while (position < summary.first_record) {
        const std::size_t start = position;
        while (position < summary.first_record && owned[position] != 0) {
            ++position;
        }
        if (position == start) {
            ++position;
            continue;
        }
        std::string_view description(
            reinterpret_cast<const char*>(owned.data() + start),
            position - start);
        const std::size_t separator = description.find('\r');
        const std::string_view short_name =
            separator == std::string_view::npos
                ? description
                : description.substr(0, separator);
        summary.libraries.emplace_back(short_name);
        if (position < summary.first_record) ++position;
    }

    std::uint32_t offset = summary.first_record;
    std::size_t guard = 0;
    while (offset != kNoOffset) {
        if (++guard > 32) {
            return common::Status::failure("link-image: 记录链过长/成环");
        }
        if (static_cast<std::uint64_t>(offset) + kRecordHeaderSize >
            image.size()) {
            return common::Status::failure(
                "link-image: 记录头越界 " + std::to_string(offset));
        }
        const std::uint32_t header_size = read_u32(owned, offset);
        const std::uint32_t next = read_u32(owned, offset + 4);
        const std::uint32_t flag = read_u32(owned, offset + 8);
        const std::uint32_t size = read_u32(owned, offset + 0x24);
        const std::uint32_t data_offset = read_u32(owned, offset + 0x2C);
        const std::uint32_t count = read_u32(owned, offset + 0x30);
        if (header_size < kRecordHeaderSize ||
            header_size != kRecordHeaderSize + count * 4) {
            return common::Status::failure(
                "link-image: 记录头尺寸不符 @0x" + std::to_string(offset));
        }
        if (static_cast<std::uint64_t>(offset) + header_size >
            image.size()) {
            return common::Status::failure(
                "link-image: 记录表越界 @0x" + std::to_string(offset));
        }
        LinkImageRecordInfo info;
        info.offset = offset;
        info.header_size = header_size;
        info.data_offset = data_offset;
        info.data_size = size;
        info.table_count = count;
        info.flag = flag;
        std::string name;
        for (std::uint32_t i = 0; i < 8; ++i) {
            const std::uint8_t byte = owned[offset + 0x0C + i];
            if (byte == 0) break;
            name.push_back(static_cast<char>(byte));
        }
        info.name = name;
        if (data_offset != kNoOffset) {
            if (static_cast<std::uint64_t>(data_offset) + size >
                image.size()) {
                return common::Status::failure(
                    "link-image: 记录数据越界 @0x" + std::to_string(offset));
            }
        }
        summary.records.push_back(std::move(info));
        if (name == "const") summary.const_record = offset;
        if (name == "form") summary.form_record = offset;
        if (name == "help") summary.help_record = offset;
        if (name == "code") summary.code_record = offset;
        if (name == "var") {
            summary.var_record = offset;
            summary.var_size = size;
        }
        if (name == "export") summary.export_record = offset;
        if (name == "@reloc1") summary.reloc1_record = offset;
        if (name == "import") {
            summary.import_record = offset;
            // data: [u32 count][count × u32 imm_image_offset]
            //       [键 GBK NUL ...][u32 0]
            if (data_offset == kNoOffset || size < 4) {
                return common::Status::failure(
                    "link-image: import 记录数据非法");
            }
            const std::uint32_t import_count = read_u32(owned, data_offset);
            if (static_cast<std::uint64_t>(import_count) * 4 + 4 > size) {
                return common::Status::failure(
                    "link-image: import 调用点数越界");
            }
            summary.epk_import_count = import_count;
            summary.epk_import_sites.clear();
            summary.epk_import_sites.reserve(import_count);
            for (std::uint32_t i = 0; i < import_count; ++i) {
                summary.epk_import_sites.push_back(
                    read_u32(owned, data_offset + 4 + i * 4));
            }
            summary.epk_import_keys.clear();
            std::size_t position =
                static_cast<std::size_t>(data_offset) + 4 +
                static_cast<std::size_t>(import_count) * 4;
            const std::size_t end =
                static_cast<std::size_t>(data_offset) + size;
            while (position + 4 <= end) {
                if (owned[position] == 0) break;  // u32 0 终止
                const std::size_t start = position;
                while (position < end && owned[position] != 0) ++position;
                summary.epk_import_keys.emplace_back(
                    reinterpret_cast<const char*>(owned.data() + start),
                    position - start);
                if (position < end) ++position;
            }
        }
        if (name == "code") {
            for (std::uint32_t i = 0; i < count; ++i) {
                const std::uint32_t value =
                    read_u32(owned, offset + kRecordHeaderSize + i * 4);
                LinkImageFixup fixup;
                fixup.code_offset = value >> 3;
                fixup.kind = static_cast<std::uint8_t>(value & 7);
                if (fixup.kind > 3 || fixup.code_offset + 4 > size) {
                    return common::Status::failure(
                        "link-image: 非法 code fixup 0x" +
                        std::to_string(value));
                }
                summary.fixups.push_back(fixup);
            }
        }
        // 2b-4：const 记录的表项同样是 (data_off<<3)|kind，指向 const
        // 数据内的 4B 槽（vtable）。与 code 同样校验 kind/边界。
        if (name == "const") {
            for (std::uint32_t i = 0; i < count; ++i) {
                const std::uint32_t value =
                    read_u32(owned, offset + kRecordHeaderSize + i * 4);
                LinkImageFixup fixup;
                fixup.code_offset = value >> 3;
                fixup.kind = static_cast<std::uint8_t>(value & 7);
                if (fixup.kind > 3 || fixup.code_offset + 4 > size) {
                    return common::Status::failure(
                        "link-image: 非法 const fixup 0x" +
                        std::to_string(value));
                }
                summary.const_fixups.push_back(fixup);
            }
        }
        if (name == "export") {
            std::size_t cursor = data_offset;
            while (cursor + 4 <= data_offset + size) {
                if (read_u32(owned, cursor) == 0) break;
                const std::size_t start = cursor;
                while (cursor < data_offset + size && owned[cursor] != 0) {
                    ++cursor;
                }
                if (cursor + 4 >= data_offset + size) break;
                LinkImageExport export_info;
                std::string_view text(
                    reinterpret_cast<const char*>(owned.data() + start),
                    cursor - start);
                const std::size_t at = text.find('@');
                if (at == std::string_view::npos) {
                    export_info.name = std::string(text);
                } else {
                    const std::string_view gbk_name = text.substr(0, at);
                    auto converted = common::gbk_to_utf8(gbk_name);
                    export_info.name = converted.ok()
                                           ? converted.value()
                                           : std::string(gbk_name);
                    export_info.guid = std::string(text.substr(at + 1));
                }
                ++cursor;  // NUL
                export_info.entry = read_u32(owned, cursor);
                cursor += 4;
                summary.exports.push_back(std::move(export_info));
            }
        }
        offset = next;
    }
    if (summary.code_record == kNoOffset) {
        return common::Status::failure("link-image: 缺少 code 记录");
    }
    return summary;
}

std::string format_link_image_dump(const LinkImageSummary& summary) {
    std::string text;
    text.reserve(1024);
    const auto hex = [](std::uint32_t value) {
        static constexpr char kHex[] = "0123456789ABCDEF";
        std::string out = "0x";
        bool started = false;
        for (int shift = 28; shift >= 0; shift -= 4) {
            const unsigned nibble =
                (value >> static_cast<unsigned>(shift)) & 0xFu;
            if (nibble != 0 || started || shift == 0) {
                out.push_back(kHex[nibble]);
                started = true;
            }
        }
        return out;
    };
    text += "link-image: bytes=" + std::to_string(summary.size) +
            " records=" + std::to_string(summary.records.size()) + "\n";
    text += "  header: first=" + hex(summary.first_record) +
            " flags=" + hex(summary.flags) +
            " imports=" + std::to_string(summary.import_count) +
            " entry=" + hex(summary.entry) +
            " const=" + hex(summary.const_record) +
            " form=" + hex(summary.form_record) +
            " help=" + hex(summary.help_record) +
            " code=" + hex(summary.code_record) +
            " var=" + hex(summary.var_record) +
            " export=" + hex(summary.export_record) +
            " import=" + hex(summary.import_record) +
            " reloc1=" + hex(summary.reloc1_record) + "\n";
    if (!summary.epk_import_sites.empty()) {
        text += "  import: sites=" +
                std::to_string(summary.epk_import_sites.size()) +
                " keys=" + std::to_string(summary.epk_import_keys.size()) +
                "\n";
    }
    for (const LinkImageRecordInfo& record : summary.records) {
        text += "  [" + record.name + "] rec=" + hex(record.offset) +
                " hsz=" + hex(record.header_size) +
                " flag=" + std::to_string(record.flag) +
                " size=" + hex(record.data_size) +
                " data=" + hex(record.data_offset) +
                " n=" + std::to_string(record.table_count) + "\n";
    }
    std::size_t kinds[4] = {0, 0, 0, 0};
    for (const LinkImageFixup& fixup : summary.fixups) {
        if (fixup.kind < 4) ++kinds[fixup.kind];
    }
    text += "  code: fixups=" + std::to_string(summary.fixups.size()) +
            " kind0=" + std::to_string(kinds[0]) +
            " kind1=" + std::to_string(kinds[1]) +
            " kind2=" + std::to_string(kinds[2]) +
            " kind3=" + std::to_string(kinds[3]) +
            " startup=" + hex(summary.startup_offset) +
            " init=" +
            (summary.init_fragment_offset == kNoOffset
                 ? std::string("none")
                 : hex(summary.init_fragment_offset) + "/" +
                       std::to_string(summary.init_fragment_size)) +
            " cleanup=" +
            (summary.cleanup_fragment_offset == kNoOffset
                 ? std::string("none")
                 : hex(summary.cleanup_fragment_offset) + "/" +
                       std::to_string(summary.cleanup_fragment_size)) +
            " var_size=" + std::to_string(summary.var_size) + "\n";
    if (!summary.const_fixups.empty()) {
        std::size_t const_kinds[4] = {0, 0, 0, 0};
        for (const LinkImageFixup& fixup : summary.const_fixups) {
            if (fixup.kind < 4) ++const_kinds[fixup.kind];
        }
        text += "  const: fixups=" +
                std::to_string(summary.const_fixups.size()) +
                " kind0=" + std::to_string(const_kinds[0]) +
                " kind1=" + std::to_string(const_kinds[1]) +
                " kind2=" + std::to_string(const_kinds[2]) +
                " kind3=" + std::to_string(const_kinds[3]) + "\n";
    }
    for (const LinkImageExport& export_info : summary.exports) {
        text += "  export: " + export_info.name + "@" + export_info.guid +
                " entry=" + hex(export_info.entry) + "\n";
    }
    for (const std::string& library : summary.libraries) {
        text += "  library: " + library + "\n";
    }
    for (const std::string& symbol : summary.unresolved_symbols) {
        text += "  unresolved: " + symbol + "\n";
    }
    for (const std::string& warning : summary.warnings) {
        text += "  warning: " + warning + "\n";
    }
    return text;
}

}  // namespace ecxx::codegen
