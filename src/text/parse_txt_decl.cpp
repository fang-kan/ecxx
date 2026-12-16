// ecxx — parse_txt 配置/声明/文件装载（批 53 从 parse_txt.cpp 原样拆出）。
#include "text/parse_txt_internal.h"

#include <cerrno>

namespace ecxx::text {
namespace {

// 窗口声明资源保留目录：`资源/窗口资源/` 下文件不是资源常量载荷
// （可能含图片、图片组 .bin 以及未来声音等）。整棵子树都跳过：无清单
// 全量合成、孤立告警、旧“名字=stem”常量匹配、模块资源合成。
// 旧 `资源/图片/` 不再是保留目录，按普通子目录遵守资源进入规则。
constexpr std::string_view kWindowImageResourcePrefix = "资源/窗口资源/";

bool is_window_image_resource(std::string_view relative) {
    return relative.rfind(kWindowImageResourcePrefix, 0) == 0;
}

}  // namespace

// 定义在本文件后部；资源自动合成先在此前置声明。
bool valid_utf8(std::span<const std::uint8_t> bytes);
std::string resource_stem(std::string_view relative);
bool legacy_resource_match(std::string_view relative,
                           std::string_view constant_name, bool text_resource);
bool resolve_manifest_resource_path(std::string_view project_dir,
                                    std::string_view file,
                                    std::string& relative_out,
                                    std::filesystem::path& path_out,
                                    std::string& error);

VarDecl ProjectParser::make_var_decl(
    std::string_view name, std::uint32_t type, std::uint32_t flags,
    std::uint8_t dims, const std::vector<std::uint32_t>& dim_lengths,
    std::string_view remark, bool count) {
    VarDecl decl;
    decl.tag = next_var_tag_++;
    decl.type = type;
    decl.flags = flags;
    decl.dims = dims;
    decl.dim_lens = builder_.add_dim_lens(
        std::span<const std::uint32_t>(dim_lengths.data(), dim_lengths.size()));
    decl.name = builder_.intern(name);
    decl.remark = builder_.intern(remark);
    if (count) ++declared_vars_;
    return decl;
}

void ProjectParser::push_var(VarDecl decl) {
    result_.program.vars.push_back(decl);
}

std::uint32_t ProjectParser::library_type_code(std::string_view name) {
    const auto found = library_type_ids_.find(name);
    if (found != library_type_ids_.end()) return found->second;
    // 按 resolve_pending 的规范化顺序（krnln 在首位、去重）逐库加载；
    // 只加载尚未处理的库，类型名表在进程内复用。
    std::vector<std::string> normalized;
    normalized.push_back("krnln");
    for (const std::string& library : library_names_) {
        if (library.empty()) continue;
        if (std::find(normalized.begin(), normalized.end(), library) ==
            normalized.end()) {
            normalized.push_back(library);
        }
    }
    for (std::size_t i = 0; i < normalized.size(); ++i) {
        if (!library_types_loaded_.insert(i).second) continue;
        libmeta_set_.load(normalized[i], project_dir_);
        const LibMetadata* metadata = libmeta_set_.find(normalized[i]);
        if (metadata == nullptr || !metadata->valid()) continue;
        const std::uint32_t high =
            static_cast<std::uint32_t>((i + 1) << 16);
        for (std::size_t t = 0; t < metadata->info->types.size(); ++t) {
            const libmeta::DataTypeInfo& type = metadata->info->types[t];
            const std::uint32_t code =
                high | static_cast<std::uint32_t>(t + 1);
            if (!type.name.empty()) {
                library_type_ids_.emplace(type.name, code);
            }
            if (!type.eg_name.empty()) {
                library_type_ids_.emplace(type.eg_name, code);
            }
        }
    }
    const auto loaded = library_type_ids_.find(name);
    return loaded == library_type_ids_.end() ? 0 : loaded->second;
}

std::uint32_t ProjectParser::type_code_for(std::string_view name,
                                           const ParseContext& ctx) {
    const std::string trimmed = trim_copy(name);
    if (trimmed.empty()) return 0;
    // e2t 对无法命名的类型码输出 `<TAG:xxxxxxxx>`（模块私有类型/陈旧引用）。
    // 严格回环必须原样保留该数值，否则 DLL 参数/返回类型的 0x300 字节变化。
    if (trimmed.size() > 6 && trimmed.rfind("<TAG:", 0) == 0 &&
        trimmed.back() == '>') {
        const std::string digits =
            trimmed.substr(5, trimmed.size() - 6);
        std::uint32_t value = 0;
        bool valid = !digits.empty() && digits.size() <= 8;
        for (const char ch : digits) {
            std::uint32_t nibble = 0;
            if (ch >= '0' && ch <= '9') {
                nibble = static_cast<std::uint32_t>(ch - '0');
            } else if (ch >= 'a' && ch <= 'f') {
                nibble = static_cast<std::uint32_t>(ch - 'a') + 10u;
            } else if (ch >= 'A' && ch <= 'F') {
                nibble = static_cast<std::uint32_t>(ch - 'A') + 10u;
            } else {
                valid = false;
                break;
            }
            value = (value << 4) | nibble;
        }
        if (valid) return value;
    }
    static const std::unordered_map<std::string, std::uint32_t> builtins = {
        {"通用型", 0x80000000u},   {"逻辑型", 0x80000002u},
        {"日期时间型", 0x80000003u}, {"文本型", 0x80000004u},
        {"字节集", 0x80000005u},   {"子程序指针", 0x80000006u},
        {"语句型", 0x80000008u},   {"字节型", 0x80000101u},
        {"短整数型", 0x80000201u}, {"整数型", 0x80000301u},
        {"长整数型", 0x80000401u}, {"小数型", 0x80000501u},
        {"双精度小数型", 0x80000601u}, {"对象", 65584u},
        {"变体型", 65585u},
        // C23-2：`窗口组件` 是支持库组件型的父类型占位（库类型基址
        // 0x00010000，类型下标 0，state 无 bit6），不是某个具体组件。
        // 必须原样保留类型码；不能落到 0（ECL 会按整数型读取）。
        {"窗口组件", 0x00010000u},
    };
    const auto builtin = builtins.find(trimmed);
    if (builtin != builtins.end()) return builtin->second;
    // 类程序集名与 `.数据类型` 名都可直接作类型码；类 TAG 本身即类型码。
    const auto klass = class_type_ids_.find(trimmed);
    if (klass != class_type_ids_.end()) return klass->second;
    // R10-5：模块声明优先解析本模块同名类型。
    if (current_module_ != 0 &&
        current_module_ - 1 < module_type_ids_.size()) {
        const auto local =
            module_type_ids_[current_module_ - 1].find(trimmed);
        if (local != module_type_ids_[current_module_ - 1].end()) {
            return local->second;
        }
    }
    const auto custom = type_ids_.find(trimmed);
    if (custom != type_ids_.end()) return custom->second;
    // 前置能力：原生 txt 工程可直接声明已安装支持库的类型名（如“记录集”
    // “超级列表框”）。按规范化库顺序 + 按需 libmeta 解析；找不到仍按
    // 原有“未定义的数据类型”警告处理，不误判为其他类型。
    if (const std::uint32_t library_type = library_type_code(trimmed);
        library_type != 0) {
        return library_type;
    }
    warn(trimmed, ctx, "未定义的数据类型", true, 0, true);
    return 0;
}

std::uint32_t ProjectParser::parse_flags(std::string_view field, int kind) {
    const std::string trimmed = trim_copy(field);
    std::uint32_t flags = 0;
    const auto has = [&trimmed](std::string_view word) {
        std::size_t pos = 0;
        while (pos < trimmed.size()) {
            while (pos < trimmed.size() && ascii_space(trimmed[pos])) ++pos;
            const std::size_t begin = pos;
            while (pos < trimmed.size() && !ascii_space(trimmed[pos])) ++pos;
            if (trimmed.substr(begin, pos - begin) == word) return true;
        }
        return false;
    };
    switch (kind) {
        case 0:  // 全局变量（ECL：公开=0x100；0x200 不是公开位）
            if (has("公开")) flags |= 0x100u;
            if (has("静态")) flags |= 1u;
            break;
        case 1:  // 局部变量
            if (has("静态")) flags |= 1u;
            break;
        case 2:  // 程序集变量 / 类型成员
            if (has("公开")) flags |= 2u;
            break;
        case 3:  // 参数 / DLL 参数
            if (has("参考")) flags |= 2u;
            if (has("可空")) flags |= 4u;
            if (has("数组")) flags |= 8u;
            break;
        default: break;
    }
    return flags;
}

std::uint8_t ProjectParser::parse_dims(
    std::string_view field, std::vector<std::uint32_t>& lengths) {
    const std::string text = strip_outer_quotes(trim(field));
    if (trim(text).empty()) return 0;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t comma = text.find(',', start);
        const std::string_view part =
            trim(comma == std::string::npos
                     ? std::string_view(text).substr(start)
                     : std::string_view(text).substr(start, comma - start));
        if (!part.empty()) {
            lengths.push_back(static_cast<std::uint32_t>(
                std::strtoul(std::string(part).c_str(), nullptr, 10)));
        } else {
            lengths.push_back(0);
        }
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return static_cast<std::uint8_t>(lengths.size());
}

// ---------- 文件读取/加载 ----------

common::Result<SourceFile> ProjectParser::read_source_file(
    const FileEntry& entry) {
    auto text = read_text_file(entry.path);
    if (!text.ok()) return text.status();
    SourceFile file;
    file.relative = entry.relative;
    file.lines = split_lines(text.value());
    file.line_offsets.reserve(file.lines.size());
    std::uint32_t offset = 0;
    for (const std::string& line : file.lines) {
        file.line_offsets.push_back(offset);
        offset += static_cast<std::uint32_t>(line.size() + 1);  // '\n'
    }
    file.file_id = builder_.intern(file.relative);
    return file;
}

common::Status ProjectParser::load_config() {
    const std::filesystem::path path =
        path_from_utf8(common::path_join(project_dir_, "配置.config.json"));
    std::error_code error;
    if (!std::filesystem::exists(path, error)) {
        return {};
    }
    auto text = read_text_file(path);
    if (!text.ok()) return text.status();
    auto parsed = common::json::parse(text.value());
    if (!parsed.ok()) {
        return common::Status::failure("配置.config.json 解析失败: " +
                                       parsed.status().to_string());
    }
    const common::json::Value& config = parsed.value();
    if (!config.is_object()) {
        return common::Status::failure("配置.config.json 根节点不是对象");
    }
    if (const common::json::Value* value = config.find("程序类型");
        value != nullptr && value->is_number()) {
        result_.meta.program_type = static_cast<int>(value->as_int64());
    }
    if (const common::json::Value* value = config.find("名称");
        value != nullptr && value->is_string()) {
        result_.meta.name = value->as_string();
    }
    if (const common::json::Value* value = config.find("作者");
        value != nullptr && value->is_string()) {
        result_.meta.author = value->as_string();
    }
    if (const common::json::Value* value = config.find("描述");
        value != nullptr && value->is_string()) {
        result_.meta.description = value->as_string();
    }
    if (const common::json::Value* value = config.find("版本");
        value != nullptr && value->is_object()) {
        if (const common::json::Value* major = value->find("主版本");
            major != nullptr && major->is_number()) {
            result_.meta.version_major = static_cast<int>(major->as_int64());
        }
        if (const common::json::Value* minor = value->find("次版本");
            minor != nullptr && minor->is_number()) {
            result_.meta.version_minor = static_cast<int>(minor->as_int64());
        }
    }
    if (const common::json::Value* value = config.find("支持库");
        value != nullptr && value->is_array()) {
        for (const common::json::Value& item : value->items()) {
            std::string name;
            if (item.is_string()) {
                name = item.as_string();
            } else if (item.is_object()) {
                if (const common::json::Value* short_name = item.find("短名");
                    short_name != nullptr && short_name->is_string()) {
                    name = short_name->as_string();
                }
            }
            if (!name.empty()) {
                if (std::find(library_names_.begin(), library_names_.end(),
                              name) == library_names_.end()) {
                    library_names_.push_back(std::move(name));
                }
            }
        }
    }
    if (const common::json::Value* value = config.find("模块");
        value != nullptr && value->is_array()) {
        for (const common::json::Value& item : value->items()) {
            ModuleSpec spec;
            if (item.is_string()) {
                spec.path = item.as_string();
            } else if (item.is_object()) {
                if (const common::json::Value* path_value = item.find("路径");
                    path_value != nullptr && path_value->is_string()) {
                    spec.path = path_value->as_string();
                }
                if (const common::json::Value* name_value = item.find("名称");
                    name_value != nullptr && name_value->is_string()) {
                    spec.name = name_value->as_string();
                }
                spec.continue_public = config_flag(item.find("继续公开"));
                // 严格回环携带的 0x0C 记录字段（t2e-strict-roundtrip-plan
                // §4.2 A / §5.7）。
                if (const common::json::Value* size_value = item.find("大小");
                    size_value != nullptr && size_value->is_number()) {
                    spec.file_size = static_cast<std::uint32_t>(
                        size_value->as_int64());
                }
                if (const common::json::Value* time_value = item.find("时间");
                    time_value != nullptr && time_value->is_number()) {
                    spec.file_time = static_cast<std::uint64_t>(
                        time_value->as_int64());
                }
                if (const common::json::Value* flags_value = item.find("标志");
                    flags_value != nullptr && flags_value->is_number()) {
                    spec.flags = static_cast<std::uint32_t>(
                        flags_value->as_int64());
                }
                if (const common::json::Value* sha_value = item.find("SHA256");
                    sha_value != nullptr && sha_value->is_string()) {
                    spec.sha256 = sha_value->as_string();
                }
                if (const common::json::Value* ranges = item.find("区间");
                    ranges != nullptr && ranges->is_array()) {
                    spec.has_ranges = true;
                    for (const common::json::Value& range : ranges->items()) {
                        if (!range.is_object()) continue;
                        ModuleRange entry;
                        if (const common::json::Value* first =
                                range.find("首TAG");
                            first != nullptr) {
                            // `0x` 前缀的十六进制或十进制文本。
                            if (first->is_string()) {
                                entry.tag = static_cast<std::uint32_t>(
                                    std::strtoul(first->as_string().c_str(),
                                                 nullptr, 0));
                            } else if (first->is_number()) {
                                entry.tag = static_cast<std::uint32_t>(
                                    first->as_int64());
                            }
                        }
                        if (const common::json::Value* count =
                                range.find("个数");
                            count != nullptr && count->is_number()) {
                            entry.count = static_cast<std::uint32_t>(
                                count->as_int64());
                        }
                        spec.ranges.push_back(entry);
                    }
                }
            }
            // 未知键忽略；路径/名称都缺失的项没有导入意义，保持既有行为跳过。
            if (!spec.import_path().empty()) {
                result_.meta.modules.push_back(std::move(spec));
            }
        }
    }
    if (const common::json::Value* value = config.find("_e2t模式");
        value != nullptr && value->is_string()) {
        if (value->as_string() == "0xC") {
            result_.meta.has_module_records = true;
        } else if (value->as_string() == "0xE") {
            strict_ = true;
            result_.strict = true;
        }
    }
    // 保真.程序集顺序：严格回环按源 `.e` 的程序集表顺序恢复，而不是
    // 依赖 代码/ 目录扫描顺序（分组目录会改变扫描序）。
    if (const common::json::Value* faithful = config.find("保真");
        faithful != nullptr && faithful->is_object()) {
        if (const common::json::Value* order = faithful->find("程序集顺序");
            order != nullptr && order->is_array()) {
            for (const common::json::Value& item : order->items()) {
                if (item.is_string()) assembly_order_.push_back(item.as_string());
            }
        }
        if (const common::json::Value* files = faithful->find("程序集文件");
            files != nullptr && files->is_array()) {
            for (const common::json::Value& item : files->items()) {
                if (item.is_string()) {
                    assembly_file_order_.push_back(item.as_string());
                }
            }
        }
    }
    if (const common::json::Value* value = config.find("窗口顺序");
        value != nullptr && value->is_array()) {
        for (const common::json::Value& item : value->items()) {
            if (item.is_string()) {
                result_.window_order.push_back(item.as_string());
            }
        }
    }
    return {};
}

common::Status ProjectParser::load_root_files() {
    const auto load = [this](std::string_view name,
                             SourceFile& target) -> common::Status {
        const std::filesystem::path path =
            path_from_utf8(common::path_join(project_dir_, name));
        std::error_code error;
        if (!std::filesystem::exists(path, error)) return {};
        FileEntry entry{path, std::string(name)};
        auto file = read_source_file(entry);
        if (!file.ok()) return file.status();
        target = file.take();
        return {};
    };
    if (auto status = load("全局变量.e.txt", globals_file_); !status.ok()) {
        return status;
    }
    if (auto status = load("常量.e.txt", consts_file_); !status.ok()) {
        return status;
    }
    if (auto status = load("自定义类型.e.txt", types_file_); !status.ok()) {
        return status;
    }
    if (auto status = load("DLL.e.txt", dlls_file_); !status.ok()) return status;
    // 混写支持：工程根目录额外扫描 `*.e.txt`（非递归），排除上面 4 个标准
    // 声明文件。这些文件可同时含 `.常量`/`.全局变量`/`.DLL命令`/`.数据类型`/
    // `.程序集`/`.子程序`，由 parse_mixed_file 按段解析。
    {
        std::vector<FileEntry> entries;
        const std::filesystem::path root = path_from_utf8(project_dir_);
        const auto keep = [](std::string_view name) {
            if (!ends_with(name, ".e.txt")) return false;
            return name != "全局变量.e.txt" && name != "常量.e.txt" &&
                   name != "自定义类型.e.txt" && name != "DLL.e.txt";
        };
        if (auto status = collect_entries(root, "", false, keep, entries);
            !status.ok()) {
            return status;
        }
        mixed_root_files_.reserve(entries.size());
        for (const FileEntry& entry : entries) {
            auto file = read_source_file(entry);
            if (!file.ok()) return file.status();
            mixed_root_files_.push_back(file.take());
        }
    }
    // E5：工程图标。`图标.ico` 优先，缺失回退 `资源/default.ico`。
    for (const std::string_view name : {std::string_view("图标.ico"),
                                        std::string_view("资源/default.ico")}) {
        const std::string path = common::path_join(project_dir_, name);
        if (!common::path_exists(path)) continue;
        auto bytes = common::read_all(path);
        if (!bytes.ok()) return bytes.status();
        result_.icon = bytes.take();
        break;
    }
    return {};
}

common::Status ProjectParser::load_code_files() {
    const std::filesystem::path directory =
        path_from_utf8(common::path_join(project_dir_, "代码"));
    std::error_code error;
    if (!std::filesystem::exists(directory, error)) return {};
    if (!std::filesystem::is_directory(directory, error)) return {};
    std::vector<FileEntry> entries;
    auto status = collect_entries(
        directory, "代码/", true,
        [](std::string_view name) { return ends_with(name, ".e.txt"); },
        entries);
    if (!status.ok()) return status;
    code_files_.reserve(entries.size());
    for (const FileEntry& entry : entries) {
        auto file = read_source_file(entry);
        if (!file.ok()) return file.status();
        code_files_.push_back(file.take());
    }
    // 严格回环：`保真.程序集文件` 给出精确的程序表顺序（同名程序集也唯一），
    // 优先于名字排序/目录扫描顺序。
    if (!assembly_file_order_.empty()) {
        std::unordered_map<std::string, std::size_t> rank;
        rank.reserve(assembly_file_order_.size() * 2 + 1);
        for (std::size_t i = 0; i < assembly_file_order_.size(); ++i) {
            rank.emplace(assembly_file_order_[i], i);
        }
        std::stable_sort(
            code_files_.begin(), code_files_.end(),
            [&rank](const SourceFile& a, const SourceFile& b) {
                const auto left = rank.find(a.relative);
                const auto right = rank.find(b.relative);
                const std::size_t left_rank =
                    left == rank.end() ? rank.size() : left->second;
                const std::size_t right_rank =
                    right == rank.end() ? rank.size() : right->second;
                if (left_rank != right_rank) return left_rank < right_rank;
                return a.relative < b.relative;
            });
        return {};
    }
    // 严格回环：`保真.程序集顺序` 优先于目录扫描顺序。
    if (!assembly_order_.empty()) {
        std::unordered_map<std::string, std::size_t> rank;
        rank.reserve(assembly_order_.size() * 2 + 1);
        for (std::size_t i = 0; i < assembly_order_.size(); ++i) {
            rank.emplace(assembly_order_[i], i);
        }
        const auto file_assembly = [](const SourceFile& file) {
            for (const std::string& line : file.lines) {
                const std::string_view trimmed = trim_left(line);
                Directive directive;
                if (!split_directive(trimmed, directive)) continue;
                if (directive.name != "程序集") continue;
                const std::vector<std::string> fields =
                    split_fields(directive.rest);
                if (fields.empty()) return std::string();
                return trim_copy(fields[0]);
            }
            return std::string();
        };
        std::stable_sort(
            code_files_.begin(), code_files_.end(),
            [&rank, &file_assembly](const SourceFile& a, const SourceFile& b) {
                const auto left = rank.find(file_assembly(a));
                const auto right = rank.find(file_assembly(b));
                const std::size_t left_rank =
                    left == rank.end() ? rank.size() : left->second;
                const std::size_t right_rank =
                    right == rank.end() ? rank.size() : right->second;
                return left_rank < right_rank;
            });
    }
    return {};
}

// 严格回环：`保真.程序集文件` 与 `保真.程序集顺序` 一起恢复空程序集名。
// e2t 把空名程序集渲染成占位 `程序集`；只有 `程序集顺序` 能证明它原本为空
// （非空名会逐项出现在该数组里）。仅当对应关系唯一时才改写，否则保持文本

void ProjectParser::apply_assembly_file_fidelity() {
    if (!strict_ || assembly_file_order_.empty()) return;
    ast::Program& program = result_.program;
    if (assembly_file_order_.size() != program.assemblies.size()) return;
    constexpr std::string_view kPlaceholder = "程序集";
    const auto assembly_name = [&program](const ast::Assembly& assembly) {
        return assembly.name != 0
                   ? std::string(ast::string_at(program, assembly.name))
                   : std::string();
    };
    std::size_t placeholders = 0;
    for (const ast::Assembly& assembly : program.assemblies) {
        if (assembly_name(assembly) == kPlaceholder) ++placeholders;
    }
    if (placeholders == 0) return;
    // `程序集顺序` 与程序表同长：每个程序集都携带名字（空名字符串也写入），
    // 逐项对齐即可判定空名，不需要子序列推断。
    if (assembly_order_.size() == program.assemblies.size()) {
        for (std::size_t i = 0; i < program.assemblies.size(); ++i) {
            ast::Assembly& assembly = program.assemblies[i];
            const std::string name = assembly_name(assembly);
            const std::string& expected = assembly_order_[i];
            if (expected.empty()) {
                if (name.empty()) continue;
                if (name != kPlaceholder) return;  // 文本/保真不对应，不猜
                assembly.name = 0;
                continue;
            }
            if (name != expected) return;  // 占位名与真实名不对应，不猜
        }
        return;
    }
    std::size_t order_placeholders = 0;
    for (const std::string& name : assembly_order_) {
        if (name == kPlaceholder) ++order_placeholders;
    }
    if (order_placeholders != 0) {
        // `程序集顺序` 里出现占位名：存在“字面名为程序集”的程序集，无法
        // 可靠区分哪一个占位项原本为空；不猜测。
        return;
    }
    // 所有非占位名必须按顺序与 `程序集顺序` 逐项一致；否则文本与保真
    // 记录不对应，保持原样交给 writer 报错。
    std::size_t next = 0;
    for (const ast::Assembly& assembly : program.assemblies) {
        const std::string name = assembly_name(assembly);
        if (name == kPlaceholder) continue;
        if (next >= assembly_order_.size() ||
            assembly_order_[next] != name) {
            return;
        }
        ++next;
    }
    if (next != assembly_order_.size()) return;
    // 唯一解：所有占位名原本都是空名。
    for (ast::Assembly& assembly : program.assemblies) {
        if (assembly_name(assembly) == kPlaceholder) assembly.name = 0;
    }
}

common::Status ProjectParser::load_windows_and_resources() {
    const std::filesystem::path window_dir =
        path_from_utf8(common::path_join(project_dir_, "窗口"));
    std::error_code error;
    if (std::filesystem::exists(window_dir, error) &&
        std::filesystem::is_directory(window_dir, error)) {
        if (auto status = collect_entries(
                window_dir, "窗口/", true,
                [](std::string_view name) {
                    return ends_with(name, ".form.json");
                },
                window_entries_);
            !status.ok()) {
            return status;
        }
    }
    // e2txt 工程把部分窗口的 form.json 放在 `代码/` 下（如客户端
    // `代码/核注清单/窗口_核注清单_*.form.json`）。递归收集并追加在
    // `窗口/` 之后，按相对路径去重；不改变 `窗口/` 的既有顺序。
    const std::filesystem::path code_dir =
        path_from_utf8(common::path_join(project_dir_, "代码"));
    if (std::filesystem::exists(code_dir, error) &&
        std::filesystem::is_directory(code_dir, error)) {
        std::vector<FileEntry> code_form_entries;
        if (auto status = collect_entries(
                code_dir, "代码/", true,
                [](std::string_view name) {
                    return ends_with(name, ".form.json");
                },
                code_form_entries);
            !status.ok()) {
            return status;
        }
        std::unordered_set<std::string> seen;
        seen.reserve(window_entries_.size() + code_form_entries.size());
        for (const FileEntry& entry : window_entries_) {
            seen.insert(entry.relative);
        }
        for (FileEntry& entry : code_form_entries) {
            if (seen.insert(entry.relative).second) {
                window_entries_.push_back(std::move(entry));
            }
        }
    }
    // 按文件排序后读入；名称排序由 collect_entries 保证。
    std::vector<ParseTxtWindow> windows;
    windows.reserve(window_entries_.size());
    for (const FileEntry& entry : window_entries_) {
        auto text = read_text_file(entry.path);
        if (!text.ok()) return text.status();
        ParseTxtWindow window;
        window.relative_path = entry.relative;
        window.json = text.value();
        std::string stem = path_from_utf8_bytes(entry.path.filename());
        if (ends_with(stem, ".form.json")) {
            stem.resize(stem.size() - std::strlen(".form.json"));
        }
        window.name = stem;
        auto parsed = common::json::parse(window.json);
        if (parsed.ok() && parsed.value().is_object()) {
            const common::json::Value& object = parsed.value();
            if (const common::json::Value* value = object.find("名称");
                value != nullptr && value->is_string() &&
                !value->as_string().empty()) {
                window.name = value->as_string();
            }
            // 新格式 `绑定程序集` 优先；旧 e2t/严格产物仍是 `类名`。
            const common::json::Value* class_value =
                object.find("绑定程序集");
            if (class_value == nullptr || !class_value->is_string()) {
                class_value = object.find("类名");
            }
            if (class_value != nullptr && class_value->is_string()) {
                window.class_name = class_value->as_string();
            }
            std::string remark;
            if (const common::json::Value* value = object.find("备注");
                value != nullptr && value->is_string()) {
                remark = value->as_string();
            }
            ast::Window decl;
            decl.name = builder_.intern(window.name);
            decl.remark = builder_.intern(remark);
            result_.program.windows.push_back(decl);
        } else {
            ParseContext ctx{entry.relative, 1, 0, 0};
            warn(stem, ctx, "窗口 form JSON 解析失败", false);
            ast::Window decl;
            decl.name = builder_.intern(window.name);
            result_.program.windows.push_back(decl);
        }
        window_names_.insert(window.name);
        windows.push_back(std::move(window));
    }
    // 配置窗口顺序优先，其余保持文件名顺序。
    std::unordered_map<std::string, std::size_t> by_name;
    for (std::size_t i = 0; i < windows.size(); ++i) {
        by_name.emplace(windows[i].name, i);
    }
    std::vector<bool> used(windows.size(), false);
    for (const std::string& name : result_.window_order) {
        const auto found = by_name.find(name);
        if (found != by_name.end() && !used[found->second]) {
            used[found->second] = true;
            result_.windows.push_back(windows[found->second]);
        }
    }
    for (std::size_t i = 0; i < windows.size(); ++i) {
        if (!used[i]) result_.windows.push_back(windows[i]);
    }

    // 资源/：只列文件与 desc。按 R8，`资源.desc.json` 原样保留。
    const std::filesystem::path resource_dir =
        path_from_utf8(common::path_join(project_dir_, "资源"));
    if (std::filesystem::exists(resource_dir, error) &&
        std::filesystem::is_directory(resource_dir, error)) {
        if (auto status = collect_entries(
                resource_dir, "资源/", true,
                [](std::string_view) { return true; }, resource_entries_);
            !status.ok()) {
            return status;
        }
        for (const FileEntry& entry : resource_entries_) {
            std::error_code size_error;
            const std::uintmax_t size =
                std::filesystem::file_size(entry.path, size_error);
            ParseTxtResourceFile info;
            info.relative_path = entry.relative;
            info.size = size_error ? 0 : static_cast<std::uint64_t>(size);
            result_.resources.push_back(std::move(info));
            if (ends_with(entry.relative, "资源.desc.json")) {
                auto desc = read_text_file(entry.path);
                if (desc.ok()) result_.resource_desc_json = desc.take();
            }
        }
        // 清单（新 schema 或旧 map）；缺失时保持“名字 = 文件 stem”旧行为。
        auto manifest = load_resource_manifest(project_dir_);
        if (!manifest.ok()) return manifest.status();
        if (manifest.value().present) {
            result_.resource_manifest = manifest.take();
        }
    }
    return {};

}

// 资源进入规则（用户决策 2026-12-10）：
// - 无 `资源.desc.json`：`资源/` 下所有非保留文件（递归）自动合成为二进制
//   资源常量；显式 `.常量` 已消耗的文件优先，保留其声明的 kind。
// - 有 `资源.desc.json`：清单即白名单，只合成登记条目；未登记文件忽略。
// 本函数在 `record_new_module_nodes(0)` 之前调用，保证常量表/模块归属平行。
void ProjectParser::finalize_project_resources() {
    ast::Program& program = result_.program;
    std::vector<std::string> skipped;
    const auto append_skipped_warning = [this, &skipped](std::string message) {
        if (skipped.empty()) return;
        std::sort(skipped.begin(), skipped.end());
        message = "资源/ 下 " + std::to_string(skipped.size()) +
                  " 个文件" + message + ": ";
        constexpr std::size_t kMaxListed = 10;
        for (std::size_t i = 0; i < skipped.size() && i < kMaxListed; ++i) {
            if (i != 0) message += ", ";
            message += skipped[i];
        }
        if (skipped.size() > kMaxListed) message += " 等";
        ParseContext ctx;
        ctx.file = "资源/";
        warn(std::string(), ctx, std::move(message), false);
    };
    const auto push_constant = [this, &program](ConstDecl decl,
                                                const std::string& name,
                                                const std::string& relative) {
        const_name_ids_[name] = decl.tag;
        used_resource_files_.insert(relative);
        program.consts.push_back(std::move(decl));
        result_.const_explicit_tags.push_back(0);
    };

    if (!result_.resource_manifest.present) {
        for (const FileEntry& entry : resource_entries_) {
            if (entry.relative == std::string(kResourceManifestRelativePath) ||
                entry.relative == "资源/default.ico") {
                // default.ico 是工程图标回退（E5），不是资源常量。
                continue;
            }
            // `资源/窗口资源/` 是窗口声明资源保留目录：不是资源常量载荷。
            if (is_window_image_resource(entry.relative)) continue;
            // 显式 `.常量` 已消耗该文件：保留其声明的 kind/备注，不重复合成。
            if (used_resource_files_.find(entry.relative) !=
                used_resource_files_.end()) {
                continue;
            }
            const std::string name = resource_stem(entry.relative);
            if (name.empty()) {
                skipped.push_back(entry.relative);
                continue;
            }
            if (const_name_ids_.find(name) != const_name_ids_.end()) {
                resource_errors_.push_back(
                    "资源文件 " + entry.relative + " 推导出的常量名「" + name +
                    "」与已有常量同名");
                continue;
            }
            auto bytes = common::read_all(path_from_utf8_bytes(entry.path));
            if (!bytes.ok()) {
                resource_errors_.push_back(
                    "读取资源文件失败: 文件「" + entry.relative + "」: " +
                    bytes.status().to_string());
                continue;
            }
            ConstDecl decl;
            decl.tag = next_const_tag_++;
            decl.name = builder_.intern(name);
            decl.loc.file_id = builder_.intern(entry.relative);
            decl.kind = LitKind::Const;
            decl.bytes = builder_.add_blob(bytes.value());
            decl.flags = 0;
            push_constant(std::move(decl), name, entry.relative);
        }
        append_skipped_warning("无法推导出常量名，已跳过");
        return;
    }

    const std::string manifest_path(
        result_.resource_manifest.relative_path);
    for (const ResourceManifestEntry& entry :
         result_.resource_manifest.entries) {
        // 已由 `.常量` 行声明：该路径已完成 kind 交叉校验/缺文件校验。
        if (const_name_ids_.find(entry.name) != const_name_ids_.end()) {
            continue;
        }
        if (entry.name.empty()) {
            skipped.push_back("（空资源名）");
            continue;
        }
        const bool text_resource = entry.kind == "text";
        std::string relative;
        std::filesystem::path path;
        bool have_path = false;
        if (entry.has_file) {
            std::string error;
            if (!resolve_manifest_resource_path(project_dir_, entry.file,
                                                relative, path, error)) {
                resource_errors_.push_back(
                    "资源「" + entry.name + "」清单 file 非法: " + error +
                    "（清单: " + manifest_path + "）");
                continue;
            }
            have_path = true;
        } else {
            // 旧 map 条目无 file：继续按“名字 = 文件 stem”旧约定定位。
            for (const FileEntry& file : resource_entries_) {
                if (file.relative.rfind("资源/", 0) != 0) continue;
                if (is_window_image_resource(file.relative)) continue;
                if (legacy_resource_match(file.relative, entry.name,
                                          text_resource)) {
                    relative = file.relative;
                    path = file.path;
                    have_path = true;
                    break;
                }
            }
        }
        const std::string expected =
            have_path ? relative
                      : "资源/" + entry.name + (text_resource ? ".txt" : "");
        ParseContext ctx;
        ctx.file = manifest_path;
        if (!have_path || !common::path_exists(path_from_utf8_bytes(path))) {
            if (options_.tolerate_missing_resource) {
                warn(entry.name, ctx, "未找到资源文件: " + expected, false);
            } else {
                resource_errors_.push_back(
                    "缺资源文件: 资源名「" + entry.name + "」，期望文件「" +
                    expected + "」，清单「" + manifest_path +
                    "」不存在该文件（可用 --tolerate-missing-resource "
                    "临时回到告警行为）");
            }
            continue;
        }
        auto bytes = common::read_all(path_from_utf8_bytes(path));
        if (!bytes.ok()) {
            if (options_.tolerate_missing_resource) {
                warn(entry.name, ctx,
                     "读取资源文件失败: " + bytes.status().to_string(), false);
            } else {
                resource_errors_.push_back(
                    "读取资源文件失败: 资源名「" + entry.name + "」，文件「" +
                    relative + "」，清单「" + manifest_path +
                    "」: " + bytes.status().to_string());
            }
            continue;
        }
        ConstDecl decl;
        decl.tag = next_const_tag_++;
        decl.name = builder_.intern(entry.name);
        decl.loc.file_id = builder_.intern(relative);
        if (text_resource) {
            const std::vector<std::uint8_t>& data = bytes.value();
            std::string text;
            const std::string& encoding = entry.encoding;
            bool decoded_ok = true;
            if (encoding == "gbk") {
                auto decoded = common::gbk_to_utf8(std::string_view(
                    reinterpret_cast<const char*>(data.data()), data.size()));
                if (decoded.ok()) {
                    text = decoded.take();
                } else {
                    decoded_ok = false;
                }
            } else if (encoding == "utf-8" || encoding.empty()) {
                if (valid_utf8(data)) {
                    text.assign(reinterpret_cast<const char*>(data.data()),
                                data.size());
                } else if (encoding == "utf-8") {
                    decoded_ok = false;
                } else {
                    const std::string_view raw(
                        reinterpret_cast<const char*>(data.data()), data.size());
                    auto decoded = common::gbk_to_utf8(raw);
                    if (decoded.ok()) {
                        text = decoded.take();
                    } else {
                        text.assign(raw);
                    }
                }
            } else {
                decoded_ok = false;
            }
            if (!decoded_ok) {
                resource_errors_.push_back(
                    "文本资源解码失败: 资源名「" + entry.name + "」，文件「" +
                    relative + "」，encoding=" +
                    (encoding.empty() ? std::string("auto") : encoding) +
                    "（清单: " + manifest_path + "）");
                continue;
            }
            decl.kind = LitKind::Text;
            decl.text = builder_.intern(text);
            decl.flags |= 0x10u;
        } else {
            decl.kind = LitKind::Const;
            decl.bytes = builder_.add_blob(bytes.value());
        }
        if (entry.has_public && entry.is_public) decl.flags |= 2u;
        decl.remark = builder_.intern(entry.remark);
        push_constant(std::move(decl), entry.name, relative);
    }
    append_skipped_warning("无法自动合成常量，已跳过");
}

// 无清单：所有可进入文件已自动合成/被显式 `.常量` 消耗，不再产生孤立告警。
// 有清单：清单即白名单，未登记文件汇总一条 warning（最多列 10 个）。
void ProjectParser::report_resource_orphans() {
    if (resource_orphan_reported_) return;
    resource_orphan_reported_ = true;
    if (!result_.resource_manifest.present) return;
    std::vector<std::string> orphans;
    for (const FileEntry& entry : resource_entries_) {
        if (entry.relative == std::string(kResourceManifestRelativePath) ||
            entry.relative == "资源/default.ico") {
            // default.ico 是工程图标回退（E5），不是资源常量。
            continue;
        }
        // `资源/窗口资源/` 是窗口声明资源保留目录：不是孤立资源。
        if (is_window_image_resource(entry.relative)) continue;
        if (used_resource_files_.find(entry.relative) !=
            used_resource_files_.end()) {
            continue;
        }
        orphans.push_back(entry.relative);
    }
    if (orphans.empty()) return;
    std::sort(orphans.begin(), orphans.end());
    std::string message = "资源/ 下 " + std::to_string(orphans.size()) +
                          " 个文件未在清单中登记（已忽略）";
    constexpr std::size_t kMaxListed = 10;
    for (std::size_t i = 0; i < orphans.size() && i < kMaxListed; ++i) {
        message += i == 0 ? ": " : ", ";
        message += orphans[i];
    }
    if (orphans.size() > kMaxListed) message += " 等";
    ParseContext ctx;
    ctx.file = "资源/";
    warn(std::string(), ctx, message, false);
}

// R10-5 A1：发现 `模块/**/*.desc.json`，desc 与模块根目录同级；模块根 =
// desc 路径去掉 `.desc.json` 后缀。按 `配置.模块` 顺序匹配，未匹配的配置项

common::Status ProjectParser::load_module_declarations() {
    const auto& specs = result_.meta.modules;
    if (specs.empty()) return {};
    module_texts_.resize(specs.size());
    module_type_ids_.resize(specs.size());
    result_.module_decls.resize(specs.size());

    struct RootInfo {
        std::string relative;   // 相对 模块/，`/` 分隔
        std::string source;     // desc.Source（缺省空）
        std::filesystem::path directory;
        bool has_desc = false;
    };
    std::vector<RootInfo> roots;
    const std::filesystem::path module_dir =
        path_from_utf8(common::path_join(project_dir_, "模块"));
    std::error_code error;
    if (std::filesystem::exists(module_dir, error) &&
        std::filesystem::is_directory(module_dir, error)) {
        std::vector<FileEntry> descs;
        const auto status = collect_entries(
            module_dir, "", true,
            [](std::string_view name) { return ends_with(name, ".desc.json"); },
            descs);
        if (!status.ok()) return status;
        roots.reserve(descs.size());
        for (const FileEntry& entry : descs) {
            std::string relative = entry.relative;
            relative.resize(relative.size() - std::string(".desc.json").size());
            RootInfo root;
            root.relative = std::move(relative);
            root.directory =
                path_from_utf8(common::path_join(
                    project_dir_, "模块/" + root.relative));
            root.has_desc = true;
            auto text = read_text_file(entry.path);
            if (text.ok()) {
                auto parsed = common::json::parse(text.value());
                if (parsed.ok() && parsed.value().is_object()) {
                    if (const common::json::Value* value =
                            parsed.value().find("Source");
                        value != nullptr && value->is_string()) {
                        root.source = value->as_string();
                    }
                }
            }
            roots.push_back(std::move(root));
        }
    }

    // 路径字面量比较：`$` 前缀/绝对路径都可能带反斜杠；先原样，再 basename。
    const auto normalize_path = [](std::string_view text) {
        std::string result(text);
        std::replace(result.begin(), result.end(), '\\', '/');
        return result;
    };
    const auto stem_of = [&normalize_path](std::string_view text) {
        std::string normalized = normalize_path(text);
        const std::size_t slash = normalized.find_last_of('/');
        normalized = normalized.substr(
            slash == std::string::npos ? 0 : slash + 1);
        if (normalized.size() > 3 && normalized.rfind("$", 0) == 0) {
            // `$名字.ec` 与 `名字.ec` 视为同一 basename。
            normalized.erase(normalized.begin());
        }
        const std::size_t dot = normalized.find_last_of('.');
        if (dot != std::string::npos) normalized.resize(dot);
        return normalized;
    };
    std::vector<bool> claimed(roots.size(), false);
    for (std::size_t i = 0; i < specs.size(); ++i) {
        ModuleText& module = module_texts_[i];
        module.config_path = specs[i].path;
        module.continue_public = specs[i].continue_public;
        std::size_t matched = roots.size();
        const std::string wanted = normalize_path(specs[i].import_path());
        const std::string wanted_stem = stem_of(specs[i].import_path());
        for (std::size_t r = 0; r < roots.size(); ++r) {
            if (claimed[r]) continue;
            const std::string source = normalize_path(roots[r].source);
            const bool exact =
                !source.empty() && !wanted.empty() && source == wanted;
            const bool by_name =
                !specs[i].name.empty() &&
                roots[r].relative == normalize_path(specs[i].name);
            const bool by_stem = !source.empty() && !wanted_stem.empty() &&
                                 stem_of(source) == wanted_stem;
            if (exact || by_name || by_stem) {
                matched = r;
                break;
            }
        }
        if (matched == roots.size()) continue;
        claimed[matched] = true;
        RootInfo& root = roots[matched];
        module.matched = true;
        module.relative_root = root.relative;
        module.directory = root.directory;
        module.has_desc = root.has_desc;
        module.source_literal =
            root.source.empty() ? specs[i].path : root.source;
        module.record_name = !specs[i].name.empty() ? specs[i].name
                                                    : root.relative;

        const std::string prefix = "模块/" + root.relative + "/";
        const auto load = [this, &root, &prefix](std::string_view name,
                                                 SourceFile& target) {
            const std::filesystem::path path = root.directory /
                path_from_utf8(name);
            std::error_code exists_error;
            if (!std::filesystem::exists(path, exists_error)) return;
            FileEntry entry{path, prefix + std::string(name)};
            auto file = read_source_file(entry);
            if (file.ok()) target = file.take();
        };
        load("全局变量.e.txt", module.globals_file);
        load("常量.e.txt", module.consts_file);
        load("自定义类型.e.txt", module.types_file);
        load("DLL.e.txt", module.dlls_file);
        {
            const std::filesystem::path directory =
                root.directory / path_from_utf8("代码");
            std::error_code dir_error;
            if (std::filesystem::exists(directory, dir_error)) {
                std::vector<FileEntry> entries;
                collect_entries(
                    directory, prefix + "代码/", true,
                    [](std::string_view name) {
                        return ends_with(name, ".e.txt");
                    },
                    entries);
                for (const FileEntry& entry : entries) {
                    auto file = read_source_file(entry);
                    if (!file.ok()) return file.status();
                    module.code_files.push_back(file.take());
                }
            }
        }
        {
            const std::filesystem::path directory =
                root.directory / path_from_utf8("资源");
            std::error_code dir_error;
            if (std::filesystem::exists(directory, dir_error)) {
                std::vector<FileEntry> entries;
                common::Status status = collect_entries(
                    directory, prefix + "资源/", true,
                    [](std::string_view name) {
                        return !ends_with(name, ".desc.json");
                    },
                    entries);
                if (!status.ok()) return status;
                // 首期不做模块窗口资源：`资源/窗口资源/` 不进入模块
                // 资源常量合成。
                entries.erase(
                    std::remove_if(entries.begin(), entries.end(),
                                   [](const FileEntry& entry) {
                                       return is_window_image_resource(
                                           entry.relative);
                                   }),
                    entries.end());
                module.resource_entries = std::move(entries);
            }
        }
        module.text_declared =
            !module.globals_file.lines.empty() ||
            !module.consts_file.lines.empty() ||
            !module.types_file.lines.empty() ||
            !module.dlls_file.lines.empty() || !module.code_files.empty();
        module.ec_fallback = !module.text_declared;
    }
    for (std::size_t r = 0; r < roots.size(); ++r) {
        if (claimed[r]) continue;
        ParseContext ctx;
        ctx.file = "模块/" + roots[r].relative;
        warn(std::string(), ctx,
             "模块目录未在配置 `模块` 中声明，已忽略: " + roots[r].relative,
             false);
    }

    // 与配置平行的对外视图（含 ec_fallback 项），供 t2e 写 0x0C。
    for (std::size_t i = 0; i < specs.size(); ++i) {
        ParseTxtModuleDecl& decl = result_.module_decls[i];
        const ModuleText& module = module_texts_[i];
        decl.config_path = module.config_path;
        decl.relative_root = module.relative_root;
        decl.project_dir = module.matched
                               ? path_from_utf8_bytes(module.directory)
                               : std::string();
        decl.source_literal = module.matched ? module.source_literal
                                             : module.config_path;
        decl.record_name = module.matched
                               ? module.record_name
                               : (!specs[i].name.empty()
                                      ? specs[i].name
                                      : stem_of(specs[i].import_path()));
        decl.continue_public = module.continue_public;
        decl.has_desc = module.has_desc;
        decl.text_declared = module.text_declared;
        decl.ec_fallback = !module.matched || module.ec_fallback;
        if (module.matched) {
            const std::string prefix = "模块/" + module.relative_root + "/";
            if (!module.globals_file.relative.empty())
                decl.files.push_back(module.globals_file.relative);
            if (!module.consts_file.relative.empty())
                decl.files.push_back(module.consts_file.relative);
            if (!module.types_file.relative.empty())
                decl.files.push_back(module.types_file.relative);
            if (!module.dlls_file.relative.empty())
                decl.files.push_back(module.dlls_file.relative);
            for (const SourceFile& file : module.code_files)
                decl.files.push_back(file.relative);
        }
        if (decl.ec_fallback && module.matched) {
            ParseContext ctx;
            ctx.file = "模块/" + module.relative_root;
            warn(std::string(), ctx,
                 "模块声明文本缺失，改用 .ec 声明回退: " +
                     decl.record_name,
                 false);
        }
    }
    return {};
}

void ProjectParser::prescan_types() {
    const auto scan = [this](const SourceFile& file) {
        for (const std::string& line : file.lines) {
            const std::string_view trimmed = trim_left(line);
            Directive directive;
            if (!split_directive(trimmed, directive)) continue;
            if (directive.name != "数据类型") continue;
            const std::vector<std::string> fields =
                split_fields(trim(directive.rest));
            if (fields.empty() || fields[0].empty()) continue;
            if (type_ids_.find(fields[0]) == type_ids_.end()) {
                type_ids_.emplace(fields[0], next_type_tag_++);
            }
        }
    };
    scan(types_file_);
    for (const SourceFile& file : mixed_root_files_) scan(file);
    for (const SourceFile& file : code_files_) scan(file);

    // R10-5：模块 `自定义类型.e.txt` 与 `代码/**` 的类型。同名类型在模块内
    // 各保留一份（官方 `.e` 的工程/模块同名类型是两条声明），但向全局
    // type_ids_ 登记首个名字，供工程方法体按名引用模块类型。
    for (std::size_t m = 0; m < module_texts_.size(); ++m) {
        auto& module_types = module_type_ids_[m];
        const auto scan_module = [this, &module_types](
                                     const SourceFile& file) {
            for (const std::string& line : file.lines) {
                const std::string_view trimmed = trim_left(line);
                Directive directive;
                if (!split_directive(trimmed, directive)) continue;
                if (directive.name != "数据类型") continue;
                const std::vector<std::string> fields =
                    split_fields(trim(directive.rest));
                if (fields.empty() || fields[0].empty()) continue;
                if (module_types.find(fields[0]) != module_types.end()) {
                    continue;
                }
                const std::uint32_t tag = next_type_tag_++;
                module_types.emplace(fields[0], tag);
                type_ids_.emplace(fields[0], tag);  // 首个名字全局可见。
            }
        };
        if (!module_texts_[m].matched) continue;
        scan_module(module_texts_[m].types_file);
        for (const SourceFile& file : module_texts_[m].code_files) {
            scan_module(file);
        }
    }

    // 类程序集：E2T 用文件名区分类（0x49）与普通程序集（0x09）。类名在
    // 声明文件（全局变量/自定义类型成员/DLL 参数）和方法签名里都可直接
    // 作类型使用，因此必须在解析任何声明前登记为类型码。
    const auto scan_class = [this](const SourceFile& file) {
        if (!is_class_source_file(file.relative)) return;
        for (const std::string& line : file.lines) {
            const std::string_view trimmed = trim_left(line);
            Directive directive;
            if (!split_directive(trimmed, directive)) continue;
            if (directive.name != "程序集") continue;
            const std::vector<std::string> fields =
                split_fields(directive.rest);
            if (fields.empty() || fields[0].empty()) break;
            if (class_type_ids_.find(fields[0]) != class_type_ids_.end()) {
                break;
            }
            const std::uint32_t tag =
                0x49000000u | (next_class_ordinal_++ & 0xFFFFFFu);
            class_type_ids_.emplace(fields[0], tag);
            class_assembly_tags_.push_back(tag);
            break;  // 与 e2t 一致：一个类文件只含一个类程序集。
        }
    };
    for (const SourceFile& file : mixed_root_files_) scan_class(file);
    for (const SourceFile& file : code_files_) scan_class(file);
    for (const ModuleText& module : module_texts_) {
        for (const SourceFile& file : module.code_files) scan_class(file);
    }
}

// ---------- 声明文件 ----------

void ProjectParser::add_global_variable(std::string_view rest,
                                        const ParseContext& ctx) {
    const std::vector<std::string> fields = split_fields(rest);
    const auto field = [&fields](std::size_t index) -> std::string {
        return index < fields.size() ? fields[index] : std::string();
    };
    if (field(0).empty()) {
        warn(std::string(), ctx, "全局变量缺少名称", false);
        return;
    }
    std::vector<std::uint32_t> lengths;
    const std::uint8_t dims = parse_dims(field(3), lengths);
    std::uint32_t flags = parse_flags(field(2), 0);
    if (current_module_ != 0) flags |= 0x100u;  // 模块全局变量公开
    VarDecl decl = make_var_decl(field(0), type_code_for(field(1), ctx),
                                 flags, dims, lengths,
                                 field_join(fields, 4), true);
    decl.loc = loc_of_context(ctx);
    global_ids_[field(0)] = decl.tag;
    pending_globals_.push_back(decl);
}

// `.常量 ... ' @TAG:XXXXXXXX` / `@SENTINEL:XXXXXXXX`：在剥离声明注释前

std::uint32_t parse_explicit_tag(std::string_view line) {
    static constexpr std::string_view kMarkers[] = {"@TAG:", "@SENTINEL:"};
    for (const std::string_view marker : kMarkers) {
        const std::size_t found = line.rfind(marker);
        if (found == std::string_view::npos) continue;
        std::size_t begin = found + marker.size();
        std::uint32_t tag = 0;
        std::size_t digits = 0;
        while (begin < line.size() && digits < 8) {
            const char ch = line[begin];
            std::uint32_t value = 0;
            if (ch >= '0' && ch <= '9') {
                value = static_cast<std::uint32_t>(ch - '0');
            } else if (ch >= 'a' && ch <= 'f') {
                value = static_cast<std::uint32_t>(ch - 'a' + 10);
            } else if (ch >= 'A' && ch <= 'F') {
                value = static_cast<std::uint32_t>(ch - 'A' + 10);
            } else {
                break;
            }
            tag = (tag << 4) | value;
            ++begin;
            ++digits;
        }
        if (digits == 8) return tag;
    }
    return 0;
}

bool valid_utf8(std::span<const std::uint8_t> bytes) {
    std::size_t i = 0;
    while (i < bytes.size()) {
        const std::uint8_t lead = bytes[i];
        if (lead < 0x80) {
            ++i;
            continue;
        }
        std::size_t extra = 0;
        if ((lead & 0xE0) == 0xC0) {
            extra = 1;
        } else if ((lead & 0xF0) == 0xE0) {
            extra = 2;
        } else if ((lead & 0xF8) == 0xF0) {
            extra = 3;
        } else {
            return false;
        }
        if (i + extra >= bytes.size()) return false;
        for (std::size_t k = 1; k <= extra; ++k) {
            if ((bytes[i + k] & 0xC0) != 0x80) return false;
        }
        i += extra + 1;
    }
    return true;
}

std::string resource_stem(std::string_view relative) {
    const std::size_t slash = relative.find_last_of('/');
    std::string_view name =
        slash == std::string_view::npos ? relative : relative.substr(slash + 1);
    const std::size_t dot = name.find_last_of('.');
    if (dot != std::string_view::npos) name = name.substr(0, dot);
    return std::string(name);
}

std::string resource_basename(std::string_view relative) {
    const std::size_t slash = relative.find_last_of('/');
    return std::string(slash == std::string_view::npos ? relative
                                                       : relative.substr(slash + 1));
}

// 资源文件的旧约定匹配：文本比较 `名字.txt`（也接受百分号编码文件名），
// 二进制比较去扩展名的解码 stem。
bool legacy_resource_match(std::string_view relative,
                           std::string_view constant_name, bool text_resource) {
    const std::string basename = resource_basename(relative);
    const std::string decoded = decode_resource_file_component(basename);
    if (text_resource) {
        const std::string wanted = std::string(constant_name) + ".txt";
        if (decoded == wanted) return true;
        return relative == std::string("资源/") + wanted;
    }
    const std::size_t dot = decoded.find_last_of('.');
    const std::string stem =
        dot == std::string::npos ? decoded : decoded.substr(0, dot);
    return stem == constant_name;
}

// 清单 file：相对工程根或 `资源/`，`/` 分隔。拒绝绝对路径与 `..`，
// 规范化后必须位于 `资源/` 内。输出 relative 与文件绝对路径。
bool resolve_manifest_resource_path(std::string_view project_dir,
                                    std::string_view file,
                                    std::string& relative_out,
                                    std::filesystem::path& path_out,
                                    std::string& error) {
    std::string normalized;
    normalized.reserve(file.size() + 8);
    for (const char ch : file) normalized.push_back(ch == '\\' ? '/' : ch);
    if (normalized.empty()) {
        error = "file 为空";
        return false;
    }
    if (normalized.front() == '/' ||
        (normalized.size() >= 2 && normalized[1] == ':')) {
        error = "file 不允许绝对路径: " + normalized;
        return false;
    }
    std::vector<std::string> components;
    std::size_t begin = 0;
    while (begin <= normalized.size()) {
        const std::size_t end = normalized.find('/', begin);
        // 必须显式构造 string_view 再 substr：`normalized` 是 std::string，
        // 其 substr 返回临时 std::string，直接绑到 string_view 会悬空。
        const std::string_view part =
            std::string_view(normalized).substr(begin, end == std::string::npos
                                                           ? std::string::npos
                                                           : end - begin);
        if (!part.empty()) {
            if (part == "." || part == "..") {
                error = "file 包含非法路径段: " + normalized;
                return false;
            }
            components.emplace_back(part);
        }
        if (end == std::string::npos) break;
        begin = end + 1;
    }
    if (components.empty() || components.front() != "资源") {
        components.insert(components.begin(), "资源");
    }
    if (components.size() < 2) {
        error = "file 缺少文件名: " + normalized;
        return false;
    }
    relative_out.clear();
    for (const std::string& component : components) {
        if (!relative_out.empty()) relative_out += '/';
        relative_out += component;
    }
    path_out = path_from_utf8(
        common::path_join(project_dir, relative_out));
    return true;
}

void ProjectParser::add_constant(std::string_view rest, const ParseContext& ctx,
                                 std::uint32_t explicit_tag) {
    const std::string trimmed_rest = trim_copy(rest);
    if (trimmed_rest.rfind("@SENTINEL:", 0) == 0) {
        ConstDecl decl;
        decl.tag = explicit_tag != 0 ? explicit_tag : next_const_tag_++;
        decl.kind = LitKind::Empty;
        decl.loc = loc_of_context(ctx);
        result_.program.consts.push_back(decl);
        result_.const_explicit_tags.push_back(explicit_tag);
        return;
    }
    const std::vector<std::string> fields = split_fields(rest);
    const auto field = [&fields](std::size_t index) -> std::string {
        return index < fields.size() ? fields[index] : std::string();
    };
    if (field(0).empty()) {
        warn(std::string(), ctx, "常量缺少名称", false);
        return;
    }
    ConstDecl decl;
    decl.tag = explicit_tag != 0 ? explicit_tag : next_const_tag_++;
    decl.name = builder_.intern(field(0));
    decl.loc = loc_of_context(ctx);
    std::string value = strip_outer_quotes(field(1));
    // e2t 用全角引号 `“...“` 包住“看起来像数值的文本常量”，强制按文本解释。
    bool forced_text = false;
    if (value.size() >= 6 && value.compare(0, 3, "“") == 0 &&
        value.compare(value.size() - 3, 3, "”") == 0) {
        value = value.substr(3, value.size() - 6);
        forced_text = true;
    }
    if (forced_text) {
        decl.kind = LitKind::Text;
        decl.text = builder_.intern(value);
    } else if (value == "真" || value == "假") {
        decl.kind = LitKind::Bool;
        decl.value = value == "真" ? 0xFFFFu : 0;
    } else if (!value.empty() && value.front() == '[' && value.back() == ']') {
        double date = 0.0;
        if (parse_date_literal(std::string_view(value).substr(
                                   1, value.size() - 2),
                               date)) {
            decl.kind = LitKind::Date;
            decl.value = double_bits(date);
        } else {
            decl.kind = LitKind::Text;
            decl.text = builder_.intern(value);
        }
    } else if (!value.empty() &&
               (value[0] == '-' || value[0] == '+' || value[0] == '.' ||
                (value[0] >= '0' && value[0] <= '9'))) {
        char* end = nullptr;
        const double number = std::strtod(value.c_str(), &end);
        if (end != nullptr && *end == '\0' && !value.empty()) {
            const bool integer_text =
                value.find('.') == std::string::npos &&
                value.find('e') == std::string::npos &&
                value.find('E') == std::string::npos;
            errno = 0;
            const long long integer_value =
                integer_text ? std::strtoll(value.c_str(), nullptr, 10) : 0;
            if (integer_text && errno != ERANGE) {
                decl.kind = LitKind::Int;
                decl.value = static_cast<std::uint64_t>(integer_value);
            } else {
                decl.kind = LitKind::Double;
                decl.value = double_bits(number);
            }
        } else {
            decl.kind = LitKind::Text;
            decl.text = builder_.intern(value);
        }
    } else {
        decl.kind = LitKind::Text;
        decl.text = builder_.intern(value);
    }

    // 资源常量：`<资源>`（二进制）与 `<文本长度: N>`（GBK 文本资源）。
    // 清单（资源/资源.desc.json）优先决定文件/kind/encoding；无清单或条目
    // 无 file 时回退旧约定“名字 = 文件 stem”。缺文件默认硬错误 rc=3。
    const bool binary_resource = value == "<资源>";
    const bool text_resource =
        value.rfind("<文本长度:", 0) == 0 && value.back() == '>';
    if (binary_resource || text_resource) {
        const std::string constant_name = field(0);
        const std::string manifest_path(
            result_.resource_manifest.relative_path);
        const ResourceManifestEntry* manifest_entry =
            result_.resource_manifest.find(constant_name);
        const std::string default_expected =
            "资源/" + constant_name + (text_resource ? ".txt" : "");
        bool blocked = false;

        // 清单即白名单：存在清单时不再回退“名字 = 文件 stem”。
        if (result_.resource_manifest.present && manifest_entry == nullptr) {
            resource_errors_.push_back(
                "资源「" + constant_name + "」未在清单 资源/资源.desc.json 中登记"
                "（清单存在时只允许登记条目）");
            blocked = true;
        }

        // kind 与 `.常量` token 交叉校验（清单是权威声明的一部分）。
        if (manifest_entry != nullptr && manifest_entry->has_kind) {
            const bool manifest_text = manifest_entry->kind == "text";
            if (manifest_text != text_resource) {
                resource_errors_.push_back(
                    "资源「" + constant_name + "」kind 冲突: 清单为 " +
                    manifest_entry->kind + "，.常量 标记为 " +
                    (text_resource ? "text" : "binary") + "（清单: " +
                    manifest_path + "）");
                blocked = true;
            }
        }

        std::string relative;
        std::filesystem::path path;
        bool have_path = false;
        if (!blocked && manifest_entry != nullptr &&
            manifest_entry->has_file) {
            std::string error;
            if (!resolve_manifest_resource_path(project_dir_,
                                                manifest_entry->file, relative,
                                                path, error)) {
                resource_errors_.push_back(
                    "资源「" + constant_name + "」清单 file 非法: " + error +
                    "（清单: " + manifest_path + "）");
                blocked = true;
            } else {
                have_path = true;
            }
        } else if (!blocked) {
            for (const FileEntry& entry : resource_entries_) {
                if (entry.relative.rfind("资源/", 0) != 0) continue;
                // 保留目录内文件不参与“名字=stem”旧约定匹配，避免图片 id
                // 被误当成同名资源常量。
                if (is_window_image_resource(entry.relative)) continue;
                if (legacy_resource_match(entry.relative, constant_name,
                                          text_resource)) {
                    relative = entry.relative;
                    path = entry.path;
                    have_path = true;
                    break;
                }
            }
        }

        if (!blocked && !have_path) {
            if (options_.tolerate_missing_resource) {
                warn(constant_name, ctx,
                     "未找到资源文件: " + default_expected, false);
            } else {
                resource_errors_.push_back(
                    "缺资源文件: 资源名「" + constant_name + "」，期望文件「" +
                    default_expected + "」，清单「" + manifest_path +
                    "」不存在该文件（可用 --tolerate-missing-resource "
                    "临时回到告警行为）");
            }
        } else if (!blocked) {
            const std::string path_utf8 = path_from_utf8_bytes(path);
            if (!common::path_exists(path_utf8)) {
                if (options_.tolerate_missing_resource) {
                    warn(constant_name, ctx,
                         "未找到资源文件: " + relative, false);
                } else {
                    resource_errors_.push_back(
                        "缺资源文件: 资源名「" + constant_name + "」，期望文件「" +
                        relative + "」，清单「" + manifest_path +
                        "」不存在该文件（可用 --tolerate-missing-resource "
                        "临时回到告警行为）");
                }
            } else {
            auto bytes = common::read_all(path_utf8);
            if (!bytes.ok()) {
                if (options_.tolerate_missing_resource) {
                    warn(constant_name, ctx,
                         "读取资源文件失败: " + bytes.status().to_string(),
                         false);
                } else {
                    resource_errors_.push_back(
                        "读取资源文件失败: 资源名「" + constant_name +
                        "」，文件「" + relative + "」，清单「" + manifest_path +
                        "」: " + bytes.status().to_string());
                }
            } else if (text_resource) {
                const std::vector<std::uint8_t>& data = bytes.value();
                std::string text;
                const std::string encoding =
                    manifest_entry != nullptr ? manifest_entry->encoding
                                              : std::string();
                bool decoded_ok = true;
                if (encoding == "gbk") {
                    auto decoded = common::gbk_to_utf8(std::string_view(
                        reinterpret_cast<const char*>(data.data()),
                        data.size()));
                    if (decoded.ok()) {
                        text = decoded.take();
                    } else {
                        decoded_ok = false;
                    }
                } else if (encoding == "utf-8" || encoding.empty()) {
                    if (valid_utf8(data)) {
                        text.assign(
                            reinterpret_cast<const char*>(data.data()),
                            data.size());
                    } else if (encoding == "utf-8") {
                        decoded_ok = false;
                    } else {
                        const std::string_view raw(
                            reinterpret_cast<const char*>(data.data()),
                            data.size());
                        auto decoded = common::gbk_to_utf8(raw);
                        if (decoded.ok()) {
                            text = decoded.take();
                        } else {
                            text.assign(raw);
                        }
                    }
                } else {
                    decoded_ok = false;
                }
                if (!decoded_ok) {
                    resource_errors_.push_back(
                        "文本资源解码失败: 资源名「" + constant_name +
                        "」，文件「" + relative + "」，encoding=" +
                        (encoding.empty() ? std::string("auto") : encoding) +
                        "（清单: " + manifest_path + "）");
                } else {
                    used_resource_files_.insert(relative);
                    decl.kind = LitKind::Text;
                    decl.text = builder_.intern(text);
                    decl.flags |= 0x10u;
                }
            } else {
                used_resource_files_.insert(relative);
                const std::vector<std::uint8_t>& data = bytes.value();
                decl.kind = LitKind::Const;
                decl.bytes = builder_.add_blob(data);
            }
            }
        }
    }

    const std::string field2 = field(2);
    std::string remark;
    if (field2 == "公开") {
        decl.flags |= 2u;
        remark = field_join(fields, 3);
    } else if (fields.size() > 3 && field2.empty()) {
        // e2t 非公开但有备注时写空占位：`.常量 名, "值", , 备注`。
        remark = field_join(fields, 3);
    } else {
        remark = field_join(fields, 2);
    }
    if (current_module_ != 0) {
        // R10-5：模块常量一律按导入常量导出（flags=4），文本里的公开位
        // 不作为依据。e2t 偶发把两条 `.常量` 粘在同一行：只保留第一条，
        // 第二条起从备注截断（精简-精易模块 的 `网页事件_onactivate`）。
        const std::size_t glued = remark.find(".常量");
        if (glued != std::string::npos) remark.resize(glued);
        decl.flags = 4u;
    }
    decl.remark = builder_.intern(remark);
    const_name_ids_[field(0)] = decl.tag;
    result_.program.consts.push_back(decl);
    result_.const_explicit_tags.push_back(explicit_tag);
}

void ProjectParser::add_type(const SourceFile& file, std::size_t& index,
                             std::string_view rest, const ParseContext& ctx) {
    const std::vector<std::string> fields = split_fields(rest);
    const auto field = [&fields](std::size_t index_value) -> std::string {
        return index_value < fields.size() ? fields[index_value]
                                           : std::string();
    };
    if (field(0).empty()) {
        warn(std::string(), ctx, "数据类型缺少名称", false);
        return;
    }
    TypeDecl decl;
    decl.loc = loc_of_context(ctx);
    if (current_module_ != 0) {
        // R10-5：模块类型独立于工程同名类型（各保留一份 TAG）。
        auto& scoped = module_type_ids_[current_module_ - 1];
        const auto found = scoped.find(field(0));
        if (found != scoped.end()) {
            decl.tag = found->second;
        } else {
            decl.tag = next_type_tag_++;
            scoped.emplace(field(0), decl.tag);
            type_ids_.emplace(field(0), decl.tag);
        }
    } else {
        const auto found = type_ids_.find(field(0));
        decl.tag = found == type_ids_.end() ? next_type_tag_++ : found->second;
        if (found == type_ids_.end()) type_ids_.emplace(field(0), decl.tag);
    }
    decl.name = builder_.intern(field(0));
    std::string remark;
    if (field(1) == "公开") {
        decl.flag |= 1u;
        remark = field_join(fields, 2);
    } else if (fields.size() > 2 && field(1).empty()) {
        // e2t 非公开但有备注：`.数据类型 名, , 备注`。
        remark = field_join(fields, 2);
    } else {
        remark = field_join(fields, 1);
    }
    if (current_module_ != 0) {
        // 官方模块源 `.e`：51 个模块类型全部 flag=2（模块导入标记；
        // 公开由 0x0C 区间表达）。实测 `类型标志` 直方图 87×1 + 51×2。
        decl.flag = 2u;
    }
    decl.remark = builder_.intern(remark);
    const std::uint32_t members_begin =
        static_cast<std::uint32_t>(result_.program.vars.size());
    while (index + 1 < file.lines.size()) {
        const std::string_view next =
            trim_left(strip_decl_comment(file.lines[index + 1]));
        Directive directive;
        if (!split_directive(next, directive) || directive.name != "成员") {
            break;
        }
        ++index;
        ParseContext member_ctx = context_at(file, index);
        const std::vector<std::string> member_fields =
            split_fields(directive.rest);
        const auto mfield = [&member_fields](std::size_t i) -> std::string {
            return i < member_fields.size() ? member_fields[i] : std::string();
        };
        std::vector<std::uint32_t> lengths;
        const std::uint8_t dims = parse_dims(mfield(3), lengths);
        VarDecl member =
            make_var_decl(mfield(0), type_code_for(mfield(1), member_ctx),
                          parse_flags(mfield(2), 2), dims, lengths,
                          field_join(member_fields, 4), true);
        member.loc = loc_of_context(member_ctx);
        push_var(member);
    }
    decl.members.begin = members_begin;
    decl.members.count = static_cast<std::uint32_t>(result_.program.vars.size()) -
                         members_begin;
    result_.program.types.push_back(decl);
}

void ProjectParser::add_dll(const SourceFile& file, std::size_t& index,
                            std::string_view rest, const ParseContext& ctx) {
    const std::vector<std::string> fields = split_fields(rest);
    const auto field = [&fields](std::size_t i) -> std::string {
        return i < fields.size() ? fields[i] : std::string();
    };
    if (field(0).empty()) {
        warn(std::string(), ctx, "DLL 命令缺少名称", false);
        return;
    }
    DllDecl decl;
    decl.tag = next_dll_tag_++;
    decl.name = builder_.intern(field(0));
    decl.loc = loc_of_context(ctx);
    decl.ret_type = type_code_for(field(1), ctx);
    const bool has_modifier =
        field(2) == "公开" || field(2) == "私有" || field(2) == "保护";
    if (field(2) == "公开") decl.flag |= 2u;
    const std::size_t base = has_modifier ? 3 : 2;
    // e2txt 模块布局 `.DLL命令 名, 返回, "dll", "函数", 公开, 备注`：公开位
    // 在第 5 字段，当前实现此前丢掉该位，导致 0x0C 的 0x0A 记录变 0。
    if (!has_modifier && field(4) == "公开") decl.flag |= 2u;
    decl.dll_name = builder_.intern(strip_outer_quotes(field(base)));
    decl.func_name = builder_.intern(strip_outer_quotes(field(base + 1)));
    decl.remark = builder_.intern(
        fields.size() > base + 3 ? field_join(fields, base + 3)
                                 : std::string());
    if (current_module_ != 0) {
        // 官方模块源 `.e`：599 个模块 DLL 命令全部 flag=4（模块导入标记）。
        decl.flag = 4u;
    }
    const std::uint32_t params_begin =
        static_cast<std::uint32_t>(result_.program.vars.size());
    while (index + 1 < file.lines.size()) {
        const std::string_view next =
            trim_left(strip_decl_comment(file.lines[index + 1]));
        Directive directive;
        if (!split_directive(next, directive) || directive.name != "参数") {
            break;
        }
        ++index;
        ParseContext param_ctx = context_at(file, index);
        const std::vector<std::string> param_fields =
            split_fields(directive.rest);
        const auto pfield = [&param_fields](std::size_t i) -> std::string {
            return i < param_fields.size() ? param_fields[i] : std::string();
        };
        std::vector<std::uint32_t> lengths;
        const std::string dims_field = pfield(3);
        const bool dims_quoted = is_quoted_dims(dims_field);
        std::uint8_t dims = dims_quoted ? parse_dims(dims_field, lengths) : 0;
        std::uint32_t flags = parse_flags(pfield(2), 3);
        if ((flags & 8u) != 0 || dims > 0) {
            flags |= 8u;
            dims = 0;
            lengths.clear();
        }
        const std::size_t remark_from =
            dims_quoted || trim_copy(dims_field).empty() ? 4 : 3;
        VarDecl param = make_var_decl(pfield(0), type_code_for(pfield(1), param_ctx),
                                      flags, dims, lengths,
                                      field_join(param_fields, remark_from), true);
        param.loc = loc_of_context(param_ctx);
        push_var(param);
    }
    decl.params.begin = params_begin;
    decl.params.count = static_cast<std::uint32_t>(result_.program.vars.size()) -
                        params_begin;
    dll_name_ids_[field(0)] = decl.tag;
    result_.program.dlls.push_back(decl);
}

void ProjectParser::parse_global_file(const SourceFile& file) {
    for (std::size_t i = 0; i < file.lines.size(); ++i) {
        const std::string_view trimmed =
            trim_left(strip_decl_comment(file.lines[i]));
        if (trimmed.empty() || trimmed.front() == '\'') continue;
        const ParseContext ctx = context_at(file, i);
        Directive directive;
        if (!split_directive(trimmed, directive)) {
            warn(std::string(), ctx, "全局变量文件中出现未知行", false);
            continue;
        }
        if (directive.name == "全局变量") {
            add_global_variable(directive.rest, ctx);
        } else if (directive.name != "版本" && directive.name != "支持库") {
            warn(std::string(), ctx,
                 "全局变量文件中出现未知指令: " + directive.name, false);
        }
    }
}

void ProjectParser::parse_const_file(const SourceFile& file) {
    for (std::size_t i = 0; i < file.lines.size(); ++i) {
        const std::uint32_t explicit_tag =
            parse_explicit_tag(file.lines[i]);
        const std::string_view trimmed =
            trim_left(strip_decl_comment(file.lines[i]));
        if (trimmed.empty() || trimmed.front() == '\'') continue;
        const ParseContext ctx = context_at(file, i);
        if (trimmed.rfind("@SENTINEL:", 0) == 0) {
            add_constant(trimmed, ctx, explicit_tag);
            continue;
        }
        Directive directive;
        if (!split_directive(trimmed, directive)) {
            warn(std::string(), ctx, "常量文件中出现未知行", false);
            continue;
        }
        if (directive.name == "常量") {
            add_constant(directive.rest, ctx, explicit_tag);
        } else if (directive.name != "版本" && directive.name != "支持库") {
            warn(std::string(), ctx,
                 "常量文件中出现未知指令: " + directive.name, false);
        }
    }
}

void ProjectParser::parse_type_file(const SourceFile& file) {
    for (std::size_t i = 0; i < file.lines.size(); ++i) {
        const std::string_view trimmed =
            trim_left(strip_decl_comment(file.lines[i]));
        if (trimmed.empty() || trimmed.front() == '\'') continue;
        const ParseContext ctx = context_at(file, i);
        Directive directive;
        if (!split_directive(trimmed, directive)) {
            warn(std::string(), ctx, "自定义类型文件中出现未知行", false);
            continue;
        }
        if (directive.name == "数据类型") {
            add_type(file, i, directive.rest, ctx);
        } else if (directive.name != "版本" && directive.name != "支持库" &&
                   directive.name != "成员") {
            warn(std::string(), ctx,
                 "自定义类型文件中出现未知指令: " + directive.name, false);
        }
    }
}

void ProjectParser::parse_dll_file(const SourceFile& file) {
    for (std::size_t i = 0; i < file.lines.size(); ++i) {
        const std::string_view trimmed =
            trim_left(strip_decl_comment(file.lines[i]));
        if (trimmed.empty() || trimmed.front() == '\'') continue;
        const ParseContext ctx = context_at(file, i);
        Directive directive;
        if (!split_directive(trimmed, directive)) {
            warn(std::string(), ctx, "DLL 文件中出现未知行", false);
            continue;
        }
        if (directive.name == "DLL命令") {
            add_dll(file, i, directive.rest, ctx);
        } else if (directive.name != "版本" && directive.name != "支持库" &&
                   directive.name != "参数") {
            warn(std::string(), ctx,
                 "DLL 文件中出现未知指令: " + directive.name, false);
        }
    }
}

// ---------- 代码文件 ----------

bool is_method_boundary(std::string_view trimmed) {
    Directive directive;
    if (!split_directive(trimmed, directive)) return false;
    return directive.name == "子程序" || directive.name == "程序集" ||
           directive.name == "版本" || directive.name == "支持库";
}

void ProjectParser::parse_code_file(const SourceFile& file) {
    MethodState method;
    bool has_method = false;
    // 方法体起点：`    .子程序 名` 之后、最后一条 .参数/.局部变量 之后。
    // e2t 文本常在声明之间插入空行/注释；这些不能结束声明区，否则后续
    // `.局部变量` 会被当作正文文本（导致变量未声明、整段语句退化为
    // TextCode，ECL 也无法编译）。声明区一直持续到第一条正文语句。
    std::size_t body_begin = 0;
    std::size_t i = 0;
    while (i < file.lines.size()) {
        const std::string_view trimmed =
            trim_left(strip_decl_comment(file.lines[i]));
        const ParseContext ctx = context_at(file, i);
        if (trimmed.empty() || trimmed.front() == '\'') {
            // 声明区的空行/注释跳过；它们仍属于方法体起点之前的位置。
            // 注释若不是空行（整行 `'…`），先记下行号：若后续 `.参数`
            // 把 body_begin 推到它之后，parse_method_body 会把这些被跳过
            // 的注释补为方法体前导 Comment（todesk `解密`）。
            if (has_method) {
                const std::string_view raw_left = trim_left(file.lines[i]);
                if (!raw_left.empty() && raw_left.front() == '\'') {
                    method.leading_comments.push_back(i);
                }
            }
            ++i;
            continue;
        }
        Directive directive;
        if (!split_directive(trimmed, directive)) {
            if (has_method) {
                std::size_t end = i;
                while (end < file.lines.size() &&
                       !is_method_boundary(trim_left(file.lines[end]))) {
                    ++end;
                }
                parse_method_body(method, file, body_begin, end);
                has_method = false;
                i = end;
                continue;
            }
            warn(std::string(), ctx, "方法体外的语句已忽略", false);
            ++i;
            continue;
        }
        if (directive.name == "版本") {
            ++i;
            continue;
        }
        if (directive.name == "支持库") {
            const std::string name = trim_copy(directive.rest);
            if (!name.empty() &&
                std::find(library_names_.begin(), library_names_.end(), name) ==
                    library_names_.end()) {
                library_names_.push_back(name);
            }
            ++i;
            continue;
        }
        if (directive.name == "程序集") {
            if (has_method) {
                parse_method_body(method, file, body_begin, i);
                has_method = false;
            }
            const std::vector<std::string> fields =
                split_fields(directive.rest);
            const auto field = [&fields](std::size_t index) -> std::string {
                return index < fields.size() ? fields[index]
                                             : std::string();
            };
            Assembly assembly;
            const auto class_tag = is_class_source_file(file.relative)
                                       ? class_type_ids_.find(field(0))
                                       : class_type_ids_.end();
            if (class_tag != class_type_ids_.end()) {
                // 类程序集直接占用 0x49 TAG：该 TAG 同时是类变量/参数/
                // 返回值的类型码，必须在 bind 前就与类声明一致。
                assembly.tag = class_tag->second;
                // 官方类程序集无基类时写 0xFFFFFFFF（不是 0）。
                assembly.base = 0xFFFFFFFFu;
            } else {
                assembly.tag = static_cast<std::uint32_t>(
                    result_.program.assemblies.size() + 1);
            }
            assembly.loc = loc_of_context(ctx);
            assembly.name = builder_.intern(field(0));
            if (current_module_ != 0) {
                // R10-5：e2txt 模块布局 `.程序集 名, , 公开[, 备注]`。
                // 模块程序集 attr 恒 0（公开性由 0x0C/0x0B 表达），且不得
                // 生成工程自身 0x0B action=1。
                assembly.attr = 0;
                assembly.remark = builder_.intern(
                    field_join(fields, field(2) == "公开" ? 3 : 2));
            } else {
                assembly.attr = field(1) == "公开" ? 1u : 0u;
                if (field(1) == "公开") {
                    // 0x0B 公开动作：文本 `公开` 与 attr 位分离记录，避免
                    // 严格 tagmap 回填 `属性` 后丢失公开标记。
                    result_.public_action_assemblies.push_back(field(0));
                }
                assembly.remark = builder_.intern(field_join(fields, 2));
            }
            current_assembly_ =
                static_cast<std::uint32_t>(result_.program.assemblies.size());
            assembly_name_ids_.emplace(field(0), assembly.tag);
            result_.program.assemblies.push_back(assembly);
            assembly_scopes_.emplace_back();
            ++i;
            continue;
        }
        if (directive.name == "继承") {
            if (current_assembly_ == kNone) {
                warn(std::string(), ctx, "继承指令前没有程序集", false);
            } else {
                base_pending_.push_back(
                    {current_assembly_, trim_copy(directive.rest), file.relative,
                     ctx.line});
            }
            ++i;
            continue;
        }
        if (directive.name == "程序集变量") {
            const std::vector<std::string> fields =
                split_fields(directive.rest);
            const auto field = [&fields](std::size_t index) -> std::string {
                return index < fields.size() ? fields[index]
                                             : std::string();
            };
            std::vector<std::uint32_t> lengths;
            const std::uint8_t dims = parse_dims(field(3), lengths);
            VarDecl decl = make_var_decl(
                field(0), type_code_for(field(1), ctx),
                parse_flags(field(2), 2), dims, lengths, field_join(fields, 4),
                true);
            decl.loc = loc_of_context(ctx);
            if (current_assembly_ != kNone) {
                Assembly& assembly = result_.program.assemblies[current_assembly_];
                if (assembly.members.count == 0) {
                    assembly.members.begin =
                        static_cast<std::uint32_t>(result_.program.vars.size());
                }
                ++assembly.members.count;
                assembly_scopes_[current_assembly_][field(0)] = decl.tag;
            }
            push_var(decl);
            ++i;
            continue;
        }
        if (directive.name == "全局变量") {
            add_global_variable(directive.rest, ctx);
            ++i;
            continue;
        }
        if (directive.name == "常量") {
            add_constant(directive.rest, ctx,
                         parse_explicit_tag(file.lines[i]));
            ++i;
            continue;
        }
        if (directive.name == "数据类型") {
            add_type(file, i, directive.rest, ctx);
            ++i;
            continue;
        }
        if (directive.name == "DLL命令") {
            add_dll(file, i, directive.rest, ctx);
            ++i;
            continue;
        }
        if (directive.name == "子程序") {
            // 上一个方法没有正文语句（只有声明）时在这里收尾，避免其
            // locals/params 被下一个方法继承。
            if (has_method) {
                parse_method_body(method, file, body_begin, i);
                has_method = false;
            }
            const std::vector<std::string> fields =
                split_fields(directive.rest);
            const auto field = [&fields](std::size_t index) -> std::string {
                return index < fields.size() ? fields[index]
                                             : std::string();
            };
            Method m;
            m.name = builder_.intern(field(0));
            m.loc = loc_of_context(ctx);
            m.remark = builder_.intern(field_join(fields, 3));
            m.tag = next_method_tag_++;
            m.owner = current_assembly_ == kNone
                          ? 0
                          : result_.program.assemblies[current_assembly_].tag;
            if (current_module_ != 0) {
                // R10-5：模块声明方法 attr 0x80（平坦）/0x88（类方法）。
                const bool class_assembly =
                    current_assembly_ != kNone &&
                    (result_.program.assemblies[current_assembly_].tag >>
                     24) == 0x49u;
                m.attr = class_assembly ? 0x88u : 0x80u;
            } else {
                m.attr = field(2) == "公开" ? 8u : 0u;
            }
            m.ret_type = type_code_for(field(1), ctx);
            const std::uint32_t method_index =
                static_cast<std::uint32_t>(result_.program.methods.size());
            result_.program.methods.push_back(m);
            method_scopes_.emplace_back();
            if (method_name_ids_.find(field(0)) == method_name_ids_.end()) {
                method_name_ids_.emplace(field(0), m.tag);
            }
            if (current_assembly_ != kNone) {
                Assembly& assembly = result_.program.assemblies[current_assembly_];
                if (assembly.methods.count == 0) {
                    assembly.methods.begin = method_index;
                }
                ++assembly.methods.count;
            }
            method.method_index = method_index;
            method.params.clear();
            method.locals.clear();
            method.leading_comments.clear();
            has_method = true;
            body_begin = i + 1;
            ++i;
            continue;
        }
        if (has_method && (directive.name == "参数" ||
                           directive.name == "局部变量")) {
            const std::vector<std::string> fields =
                split_fields(directive.rest);
            const auto field = [&fields](std::size_t index) -> std::string {
                return index < fields.size() ? fields[index]
                                             : std::string();
            };
            std::vector<std::uint32_t> lengths;
            std::uint8_t dims = parse_dims(field(3), lengths);
            std::size_t remark_from = 4;
            std::uint32_t flags = 0;
            if (directive.name == "参数") {
                // 仅带引号的数字列表是维数；否则第 4 字段是备注。
                const std::string dims_field = field(3);
                const bool dims_quoted = is_quoted_dims(dims_field);
                if (!dims_quoted) {
                    dims = 0;
                    lengths.clear();
                    if (!trim_copy(dims_field).empty()) remark_from = 3;
                }
                flags = parse_flags(field(2), 3);
                if ((flags & 8u) != 0 || dims > 0) {
                    flags |= 8u;
                    dims = 0;
                    lengths.clear();
                }
            } else {
                flags = parse_flags(field(2), 1);
            }
            VarDecl decl = make_var_decl(
                field(0), type_code_for(field(1), ctx), flags, dims, lengths,
                field_join(fields, remark_from), true);
            decl.loc = loc_of_context(ctx);
            if (directive.name == "参数") {
                method.params.push_back(decl);
            } else {
                method.locals.push_back(decl);
            }
            body_begin = i + 1;
            ++i;
            continue;
        }
        if (has_method) {
            // 方法体起点：从最后一条声明之后开始（保留声明之间的注释/空行
            // 作为正文文本，不把它们误当变量声明）。
            std::size_t end = i;
            while (end < file.lines.size() &&
                   !is_method_boundary(trim_left(file.lines[end]))) {
                ++end;
            }
            parse_method_body(method, file, body_begin, end);
            has_method = false;
            i = end;
            continue;
        }
        warn(std::string(), ctx,
             "代码文件中出现未知指令: " + directive.name, false);
        ++i;
    }
    if (has_method) {
        parse_method_body(method, file, body_begin, file.lines.size());
    }
}

// ---------- 混写文件（一个 .e.txt 同时含声明与代码） ----------


bool is_top_level_line(std::string_view line) {
    return trim_left(line).size() == line.size();
}

enum class MixedSegmentKind : std::uint8_t {
    kHeader,  // .版本 / .支持库（可出现在任意位置、可重复）
    kGlobal,
    kConst,
    kType,
    kDll,
    kCode,
};

struct MixedSegment {
    MixedSegmentKind kind;
    std::size_t begin;  // 含
    std::size_t end;    // 不含
};


bool ProjectParser::needs_mixed_parse(const SourceFile& file) const {
    bool has_assembly = false;
    bool has_subprogram = false;
    bool has_declaration = false;
    for (const std::string& raw : file.lines) {
        if (!is_top_level_line(raw)) continue;
        const std::string_view trimmed = trim_left(strip_decl_comment(raw));
        if (trimmed.empty() || trimmed.front() == '\'') continue;
        if (trimmed.rfind("@SENTINEL:", 0) == 0) {
            has_declaration = true;
            continue;
        }
        Directive directive;
        if (!split_directive(trimmed, directive)) continue;
        if (directive.name == "程序集") {
            has_assembly = true;
        } else if (directive.name == "子程序") {
            has_subprogram = true;
        } else if (directive.name == "全局变量" || directive.name == "常量" ||
                   directive.name == "数据类型" || directive.name == "DLL命令") {
            has_declaration = true;
        }
    }
    return has_declaration || (has_subprogram && !has_assembly);
}

void ProjectParser::ensure_default_assembly(std::string_view name,
                                            const ParseContext& ctx) {
    for (std::size_t i = 0; i < result_.program.assemblies.size(); ++i) {
        if (ast::string_at(result_.program,
                           result_.program.assemblies[i].name) == name) {
            // 与既有同名程序集合并（重复声明规则留给 bind 校验）。
            current_assembly_ = static_cast<std::uint32_t>(i);
            return;
        }
    }
    Assembly assembly;
    // 与 parse_code_file 的非类程序集一致：按程序集序号分配 0x09 TAG。
    assembly.tag =
        static_cast<std::uint32_t>(result_.program.assemblies.size() + 1);
    assembly.loc = loc_of_context(ctx);
    assembly.name = builder_.intern(name);
    assembly.attr = 0;
    assembly.remark = builder_.intern("");
    current_assembly_ =
        static_cast<std::uint32_t>(result_.program.assemblies.size());
    assembly_name_ids_.emplace(std::string(name), assembly.tag);
    result_.program.assemblies.push_back(assembly);
    assembly_scopes_.emplace_back();
}

void ProjectParser::parse_mixed_file(const SourceFile& file) {
    std::vector<MixedSegment> segments;
    segments.reserve(8);
    MixedSegmentKind current = MixedSegmentKind::kHeader;
    bool has_current = false;
    std::size_t begin = 0;
    bool has_assembly = false;
    bool has_subprogram = false;
    std::size_t first_subprogram = 0;

    const auto flush = [&](std::size_t end) {
        if (!has_current) return;
        if (end > begin) segments.push_back({current, begin, end});
        has_current = false;
    };
    const auto start = [&](MixedSegmentKind kind, std::size_t at) {
        flush(at);
        current = kind;
        has_current = true;
        begin = at;
    };

    for (std::size_t i = 0; i < file.lines.size(); ++i) {
        const std::string& raw = file.lines[i];
        if (!is_top_level_line(raw)) continue;  // 正文/缩进行归当前段
        const std::string_view trimmed = trim_left(strip_decl_comment(raw));
        const std::string_view plain = trim_left(raw);
        if (trimmed.empty() || trimmed.front() == '\'') continue;
        if (plain.rfind("@SENTINEL:", 0) == 0) {
            if (!has_current || current != MixedSegmentKind::kConst) {
                start(MixedSegmentKind::kConst, i);
            }
            continue;
        }
        Directive directive;
        if (!split_directive(trimmed, directive)) {
            if (!has_current) {
                const ParseContext ctx = context_at(file, i);
                warn(std::string(), ctx, "混写文件中出现无法归属的语句", false);
            }
            continue;
        }
        const std::string& name = directive.name;
        if (name == "版本" || name == "支持库") {
            if (!has_current || current != MixedSegmentKind::kHeader) {
                start(MixedSegmentKind::kHeader, i);
            }
            continue;
        }
        if (name == "全局变量") {
            if (!has_current || current != MixedSegmentKind::kGlobal) {
                start(MixedSegmentKind::kGlobal, i);
            }
            continue;
        }
        if (name == "常量") {
            if (!has_current || current != MixedSegmentKind::kConst) {
                start(MixedSegmentKind::kConst, i);
            }
            continue;
        }
        if (name == "数据类型") {
            if (!has_current || current != MixedSegmentKind::kType) {
                start(MixedSegmentKind::kType, i);
            }
            continue;
        }
        if (name == "DLL命令") {
            if (!has_current || current != MixedSegmentKind::kDll) {
                start(MixedSegmentKind::kDll, i);
            }
            continue;
        }
        if (name == "程序集" || name == "子程序") {
            if (name == "程序集") {
                has_assembly = true;
            } else if (!has_subprogram) {
                has_subprogram = true;
                first_subprogram = i;
            }
            if (!has_current || current != MixedSegmentKind::kCode) {
                start(MixedSegmentKind::kCode, i);
            }
            continue;
        }
        // `.参数`/`.局部变量`/`.程序集变量`/`.继承`/`.成员` 按上下文归属。
        if (name == "参数" || name == "局部变量" || name == "程序集变量" ||
            name == "继承" || name == "成员") {
            bool context_ok = false;
            if (name == "参数") {
                context_ok = current == MixedSegmentKind::kDll ||
                             current == MixedSegmentKind::kCode;
            } else if (name == "成员") {
                context_ok = current == MixedSegmentKind::kType;
            } else {
                context_ok = current == MixedSegmentKind::kCode;
            }
            if (has_current && context_ok) {
                // `.成员`/`.参数` 只在紧邻其宿主声明时才会被 add_type/add_dll
                // 消费；中间夹空行/注释时底层解析器会静默忽略，这里补警告。
                const bool adjacency_required =
                    name == "成员" ? current == MixedSegmentKind::kType
                                   : (name == "参数" &&
                                      current == MixedSegmentKind::kDll);
                if (adjacency_required && i > 0) {
                    const std::string_view prev =
                        trim_left(strip_decl_comment(file.lines[i - 1]));
                    std::string prev_name;
                    bool has_prev = false;
                    if (!prev.empty() && prev.front() != '\'') {
                        Directive prev_directive;
                        if (split_directive(prev, prev_directive)) {
                            prev_name = prev_directive.name;
                            has_prev = true;
                        }
                    }
                    const bool attached =
                        name == "成员"
                            ? (has_prev && (prev_name == "数据类型" ||
                                            prev_name == "成员"))
                            : (has_prev && (prev_name == "DLL命令" ||
                                            prev_name == "参数"));
                    if (!attached) {
                        const ParseContext ctx = context_at(file, i);
                        warn(std::string(), ctx,
                             "混写文件中出现错位指令: " + name, false);
                    }
                }
                continue;
            }
            const ParseContext ctx = context_at(file, i);
            warn(std::string(), ctx, "混写文件中出现错位指令: " + name, false);
            flush(i);
            begin = i + 1;  // 跳过该行，避免其它段解析器重复告警
            continue;
        }
        // 未知指令：代码段交给 parse_code_file（可能是未缩进的正文块，
        // 如 `.如果`）；其它位置由所在段的解析器告警，不在这里静默丢弃。
        if (has_current && current == MixedSegmentKind::kCode) continue;
        if (!has_current) {
            const ParseContext ctx = context_at(file, i);
            warn(std::string(), ctx, "混写文件中出现未知指令: " + name, false);
        }
    }
    flush(file.lines.size());

    // 只有 .子程序 没有 .程序集：归入默认程序集（同名则合并）。
    if (has_subprogram && !has_assembly) {
        ensure_default_assembly("程序集1", context_at(file, first_subprogram));
    }

    // 按文件顺序逐段复用现有解析器，保持声明/方法相对顺序。
    for (const MixedSegment& segment : segments) {
        const SourceFile part =
            slice_source_file(file, segment.begin, segment.end);
        switch (segment.kind) {
            case MixedSegmentKind::kHeader:
                parse_code_file(part);  // .版本 忽略；.支持库 追加库名
                break;
            case MixedSegmentKind::kGlobal:
                parse_global_file(part);
                break;
            case MixedSegmentKind::kConst:
                parse_const_file(part);
                break;
            case MixedSegmentKind::kType:
                parse_type_file(part);
                break;
            case MixedSegmentKind::kDll:
                parse_dll_file(part);
                break;
            case MixedSegmentKind::kCode:
                parse_code_file(part);
                break;
        }
    }
}

// ---------- R10-5 模块声明 ----------

namespace {

bool path_is_absolute(std::string_view path) {
    if (path.size() >= 2 && path[1] == ':') return true;
    return path.size() >= 2 &&
           ((path[0] == '\\' && path[1] == '\\') ||
            (path[0] == '/' && path[1] == '/'));
}

// `$名字.ec` / 绝对路径 / 相对路径 → 本机实际 `.ec`（只用于 stat 与零常量

std::string resolve_module_ec(
    std::string_view spec, std::string_view project_dir,
    const std::vector<std::string>* search_dirs = nullptr) {
    std::string raw(spec);
    if (!raw.empty() && raw.front() == '$') raw.erase(raw.begin());
    if (raw.empty()) return {};
    const bool absolute = path_is_absolute(raw);
    // R30-R4 T2：正斜杠绝对路径先规范化再查存在性（与 bind 同口径）。
    std::string absolute_raw = raw;
    if (absolute) {
        std::replace(absolute_raw.begin(), absolute_raw.end(), '/', '\\');
        if (common::path_exists(absolute_raw)) return absolute_raw;
    }
    const std::size_t slash = raw.find_last_of("/\\");
    const std::string name =
        slash == std::string::npos ? raw : raw.substr(slash + 1);
    if (name.empty()) return {};
    // 搜索顺序与 bind::resolve_module 保持一致（§4.1）：
    //   绝对缺失 → --module-dir → 工程目录 → ET_ECOM_DIR → 安装目录；
    //   相对      → 工程目录 → --module-dir → ET_ECOM_DIR → 安装目录。
    // 不查 CWD、不查工程父/祖父目录。
    const auto try_directory = [&](const std::string& directory,
                                   bool name_only) -> std::string {
        if (directory.empty()) return {};
        if (!name_only && !absolute) {
            std::string candidate = common::path_join(directory, raw);
            if (common::path_exists(candidate)) return candidate;
            if (name != raw) {
                candidate = common::path_join(directory, name);
                if (common::path_exists(candidate)) return candidate;
            }
            return {};
        }
        std::string candidate = common::path_join(directory, name);
        return common::path_exists(candidate) ? candidate : std::string();
    };
    const auto try_module_dirs = [&]() -> std::string {
        if (search_dirs == nullptr) return {};
        for (const std::string& directory : *search_dirs) {
            if (std::string found = try_directory(directory, false);
                !found.empty()) {
                return found;
            }
        }
        return {};
    };
    const auto try_project = [&]() -> std::string {
        return try_directory(std::string(project_dir), false);
    };
    std::vector<std::string> env_directories;
    if (const char* env = std::getenv("ET_ECOM_DIR");
        env != nullptr && *env != '\0') {
        std::string text(env);
        std::size_t begin = 0;
        while (begin <= text.size()) {
            std::size_t end = text.find(';', begin);
            if (end == std::string::npos) end = text.size();
            if (end > begin) env_directories.push_back(text.substr(begin, end - begin));
            if (end == text.size()) break;
            begin = end + 1;
        }
    }
    const auto try_env = [&]() -> std::string {
        for (const std::string& directory : env_directories) {
            if (std::string found = try_directory(directory, false);
                !found.empty()) {
                return found;
            }
        }
        return {};
    };
    const auto try_install = [&]() -> std::string {
        for (const char* directory :
             {"D:\\e\\ecom", "C:\\e\\ecom", "D:\\e\\ec", "C:\\e\\ec"}) {
            if (std::string found = try_directory(directory, true);
                !found.empty()) {
                return found;
            }
        }
        return {};
    };
    const auto in_order = [&]() -> std::string {
        if (absolute) {
            if (std::string found = try_module_dirs(); !found.empty()) {
                return found;
            }
            if (std::string found = try_project(); !found.empty()) {
                return found;
            }
        } else {
            if (std::string found = try_project(); !found.empty()) {
                return found;
            }
            if (std::string found = try_module_dirs(); !found.empty()) {
                return found;
            }
        }
        if (std::string found = try_env(); !found.empty()) return found;
        return try_install();
    };
    return in_order();
}


std::vector<std::string> read_ec_public_constant_names(
    std::string_view path) {
    std::vector<std::string> names;
    container::Container parsed;
    if (!parsed.parse_file(path).ok()) return names;
    std::size_t resource_index = parsed.segment_count();
    for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
        if (parsed.segments()[i].type_tag == model::kResourceSegmentTypeTag) {
            resource_index = i;
            break;
        }
    }
    if (resource_index == parsed.segment_count()) return names;
    auto resource = model::ResourceSegment::parse(parsed.data(resource_index));
    if (!resource.ok()) return names;
    for (const model::Constant& constant : resource.value().constants) {
        if ((constant.flags & 2u) != 0 && !constant.name.empty()) {
            names.push_back(constant.name);
        }
    }
    return names;
}

}  // namespace

