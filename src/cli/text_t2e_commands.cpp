#include "cli/cli_internal.h"

#include "cli/cli_json.h"
#include "cli/text_commands_internal.h"
#include "common/encoding.h"
#include "text/gbk_text_check.h"
#include "text/text_code_rewrite.h"

#include <algorithm>
#include <cstring>
#include <optional>
#include <unordered_map>

namespace ecxx::cli {


// ---------- t2e：文本工程 → 完整 .e（W27d2） ----------

struct TxtConfigExtras {
    int language = 1;
    int inner_type = 1;
    int system_major = 5;
    int system_minor = 6;
    std::uint32_t program_head0 = 0;
    std::vector<std::uint8_t> user_tail;
    std::vector<std::uint8_t> system_rest;
    // `_e2t模式:"0xE"`：严格回环（C9-6a S1）。
    bool strict = false;
    // 配置对象形式的支持库（GUID/版本/名称/三上限）；缺项回退本机元数据。
    std::vector<writer::SupportLibraryDescriptor> support_libraries;
    // `保真` 原样携带段。
    writer::FromTxtFaithful faithful;
    bool has_faithful = false;
    // `保真.程序表`：TAG 顺序/第二列/记录长度（S2）。
    writer::ProgramTableSet program_tables;
    bool has_program_tables = false;
    // 支持库名串后的 2×u32 与 extension 区。
    std::array<std::uint32_t, 2> library_tail{};
    std::vector<std::uint8_t> extension;
};


std::vector<std::uint8_t> parse_hex_bytes(std::string_view text) {
    std::vector<std::uint8_t> bytes;
    int high = -1;
    for (const char character : text) {
        int value = -1;
        if (character >= '0' && character <= '9') {
            value = character - '0';
        } else if (character >= 'a' && character <= 'f') {
            value = character - 'a' + 10;
        } else if (character >= 'A' && character <= 'F') {
            value = character - 'A' + 10;
        }
        if (value < 0) continue;
        if (high < 0) {
            high = value;
        } else {
            bytes.push_back(static_cast<std::uint8_t>((high << 4) | value));
            high = -1;
        }
    }
    return bytes;
}


// ---------- 0x0E 分组段（FromTxt 生成） ----------
// 文本工程用 `代码/<子目录>/...` 组织程序集；ECL 的 0x0E 记录为：
//   [u32 组数][u32 0] + 组记录
//   组记录 = [组号][父组号][lenstr 单级组名][u32 4n][工程项 TAG × n]
//   非末组后另加 u32 0
// 组名是单级目录名，层级由父组号表达（官方样本 样本4.e：组1 `a` parent=0，
// 组2 `b` parent=1 即 `a/b`）。每个 `代码/` 下的目录（含仅作为父目录出现、
// 自身无直接程序集的目录）写一条组；`代码/` 根下的程序集不分组。
// 组号按完整路径字典序分配（父路径前缀必先于子路径，父组号已定义）。
struct TxtGroupSegment {
    std::vector<std::uint8_t> bytes;
    std::size_t groups = 0;
    std::size_t assemblies = 0;  // 组内 TAG 总数（程序集 + 窗口对象）
};


void append_u32(std::vector<std::uint8_t>& bytes, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) {
        bytes.push_back(static_cast<std::uint8_t>((value >> (8 * i)) & 0xFFu));
    }
}


void append_lenstr(std::vector<std::uint8_t>& bytes, std::string_view text) {
    std::string payload;
    auto gbk = common::utf8_to_gbk(text);
    if (gbk.ok()) {
        payload = gbk.take();
    } else {
        payload.assign(text);
    }
    append_u32(bytes, static_cast<std::uint32_t>(payload.size()));
    bytes.insert(bytes.end(), payload.begin(), payload.end());
}


TxtGroupSegment build_txt_group_segment(const ast::Program& program,
                                        const model::WindowSet& window_set) {
    // 分组键 = `代码/` 下的**完整相对目录**（`/` 分隔）。目录树写成
    // parent 链：组名只存最后一级目录名，父目录缺直接程序集时也写空 TAG 组，
    // 保证父组号存在。目录按完整路径字典序编号（父路径是子路径前缀，
    // 必然先排序，父组号已分配）。`代码/` 根下程序集不分组。
    //
    // 窗口程序集（0x19）与其窗口对象（0x52）同属一个 IDE 目录：ECL 样本
    // 的组内 TAG 先列程序集、后列窗口对象（bigproj1：4×0x19 + 4×0x52）。
    std::unordered_map<std::uint32_t, std::uint32_t> object_by_assembly;
    for (const model::WindowModel& window : window_set.windows) {
        if (window.asm_tag != 0 && window.object_tag != 0) {
            object_by_assembly.emplace(window.asm_tag, window.object_tag);
        }
    }
    struct Node {
        std::string path;        // 完整相对目录（`/` 分隔）
        std::string name;        // 最后一级目录名（GBK 编码时写入）
        std::uint32_t parent_id = 0;
        std::vector<std::uint32_t> tags;  // 直接程序集 + 窗口对象
    };
    std::unordered_map<std::string, std::size_t> index_by_path;
    std::vector<Node> nodes;
    // 确保目录及其所有祖先各有一条组记录。
    const auto ensure_directory = [&](const std::string& path) {
        std::size_t start = 0;
        while (true) {
            const std::size_t slash = path.find('/', start);
            const std::string prefix =
                slash == std::string::npos ? path : path.substr(0, slash);
            if (!prefix.empty() &&
                index_by_path.find(prefix) == index_by_path.end()) {
                Node node;
                node.path = prefix;
                const std::size_t last = prefix.rfind('/');
                node.name = last == std::string::npos ? prefix
                                                      : prefix.substr(last + 1);
                index_by_path.emplace(prefix, nodes.size());
                nodes.push_back(std::move(node));
            }
            if (slash == std::string::npos) break;
            start = slash + 1;
        }
    };
    for (const ast::Assembly& assembly : program.assemblies) {
        if (assembly.tag == 0 || assembly.loc.file_id == 0) continue;
        std::string relative(ast::string_at(program, assembly.loc.file_id));
        for (char& ch : relative) {
            if (ch == '\\') ch = '/';
        }
        if (relative.rfind("代码/", 0) != 0) continue;
        const std::string rest = relative.substr(std::strlen("代码/"));
        const std::size_t slash = rest.rfind('/');
        if (slash == std::string::npos || slash == 0) continue;  // 根目录
        const std::string directory = rest.substr(0, slash);
        ensure_directory(directory);
        Node& node = nodes[index_by_path[directory]];
        if (std::find(node.tags.begin(), node.tags.end(), assembly.tag) ==
            node.tags.end()) {
            node.tags.push_back(assembly.tag);
        }
    }
    TxtGroupSegment result;
    if (nodes.empty()) return result;
    std::vector<std::string> order;
    order.reserve(nodes.size());
    for (const Node& node : nodes) order.push_back(node.path);
    std::sort(order.begin(), order.end());
    // 组号 = 字典序位置 + 1；父路径是子路径前缀且更短，必然先排序。
    std::unordered_map<std::string, std::uint32_t> id_by_path;
    id_by_path.reserve(order.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        id_by_path.emplace(order[i], static_cast<std::uint32_t>(i + 1));
    }
    for (std::size_t i = 0; i < order.size(); ++i) {
        Node& node = nodes[index_by_path[order[i]]];
        node.parent_id = 0;  // 默认顶层
        const std::size_t slash = order[i].rfind('/');
        if (slash == std::string::npos) continue;
        const auto parent = id_by_path.find(order[i].substr(0, slash));
        if (parent != id_by_path.end()) node.parent_id = parent->second;
    }
    result.groups = order.size();
    append_u32(result.bytes, static_cast<std::uint32_t>(order.size()));
    append_u32(result.bytes, 0);  // 当前组号（样本恒 0）
    for (std::size_t i = 0; i < order.size(); ++i) {
        const Node& node = nodes[index_by_path[order[i]]];
        // 组内 TAG 先直接程序集，再其窗口对象；无直接程序集的父目录为空组。
        std::vector<std::uint32_t> tags = node.tags;
        for (const std::uint32_t assembly_tag : node.tags) {
            const auto found = object_by_assembly.find(assembly_tag);
            if (found == object_by_assembly.end()) continue;
            if (std::find(tags.begin(), tags.end(), found->second) ==
                tags.end()) {
                tags.push_back(found->second);
            }
        }
        append_u32(result.bytes, static_cast<std::uint32_t>(i + 1));  // 组号
        append_u32(result.bytes, node.parent_id);                     // 父组号
        append_lenstr(result.bytes, node.name);
        append_u32(result.bytes, static_cast<std::uint32_t>(tags.size() * 4));
        for (const std::uint32_t tag : tags) append_u32(result.bytes, tag);
        result.assemblies += tags.size();
        if (i + 1 < order.size()) append_u32(result.bytes, 0);  // 非末组尾字段
    }
    return result;
}


TxtConfigExtras read_txt_config_extras(std::string_view project_dir) {
    TxtConfigExtras extras;
    const std::string path =
        common::path_join(project_dir, "配置.config.json");
    if (!common::path_exists(path)) return extras;
    auto bytes = common::read_all(path);
    if (!bytes.ok()) return extras;
    std::string_view text(
        reinterpret_cast<const char*>(bytes.value().data()),
        bytes.value().size());
    if (text.size() >= 3 && static_cast<std::uint8_t>(text[0]) == 0xEF &&
        static_cast<std::uint8_t>(text[1]) == 0xBB &&
        static_cast<std::uint8_t>(text[2]) == 0xBF) {
        text.remove_prefix(3);
    }
    auto parsed = common::json::parse(text);
    if (!parsed.ok() || !parsed.value().is_object()) return extras;
    const common::json::Value& config = parsed.value();
    if (const auto* value = config.find("语言");
        value != nullptr && value->is_number()) {
        extras.language = static_cast<int>(value->as_int64());
    }
    if (const auto* value = config.find("内部程序类型");
        value != nullptr && value->is_number()) {
        extras.inner_type = static_cast<int>(value->as_int64());
    }
    if (const auto* value = config.find("系统版本");
        value != nullptr && value->is_object()) {
        if (const auto* major = value->find("主版本");
            major != nullptr && major->is_number()) {
            extras.system_major = static_cast<int>(major->as_int64());
        }
        if (const auto* minor = value->find("次版本");
            minor != nullptr && minor->is_number()) {
            extras.system_minor = static_cast<int>(minor->as_int64());
        }
    }
    if (const auto* value = config.find("程序段头");
        value != nullptr && value->is_string()) {
        const std::vector<std::uint8_t> bytes =
            parse_hex_bytes(value->as_string());
        for (std::size_t i = 0; i < 4; ++i) {
            const std::uint32_t byte =
                i < bytes.size() ? bytes[i] : 0;
            extras.program_head0 |= byte << (8 * i);
        }
    }
    if (const auto* value = config.find("用户段尾");
        value != nullptr && value->is_string()) {
        extras.user_tail = parse_hex_bytes(value->as_string());
    }
    if (const auto* value = config.find("系统段尾");
        value != nullptr && value->is_string()) {
        extras.system_rest = parse_hex_bytes(value->as_string());
    }
    if (const auto* value = config.find("_e2t模式");
        value != nullptr && value->is_string() &&
        value->as_string() == "0xE") {
        extras.strict = true;
    }
    // 支持库对象：GUID/版本/名称/三上限。字符串项仍走本机元数据。
    if (const auto* value = config.find("支持库");
        value != nullptr && value->is_array()) {
        for (const common::json::Value& item : value->items()) {
            if (!item.is_object()) continue;
            writer::SupportLibraryDescriptor descriptor;
            const auto string_field = [&item](const char* key) {
                const common::json::Value* found = item.find(key);
                return found != nullptr && found->is_string()
                           ? found->as_string()
                           : std::string();
            };
            descriptor.short_name = string_field("短名");
            descriptor.display_name = string_field("名称");
            descriptor.guid = string_field("唯一标识");
            if (const auto* version = item.find("版本");
                version != nullptr && version->is_object()) {
                if (const auto* major = version->find("主版本");
                    major != nullptr && major->is_number()) {
                    descriptor.major =
                        std::to_string(major->as_int64());
                }
                if (const auto* minor = version->find("次版本");
                    minor != nullptr && minor->is_number()) {
                    descriptor.minor =
                        std::to_string(minor->as_int64());
                }
            }
            if (const auto* limit = item.find("命令数");
                limit != nullptr && limit->is_number()) {
                descriptor.command_count_limit =
                    static_cast<std::uint32_t>(limit->as_int64());
            }
            if (const auto* limit = item.find("最大对象引用");
                limit != nullptr && limit->is_number()) {
                descriptor.object_ref_limit =
                    static_cast<std::uint16_t>(limit->as_int64());
            }
            if (const auto* limit = item.find("最大常量引用");
                limit != nullptr && limit->is_number()) {
                descriptor.constant_ref_limit =
                    static_cast<std::uint16_t>(limit->as_int64());
            }
            if (!descriptor.short_name.empty()) {
                extras.support_libraries.push_back(std::move(descriptor));
            }
        }
    }
    // `保真`：可选 hex 原始段。只由 `e2t --strict` 写出。
    if (const auto* faithful = config.find("保真");
        faithful != nullptr && faithful->is_object()) {
        extras.has_faithful = true;
        const auto hex_field = [faithful](const char* key,
                                          std::vector<std::uint8_t>& out) {
            const common::json::Value* value = faithful->find(key);
            if (value == nullptr || !value->is_string()) return;
            out = parse_hex_bytes(value->as_string());
        };
        hex_field("符号名段", extras.faithful.symbol_names);
        hex_field("编辑信息段", extras.faithful.edit_info);
        hex_field("公开动作段", extras.faithful.public_actions);
        hex_field("分组段", extras.faithful.groups);
        if (const auto* name = faithful->find("分组段名");
            name != nullptr && name->is_string()) {
            const std::vector<std::uint8_t> bytes =
                parse_hex_bytes(name->as_string());
            if (bytes.size() == extras.faithful.group_name.size()) {
                std::memcpy(extras.faithful.group_name.data(), bytes.data(),
                            bytes.size());
                extras.faithful.has_group_header = true;
            }
        }
        if (const auto* check = faithful->find("分组段头校验");
            check != nullptr && check->is_string()) {
            const std::vector<std::uint8_t> bytes =
                parse_hex_bytes(check->as_string());
            if (bytes.size() == 4) {
                std::uint32_t value = 0;
                for (std::size_t i = 0; i < 4; ++i) {
                    value |= static_cast<std::uint32_t>(bytes[i]) << (8 * i);
                }
                extras.faithful.group_header_check = value;
            }
        }
        hex_field("易包信息段", extras.faithful.epkg_info);
        hex_field("事件段", extras.faithful.events);
        hex_field("程序段尾", extras.faithful.program_tail);
        hex_field("扩展区", extras.extension);
        if (const auto* tail = faithful->find("支持库尾");
            tail != nullptr && tail->is_string()) {
            const std::vector<std::uint8_t> bytes =
                parse_hex_bytes(tail->as_string());
            for (std::size_t i = 0; i < 2; ++i) {
                std::uint32_t value = 0;
                for (std::size_t b = 0; b < 4; ++b) {
                    const std::size_t index = i * 4 + b;
                    if (index < bytes.size()) {
                        value |= static_cast<std::uint32_t>(bytes[index])
                                 << (8 * b);
                    }
                }
                extras.library_tail[i] = value;
            }
        }
        if (const auto* order = faithful->find("程序集顺序");
            order != nullptr && order->is_array()) {
            for (const common::json::Value& item : order->items()) {
                if (item.is_string()) {
                    extras.faithful.assembly_order.push_back(item.as_string());
                }
            }
        }
        // 程序表：程序集/方法/类型/DLL 的 TAG 顺序、第二列与记录长度。
        if (const auto* tables = faithful->find("程序表");
            tables != nullptr && tables->is_object()) {
            extras.has_program_tables = true;
            const auto read_table = [](const common::json::Value& object,
                                       writer::ProgramTableFidelity& out) {
                const auto read_u32_list =
                    [](const common::json::Value* list, bool hex,
                       std::vector<std::uint32_t>& values) {
                        if (list == nullptr || !list->is_array()) return;
                        values.reserve(list->items().size());
                        for (const common::json::Value& item :
                             list->items()) {
                            if (hex && item.is_string()) {
                                std::uint32_t value = 0;
                                for (const char c : item.as_string()) {
                                    int digit = -1;
                                    if (c >= '0' && c <= '9') {
                                        digit = c - '0';
                                    } else if (c >= 'a' && c <= 'f') {
                                        digit = c - 'a' + 10;
                                    } else if (c >= 'A' && c <= 'F') {
                                        digit = c - 'A' + 10;
                                    }
                                    if (digit < 0) continue;
                                    value = (value << 4) |
                                            static_cast<std::uint32_t>(digit);
                                }
                                values.push_back(value);
                            } else if (!hex && item.is_number()) {
                                values.push_back(static_cast<std::uint32_t>(
                                    item.as_int64()));
                            }
                        }
                    };
                read_u32_list(object.find("TAG"), true, out.tags);
                read_u32_list(object.find("偏移列"), false, out.offsets);
                read_u32_list(object.find("记录长度"), false, out.lengths);
                if (const common::json::Value* rows =
                        object.find("方法TAG");
                    rows != nullptr && rows->is_array()) {
                    out.child_tags.reserve(rows->items().size());
                    for (const common::json::Value& row : rows->items()) {
                        std::vector<std::uint32_t> list;
                        read_u32_list(&row, true, list);
                        out.child_tags.push_back(std::move(list));
                    }
                }
            };
            if (const auto* item = tables->find("程序集")) {
                if (item->is_object()) {
                    read_table(*item, extras.program_tables.assemblies);
                }
            }
            if (const auto* item = tables->find("方法")) {
                if (item->is_object()) {
                    read_table(*item, extras.program_tables.methods);
                }
            }
            if (const auto* item = tables->find("类型")) {
                if (item->is_object()) {
                    read_table(*item, extras.program_tables.types);
                }
            }
            if (const auto* item = tables->find("DLL")) {
                if (item->is_object()) {
                    read_table(*item, extras.program_tables.dlls);
                }
            }
        }
    }
    return extras;
}


std::vector<writer::SupportLibraryDescriptor> load_support_libraries(
    const std::vector<std::string>& names, std::string_view project_dir,
    std::ostream& err) {
    std::vector<writer::SupportLibraryDescriptor> libraries;
    libraries.reserve(names.size());
    for (const std::string& name : names) {
        writer::SupportLibraryDescriptor descriptor;
        descriptor.short_name = name;
        libmeta::LoadOptions options;
        options.project_dir = std::string(project_dir);
        auto loaded = libmeta::load_library(name, options);
        if (!loaded.ok()) {
            err << "t2e: warning: 支持库元数据加载失败 " << name << ": "
                << loaded.status().to_string() << "\n";
        } else {
            const libmeta::LibraryInfo& info = *loaded.value();
            descriptor.guid = info.guid;
            descriptor.major = std::to_string(info.major_version);
            descriptor.minor = std::to_string(info.minor_version);
            descriptor.display_name = info.name;
        }
        libraries.push_back(std::move(descriptor));
    }
    return libraries;
}


struct EtagsBuildResult {
    std::string json;
    std::size_t count = 0;
};


EtagsBuildResult build_etags_json(const ast::Program& program) {
    struct Entry {
        std::uint32_t tag = 0;
        const char* kind = "";
        ast::StringId name = 0;
        ast::SourceLoc loc;
    };
    std::vector<Entry> entries;
    entries.reserve(program.consts.size() + program.vars.size() +
                    program.types.size() + program.dlls.size() +
                    program.assemblies.size() + program.methods.size());
    for (const ast::ConstDecl& decl : program.consts) {
        entries.push_back({decl.tag, "constant", decl.name, decl.loc});
    }
    for (std::size_t i = 0; i < program.vars.size(); ++i) {
        const ast::VarDecl& decl = program.vars[i];
        const bool global =
            i >= program.globals.begin &&
            i < static_cast<std::size_t>(program.globals.begin) +
                    program.globals.count;
        entries.push_back({decl.tag, global ? "global" : "variable",
                           decl.name, decl.loc});
    }
    for (const ast::TypeDecl& decl : program.types) {
        entries.push_back({decl.tag, "type", decl.name, decl.loc});
    }
    for (const ast::DllDecl& decl : program.dlls) {
        entries.push_back({decl.tag, "dll", decl.name, decl.loc});
    }
    for (const ast::Assembly& assembly : program.assemblies) {
        entries.push_back({assembly.tag, "assembly", assembly.name,
                           assembly.loc});
    }
    for (const ast::Method& method : program.methods) {
        entries.push_back({method.tag, "method", method.name, method.loc});
    }
    std::sort(entries.begin(), entries.end(),
              [](const Entry& left, const Entry& right) {
                  return left.tag < right.tag;
              });

    // P6：直接流式写出与 `json::serialize(root, 2)` 逐字节相同的文本，
    // 不再为每个 TAG 构造 6 字段的 Value 对象（大工程 1.2 万条）。
    // 格式保持不变：缩进 2、键序 kind/name/file/line/column/offset、
    // 字符串转义沿用 json::escape、整数用十进制、末条无逗号。
    EtagsBuildResult result;
    // 按条目粗略预留（固定字段约 150B + 名字/文件名长度）。
    result.json.reserve(entries.size() * 160 + 64);
    std::unordered_set<std::uint32_t> seen;
    seen.reserve(entries.size() * 2 + 1);
    std::string& out = result.json;
    out += '{';
    bool first = true;
    const auto append_escaped = [&out](std::string_view text) {
        out += common::json::escape(text);
    };
    for (const Entry& entry : entries) {
        if (entry.tag == 0 || !seen.insert(entry.tag).second) continue;
        if (first) {
            out += '\n';
            first = false;
        } else {
            out += ",\n";
        }
        out += "  ";
        append_escaped(hex_u32(entry.tag));
        out += ": {\n    \"kind\": ";
        append_escaped(entry.kind);
        out += ",\n    \"name\": ";
        append_escaped(ast::string_at(program, entry.name));
        const std::string_view file =
            entry.loc.file_id != 0
                ? ast::string_at(program, entry.loc.file_id)
                : std::string_view();
        out += ",\n    \"file\": ";
        append_escaped(file);
        out += ",\n    \"line\": ";
        out += std::to_string(entry.loc.line);
        out += ",\n    \"column\": ";
        out += std::to_string(entry.loc.column);
        out += ",\n    \"offset\": ";
        out += std::to_string(entry.loc.byte_offset);
        out += "\n  }";
        ++result.count;
    }
    if (!first) out += '\n';
    out += '}';
    return result;
}


std::size_t count_project_files(std::string_view project_dir) {
    auto wide = common::utf8_to_wide(project_dir);
    if (!wide.ok()) return 0;
    std::error_code error;
    std::filesystem::recursive_directory_iterator iterator(
        std::filesystem::path(wide.value()), error);
    const std::filesystem::recursive_directory_iterator end;
    std::size_t count = 0;
    while (!error && iterator != end) {
        if (iterator->is_regular_file(error)) ++count;
        iterator.increment(error);
    }
    return count;
}


// t2e 阶段计时（--stats 时输出到 stderr）；不参与正常 stdout。
struct T2eStageTimer {
    std::vector<std::pair<const char*, double>> stages;
    std::chrono::steady_clock::time_point last =
        std::chrono::steady_clock::now();

    void mark(const char* name) {
        const auto now = std::chrono::steady_clock::now();
        stages.emplace_back(
            name,
            std::chrono::duration<double, std::milli>(now - last).count());
        last = now;
    }
    void print(std::ostream& err) const {
        err << "t2e: stats:";
        for (const auto& stage : stages) {
            err << " " << stage.first << "=" << std::fixed
                << std::setprecision(3) << stage.second << "ms";
        }
        err << "\n";
    }
};


// t2e 警告输出汇聚：默认只写前 N 条，其余只计数；--verbose-warnings 全量。
// 只改变输出量，不改变诊断生成/退出码语义。
class T2eWarningSink {
public:
    static constexpr std::size_t kDefaultLimit = 50;

    T2eWarningSink(std::ostream& err, bool verbose)
        : err_(err), verbose_(verbose) {}

    bool wants_line() const { return verbose_ || shown_ < kDefaultLimit; }

    void emit(std::string line) {
        ++total_;
        if (wants_line()) {
            err_ << line << '\n';
            ++shown_;
        } else {
            ++omitted_;
        }
    }

    // 已达上限且非 verbose：不构造行文本，只计数。
    void skip() {
        ++total_;
        ++omitted_;
    }

    void finish() {
        if (omitted_ != 0) {
            err_ << "t2e: warning: 共 " << total_ << " 条，已省略 "
                 << omitted_ << " 条（--verbose-warnings 查看全部）\n";
        }
    }

private:
    std::ostream& err_;
    bool verbose_;
    std::size_t total_ = 0;
    std::size_t shown_ = 0;
    std::size_t omitted_ = 0;
};


// t2e 0x0C 模块记录：读取 `.ec` 的 Windows 文件大小与 FILETIME
//（100ns since 1601-01-01 UTC）。读取失败必须由调用方告警，不能静默写 0。
common::Status read_module_file_stamp(std::string_view path,
                                      std::uint32_t* file_size,
                                      std::uint64_t* file_time) {
    auto wide = common::utf8_to_wide(path);
    if (!wide.ok()) return wide.status();
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (GetFileAttributesExW(wide.value().c_str(), GetFileExInfoStandard,
                             &info) == 0) {
        return common::Status::failure("GetFileAttributesExW 失败");
    }
    if (info.nFileSizeHigh != 0) {
        return common::Status::failure("模块文件超过 4GB");
    }
    *file_size = info.nFileSizeLow;
    *file_time =
        (static_cast<std::uint64_t>(info.ftLastWriteTime.dwHighDateTime)
         << 32) |
        static_cast<std::uint64_t>(info.ftLastWriteTime.dwLowDateTime);
    return {};
}


// t2e 0x0C 模块路径：模块位于工程目录内时写相对路径（可复现，IDE 也接受
// 相对 .ec 路径），否则写绝对路径。研究 §3.3：IDE 存实际路径，t2e 不应
// 依赖调用方当前目录。
std::string module_record_path(std::string_view path,
                               std::string_view project_dir) {
    const std::string fallback(path);
    auto module_wide = common::utf8_to_wide(path);
    auto project_wide = common::utf8_to_wide(project_dir);
    if (!module_wide.ok() || !project_wide.ok()) return fallback;
    std::error_code module_error;
    const std::filesystem::path module_abs =
        std::filesystem::absolute(std::filesystem::path(module_wide.value()),
                                  module_error);
    if (module_error) return fallback;
    std::error_code project_error;
    const std::filesystem::path project_abs =
        std::filesystem::absolute(std::filesystem::path(project_wide.value()),
                                  project_error);
    if (!project_error) {
        const std::filesystem::path relative =
            module_abs.lexically_relative(project_abs);
        const std::wstring& native = relative.native();
        if (!relative.empty() && !relative.is_absolute() &&
            native.rfind(L"..", 0) != 0) {
            auto utf8 = common::wide_to_utf8(native);
            if (utf8.ok()) {
                std::string text = utf8.take();
                for (char& ch : text) {
                    if (ch == '/') ch = '\\';
                }
                return text;
            }
        }
    }
    auto absolute_utf8 = common::wide_to_utf8(module_abs.native());
    return absolute_utf8.ok() ? absolute_utf8.take() : fallback;
}