void ProjectParser::record_new_module_nodes(
    std::size_t module_one_based) {
    const std::uint16_t value = static_cast<std::uint16_t>(module_one_based);
    const auto fill = [value](std::vector<std::uint16_t>& target,
                              std::size_t size) {
        while (target.size() < size) target.push_back(value);
    };
    const ast::Program& program = result_.program;
    fill(result_.method_module, program.methods.size());
    fill(result_.type_module, program.types.size());
    fill(result_.const_module, program.consts.size());
    fill(result_.dll_module, program.dlls.size());
    fill(result_.assembly_module, program.assemblies.size());
    while (pending_global_modules_.size() < pending_globals_.size()) {
        pending_global_modules_.push_back(value);
    }
}

void ProjectParser::parse_module_declarations() {
    const std::uint32_t saved_module = current_module_;
    for (std::size_t m = 0; m < module_texts_.size(); ++m) {
        ModuleText& module = module_texts_[m];
        if (!module.matched || !module.text_declared) continue;
        current_module_ = static_cast<std::uint32_t>(m + 1);
        const std::size_t consts_before = result_.program.consts.size();
        parse_type_file(module.types_file);
        parse_const_file(module.consts_file);
        module.const_declarations = static_cast<std::uint32_t>(
            result_.program.consts.size() - consts_before);
        parse_dll_file(module.dlls_file);
        parse_global_file(module.globals_file);
        for (const SourceFile& file : module.code_files) {
            parse_code_file(file);
        }
        record_new_module_nodes(m + 1);
    }
    current_module_ = saved_module;
}

void ProjectParser::finalize_module_constants() {
    ast::Program& program = result_.program;
    const auto module_name = [&program](const ast::ConstDecl& decl) {
        return std::string(ast::string_at(program, decl.name));
    };
    for (std::size_t m = 0; m < module_texts_.size(); ++m) {
        ModuleText& module = module_texts_[m];
        if (!module.matched || !module.text_declared) continue;
        // 资源常量：模块 `资源/` 的文件，一律按导入常量（flags=4）归属该模块。
        for (const FileEntry& entry : module.resource_entries) {
            // `资源/窗口资源/` 保留目录不合成常量（首期不支持模块
            // 窗口资源）。
            if (is_window_image_resource(entry.relative)) continue;
            auto bytes = common::read_all(path_from_utf8_bytes(entry.path));
            if (!bytes.ok()) continue;
            ConstDecl decl;
            decl.tag = next_const_tag_++;
            decl.flags = 4u;
            std::string name = resource_stem(entry.relative);
            // 模块资源 `X.image.dat` 的公开常量名是 X（官方 JB-ReName）。
            if (ends_with(name, ".image")) {
                name.resize(name.size() - std::string(".image").size());
            }
            decl.name = builder_.intern(name);
            decl.loc.file_id = builder_.intern(entry.relative);
            if (ends_with(entry.relative, ".txt")) {
                const std::vector<std::uint8_t>& raw = bytes.value();
                decl.kind = LitKind::Text;
                decl.text = builder_.intern(std::string_view(
                    reinterpret_cast<const char*>(raw.data()), raw.size()));
            } else {
                decl.kind = LitKind::Const;
                decl.bytes = builder_.add_blob(bytes.value());
            }
            module.resource_consts.push_back(decl);
        }
        if (module.const_declarations != 0) continue;
        // 只有“零常量声明”的模块：用 `<模块>.ec` 公开常量名单把工程根
        // `常量.e.txt` 里的同名节点重新归属（不覆盖文本值；样本 JB-ReName）。
        const std::string ec = resolve_module_ec(
            module.source_literal.empty() ? module.config_path
                                          : module.source_literal,
            project_dir_, &options_.module_search_dirs);
        if (ec.empty()) {
            ParseContext ctx;
            ctx.file = "模块/" + module.relative_root;
            warn(std::string(), ctx,
                 "零常量模块找不到 .ec，无法补齐公开常量: " + module.record_name,
                 false);
            continue;
        }
        const std::vector<std::string> public_names =
            read_ec_public_constant_names(ec);
        if (public_names.empty()) continue;
        std::unordered_set<std::string> wanted(public_names.begin(),
                                               public_names.end());
        std::unordered_set<std::string> have_resource;
        for (const ConstDecl& decl : module.resource_consts) {
            have_resource.insert(std::string(ast::string_at(program, decl.name)));
        }
        std::size_t reclaimed = 0;
        std::size_t cloned = 0;
        std::size_t missing = 0;
        for (const std::string& name : public_names) {
            if (have_resource.count(name) != 0) continue;
            const std::size_t none = program.consts.size();
            std::size_t root_index = none;
            std::size_t any_index = none;
            for (std::size_t i = 0; i < program.consts.size(); ++i) {
                if (module_name(program.consts[i]) != name) continue;
                if (any_index == none) any_index = i;
                if (result_.const_module[i] == 0) {
                    root_index = i;
                    break;
                }
            }
            if (root_index != none) {
                // 根 `常量.e.txt` 里的同名节点重新归属该模块（值不变）。
                result_.const_module[root_index] =
                    static_cast<std::uint16_t>(m + 1);
                ++reclaimed;
            } else if (any_index != none) {
                // 多个零常量模块共用同一根常量：各自保留一份（不丢值）。
                ConstDecl copy = program.consts[any_index];
                copy.tag = next_const_tag_++;
                copy.flags = 4u;
                program.consts.push_back(copy);
                result_.const_explicit_tags.push_back(0);
                result_.const_module.push_back(
                    static_cast<std::uint16_t>(m + 1));
                ++cloned;
            } else {
                ++missing;
            }
        }
        ParseTxtWarning warning;
        warning.file = "模块/" + module.relative_root;
        warning.message =
            "模块常量回退: 公开 " + std::to_string(public_names.size()) +
            " 条，根常量重归属 " + std::to_string(reclaimed) + " 条，复制 " +
            std::to_string(cloned) + " 条，资源 " +
            std::to_string(module.resource_consts.size()) + " 条，缺失 " +
            std::to_string(missing) + " 条";
        result_.warnings.push_back(std::move(warning));
    }

    // 稳定分区：工程自身常量在前，然后按配置顺序各模块（资源常量在前）。
    std::vector<ConstDecl> consts;
    std::vector<std::uint32_t> explicit_tags;
    std::vector<std::uint16_t> modules;
    consts.reserve(program.consts.size());
    explicit_tags.reserve(program.consts.size());
    modules.reserve(program.consts.size());
    const auto copy_one = [&](std::size_t index) {
        consts.push_back(program.consts[index]);
        explicit_tags.push_back(result_.const_explicit_tags[index]);
        modules.push_back(result_.const_module[index]);
    };
    for (std::size_t i = 0; i < program.consts.size(); ++i) {
        if (result_.const_module[i] == 0) copy_one(i);
    }
    for (std::size_t m = 0; m < module_texts_.size(); ++m) {
        for (const ConstDecl& decl : module_texts_[m].resource_consts) {
            consts.push_back(decl);
            explicit_tags.push_back(0);
            modules.push_back(static_cast<std::uint16_t>(m + 1));
        }
        for (std::size_t i = 0; i < program.consts.size(); ++i) {
            if (result_.const_module[i] == m + 1) copy_one(i);
        }
    }
    // 模块常量一律按导入常量导出（flags=4，官方 1,797 条模块常量全为 4）。
    for (std::size_t i = 0; i < consts.size(); ++i) {
        if (modules[i] != 0) consts[i].flags = 4u;
    }
    program.consts = std::move(consts);
    result_.const_explicit_tags = std::move(explicit_tags);
    result_.const_module = std::move(modules);
}