// R30-R4 T1：绝对路径判定（盘符或 UNC），用于“源绝对路径已失效”诊断。
bool txt_path_is_absolute(std::string_view path) {
    if (path.size() >= 2 && path[1] == ':') return true;
    return path.size() >= 2 &&
           ((path[0] == '\\' && path[1] == '\\') ||
            (path[0] == '/' && path[1] == '/'));
}


// t2e --module-decls：把无法解析的自身代码行（e2txt 的
// `<?未知名称:支持库不存在?>`、`[TAG:]`/`##TAG:` 反编译缺口、错误恢复
// RawStmt）替换为空语句。ECL 对这些文本行没有定义行为，模块重建时保留
// 会让 IDE 打开阶段退化；替换后产物仍是合法易代码（空操作），并汇总
// 一条明确诊断，不静默丢字节。
std::size_t sanitize_disguised_statements(ast::Program& program) {
    std::size_t removed = 0;
    for (ast::Stmt& stmt : program.arena.stmts) {
        if (stmt.kind != ast::StmtKind::TextCode &&
            stmt.kind != ast::StmtKind::RawStmt) {
            continue;
        }
        stmt.kind = ast::StmtKind::Empty;
        stmt.kids = {0, 0};
        stmt.blob = {0, 0};
        stmt.text = 0;
        stmt.extra = 0;
        stmt.ref = 0;
        stmt.expr_a = 0;
        stmt.expr_b = 0;
        ++removed;
    }
    return removed;
}


// R10-5：0x0C 只登记 ECL 导出符号空间（方法/全局/常量/DLL/类型/程序集），
// 不含成员 0x15/0x35 与参数 0x25。
bool is_module_declaration_space(std::uint32_t tag) {
    switch (tag >> 24) {
        case 0x04u:
        case 0x05u:
        case 0x09u:
        case 0x0Au:
        case 0x18u:
        case 0x28u:
        case 0x41u:
        case 0x49u:
            return true;
        default:
            return false;
    }
}


// 按模块平行向量收集声明节点 TAG，按 low24 排序后把同空间连续段合并成
// (首 TAG, count)（`0x28` 资源在前、`0x18` 常量紧随等）。节点数必须等于
// 区间 count 之和，否则 0x0C 与 AST 不一致（ECL 名称连接会静默失败）。
std::vector<writer::FromTxtModuleSpace> compute_text_module_spaces(
    const ast::Program& program, const text::ParseTxtProject& project,
    std::size_t module_one_based) {
    struct Item {
        std::uint32_t tag = 0;
        std::uint32_t low = 0;
    };
    std::vector<Item> items;
    const auto add = [&items](std::uint32_t tag) {
        if (tag == 0 || !is_module_declaration_space(tag)) return;
        items.push_back({tag, tag & 0xFFFFFFu});
    };
    const auto wanted = static_cast<std::uint16_t>(module_one_based);
    for (std::size_t i = 0; i < program.types.size(); ++i) {
        if (i < project.type_module.size() &&
            project.type_module[i] == wanted) {
            add(program.types[i].tag);
        }
    }
    for (std::size_t i = 0; i < program.consts.size(); ++i) {
        if (i < project.const_module.size() &&
            project.const_module[i] == wanted) {
            add(program.consts[i].tag);
        }
    }
    for (std::size_t i = 0; i < program.dlls.size(); ++i) {
        if (i < project.dll_module.size() &&
            project.dll_module[i] == wanted) {
            add(program.dlls[i].tag);
        }
    }
    for (std::uint32_t i = 0; i < program.globals.count; ++i) {
        if (i < project.global_module.size() &&
            project.global_module[i] == wanted) {
            add(program.vars[program.globals.begin + i].tag);
        }
    }
    for (std::size_t i = 0; i < program.assemblies.size(); ++i) {
        if (i < project.assembly_module.size() &&
            project.assembly_module[i] == wanted) {
            add(program.assemblies[i].tag);
        }
    }
    for (std::size_t i = 0; i < program.methods.size(); ++i) {
        if (i < project.method_module.size() &&
            project.method_module[i] == wanted) {
            add(program.methods[i].tag);
        }
    }
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
        if (a.low != b.low) return a.low < b.low;
        return a.tag < b.tag;
    });
    // 跨空间合并只允许 ECL 同组的空间：常量 0x18/0x28、类 0x49/平坦 0x09。
    // 不能把常量与程序集/方法混进同一条区间，否则 ECL 会按首 TAG 的空间
    // 解释整条区间，0x0C 的分类计数就错了。
    const auto same_group = [](std::uint32_t a, std::uint32_t b) {
        const auto space = [](std::uint32_t tag) { return tag >> 24; };
        const std::uint32_t left = space(a);
        const std::uint32_t right = space(b);
        if (left == right) return true;
        const auto is_const = [](std::uint32_t value) {
            return value == 0x18u || value == 0x28u;
        };
        if (is_const(left) && is_const(right)) return true;
        return (left == 0x49u && right == 0x09u) ||
               (left == 0x09u && right == 0x49u);
    };
    std::vector<writer::FromTxtModuleSpace> spaces;
    for (const Item& item : items) {
        if (!spaces.empty() && same_group(spaces.back().tag, item.tag) &&
            (spaces.back().tag & 0xFFFFFFu) + spaces.back().count ==
                item.low) {
            ++spaces.back().count;
            continue;
        }
        spaces.push_back({item.tag, 1});
    }
    return spaces;
}


// t2e 非严格：按裁剪后实际保留的模块公开声明符号重算 0x0C 区间。
// 同一空间内 low24 连续段合并为 (首 TAG, count)。0x09 平坦程序集
// （`__HIDDEN_TEMP_MOD__`）必须显式登记：ECL 消费者 `.e` 会给平坦模块
// 单独写 `0x09:<count>` 区间（`调用epk.e`、接单系统），不能只靠 0x04
// 方法区间覆盖（IDE 按 0x0C 判定程序集归属，见 t2e-module-inline-ide.md）。
std::vector<writer::FromTxtModuleSpace> compute_declaration_module_spaces(
    const bind::ModuleDeclarationSymbols& symbols) {
    struct Item {
        std::uint32_t tag = 0;
        std::uint32_t low = 0;
    };
    std::vector<Item> items;
    const auto add = [&items](std::uint32_t tag) {
        if (tag == 0) return;
        items.push_back({tag, tag & 0xFFFFFFu});
    };
    for (const std::uint32_t tag : symbols.methods) add(tag);
    for (const std::uint32_t tag : symbols.classes) add(tag);
    for (const std::uint32_t tag : symbols.windows) add(tag);
    for (const std::uint32_t tag : symbols.types) add(tag);
    for (const std::uint32_t tag : symbols.consts) add(tag);
    for (const std::uint32_t tag : symbols.dlls) add(tag);
    for (const std::uint32_t tag : symbols.globals) add(tag);
    // 0x09 平坦程序集：隐藏临时程序集本身，必须单独成段（与 0x04 方法区间
    // 互不包含，IDE 才能把它识别为导入模块程序集）。
    add(symbols.flat_assembly);
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
        if (a.low != b.low) return a.low < b.low;
        return a.tag < b.tag;
    });
    std::vector<writer::FromTxtModuleSpace> spaces;
    for (const Item& item : items) {
        if (!spaces.empty() && (spaces.back().tag >> 24) == (item.tag >> 24) &&
            (spaces.back().tag & 0xFFFFFFu) + spaces.back().count ==
                item.low) {
            ++spaces.back().count;
            continue;
        }
        spaces.push_back({item.tag, 1});
    }
    return spaces;
}


// 0x0B 公开动作记录统一先收集 (TAG, action)，按 TAG 升序去重后写出。
// 黄金消费者（test3/调用epk/接单）的模块程序集记录按 TAG 升序排列。
using PublicActionRecord = std::pair<std::uint32_t, std::uint32_t>;

void write_public_actions(std::vector<PublicActionRecord>& records,
                          std::vector<std::uint8_t>& actions) {
    std::sort(records.begin(), records.end(),
              [](const PublicActionRecord& a, const PublicActionRecord& b) {
                  return a.first < b.first;
              });
    std::uint32_t last = 0;
    for (const PublicActionRecord& record : records) {
        if (record.first == 0 || record.first == last) continue;
        last = record.first;
        for (int b = 0; b < 4; ++b) {
            actions.push_back(
                static_cast<std::uint8_t>((record.first >> (8 * b)) & 0xFFu));
        }
        for (int b = 0; b < 4; ++b) {
            actions.push_back(
                static_cast<std::uint8_t>((record.second >> (8 * b)) & 0xFFu));
        }
    }
}


// 0x0B：导入模块的公开程序集写 action=2。TAG 来源必须是模块导入/裁剪后
// 实际保留的声明结构（module_declarations 的 classes + flat_assembly），
// 不能用 `project.assembly_module` 平行向量（模块导入追加的程序集没有对应
// 项，会被误判成工程自身类）。含 `__HIDDEN_TEMP_MOD__`（0x09）。
void append_imported_module_public_actions(
    const bind::ModuleImportResult& imported,
    std::vector<PublicActionRecord>& records) {
    for (const bind::ModuleDeclarationSymbols& symbols :
         imported.module_declarations) {
        for (const std::uint32_t tag : symbols.classes) {
            records.emplace_back(tag, 2u);
        }
        if (symbols.flat_assembly != 0) {
            records.emplace_back(symbols.flat_assembly, 2u);
        }
    }
}


// --module-decls：工程自身 class 程序集 action=1；文本声明/ec_fallback 导入
// 的模块程序集 action=2。ec_fallback 的声明桩现在保留在 `.e` 里（不再 strip），
// 因此模块 class/flat 程序集必须写 action=2，否则 IDE 会把模块声明桩当成
// 工程自身项展开（t2e-module-inline-ide.md）。
void append_module_public_actions(
    const ast::Program& program, const text::ParseTxtProject& project,
    const bind::ModuleImportResult& imported,
    std::vector<PublicActionRecord>& records) {
    const std::unordered_set<std::uint32_t> imported_tags(
        imported.preserved_tags.begin(), imported.preserved_tags.end());
    for (std::size_t i = 0; i < program.assemblies.size(); ++i) {
        const std::uint32_t tag = program.assemblies[i].tag;
        if (tag == 0) continue;
        const std::uint32_t space = tag >> 24;
        if (imported_tags.find(tag) != imported_tags.end()) {
            // 导入模块的公开程序集（类 0x49 / 平坦 0x09）→ action=2。
            if (space == 0x49u || space == 0x09u) {
                records.emplace_back(tag, 2u);
            }
            continue;
        }
        const std::uint16_t module =
            i < project.assembly_module.size() ? project.assembly_module[i]
                                               : 0;
        if (module != 0) {
            records.emplace_back(tag, 2u);  // 文本声明模块程序集
            continue;
        }
        if (space == 0x49u) {
            records.emplace_back(tag, 1u);  // 工程自身类程序集
        }
    }
}


namespace {

int t2e_command_impl(CommandContext& context) {
    constexpr std::string_view kUsage =
        "t2e <project_dir> <out.e> [--stats] [--verbose-warnings]"
        " [--text-code] [--text-code-all] [--module-decls]"
        " [--tolerate-missing-resource] [--lossy-gbk] [--json]"
        " [--module-dir <dir>]...";
    bool stats_flag = false;
    bool verbose_warnings = false;
    bool text_code = false;
    bool text_code_all = false;
    bool module_decls = false;
    bool tolerate_missing_resource = false;
    bool lossy_gbk = false;
    bool want_module_dir = false;
    std::vector<std::string> module_dirs;
    std::vector<std::string> positional;
    positional.reserve(context.args.size());
    for (const std::string_view argument : context.args) {
        const ModuleDirParse module_dir = parse_module_dir_argument(
            argument, want_module_dir, module_dirs, context.err, "t2e", kUsage);
        if (module_dir == ModuleDirParse::kError) return 2;
        if (module_dir == ModuleDirParse::kConsumed) continue;
        if (argument == "--stats") {
            stats_flag = true;
        } else if (argument == "--verbose-warnings") {
            verbose_warnings = true;
        } else if (argument == "--text-code") {
            text_code = true;
        } else if (argument == "--text-code-all") {
            text_code = true;
            text_code_all = true;
        } else if (argument == "--module-decls") {
            module_decls = true;
        } else if (argument == "--tolerate-missing-resource") {
            tolerate_missing_resource = true;
        } else if (argument == "--lossy-gbk") {
            lossy_gbk = true;
        } else if (!argument.empty() && argument.front() == '-') {
            return report_unknown_option(context.err, "t2e", argument, kUsage);
        } else {
            positional.emplace_back(argument);
        }
    }
    if (want_module_dir) {
        return report_missing_module_dir_value(context.err, "t2e", kUsage);
    }
    if (positional.size() != 2) {
        const std::string_view names[] = {"<project_dir>", "<out.e>"};
        return report_positional_count(context.err, "t2e", kUsage, positional,
                                       names);
    }
    TxtBuildOptions options;
    options.stats = stats_flag;
    options.verbose_warnings = verbose_warnings;
    options.text_code = text_code;
    options.text_code_all = text_code_all;
    options.module_decls = module_decls;
    options.tolerate_missing_resource = tolerate_missing_resource;
    options.lossy_gbk = lossy_gbk;
    options.module_dirs = std::move(module_dirs);
    return build_txt_container(context, positional[0], positional[1], options);
}

}  // namespace