void ProjectParser::parse_window_forms() {
    if (result_.windows.empty()) return;
    std::vector<FormJsonInput> inputs;
    inputs.reserve(result_.windows.size());
    for (const ParseTxtWindow& window : result_.windows) {
        inputs.push_back({window.relative_path, window.json});
    }
    FormJsonOptions options;
    options.project_dir = project_dir_;
    // run() 已调用 normalize_libraries()：krnln 在首位，其余去重。
    options.support_libs = library_names_;
    FormJsonResult parsed = parse_form_jsons(inputs, options);
    result_.window_set = std::move(parsed.windows);
    // 图片引用硬错误：汇总到 image_errors_，run() 在 parse_window_forms 后
    // 返回 rc=3（t2e/check/exe 同口径）；form_diagnostics 保留 fatal 条目。
    for (const FormJsonDiagnostic& diagnostic : parsed.diagnostics) {
        if (!diagnostic.image_error) continue;
        std::string message = diagnostic.file;
        if (!diagnostic.path.empty()) {
            message += " ";
            message += diagnostic.path;
        }
        message += ": ";
        message += diagnostic.message;
        image_errors_.push_back(std::move(message));
    }
    for (const FormJsonDiagnostic& diagnostic : parsed.diagnostics) {
        ParseContext ctx;
        ctx.file = diagnostic.file;
        ctx.line = 1;
        // 结构/语法类诊断沿用 “form JSON”，t2e 视为工程级硬错误；
        // 属性类可回退诊断（未知属性/类型不符等）消息本身已直白说明
        // “已忽略”，这里只保留 JSON 键路径，不再加 “属性回退” 前缀。
        std::string message;
        if (diagnostic.fatal) message = "form JSON";
        if (!diagnostic.path.empty()) {
            if (!message.empty()) message += " ";
            message += diagnostic.path;
        }
        if (!message.empty()) message += ": ";
        message += diagnostic.message;
        warn(diagnostic.path, ctx, std::move(message), false);
    }
    result_.form_diagnostics = std::move(parsed.diagnostics);
}

}  // namespace ecxx::text