int t2e_command(CommandContext& context) {
    if (!has_json_flag(context.args)) return t2e_command_impl(context);
    std::vector<std::string_view> forwarded;
    strip_json_flag(context.args, forwarded);
    constexpr std::string_view kValueOptions[] = {"--module-dir"};
    const std::vector<std::string> positional =
        tool_json_positionals(forwarded, kValueOptions);
    ToolJsonRequest request;
    request.command = "t2e";
    if (!positional.empty()) request.input = positional[0];
    if (positional.size() >= 2) {
        request.output = positional[1];
        // t2e 成功时还会写 `<out.e>.etags.json` 边车。
        request.extra_outputs.push_back(positional[1] + ".etags.json");
    }
    return run_tool_json(context, forwarded, &t2e_command_impl,
                         std::move(request));
}


int build_txt_container(CommandContext& context, std::string_view project_dir_arg,
                        std::string_view output_arg,
                        const TxtBuildOptions& options) {
    const bool stats_flag = options.stats;
    const bool verbose_warnings = options.verbose_warnings;
    const bool module_decls = options.module_decls;
    // `--lossy-gbk`：本命令作用域内所有 UTF-8 → GBK 转换（解析期的
    // 文本代码行/窗口属性、写出期的备注/常量/声明名等）都替换为 '?'。
    std::optional<common::GbkLossyScope> lossy_scope;
    if (options.lossy_gbk) lossy_scope.emplace(true);
    const std::string project_dir(project_dir_arg);
    const std::string output_path(output_arg);
    T2eStageTimer stage_timer;

    text::ParseTxtOptions parse_options;
    // T12：t2e 按声明参数个数补空实参（16），与 ECL IDE 的保存形态一致。
    parse_options.fill_declared_args = true;
    // R10-5：声明模式把 `模块/**` 文本解析为声明节点（A1-A3）。
    parse_options.module_declarations = module_decls;
    // R30-R4 T2：--module-dir 透传给 parse_txt 的模块解析。
    parse_options.module_search_dirs = options.module_dirs;
    // 资源清单/文件缺失：默认硬错误；显式开关回到旧告警行为。
    parse_options.tolerate_missing_resource = options.tolerate_missing_resource;
    // R12：模块完整预载在 parse_txt 的 resolve_pending 之前完成（strict /
    // --module-decls 由 parse_txt 内部跳过，CLI 保留后置导入分支）。
    bind::BindOptions bind_options;
    bind_options.project_dir = project_dir;
    // t2e 非严格保持容错；`ec` 与 exe 同口径，模块缺失/多候选内容不同
    // 在导入阶段失败（rc=3）。
    bind::ModuleImportOptions module_options;
    module_options.search_dirs = options.module_dirs;
    module_options.missing_is_error = options.module_ec;
    module_options.ambiguous_is_error = options.module_ec;
    bind::ModuleImportResult module_import;
    bool preloaded = false;
    // 严格回环（S2）：配置里的 保真/程序表 与 tagmap 必须完整可回环，
    // 任何缺失/不匹配都明确失败，不静默回退。配置在 parse_txt 前读取，
    // 以便 `.ec` 模式能先拒绝与 `.ec` 生成语义冲突的严格配置。
    const TxtConfigExtras extras = read_txt_config_extras(project_dir);
    if (options.module_ec && extras.strict) {
        context.err << kProgramName << ": " << options.label
                    << ": 配置 `_e2t模式` 严格回环与 .ec 生成冲突"
                       "（严格模式按消费者声明桩写回）；请使用非严格配置\n";
        return 3;
    }
    parse_options.preload_modules =
        [&](ast::Program& program,
            const std::vector<text::ModuleSpec>& specs,
            std::string_view module_project_dir) {
            preloaded = true;
            return import_configured_modules(
                program, specs, module_project_dir, bind_options,
                &module_import, context.err, false, &module_options);
        };
    auto parsed = text::parse_txt(project_dir, parse_options);
    if (!parsed.ok()) {
        context.err << kProgramName << ": " << options.label << ": "
                    << parsed.status().to_string() << "\n";
        return 3;
    }
    text::ParseTxtProject& project = parsed.value();
    ast::Program& program = project.program;
    // 非严格 t2e：完整预载只用于名字/类型/成员绑定，写 `.e` 前必须把
    // 依赖模块实现裁剪成 ECL 消费者形态（公开声明桩 + 0x0C 记录）。
    // 易模块工程（程序类型 1000）例外：它编译出的 `.ec` 需要内嵌依赖
    // 模块的私有实现（ECL 模块源同样如此），否则依赖方法在运行期变成
    // 空桩（w6b_multi_module：B.ec 的 乙 → 甲）。
    const bool module_decl_output =
        !module_decls && !project.strict && !options.module_ec &&
        project.meta.program_type != 1000;
    if (!project.errors.empty()) {
        for (const std::string& error : project.errors) {
            context.err << kProgramName << ": " << options.label << ": " << error << "\n";
        }
        return 3;
    }
    // GBK 可表示性：文本工程的备注/字符串字面量/名称/窗口文本最终以
    // CP936 落盘。默认严格（rc=3，定位到第一个不可表示字符）；显式
    // `--lossy-gbk` 时仅告警并继续（上面已开启有损转换作用域）。
    if (!options.module_ec) {
        const text::GbkTextScan gbk_scan = text::scan_gbk_text(
            project.program, &project.window_set, &project.meta,
            &project.windows);
        if (!gbk_scan.empty() && !options.lossy_gbk) {
            std::size_t shown = 0;
            for (const text::GbkTextIssue& issue : gbk_scan.issues) {
                if (shown >= 5) break;
                context.err << kProgramName << ": " << options.label
                            << ": error[GBK_UNENCODABLE]: "
                            << text::format_gbk_issue_line(issue) << "\n";
                ++shown;
            }
            if (shown < gbk_scan.issues.size()) {
                context.err << kProgramName << ": " << options.label
                            << ": error: 另有 "
                            << (gbk_scan.issues.size() - shown)
                            << " 个文本字段含 GBK 无法表示的字符\n";
            }
            context.err << kProgramName << ": " << options.label
                        << ": error: 目标 .e 文本必须为 GBK；请改用 ASCII/"
                           "GBK 字符，或加 --lossy-gbk 将有损替换为 '?'"
                           "（字符串常量运行期文本会变）\n";
            return 3;
        }
        if (!gbk_scan.empty()) {
            text::print_gbk_lossy_warnings(context.err, options.label,
                                           gbk_scan, verbose_warnings);
        }
    }
    // `.ec` 易模块（B16-1）：必须是模块工程（严格配置已在 parse_txt 前
    // 拒绝）。
    if (options.module_ec && project.meta.program_type != 1000) {
        context.err << kProgramName << ": " << options.label
                    << ": 需要易模块工程（程序类型 1000），当前工程为 "
                    << project.meta.program_type << "\n";
        return 3;
    }
    // 入口规则：`ec`（易模块）必须以 `_启动子程序` 为唯一入口。
    if (options.module_ec) {
        const EntryValidation entry =
            validate_entry(program, false, true, &project.window_set, false);
        if (!entry.ok) {
            print_entry_validation(context.err, options.label, entry);
            return 3;
        }
    }
    // B101 D5：易模块工程（程序类型 1000）的公开方法体是 ECL 模块编译
    // 根（未被调用也要检查），`ec` 写侧据此发现 ECL 致命的数组命令错误。
    // t2e 容错路径（module_ec=false）不改变。
    bind_options.module_project = options.module_ec;
    if (extras.strict) {
        if (!extras.has_faithful) {
            context.err << kProgramName
                        << ": " << options.label << ": 严格回环：配置缺少 保真 段\n";
            return 3;
        }
        if (!extras.has_program_tables &&
            (!program.assemblies.empty() || !program.methods.empty() ||
             !program.types.empty() || !program.dlls.empty())) {
            context.err << kProgramName
                        << ": " << options.label << ": 严格回环：配置缺少 保真.程序表（0x300 "
                           "第二列无法回环）\n";
            return 3;
        }
    }
    stage_timer.mark("parse_txt");

    // form.json 缺失/非法是窗口工程的硬错误（W26b2）。
    std::string form_error;
    for (const text::ParseTxtWarning& warning : project.warnings) {
        if (warning.message.find("form JSON") == std::string::npos) continue;
        form_error = warning.file;
        if (warning.line != 0) {
            form_error += ":" + std::to_string(warning.line);
        }
        if (!form_error.empty()) form_error += ": ";
        form_error += warning.message;
        break;
    }
    if (form_error.empty() &&
        project.window_set.windows.size() != project.windows.size()) {
        form_error = "窗口模型数量与 窗口/*.form.json 不一致 (" +
                     std::to_string(project.window_set.windows.size()) +
                     " != " + std::to_string(project.windows.size()) + ")";
    }
    if (form_error.empty() && project.windows.empty()) {
        // e2t 对任何工程都会创建 窗口/ 目录（即使无窗口），因此目录存在
        // 本身不能作为窗口工程的证据：必须递归找到真正的 form 产物
        // （*.form.json / *.form.e.txt）才算窗口工程。
        auto contains_form_file = [](const std::string& directory,
                                     bool include_form_json) {
            auto wide = common::utf8_to_wide(directory);
            if (!wide.ok()) return false;
            std::error_code error;
            const std::filesystem::path root(wide.value());
            if (!std::filesystem::is_directory(root, error)) return false;
            std::filesystem::recursive_directory_iterator iterator(
                root,
                std::filesystem::directory_options::skip_permission_denied,
                error);
            const std::filesystem::recursive_directory_iterator end;
            while (!error && iterator != end) {
                const std::wstring name =
                    iterator->path().filename().wstring();
                const auto has_suffix = [&name](std::wstring_view suffix) {
                    return name.size() >= suffix.size() &&
                           name.compare(name.size() - suffix.size(),
                                        suffix.size(), suffix) == 0;
                };
                if (has_suffix(L".form.e.txt") ||
                    (include_form_json && has_suffix(L".form.json"))) {
                    return true;
                }
                iterator.increment(error);
            }
            return false;
        };
        const std::string window_directory =
            common::path_join(project_dir, "窗口");
        bool window_hint = false;
        if (common::path_exists(window_directory)) {
            // 空 窗口/ 目录（e2t 产物）视为无窗口工程。
            window_hint = contains_form_file(window_directory, true);
        } else {
            // 旧布局：窗口目录不存在时探测 代码/ 下的 *.form.e.txt。
            window_hint = contains_form_file(
                common::path_join(project_dir, "代码"), false);
        }
        if (window_hint) {
            form_error = "窗口工程缺少有效的 窗口/*.form.json";
        }
    }
    if (!form_error.empty()) {
        context.err << kProgramName << ": " << options.label << ": " << form_error << "\n";
        return 3;
    }

    // 控件预绑定（W25/P1）：t2e / check <dir> / exe <dir> 共用同一实现。
    prebind_txt_window_controls(project, project_dir, "t2e", context.err);
    // §2.3-2：预绑定已解决的“未找到目标”解析警告不再重复输出（减少噪声）。
    // 仅当该控件名在所有位置都已绑定（无残留未绑定同名变量引用）时过滤。
    if (!project.window_set.windows.empty()) {
        // 键指向 AST 字符串 arena（program 生命周期覆盖本作用域）；本块内
        // 不做 intern，string_view 稳定，避免逐 ref 分配 std::string。
        std::unordered_set<std::string_view> unbound_names;
        for (const ast::Ref& ref : program.arena.refs) {
            if (ref.kind != ast::RefKind::Variable || ref.bound != 0) {
                continue;
            }
            unbound_names.insert(ast::string_at(program, ref.name));
        }
        std::unordered_map<std::string, bool> control_names;
        for (const model::WindowModel& window : project.window_set.windows) {
            for (const model::Control& control : window.controls) {
                if (!control.name.empty()) control_names[control.name] = true;
            }
        }
        auto& warnings = project.warnings;
        warnings.erase(
            std::remove_if(
                warnings.begin(), warnings.end(),
                [&](const text::ParseTxtWarning& warning) {
                    if (!warning.unresolved || warning.name.empty()) {
                        return false;
                    }
                    return control_names.count(warning.name) != 0 &&
                           unbound_names.count(warning.name) == 0;
                }),
            warnings.end());
    }
    stage_timer.mark("controls_ref");

    T2eWarningSink warning_sink(context.err, verbose_warnings);
    // C19-1：parse 告警输出后移到 bind 之后，按 bind 结果回收已解析项
    // （模块类方法调用、模块公开类型名等）。filter_resolved=false 用于
    // bind 失败/提前返回：原样输出全部告警，不丢诊断。
    auto emit_parse_warnings = [&](bool filter_resolved) {
        for (const text::ParseTxtWarning& warning : project.warnings) {
            if (filter_resolved &&
                parse_warning_resolved_by_bind(program, warning)) {
                continue;
            }
            if (!warning_sink.wants_line()) {
                warning_sink.skip();
                continue;
            }
            std::string line(options.label);
            line += ": warning: ";
            if (!warning.file.empty()) {
                line += warning.file;
                line += ':';
                line += std::to_string(warning.line);
                line += ": ";
            }
            line += warning.message;
            warning_sink.emit(std::move(line));
        }
    };
    stage_timer.mark("parse_txt_warnings");

    bind_options.tolerant = true;
    // 模块重建模式：全局低 24 位唯一（对齐 ECL 模块源 `.e`）；普通 t2e
    // 保持 et 基准的按空间分配，避免 01_empty_a 等回环字节差异。
    // 严格回环的声明 TAG 全部由 tagmap 固定，缺失项也按 ECL 全局 low24
    // 口径分配，避免与模块区间冲突。
    bind_options.global_tag_low = module_decls || project.strict;
    if (project.strict) {
        // 严格消费者桩：模块方法/类型/常量/全局/DLL 已由 e2t --strict 的
        // 文本 + `工程.tagmap.json` 完整携带（0x0C 记录的 19B 桩、
        // flags=4 等），不能再合并 `.ec` 实现体（否则 2911 桩被克隆成
        // 数万方法）。这里只校验模块文件身份：SHA256 不符/缺失即失败。
        const std::vector<bind::ModuleSpec> strict_specs =
            to_bind_module_specs(project.meta.modules, false);
        if (auto status = bind::verify_module_identities(
                strict_specs, project_dir, &options.module_dirs);
            !status.ok()) {
            context.err << kProgramName << ": " << options.label << ": " << status.to_string()
                        << "\n";
            emit_parse_warnings(false);
            warning_sink.finish();
            return 3;
        }
    } else if (module_decls) {
        // R10-5：声明模式只为“文本完全缺失”的模块走 `.ec` 声明回退；
        // 有文本的模块直接使用 parse_txt 产出的声明节点（不导入/不删除）。
        std::vector<text::ModuleSpec> import_specs;
        import_specs.reserve(project.module_decls.size());
        for (std::size_t i = 0; i < project.meta.modules.size(); ++i) {
            if (i < project.module_decls.size() &&
                project.module_decls[i].ec_fallback) {
                import_specs.push_back(project.meta.modules[i]);
            }
        }
        if (auto status = import_configured_modules(
                program, import_specs, project_dir, bind_options,
                &module_import, context.err, true, &module_options);
            !status.ok()) {
            context.err << kProgramName << ": " << options.label << ": " << status.to_string()
                        << "\n";
            emit_parse_warnings(false);
            warning_sink.finish();
            return 3;
        }
    } else if (!preloaded) {
        // 防御：预载 hook 未执行（例如 parse_txt 内部判定 strict）时，
        // 保持原有后置导入语义。
        if (auto status = import_configured_modules(
                program, project.meta.modules, project_dir, bind_options,
                &module_import, context.err, false, &module_options);
            !status.ok()) {
            context.err << kProgramName << ": " << options.label << ": " << status.to_string()
                        << "\n";
            emit_parse_warnings(false);
            warning_sink.finish();
            return 3;
        }
    }
    // `.ec` 生成的 0x0D 由 project_dir 通路写 4×方法数 个 0；若依赖模块
    // 本身含外部易包方法（0x0D 非零名），该映射无法从文本重建，明确报错
    // 并提示改用 `.e` 输入（phase 1 限制，ec-command-plan.md §5）。
    if (options.module_ec &&
        (!module_import.external_epk_methods.empty() ||
         !module_import.external_epk_calls.empty())) {
        context.err << kProgramName << ": " << options.label
                    << ": 依赖模块含外部易包方法（0x0D 易包名），文本工程"
                       "通路无法重建该映射；请改用 .e 输入："
                    << kProgramName << " ec <module.e> <out.ec>\n";
        emit_parse_warnings(false);
        warning_sink.finish();
        return 3;
    }
    stage_timer.mark("modules");
    auto bound = bind_txt_program(project, bind_options);
    if (!bound.ok()) {
        context.err << kProgramName << ": " << options.label << ": "
                    << bound.status().to_string() << "\n";
        emit_parse_warnings(false);
        warning_sink.finish();
        return 3;
    }
    stage_timer.mark("bind");
    // B101：`ec` 写侧必须复核导入模块方法体的祖先成员名称连接
    // （ECL_10006/10008）：binder 对导入方法早退，只有窄口径复核能发现。
    // t2e 容错路径不改变（不引入新 warning）。
    if (options.module_ec) {
        bind::check_imported_name_link(program, bind_options, bound.value());
        append_module_name_link_diagnostics(module_import, bound.value());
    }
    // B101：易模块源的有名空 `.数据类型` 会让 ECL 消费者在名称连接阶段
    // 报 10013（致命），`ec` 写侧同样拒绝写出 `.ec`。
    if (options.module_ec) {
        // ECL 10019：自定义数据类型（TypeDecl）成员数组维长必须 ≥1；
        // 类/普通/窗口程序集动态数组维长 0 合法。
        bind::check_type_member_arrays(program, bound.value());
        append_module_type_member_array_errors(module_import, bound.value());
        bind::BindResult empty_check;
        bind::check_empty_data_types(program, empty_check);
        for (bind::BindDiagnostic& diagnostic : empty_check.diagnostics) {
            bound.value().diagnostics.push_back(std::move(diagnostic));
        }
    }
    // R7：`.ec` 消费者在名称连接阶段会拒绝祖先程序集成员引用（裸名
    // ECL_10006 / 显式成员 ECL_10008）。tolerant 绑定只把严重度降为
    // warning 但保留 code，这里在写出前按 error 拒绝；其它诊断仍是
    // warning（ECL 实测接受 10044/伪装代码等模块，不得全量拒绝）。
    bool module_source_error = false;
    if (options.module_ec) {
        for (const bind::BindDiagnostic& diagnostic :
             bound.value().diagnostics) {
            if (bind::is_module_source_fatal(diagnostic.code)) {
                module_source_error = true;
                break;
            }
        }
    }
    emit_parse_warnings(true);
    for (const bind::BindDiagnostic& diagnostic :
         bound.value().diagnostics) {
        const bool fatal =
            options.module_ec &&
            bind::is_module_source_fatal(diagnostic.code);
        if (!fatal && !warning_sink.wants_line()) {
            warning_sink.skip();
            continue;
        }
        std::string line(options.label);
        if (fatal) {
            line += ": error[";
            line += diagnostic.code;
            line += "]: ";
        } else {
            line += ": warning: ";
        }
        if (!diagnostic.file.empty()) {
            line += diagnostic.file;
            line += ':';
            if (diagnostic.line != 0) {
                line += std::to_string(diagnostic.line);
                line += ':';
                if (diagnostic.column != 0) {
                    line += std::to_string(diagnostic.column);
                    line += ':';
                }
            }
            line += ' ';
        }
        line += diagnostic.message;
        // 致命诊断不受 --verbose-warnings 上限影响，保证坏模块原因可见。
        if (fatal) {
            context.err << line << "\n";
        } else {
            warning_sink.emit(std::move(line));
        }
    }
    stage_timer.mark("bind_diagnostics");
    warning_sink.finish();
    if (module_source_error) {
        context.err << kProgramName << ": " << options.label
                    << ": error: 模块含 ECL 编译错误"
                       "（ECL_10006/ECL_10008/ECL_10013/ECL_10044/"
                       "ECL_10050/ECL_10051/ECL_10052/ECL_10128/"
                       "ECL_10129/ECL_10131/ECL_10134/"
                       "DECL_DLL_METHOD_DUPLICATE），已拒绝写出 .ec\n";
        return 3;
    }

    // e59pj（易语言 5.9 GUI）载入 `.e` 时要求控制台工程的主程序集 TAG 为
    // 0x09010000（低 24 位 0）。bind 的按空间分配默认从 0x010001 起，主
    // 程序集得到 0x09010001；GUI 会把它当成无法载入的文件并启动空白窗口
    // 工程（ECL 引擎不受影响，故 check/exe 仍通过）。写出前把主程序集改回
    // 0 并同步所属方法 owner；已被其它符号占用时保持原值（不制造冲突）。
    // 严格回环（--strict/tagmap）必须保持原字节，不做归一化。
    if (project.meta.program_type == 1 && project.windows.empty() &&
        !project.strict) {
        ast::Assembly* main_assembly = nullptr;
        std::uint32_t entry_owner = 0;
        for (const ast::Method& method : program.methods) {
            const std::string_view name = ast::string_at(program, method.name);
            if (name == "_启动子程序" || name == "主程序初始化") {
                entry_owner = method.owner;
                break;
            }
        }
        if (entry_owner != 0) {
            for (ast::Assembly& assembly : program.assemblies) {
                if (assembly.tag == entry_owner) {
                    main_assembly = &assembly;
                    break;
                }
            }
        }
        if (main_assembly == nullptr && !program.assemblies.empty() &&
            (program.assemblies.front().tag >> 24) == 0x09u) {
            main_assembly = &program.assemblies.front();
        }
        if (main_assembly != nullptr && (main_assembly->tag >> 24) == 0x09u &&
            main_assembly->tag != 0x09010000u) {
            bool in_use = false;
            const auto occupied = [&in_use](std::uint32_t tag) {
                if (tag == 0x09010000u) in_use = true;
            };
            for (const ast::Assembly& assembly : program.assemblies) {
                occupied(assembly.tag);
            }
            for (const ast::Method& method : program.methods) {
                occupied(method.tag);
            }
            for (const ast::VarDecl& var : program.vars) occupied(var.tag);
            for (const ast::TypeDecl& type : program.types) occupied(type.tag);
            for (const ast::DllDecl& dll : program.dlls) occupied(dll.tag);
            for (const ast::ConstDecl& constant : program.consts) {
                occupied(constant.tag);
            }
            for (const ast::Window& window : program.windows) {
                occupied(window.asm_tag);
                occupied(window.self_tag);
            }
            if (!in_use) {
                const std::uint32_t old_tag = main_assembly->tag;
                main_assembly->tag = 0x09010000u;
                for (ast::Method& method : program.methods) {
                    if (method.owner == old_tag) {
                        method.owner = 0x09010000u;
                    }
                }
            }
        }
    }

    // FromTxt 支持库常量：bind 存 0 基序号，emit_e 直接写 ref.tag 为
    // `1C <u32>`；.e 要求 (库序号+1) | ((常量序号+1)<<16)。这里预先打包。
    for (ast::Ref& ref : program.arena.refs) {
        if (ref.kind != ast::RefKind::LibConst || ref.tag == 0) continue;
        ref.tag = ((ref.tag + 1) << 16) |
                  (static_cast<std::uint32_t>(ref.lib) + 1u);
    }

    // 恢复 `.常量 ... ' @TAG:XXXXXXXX` / `@SENTINEL:` 显式 TAG（bind 会
    // 重新分配；t2e 与 et 的常量 TAG/字节回环依赖这里）。
    if (project.const_explicit_tags.size() == program.consts.size()) {
        std::unordered_map<std::uint32_t, std::uint32_t> const_remap;
        for (std::size_t i = 0; i < program.consts.size(); ++i) {
            const std::uint32_t explicit_tag =
                project.const_explicit_tags[i];
            if (explicit_tag == 0 ||
                explicit_tag == program.consts[i].tag) {
                continue;
            }
            const_remap.emplace(program.consts[i].tag, explicit_tag);
            program.consts[i].tag = explicit_tag;
        }
        if (!const_remap.empty()) {
            for (ast::Ref& ref : program.arena.refs) {
                const auto found = const_remap.find(ref.tag);
                if (found != const_remap.end()) ref.tag = found->second;
            }
        }
    }

    auto rewritten = bind::rewrite_unbound_as_text(program, project_dir);
    if (!rewritten.ok()) {
        context.err << kProgramName << ": " << options.label << ": "
                    << rewritten.status().to_string() << "\n";
        return 3;
    }
    if (rewritten.value().statements != 0) {
        context.err << options.label << ": warning: "
                    << rewritten.value().statements
                    << " 条未解析语句已按文本代码行保留（Ref="
                    << rewritten.value().refs << "）\n";
    }
    stage_timer.mark("rewrite_unbound");

    // 无名模块窗口（`.ec` 内部临时窗口）永不写进消费者 `.e`（避免被
    // 启动判定当成工程窗口自动显示、避免 IDE 工程树显示 `__ecmod*` 类，
    // 见下方窗口合并的 `skip_unnamed_module_windows`）。这些窗口的 0x19
    // 程序集/方法也不能随声明裁剪保留：exe/check 重新导入模块时会按隐藏名
    // 复用这批旧 TAG 的方法体、却不登记事件方法映射，窗口事件整段丢失
    // （t2e 新 `.e` 丢掉 `eportec` EPK 加载代码的根因）。从声明符号中
    // 剔除后，它们和原始 ECL `.e` 一样由编译期从 `.ec` 重新导入。
    if (module_decl_output && !module_import.module_declarations.empty()) {
        std::unordered_set<std::uint32_t> skipped_window_asm;
        for (const bind::ModuleWindowRecord& record : module_import.windows) {
            if (record.model.name.empty()) {
                skipped_window_asm.insert(record.model.asm_tag);
            }
        }
        if (!skipped_window_asm.empty()) {
            std::unordered_map<std::uint32_t, std::uint32_t> method_owner;
            method_owner.reserve(program.methods.size() * 2 + 1);
            for (const ast::Method& method : program.methods) {
                method_owner.emplace(method.tag, method.owner);
            }
            for (bind::ModuleDeclarationSymbols& symbols :
                 module_import.module_declarations) {
                symbols.windows.erase(
                    std::remove_if(
                        symbols.windows.begin(), symbols.windows.end(),
                        [&skipped_window_asm](std::uint32_t tag) {
                            return skipped_window_asm.find(tag) !=
                                   skipped_window_asm.end();
                        }),
                    symbols.windows.end());
                symbols.methods.erase(
                    std::remove_if(
                        symbols.methods.begin(), symbols.methods.end(),
                        [&method_owner,
                         &skipped_window_asm](std::uint32_t tag) {
                            const auto found = method_owner.find(tag);
                            return found != method_owner.end() &&
                                   skipped_window_asm.find(found->second) !=
                                       skipped_window_asm.end();
                        }),
                    symbols.methods.end());
            }
        }
    }

    // 非严格 t2e：模块完整预载已完成名字/类型绑定，这里把模块实现裁剪为
    // 公开声明桩。ECL 消费者 `.e` 只保存本工程源码 + 依赖模块的公开声明
    // 和 0x0C 记录；实现由 exe/check 编译时再从 `.ec` 填充。
    if (module_decl_output) {
        const bind::ModulePruneStats pruned =
            bind::prune_module_implementations(program, module_import);
        if (pruned.methods_dropped != 0 || pruned.assemblies_dropped != 0 ||
            pruned.types_dropped != 0 || pruned.consts_dropped != 0 ||
            pruned.dlls_dropped != 0 || pruned.globals_dropped != 0) {
            context.err << options.label
                        << ": warning: 依赖模块实现已裁剪为声明桩（方法 "
                        << pruned.methods_kept << "/"
                        << (pruned.methods_kept + pruned.methods_dropped)
                        << "、程序集 " << pruned.assemblies_kept << "/"
                        << (pruned.assemblies_kept + pruned.assemblies_dropped)
                        << "、类型 " << pruned.types_kept << "、DLL "
                        << pruned.dlls_kept << "、全局 "
                        << pruned.globals_kept << "；变量 "
                        << pruned.variables_before << "→"
                        << pruned.variables_after << "）\n";
        }
    }

    if (module_decls) {
        const std::size_t sanitized = sanitize_disguised_statements(program);
        if (sanitized != 0) {
            context.err << options.label << ": warning: 声明模式移除了 "
                        << sanitized
                        << " 条无法解析的自身代码语句（e2txt 占位/反编译缺口），"
                           "已写为空操作\n";
        }
    }

    // 窗口工程：规范分配 0x52/0x06/0x16/0x26 TAG，窗口程序集转 0x19。
    if (!project.windows.empty()) {
        std::vector<std::string> class_names;
        class_names.reserve(project.windows.size());
        for (const text::ParseTxtWindow& window : project.windows) {
            class_names.push_back(window.class_name);
        }
        auto tagged =
            text::assign_window_tags(program, class_names, project.window_set);
        if (!tagged.ok()) {
            context.err << kProgramName << ": " << options.label << ": "
                        << tagged.status().to_string() << "\n";
            return 3;
        }
        for (const std::string& message : tagged.value().warnings) {
            context.err << options.label << ": warning: " << message << "\n";
        }
    }
    stage_timer.mark("window_tags");

    // `--text-code`：混合输出。正常语句/块结构/已分配 TAG 的声明保持
    // 字节码；只把“回编会丢上下文”的叶子语句按原始源码行写成 flags=0x40
    // 文本代码行，让 ECL/ecxx 重新按源码解析。默认关闭，字节零变化。
    // 必须在窗口 TAG/事件重建之后（绑定结果已定型）与写出之前执行。
    if (options.text_code) {
        const text::TextCodeRewriteStats rewritten =
            text::rewrite_context_dependent_statements(
                program, project_dir,
                std::span<const std::uint16_t>(project.method_module),
                options.text_code_all);
        stage_timer.mark("text_code");
        if (rewritten.statements != 0 || rewritten.missing_source != 0) {
            context.err << options.label << ": text-code: 已改写 "
                        << rewritten.statements << " 条语句（下标调用 "
                        << rewritten.chain_index << "、复杂接收者 "
                        << rewritten.complex_receiver << "、运算符折叠链 "
                        << rewritten.operator_chain << "）";
            if (rewritten.missing_source != 0) {
                context.err << "；" << rewritten.missing_source
                            << " 条取不到源码行（保持字节码）";
            }
            context.err << "\n";
        }
    }

    // parse_txt 产物没有 .e 原始六段布局；绑定完成后标记 FromTxt。
    for (ast::Method& method : program.methods) {
        method.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
        method.extra.code_len = 0;
    }

    writer::FromTxtMeta meta;
    meta.program_type = project.meta.program_type;
    meta.language = extras.language;
    meta.inner_type = extras.inner_type;
    meta.system_major = extras.system_major;
    meta.system_minor = extras.system_minor;
    meta.project_major = project.meta.version_major;
    meta.project_minor = project.meta.version_minor;
    meta.name = project.meta.name;
    meta.description = project.meta.description;
    meta.author = project.meta.author;
    meta.user_tail = extras.user_tail;
    meta.system_rest = extras.system_rest;
    meta.program_head0 = extras.program_head0;
    meta.support_libraries = load_support_libraries(
        project.support_libs, project_dir, context.err);
    // 严格回环：配置里的支持库对象（GUID/版本/名称/三上限）优先。
    // 缺字段时保留本机元数据补齐值。
    for (writer::SupportLibraryDescriptor& descriptor : meta.support_libraries) {
        const auto found = std::find_if(
            extras.support_libraries.begin(), extras.support_libraries.end(),
            [&descriptor](const writer::SupportLibraryDescriptor& configured) {
                return configured.short_name == descriptor.short_name;
            });
        if (found == extras.support_libraries.end()) continue;
        if (!found->guid.empty()) descriptor.guid = found->guid;
        if (!found->major.empty()) descriptor.major = found->major;
        if (!found->minor.empty()) descriptor.minor = found->minor;
        if (!found->display_name.empty()) {
            descriptor.display_name = found->display_name;
        }
        if (found->command_count_limit != 0 ||
            found->object_ref_limit != 0 ||
            found->constant_ref_limit != 0) {
            descriptor.command_count_limit = found->command_count_limit;
            descriptor.object_ref_limit = found->object_ref_limit;
            descriptor.constant_ref_limit = found->constant_ref_limit;
        }
    }
    // 配置声明但本机元数据缺失的库：仍按配置写出。
    for (const writer::SupportLibraryDescriptor& configured :
         extras.support_libraries) {
        const auto found = std::find_if(
            meta.support_libraries.begin(), meta.support_libraries.end(),
            [&configured](const writer::SupportLibraryDescriptor& item) {
                return item.short_name == configured.short_name;
            });
        if (found == meta.support_libraries.end()) {
            meta.support_libraries.push_back(configured);
        }
    }
    meta.icon = project.icon;
    meta.faithful = extras.faithful;
    meta.strict = extras.strict;
    // 0x0B 公开动作：严格 tagmap 的 `保真.公开动作段` 优先；缺失时重建：
    // - 导入模块的公开程序集（含 `__HIDDEN_TEMP_MOD__`）action=2；默认
    //   消费者（module_decl_output）与 --module-decls 都要写，否则 IDE 会
    //   把模块声明桩当成本工程项显示（t2e-module-inline-ide.md §5.2）；
    // - 工程自身公开 class 程序集 action=1（`.程序集 …, 公开`；声明模式
    //   为全部自身 0x49 类）；
    // 两组按 TAG 升序合并，互不压制（黄金消费者 action=1/2 同时存在）。
    if (meta.faithful.public_actions.empty()) {
        std::vector<PublicActionRecord> records;
        if (module_decl_output) {
            append_imported_module_public_actions(module_import, records);
        }
        std::vector<std::string> missing;
        if (module_decls) {
            append_module_public_actions(program, project, module_import,
                                         records);
        } else {
            for (const std::string& name : project.public_action_assemblies) {
                std::uint32_t tag = 0;
                for (const ast::Assembly& assembly : program.assemblies) {
                    if (assembly.name == 0 || (assembly.tag >> 24) != 0x49u) {
                        continue;
                    }
                    if (std::string(ast::string_at(program, assembly.name)) !=
                        name) {
                        continue;
                    }
                    tag = assembly.tag;
                    break;
                }
                if (tag == 0) {
                    missing.push_back(name);
                    continue;
                }
                records.emplace_back(tag, 1u);
            }
        }
        if (!missing.empty()) {
            std::string names;
            for (const std::string& name : missing) {
                if (!names.empty()) names += "、";
                names += name;
            }
            if (meta.strict) {
                context.err << kProgramName
                            << ": " << options.label << ": 严格回环：公开程序集无法解析类 TAG: "
                            << names << "\n";
                return 3;
            }
            context.err << options.label
                        << ": warning: 公开程序集无法解析类 TAG（0x0B "
                           "动作已跳过）: "
                        << names << "\n";
        }
        if (!records.empty()) {
            std::vector<std::uint8_t> actions;
            write_public_actions(records, actions);
            meta.faithful.public_actions = std::move(actions);
        }
    }
    meta.tables = extras.program_tables;
    meta.library_tail = extras.library_tail;
    meta.extension = extras.extension;
    stage_timer.mark("config_libs");

    // 0x0A 事件：form JSON 显式事件优先（0x0A 原样保留；方法名映射到
    // 新 TAG），再由 IDE 命名约定 `_<窗口名>_<事件>` / `_<控件名>_<事件>`
    // 补充缺失项（事件号按本机支持库元数据事件表）。
    //
    // 事件绑定失败是结构性错误（与属性重建失败的容错 warning 不同）：
    // 方法名无法解析时不能写成 method_tag=0 的坏 0x0A 记录，必须在写出
    // 任何产物之前失败，目标 `.e` 保持原状/不产生。
    {
        std::vector<std::string> form_class_names;
        std::vector<std::string> form_files;
        form_class_names.reserve(project.windows.size());
        form_files.reserve(project.windows.size());
        for (const text::ParseTxtWindow& window : project.windows) {
            form_class_names.push_back(window.class_name);
            form_files.push_back(window.relative_path);
        }
        const std::vector<FormEventMethodIssue> issues =
            unresolved_form_event_methods(program, project.window_set,
                                          form_class_names, form_files);
        if (!issues.empty()) {
            for (const FormEventMethodIssue& issue : issues) {
                context.err << kProgramName << ": " << options.label
                            << ": error: ";
                if (!issue.file.empty()) {
                    context.err << issue.file;
                    if (!issue.path.empty()) context.err << ":";
                }
                if (!issue.path.empty()) context.err << issue.path << ": ";
                context.err << issue.message << "\n";
            }
            context.err << kProgramName << ": " << options.label
                        << ": error: 窗口事件方法无法解析，已拒绝写出目标产物\n";
            return 3;
        }
    }
    std::vector<writer::FromTxtEvent> events;
    append_form_window_events(program, project.window_set, events);
    collect_txt_window_events(program, project.window_set, project_dir,
                              events);
    // 条目原始字节里的旧方法 TAG 重定位到新 TAG（模块窗口事件表）。
    (void)relocate_form_method_tags(program, project.window_set, context.err);

    // 模块窗口：import_modules 已分配 0x52/0x06/0x16/0x26 TAG，并把窗口
    // 条目字节（含扩展数据）中的事件方法 TAG 重定位到新 TAG。必须在字面
    // 窗口 TAG 分配与事件重建之后并入，避免模块窗口/方法被重复扫描。
    // 模块窗口资源：有名字的窗口进入消费者 `.e`（ECL 公开资源语义）；
    // 无名窗口（`.ec` 内部临时窗口）不作为公开接口写出，否则它会被
    // exe 启动判定当成工程窗口并自动显示/阻塞。被跳过窗口的 0x0A 事件
    // 一并过滤。
    std::unordered_set<std::uint32_t> skipped_module_windows;
    // 普通消费者 t2e（module_decl_output）中，无名模块窗口（`.ec` 内部
    // 临时窗口）永不并入 `.e`：无论工程自身有没有窗口都跳过。否则它会
    // 被启动判定当成工程窗口自动显示，也会让 IDE 工程树出现 `__ecmod*`
    // 类。它们的 0x19 程序集/方法与 0x0A 事件已在上方从声明符号剔除，
    // 编译期会从 `.ec` 重新导入；有名字的模块窗口仍按公开资源语义写入。
    // 严格回环 / `.ec` / 声明模式（!module_decl_output）保持旧行为：
    // 这些模式不裁剪模块符号，窗口与事件必须同源写出。
    const bool skip_unnamed_module_windows =
        module_decl_output || !project.window_set.windows.empty();
    // S3 own：工程自有窗口是模块窗口追加前的前缀（ec txt 通路据此只统计
    // 消费者自己的 0x400 组件类型码）。
    const std::size_t project_own_window_count =
        project.window_set.windows.size();
    if (!module_import.windows.empty()) {
        model::WindowSet& windows = project.window_set;
        windows.windows.reserve(windows.windows.size() +
                                module_import.windows.size());
        for (bind::ModuleWindowRecord& record : module_import.windows) {
            if (skip_unnamed_module_windows && record.model.name.empty()) {
                skipped_module_windows.insert(record.model.object_tag);
                continue;
            }
            windows.windows.push_back(std::move(record.model));
        }
        windows.window_object_tags.clear();
        windows.window_object_tags.reserve(windows.windows.size());
        for (const model::WindowModel& window : windows.windows) {
            windows.window_object_tags.push_back(window.object_tag);
        }
        windows.window_address_slots.resize(windows.windows.size() + 1, 0);
    }

    // 模块 0x0A 事件：TAG 已由 import_modules 三重重映射，直接追加到
    // 字面窗口事件之后写出。无法映射的记录在导入期已告警，这里跳过。
    for (const bind::ModuleEventRecord& event : module_import.events) {
        if (!event.remapped) continue;
        if (skipped_module_windows.find(event.window_tag) !=
            skipped_module_windows.end()) {
            continue;
        }
        events.push_back({event.window_tag, event.target_tag, event.event_id,
                          event.method_tag});
    }

    stage_timer.mark("events");

    // 声明模式：依赖模块的公开声明（19B 方法桩 + 类型/DLL/全局/常量）必须
    // 保留在消费者 `.e` 里。ECL 模块源/消费者 `.e` 的真实形态就是“本工程
    // 源码 + 0x0C 区间 + 区间内的声明桩”（原始 main_fix.e：842 本地方法 +
    // 3557 个 19B 桩）。早期 `strip_imported_declaration_nodes` 会把
    // ec_fallback 模块的声明桩整体删除，导致源码引用的导入类型/方法悬空，
    // ECL 名称连接报 10001。这里不再删除（0x0C 区间由上方 record 分支写
    // 出，必须与保留的声明节点一致）。

    // FromTxt 0x0C/0x0F 模块记录：身份来自声明 `.ec`（名字/路径/stat），
    // TAG 区间来自 import_modules 按空间汇总的 module_spaces。没有实际合并
    // 的模块时不写这两个段，保持既有 9 段产物。
    std::vector<writer::FromTxtModule> module_records;
    if (project.strict && !project.meta.modules.empty()) {
        // 严格回环 T9：0x0C 记录按 e2t 携带字段原样写回（路径字面量
        // `$name.ec` 不解析、name、size/FILETIME、完整 flags、区间顺序）。
        module_records.reserve(project.meta.modules.size());
        for (const text::ModuleSpec& spec : project.meta.modules) {
            if (!spec.has_ranges) {
                context.err << kProgramName
                            << ": " << options.label << ": 严格回环：模块 " << spec.path
                            << " 缺少 0x0C 区间（无法按记录写回）\n";
                return 3;
            }
            writer::FromTxtModule record;
            record.path = spec.path;
            record.name = spec.name;
            record.file_size = spec.file_size;
            record.file_time = spec.file_time;
            record.flags = spec.flags;
            record.spaces.reserve(spec.ranges.size());
            for (const text::ModuleRange& range : spec.ranges) {
                record.spaces.push_back({range.tag, range.count});
            }
            module_records.push_back(std::move(record));
        }
    } else if (module_decls && !project.module_decls.empty()) {
        // R10-5 声明模式：配置顺序 = 0x0C 记录顺序。文本模块的区间由实际
        // 声明节点 TAG 现算；ec_fallback 模块沿用 .ec 导入的空间。
        // `module_spec_indices[j]` 是“导入结果 j → 配置记录下标”；先反查
        // 成“记录下标 → 导入结果下标”，避免按模块名/文件名猜测（`$name.ec`
        // 的 stem 与 `.ec` 内部名可能不同）。
        std::unordered_map<std::size_t, std::size_t> spec_to_import;
        spec_to_import.reserve(module_import.module_spec_indices.size());
        for (std::size_t j = 0;
             j < module_import.module_spec_indices.size(); ++j) {
            spec_to_import.emplace(module_import.module_spec_indices[j], j);
        }
        module_records.reserve(project.module_decls.size());
        for (std::size_t i = 0; i < project.module_decls.size(); ++i) {
            const text::ParseTxtModuleDecl& decl = project.module_decls[i];
            const text::ModuleSpec& spec = project.meta.modules[i];
            writer::FromTxtModule record;
            record.name = decl.record_name;
            record.path = decl.config_path;  // 保留 `$name.ec` 字面量。
            record.flags = spec.flags != 0
                               ? spec.flags
                               : (spec.continue_public ? 1u : 0u);
            const std::string ec = bind::resolve_module_file(
                spec.import_path(), project_dir, &options.module_dirs);
            if (!ec.empty()) {
                if (auto status = read_module_file_stamp(
                        ec, &record.file_size, &record.file_time);
                    !status.ok()) {
                    context.err << options.label
                                << ": warning: 模块文件信息读取失败 " << ec
                                << ": " << status.to_string()
                                << "（0x0C 大小/时间写 0）\n";
                }
            } else {
                context.err << options.label
                            << ": warning: 模块 .ec 不存在（0x0C 大小/时间"
                               "写 0）: "
                            << spec.import_path() << "\n";
            }
            if (!decl.ec_fallback) {
                record.spaces = compute_text_module_spaces(
                    program, project, i + 1);
            } else {
                // 回退模块：按 spec 下标精确取导入结果的空间区间。缺失时
                // 再按名字/文件名匹配兜底（旧行为）。
                std::size_t import_index = module_import.module_names.size();
                if (const auto found = spec_to_import.find(i);
                    found != spec_to_import.end()) {
                    import_index = found->second;
                }
                if (import_index == module_import.module_names.size()) {
                    std::string wanted_stem =
                        common::stem(std::string(spec.import_path()));
                    if (!wanted_stem.empty() && wanted_stem.front() == '$') {
                        wanted_stem.erase(0, 1);
                    }
                    for (std::size_t j = 0;
                         j < module_import.module_names.size(); ++j) {
                        const std::string& name =
                            module_import.module_names[j];
                        if (!spec.name.empty() && name != spec.name &&
                            name != wanted_stem) {
                            continue;
                        }
                        if (spec.name.empty() && name != wanted_stem) continue;
                        import_index = j;
                        break;
                    }
                }
                if (import_index < module_import.module_spaces.size()) {
                    for (const bind::ModuleTagSpace& space :
                         module_import.module_spaces[import_index]) {
                        if (!is_module_declaration_space(space.tag)) {
                            continue;
                        }
                        record.spaces.push_back({space.tag, space.count});
                    }
                }
            }
            module_records.push_back(std::move(record));
        }
    } else if (!module_import.module_paths.empty()) {
        module_records.reserve(module_import.module_paths.size());
        for (std::size_t i = 0; i < module_import.module_paths.size(); ++i) {
            writer::FromTxtModule record;
            const std::string& path = module_import.module_paths[i];
            record.name = i < module_import.module_names.size()
                              ? module_import.module_names[i]
                              : common::stem(path);
            // N4-4：优先写配置里的路径字面量（`$name.ec` / 源绝对路径），
            // 不把工程目录外的模块改写成解析后的绝对路径。按记录名/stem
            // 匹配 ModuleSpec，不能用下标（跳过/内联/重复模块会错位）。
            record.path = module_record_path(path, project_dir);
            for (const text::ModuleSpec& spec : project.meta.modules) {
                // 非严格 e2t 的 `$name.ec` 字面量经 stem() 后保留 `$`，
                // 与 0x0C 记录名（不含 `$`）比较前要剥掉。
                std::string stem =
                    common::stem(std::string(spec.import_path()));
                if (!stem.empty() && stem.front() == '$') stem.erase(0, 1);
                const bool name_match =
                    (!spec.name.empty() && spec.name == record.name) ||
                    stem == record.name;
                // 模块内部名与文件名不同（如 `接单系统-常量-枚举` vs
                // `$接单系统-常量.ec`）时按解析后的实际 `.ec` 路径匹配。
                const std::string resolved =
                    bind::resolve_module_file(spec.import_path(),
                                              project_dir,
                                              &options.module_dirs);
                const bool file_match =
                    !resolved.empty() && resolved == path;
                if ((name_match || file_match) && !spec.path.empty()) {
                    // R30-R4 T1：源绝对路径在本机不存在、且已按文件名回退
                    // 到工程目录内时，0x0C 写工程相对路径（可移植，ECL
                    // 同目录模块形态）；源绝对路径存在或模块在工程目录外
                    // 时仍保留字面量（N4-4 既有语义、产物字节不变）。
                    const bool stale_absolute =
                        txt_path_is_absolute(spec.path) &&
                        !common::path_exists(spec.path);
                    const bool inside_project =
                        !txt_path_is_absolute(record.path);
                    if (!(stale_absolute && inside_project)) {
                        record.path = spec.path;
                    }
                    break;
                }
            }
            if (auto status = read_module_file_stamp(path, &record.file_size,
                                                     &record.file_time);
                !status.ok()) {
                context.err << options.label
                            << ": warning: 模块文件信息读取失败 " << path
                            << ": " << status.to_string()
                            << "（0x0C 大小/时间写 0）\n";
            }
            if (module_decl_output &&
                i < module_import.module_declarations.size()) {
                // 非严格 t2e：区间按裁剪后实际保留的公开声明符号重算，
                // 保证 exe/check 按 0x0C 记录能定位到这些声明桩。
                record.spaces = compute_declaration_module_spaces(
                    module_import.module_declarations[i]);
            } else if (i < module_import.module_spaces.size()) {
                // 声明模式对齐 ECL 模块源 0x0C 记录：只写 ECL 导出符号
                // 空间（方法/常量/全局/DLL/类型/类/平坦程序集），不写
                // 成员 0x15/0x35 与参数 0x25 区间。
                const auto declaration_space = [](std::uint32_t tag) {
                    switch (tag >> 24) {
                        case 0x04u:
                        case 0x05u:
                        case 0x09u:
                        case 0x0Au:
                        case 0x18u:
                        case 0x28u:
                        case 0x41u:
                        case 0x49u:
                            return true;
                        default:
                            return false;
                    }
                };
                record.spaces.reserve(
                    module_import.module_spaces[i].size());
                for (const bind::ModuleTagSpace& space :
                     module_import.module_spaces[i]) {
                    // N4-4：非严格 t2e 也只写声明/导出的白名单空间，
                    // 不再把 0x06/0x15/0x16/0x19/0x25/0x35/0x52 等模块
                    // 内部空间写进 0x0C。
                    if (!declaration_space(space.tag)) {
                        continue;
                    }
                    record.spaces.push_back({space.tag, space.count});
                }
            }
            // 0x0C flags：与 module_paths/names 平行的导入顺序。txt 只能
            // 表达 bit0（`继续公开`），其他位从 txt 无从恢复，写 0。
            if (i < module_import.module_flags.size()) {
                record.flags = module_import.module_flags[i];
            }
            module_records.push_back(std::move(record));
        }
    }

    // 严格回环：tagmap 携带的非升序 seg2/seg3（IDE 登记顺序）覆盖现算结果。
    // 只有存在这类方法时才预计算六段，避免普通工程重复发射。
    std::vector<codec::MethodCodeBytes> strict_sections;
    if (project.strict && (!project.fixed_seg3.empty() ||
                           !project.fixed_seg2.empty())) {
        strict_sections.reserve(program.methods.size());
        for (const ast::Method& method : program.methods) {
            auto emitted = codec::emit_method_code(program, method);
            if (!emitted.ok()) {
                context.err << kProgramName << ": " << options.label << ": "
                            << emitted.status().to_string() << "\n";
                return 3;
            }
            codec::MethodCodeBytes bytes = emitted.take();
            const auto found = project.fixed_seg3.find(method.tag);
            if (found != project.fixed_seg3.end()) {
                bytes.seg3 = found->second;
            }
            const auto found2 = project.fixed_seg2.find(method.tag);
            if (found2 != project.fixed_seg2.end()) {
                bytes.seg2 = found2->second;
            }
            strict_sections.push_back(std::move(bytes));
        }
    }

    // `.ec` 易模块：清空只对 `.e` 有意义的可选段数据（0x0C/0x0F、0x0A、
    // 0x05、0x09、0x0E）。0x0B 保留，writer 会过滤 action!=1。
    if (options.module_ec) {
        module_records.clear();
        events.clear();
        meta.faithful.symbol_names.clear();
        meta.faithful.edit_info.clear();
        meta.faithful.events.clear();
        meta.faithful.groups.clear();
        meta.faithful.group_name = {};
        meta.faithful.group_header_check = 0;
        meta.faithful.has_group_header = false;
        meta.faithful.epkg_info.clear();
        meta.faithful.program_tail.clear();

        // S3：txt 通路 preload 已把依赖模块实现并入 `program`，U = 声明
        // 表 + 0x0C 正序模块库。按 ECL 证据构造 F（own 全 0 声明行删除，
        // 模块行正序追加/合并），再把 AST ref/类型码与窗口条目类型码重映射
        // 到 F；最后写出 F 的元数据表。
        std::vector<model::ProgramSegment> dependency_programs;
        std::vector<std::vector<model::SupportLib>> module_tables;
        for (const text::ModuleSpec& spec : project.meta.modules) {
            const std::string resolved =
                bind::resolve_module_file(spec.import_path(), project_dir,
                                          &options.module_dirs);
            if (resolved.empty()) {
                std::string raw(spec.import_path());
                if (!raw.empty() && raw.front() == '$') raw.erase(raw.begin());
                const std::string candidate =
                    txt_path_is_absolute(raw)
                        ? raw
                        : common::path_join(project_dir, raw);
                context.err << kProgramName << ": " << options.label
                            << ": error[EC_MODULE_MISSING]: 模块 \""
                            << spec.name << "\" 的依赖 .ec 不存在: "
                            << absolute_path(candidate) << "\n";
                return 3;
            }
            auto dependency_bytes = common::read_all(resolved);
            if (!dependency_bytes.ok()) {
                context.err << kProgramName << ": " << options.label
                            << ": error[EC_MODULE_UNREADABLE]: 模块依赖读取"
                            << "失败: " << absolute_path(resolved) << ": "
                            << dependency_bytes.status().to_string() << "\n";
                return 3;
            }
            container::Container dependency;
            if (auto status = dependency.parse_buffer(dependency_bytes.take());
                !status.ok()) {
                context.err << kProgramName << ": " << options.label
                            << ": error[EC_MODULE_INVALID]: 模块依赖无效: "
                            << absolute_path(resolved) << ": "
                            << status.to_string() << "\n";
                return 3;
            }
            const std::size_t dependency_program_index =
                find_segment(dependency, model::kProgramSegmentTypeTag);
            if (dependency_program_index == dependency.segment_count()) {
                context.err << kProgramName << ": " << options.label
                            << ": error[EC_MODULE_INVALID]: 模块依赖无效: "
                            << absolute_path(resolved)
                            << ": 缺少程序段 0x300\n";
                return 3;
            }
            auto dependency_program = model::ProgramSegment::parse(
                dependency.data(dependency_program_index));
            if (!dependency_program.ok()) {
                context.err << kProgramName << ": " << options.label
                            << ": error[EC_MODULE_INVALID]: 模块依赖无效: "
                            << absolute_path(resolved) << ": "
                            << dependency_program.status().to_string() << "\n";
                return 3;
            }
            module_tables.push_back(dependency_program.value().support_libs);
            dependency_programs.push_back(dependency_program.take());
        }
        const std::size_t declared_count = meta.support_libraries.size();
        if (declared_count > program.libraries.size()) {
            context.err << kProgramName << ": " << options.label
                        << ": 声明支持库数（" << declared_count
                        << "）多于 AST 库表（" << program.libraries.size()
                        << "），无法对齐库索引空间\n";
            return 3;
        }
        for (std::size_t i = 0; i < declared_count; ++i) {
            if (ast::string_at(program, program.libraries[i]) !=
                meta.support_libraries[i].short_name) {
                context.err << kProgramName << ": " << options.label
                            << ": 声明支持库 "
                            << meta.support_libraries[i].short_name
                            << " 与 AST 库表第 " << i << " 行不一致\n";
                return 3;
            }
        }
        std::vector<model::SupportLib> declared_libraries;
        declared_libraries.reserve(declared_count);
        for (const writer::SupportLibraryDescriptor& descriptor :
             meta.support_libraries) {
            model::SupportLib library;
            library.short_name = descriptor.short_name;
            library.guid = descriptor.guid;
            library.major = descriptor.major;
            library.minor = descriptor.minor;
            declared_libraries.push_back(std::move(library));
        }
        std::vector<codegen::ModuleEcLibrarySource> library_space =
            codegen::build_module_ec_library_space(declared_libraries,
                                                   module_tables);
        std::vector<codegen::ModuleEcLibraryIdentity> identities;
        identities.reserve(library_space.size());
        for (const codegen::ModuleEcLibrarySource& source : library_space) {
            identities.push_back({source.short_name, source.guid});
        }
        std::vector<codegen::ModuleEcTagSpace> module_method_spaces;
        for (const std::vector<bind::ModuleTagSpace>& spaces :
             module_import.module_spaces) {
            for (const bind::ModuleTagSpace& space : spaces) {
                module_method_spaces.push_back({space.tag, space.count});
            }
        }
        const std::vector<std::uint32_t> own_window_type_codes =
            collect_window_type_codes(project.window_set,
                                      project_own_window_count);
        const codegen::ModuleEcLimitResult limits =
            codegen::scan_module_ec_limits(
                program, nullptr, dependency_programs, identities,
                std::span<const codegen::ModuleEcTagSpace>(
                    module_method_spaces),
                std::span<const std::uint32_t>(own_window_type_codes),
                options.debug_build);
        if (!limits.ok()) {
            for (const std::string& error : limits.errors) {
                context.err << kProgramName << ": " << options.label << ": "
                            << error << "\n";
            }
            return 3;
        }
        auto final_plan = codegen::plan_module_ec_final(
            std::span<const codegen::ModuleEcLibrarySource>(library_space),
            std::span<const codegen::SupportLibraryLimits>(
                limits.own_libraries),
            std::span<const std::vector<model::SupportLib>>(module_tables));
        if (!final_plan.ok()) {
            context.err << kProgramName << ": " << options.label << ": "
                        << final_plan.status().to_string() << "\n";
            return 3;
        }
        const codegen::ModuleEcFinalPlan& plan = final_plan.value();
        std::vector<codegen::ModuleEcLibrarySource> final_space;
        std::vector<codegen::SupportLibraryLimits> final_limits;
        final_space.reserve(plan.rows.size());
        final_limits.reserve(plan.rows.size());
        for (const codegen::ModuleEcFinalRow& row : plan.rows) {
            final_space.push_back({row.short_name, row.guid, row.major,
                                   row.minor, row.declared});
            final_limits.push_back(row.limits);
        }
        auto refreshed_libraries = codegen::refresh_module_ec_libraries(
            std::span<const codegen::ModuleEcLibrarySource>(final_space),
            std::span<const codegen::SupportLibraryLimits>(final_limits),
            project_dir);
        if (!refreshed_libraries.ok()) {
            context.err << kProgramName << ": " << options.label << ": "
                        << refreshed_libraries.status().to_string() << "\n";
            return 3;
        }
        // AST 重映射：程序表类型码、Ref.lib/LibConst/TypeEnum、窗口类型码。
        remap_program_ec_type_codes(program, library_space, plan.map);
        remap_program_ec_refs(program, library_space, plan.map);
        remap_window_type_codes(project.window_set, program, library_space,
                                plan.map);
        // AST 库表同步为 F 顺序，writer/后续诊断按 F 解释 ref.lib。
        program.libraries.clear();
        program.libraries.reserve(plan.rows.size());
        for (const codegen::ModuleEcFinalRow& row : plan.rows) {
            program.libraries.push_back(
                program.arena.strings.intern(row.short_name));
        }
        // 写出 F 表（refresh 已把 GUID/版本/显示名换成本机库）。
        meta.support_libraries.clear();
        meta.support_libraries.reserve(refreshed_libraries.value().size());
        for (const codegen::ModuleEcLibraryRow& row :
             refreshed_libraries.value()) {
            writer::SupportLibraryDescriptor descriptor;
            descriptor.short_name = row.short_name;
            descriptor.guid = row.guid;
            descriptor.major = row.major;
            descriptor.minor = row.minor;
            descriptor.display_name = row.display_name;
            descriptor.command_count_limit = row.limits.command;
            descriptor.object_ref_limit = row.limits.object;
            descriptor.constant_ref_limit = row.limits.constant;
            meta.support_libraries.push_back(std::move(descriptor));
        }
    }

    // 0x0E 分组段：非严格 t2e 从 `代码/<一级子目录>/` 生成扁平目录树，
    // 让 ECL IDE 恢复代码分组（历史实现只写字节码，groups=0 导致 IDE
    // 打开大工程死循环）。严格回环用配置 `保真.分组段` 原样写回；`.ec`
    // 不写 0x0E（writer 跳过）。根目录程序集不分组——无子目录时产物
    // 与旧版逐字节相同。
    if (!extras.strict && !options.module_ec && meta.faithful.groups.empty()) {
        const TxtGroupSegment groups =
            build_txt_group_segment(program, project.window_set);
        if (!groups.bytes.empty()) {
            meta.faithful.groups = groups.bytes;
            context.err << options.label << ": groups=" << groups.groups
                        << " assemblies=" << groups.assemblies << "\n";
        }
    }

    // 非严格 t2e：依赖模块导入的 DLL 声明桩需带 IDE 的“模块导入”标志
    // （0x4）。prune 后 program.dlls 只剩工程自身 DLL + 保留的模块 DLL；
    // 后者按 module_declarations 的 TAG 集合标记。IDE 依据 flag&0x4 区分
    // 模块导入与工程自身 DLL 声明，写 0x0 会让 600+ 模块 DLL 显示为工程
    // 自身声明。严格回环 / `.ec` 模式不走 module_decl_output，不受影响。
    if (module_decl_output) {
        std::unordered_set<std::uint32_t> imported_dlls;
        std::unordered_set<std::uint32_t> imported_types;
        std::unordered_set<std::uint32_t> imported_globals;
        for (const bind::ModuleDeclarationSymbols& symbols :
             module_import.module_declarations) {
            imported_dlls.insert(symbols.dlls.begin(), symbols.dlls.end());
            imported_types.insert(symbols.types.begin(), symbols.types.end());
            imported_globals.insert(symbols.globals.begin(),
                                    symbols.globals.end());
        }
        if (!imported_dlls.empty()) {
            for (ast::DllDecl& dll : program.dlls) {
                if (imported_dlls.find(dll.tag) != imported_dlls.end()) {
                    dll.flag |= model::kDllImportFlag;
                }
            }
        }
        // 类型 0x2 / 全局 0x200：与 DLL 同理，IDE 依据标记位区分模块导入
        // 与工程自身声明（黄金 test3.e：模块类型 69/69 flag=0x2、全局
        // 5/5 flags=0x200）。置 0 会让 IDE 工程树把它们列成工程声明。
        if (!imported_types.empty()) {
            for (ast::TypeDecl& type : program.types) {
                if (imported_types.find(type.tag) != imported_types.end()) {
                    type.flag |= model::kTypeImportFlag;
                }
            }
        }
        if (!imported_globals.empty()) {
            for (std::size_t index = program.globals.begin;
                 index < static_cast<std::size_t>(program.globals.end()) &&
                 index < program.vars.size();
                 ++index) {
                ast::VarDecl& var = program.vars[index];
                if (imported_globals.find(var.tag) != imported_globals.end()) {
                    var.flags |= model::kGlobalImportFlag;
                }
            }
        }
    }

    writer::ContainerWriteRequest request;
    request.program = &program;
    request.from_txt = &meta;
    request.method_sections = strict_sections;
    request.windows =
        project.window_set.windows.empty() ? nullptr : &project.window_set;
    request.events = events;
    request.modules = std::move(module_records);
    request.module_ec = options.module_ec;
    request.debug_build = options.debug_build;
    request.lossy_gbk = options.lossy_gbk;
    auto written = writer::write_container(request);
    if (!written.ok()) {
        context.err << kProgramName << ": " << options.label << ": "
                    << written.status().to_string() << "\n";
        return 3;
    }
    const std::vector<std::uint8_t>& container_bytes = written.value();
    stage_timer.mark("write_container");

    // B102：`ec` 文本工程输出实现模块时，目标已是声明桩则拒绝覆盖
    // （t2e/emit-e 等写 `.e` 的通路不在本检查范围）。
    if (options.module_ec) {
        if (const int code = guard_ec_target_overwrite(
                context.err, options.label, output_path, false,
                options.force);
            code != 0) {
            return code;
        }
    }

    std::string directory;
    if (auto status = ensure_parent_directory(output_path, directory);
        !status.ok()) {
        context.err << kProgramName << ": " << options.label << ": " << status.to_string() << "\n";
        return 3;
    }
    if (auto status = common::write_all(output_path, container_bytes);
        !status.ok()) {
        context.err << kProgramName << ": " << options.label << ": 写入失败 "
                    << output_path << ": " << status.to_string() << "\n";
        // 写失败可能留下截断文件；不保留半成品。
        (void)common::remove_file(output_path);
        return 3;
    }
    stage_timer.mark("write_e");

    if (options.module_ec) {
        // `.ec` 模式不写 `.etags.json`（它是 `.e` 文本回环的边车）。
        std::size_t public_actions = 0;
        if (!meta.faithful.public_actions.empty()) {
            for (std::size_t offset = 0;
                 offset + 8 <= meta.faithful.public_actions.size();
                 offset += 8) {
                const std::uint8_t* record =
                    meta.faithful.public_actions.data() + offset;
                const std::uint32_t action =
                    static_cast<std::uint32_t>(record[4]) |
                    (static_cast<std::uint32_t>(record[5]) << 8) |
                    (static_cast<std::uint32_t>(record[6]) << 16) |
                    (static_cast<std::uint32_t>(record[7]) << 24);
                if (action == 1) ++public_actions;
            }
        } else {
            for (const ast::Assembly& assembly : program.assemblies) {
                if ((assembly.attr & 1u) != 0 &&
                    (assembly.tag >> 24) == 0x49u) {
                    ++public_actions;
                }
            }
        }
        context.out << options.label << ": file=" << output_path
                    << " bytes=" << container_bytes.size()
                    << " methods=" << program.methods.size()
                    << " public_actions=" << public_actions << "\n";
        if (stats_flag) stage_timer.print(context.err);
        return 0;
    }

    EtagsBuildResult etags = build_etags_json(program);
    const std::string& etags_json = etags.json;
    const std::string etags_path = output_path + ".etags.json";
    if (auto status = common::write_all(
            etags_path,
            std::span<const std::uint8_t>(
                reinterpret_cast<const std::uint8_t*>(etags_json.data()),
                etags_json.size()));
        !status.ok()) {
        context.err << kProgramName << ": " << options.label << ": 写入失败 "
                    << etags_path << ": " << status.to_string() << "\n";
        return 3;
    }
    stage_timer.mark("write_etags");

    const std::size_t tag_count = etags.count;
    const std::size_t file_count = count_project_files(project_dir);
    stage_timer.mark("count_files");
    std::size_t module_count = module_import.stats.modules;
    std::size_t module_methods = module_import.stats.public_methods;
    if (module_decls) {
        module_count = project.module_decls.size();
        module_methods = 0;
        for (std::size_t i = 0; i < program.methods.size(); ++i) {
            if (i < project.method_module.size() &&
                project.method_module[i] != 0) {
                ++module_methods;
            }
        }
    }
    context.out << options.label << ": files=" << file_count
                << " methods=" << program.methods.size()
                << " bytes=" << container_bytes.size()
                << " etags=" << tag_count
                << " modules=" << module_count
                << " module_methods=" << module_methods
                << " tagmap=" << module_import.stats.tag_entries << "\n";
    if (stats_flag) stage_timer.print(context.err);
    return 0;
}


}  // namespace ecxx::cli
