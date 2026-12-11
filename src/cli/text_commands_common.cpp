#include "cli/cli_internal.h"
#include "cli/text_commands_internal.h"

namespace ecxx::cli {


// 文本规格 → bind 规格：严格回环还要携带 0x0C 记录字段（大小/时间/flags/
// 区间/SHA256），供 t2e 写回与身份校验。
std::vector<bind::ModuleSpec> to_bind_module_specs(
    const std::vector<text::ModuleSpec>& specs, bool declaration_only) {
    std::vector<bind::ModuleSpec> module_specs;
    module_specs.reserve(specs.size());
    for (const text::ModuleSpec& spec : specs) {
        bind::ModuleSpec converted;
        converted.path = spec.path;
        converted.name = spec.name;
        converted.continue_public = spec.continue_public;
        converted.declaration_only = declaration_only;
        converted.file_size = spec.file_size;
        converted.file_time = spec.file_time;
        converted.flags = spec.flags;
        converted.sha256 = spec.sha256;
        converted.has_preferred_ranges = spec.has_ranges;
        converted.preferred_ranges.reserve(spec.ranges.size());
        for (const text::ModuleRange& range : spec.ranges) {
            converted.preferred_ranges.push_back({range.tag, range.count});
        }
        module_specs.push_back(std::move(converted));
    }
    return module_specs;
}


// W6b：按配置 `模块` 列表导入 .ec，并把保留 TAG/私有符号名交给绑定器。
common::Status import_configured_modules(
    ast::Program& program, const std::vector<text::ModuleSpec>& specs,
    std::string_view project_dir, bind::BindOptions& options,
    bind::ModuleImportResult* imported_out, std::ostream& err,
    bool declaration_only,
    const bind::ModuleImportOptions* module_options) {
    if (specs.empty()) return {};
    std::vector<bind::ModuleSpec> module_specs =
        to_bind_module_specs(specs, declaration_only);
    auto imported = bind::import_modules(program, module_specs, project_dir,
                                         false, module_options);
    if (!imported.ok()) return imported.status();
    bind::ModuleImportResult result = imported.take();
    for (const std::string& warning : result.warnings) {
        err << "module: warning: " << warning << "\n";
    }
    for (const std::string& path : result.module_paths) {
        err << "module: " << path << "\n";
    }
    options.preserved_tags = result.preserved_tags;
    // B101：跨模块同名方法/常量按模块导入顺序选择（最后模块优先）。
    options.imported_module_spaces = result.module_spaces;
    options.hidden_module_symbols = result.hidden_symbols;
    // 模块类程序集变量对消费者按名不可见（ECL 10008）：导入器新分配的
    // 类成员 TAG 排序后交给 Checker，供“引用已被 remap 到克隆成员”的
    // 消费者成员访问报 10008（b26 §4 P1）。
    options.module_member_tags = result.cloned_member_tags;
    std::sort(options.module_member_tags.begin(),
              options.module_member_tags.end());
    // 导入方法 TAG 交给绑定器：模块方法体里的 TextCode/RawStmt 是解析器
    // 覆盖缺口，不是消费者源码错误（与 `.e` 路径的导入方法排除一致）。
    options.imported_method_tags = result.merged_method_tags;
    // T16：导入模块类程序集 TAG，绑定期据此检查导入方法体的 10006/10008。
    options.imported_class_tags = bind::imported_module_class_tags(result);
    // B125：继承链填充的实现体按实际声明类做名称连接（见 BindOptions）。
    options.imported_method_resolution_owners =
        result.imported_method_resolution_owners;
    if (imported_out != nullptr) *imported_out = std::move(result);
    return {};
}


// C19-1：判定一条 parse_txt 名字/类型告警是否已被 bind/模块导入回收。
// 只在 bind 成功之后调用；任何提前返回/bind 失败都必须原样输出全部告警。
//   规则 A：名字解析告警对应的 RefId 在 bind 后已 bound（模块类方法、
//           成员命令等 parse 期看不到、bind 按接收者/继承链解析成功）。
//   规则 B：类型名告警（`未定义的数据类型`）且不是 `模块/` 内部文件，
//           且程序里已存在同名类型/程序集（import 的公开类/类型已补回
//           类型码）。负例（无模块导入、程序里无同名项）必须保留。
bool parse_warning_resolved_by_bind(const ast::Program& program,
                                    const text::ParseTxtWarning& warning) {
    if (warning.ref != 0) {
        const std::size_t index = warning.ref - 1;
        if (index < program.arena.refs.size() &&
            program.arena.refs[index].bound != 0) {
            return true;
        }
    }
    if (!warning.type_resolution) return false;
    if (warning.file.rfind("模块/", 0) == 0) return false;
    for (const ast::TypeDecl& type : program.types) {
        if (type.name != 0 &&
            ast::string_at(program, type.name) == warning.name) {
            return true;
        }
    }
    for (const ast::Assembly& assembly : program.assemblies) {
        // 只有 0x49 类程序集名字可作类型码；0x09/0x19 普通程序集名不是
        // 类型，不能用来回收“未定义的数据类型”告警。
        if ((assembly.tag >> 24) != 0x49u) continue;
        if (assembly.name != 0 &&
            ast::string_at(program, assembly.name) == warning.name) {
            return true;
        }
    }
    return false;
}


// 文本工程 0x0A 事件：按 IDE 约定 `_<窗口名>_<事件>` / `_<控件名>_<事件>`
// 从方法名恢复。事件号取自本机 krnln 5.7 GetNewInf 事件表（见
// docs/reference/window-text-remaining-plan.md）。
int txt_window_event_id(std::string_view name) {
    // 窗口自身事件号：0 创建完毕、1 可否被关闭、2 将被销毁、3 位置被改变、
    // 4 尺寸被改变、5 被激活、6 被取消激活、8 首次激活。
    if (name == "创建完毕") return 0;
    if (name == "可否被关闭") return 1;
    if (name == "将被销毁") return 2;
    if (name == "位置被改变") return 3;
    if (name == "尺寸被改变") return 4;
    if (name == "被激活") return 5;
    if (name == "被取消激活") return 6;
    if (name == "首次激活") return 8;
    return -1;
}


// 控件事件号 = krnln 5.7 `LIB_DATA_TYPE_INFO::m_pEventBegin` 下标。
// 元数据不可读时的最小回退（只覆盖已验证的 4 类控件）。
int txt_control_event_id_fallback(std::uint32_t type_code,
                                  std::string_view name) {
    constexpr std::uint32_t kEditBoxType = 0x00010005u;
    constexpr std::uint32_t kButtonType = 0x0001000Bu;
    constexpr std::uint32_t kComboBoxType = 0x0001000Eu;
    constexpr std::uint32_t kListBoxType = 0x0001000Fu;
    switch (type_code) {
        case kEditBoxType:
            if (name == "内容被改变") return 0;
            if (name == "调节钮被按下") return 1;
            return -1;
        case kButtonType:
            if (name == "被单击") return 0;
            return -1;
        case kComboBoxType:
            if (name == "列表项被选择") return 0;
            if (name == "编辑内容被改变") return 1;
            if (name == "将弹出列表") return 2;
            if (name == "列表被关闭") return 3;
            if (name == "双击选择") return 4;
            return -1;
        case kListBoxType:
            if (name == "列表项被选择") return 0;
            if (name == "双击选择") return 1;
            return -1;
        default:
            return -1;
    }
}


// 菜单（krnln 类型 2，type_code 0x00010003）只有一个事件「被选择」，事件号 0。
int txt_menu_event_id(std::string_view name) {
    return name == "被选择" ? 0 : -1;
}


// 按本机支持库元数据（GetNewInf 的 EVENT_INFO2 表）反查事件号，替代按
// 控件类型硬编码。类型码 = (库序号+1)<<16 | (类型索引+1)，与 form JSON /
// .e 的编码一致；库不可读时由调用方回退到最小硬编码表。
class TxtEventNameTable {
public:
    TxtEventNameTable(const ast::Program& program,
                      std::string_view project_dir)
        : libraries_(program_library_names(program)) {
        for (const std::string& name : libraries_) {
            if (!name.empty()) (void)libs_.load(name, project_dir);
        }
    }

    int find(std::uint32_t type_code, std::string_view name) const {
        if (type_code == 0 || name.empty()) return -1;
        const std::vector<std::string>& events = names_for(type_code);
        for (std::size_t i = 0; i < events.size(); ++i) {
            if (events[i] == name) return static_cast<int>(i);
        }
        return -1;
    }

private:
    const std::vector<std::string>& names_for(std::uint32_t type_code) const {
        const auto cached = cache_.find(type_code);
        if (cached != cache_.end()) return cached->second;
        std::vector<std::string> names;
        const std::uint32_t library = (type_code >> 16) & 0xFFFFu;
        const std::uint32_t type = type_code & 0xFFFFu;
        if (library > 0 && library <= libraries_.size() && type > 0) {
            const libmeta::LibMetadata* metadata =
                libs_.find(libraries_[library - 1]);
            if (metadata != nullptr) {
                const std::size_t count =
                    metadata->type_event_count(type - 1);
                names.reserve(count);
                for (std::size_t i = 0; i < count; ++i) {
                    const std::string* event =
                        metadata->type_event_name(type - 1,
                                                  static_cast<std::uint32_t>(i));
                    names.push_back(event == nullptr ? std::string()
                                                     : *event);
                }
            }
        }
        return cache_.emplace(type_code, std::move(names)).first->second;
    }

    mutable std::unordered_map<std::uint32_t, std::vector<std::string>> cache_;
    libmeta::LibMetadataSet libs_;
    std::vector<std::string> libraries_;
};


// 按方法名恢复 0x0A 事件（form JSON `事件` 已存在时不重复写）。事件号优先
// 查本机支持库元数据；库不可读时回退到最小硬编码表。菜单使用 `原始名称`
// （空名菜单 parser 已把 menu.name 置空，因此不会生成合成名事件）。
void collect_txt_window_events(const ast::Program& program,
                               const model::WindowSet& windows,
                               std::string_view project_dir,
                               std::vector<writer::FromTxtEvent>& events) {
    if (windows.windows.empty()) return;
    std::set<std::array<std::uint32_t, 3>> seen;
    for (const writer::FromTxtEvent& event : events) {
        seen.insert({event.window_tag, event.target_tag, event.event_id});
    }
    const auto push = [&](std::uint32_t window_tag, std::uint32_t target,
                          int event_id, std::uint32_t method_tag) {
        if (event_id < 0) return;
        const std::array<std::uint32_t, 3> key{
            window_tag, target, static_cast<std::uint32_t>(event_id)};
        if (!seen.insert(key).second) return;
        events.push_back({window_tag, target,
                          static_cast<std::uint32_t>(event_id), method_tag});
    };
    const TxtEventNameTable names(program, project_dir);
    for (const ast::Method& method : program.methods) {
        const std::string method_name(ast::string_at(program, method.name));
        if (method_name.size() < 3 || method_name.front() != '_') continue;
        bool matched = false;
        for (const model::WindowModel& window : windows.windows) {
            if (window.asm_tag != method.owner) continue;
            const std::string window_prefix = "_" + window.name + "_";
            if (method_name.size() > window_prefix.size() &&
                method_name.compare(0, window_prefix.size(), window_prefix) ==
                    0) {
                const std::string_view event_name =
                    std::string_view(method_name).substr(
                        window_prefix.size());
                int event_id =
                    names.find(window.self_entry.type_code, event_name);
                if (event_id < 0) event_id = txt_window_event_id(event_name);
                push(window.object_tag, window.self_tag, event_id, method.tag);
                matched = true;
                break;
            }
            for (const model::Control& control : window.controls) {
                if (control.name.empty()) continue;
                const std::string prefix = "_" + control.name + "_";
                if (method_name.size() <= prefix.size() ||
                    method_name.compare(0, prefix.size(), prefix) != 0) {
                    continue;
                }
                const std::string_view event_name =
                    std::string_view(method_name).substr(prefix.size());
                int event_id = names.find(control.type_code, event_name);
                if (event_id < 0) {
                    event_id = txt_control_event_id_fallback(control.type_code,
                                                             event_name);
                }
                push(window.object_tag, control.tag, event_id, method.tag);
                matched = true;
                break;
            }
            for (const model::Menu& menu : window.menus) {
                if (menu.name.empty()) continue;
                const std::string prefix = "_" + menu.name + "_";
                if (method_name.size() <= prefix.size() ||
                    method_name.compare(0, prefix.size(), prefix) != 0) {
                    continue;
                }
                const std::string_view event_name =
                    std::string_view(method_name).substr(prefix.size());
                int event_id = names.find(menu.type_code, event_name);
                if (event_id < 0) {
                    event_id = txt_menu_event_id(event_name);
                }
                push(window.object_tag, menu.tag, event_id, method.tag);
                matched = true;
                break;
            }
            if (matched) break;
        }
    }
}


// form JSON `事件` → 0x0A 记录。目标 TAG 取当前窗口/控件/菜单 TAG；
// 方法 TAG 优先按方法名映射到 bind/assign 后的新 TAG（原 TAG 仅作回退）。
// 与按方法名重建的事件按 (窗口,目标,事件号) 去重，避免重复写 0x0A。
void append_form_window_events(const ast::Program& program,
                               const model::WindowSet& windows,
                               std::vector<writer::FromTxtEvent>& events) {
    if (windows.windows.empty()) return;
    std::unordered_map<std::string, std::uint32_t> by_name;
    std::unordered_map<std::string, std::uint32_t> by_name_owner;
    by_name.reserve(program.methods.size() * 2 + 1);
    by_name_owner.reserve(program.methods.size() * 2 + 1);
    for (const ast::Method& method : program.methods) {
        const std::string name(ast::string_at(program, method.name));
        if (name.empty()) continue;
        by_name.emplace(name, method.tag);
        by_name_owner.emplace(name + '\n' + std::to_string(method.owner),
                              method.tag);
    }
    std::set<std::array<std::uint32_t, 3>> seen;
    for (const writer::FromTxtEvent& event : events) {
        seen.insert({event.window_tag, event.target_tag, event.event_id});
    }
    const auto resolve_method = [&](std::uint32_t owner,
                                    const model::EntryEvent& event) {
        if (!event.method_name.empty()) {
            const auto exact = by_name_owner.find(
                event.method_name + '\n' + std::to_string(owner));
            if (exact != by_name_owner.end()) return exact->second;
            const auto named = by_name.find(event.method_name);
            if (named != by_name.end()) return named->second;
        }
        return event.method_tag;
    };
    const auto append_one = [&](std::uint32_t window_tag, std::uint32_t target,
                                std::uint32_t asm_tag,
                                const model::EntryEvent& event) {
        const std::array<std::uint32_t, 3> key{window_tag, target,
                                               event.event_id};
        if (!seen.insert(key).second) return;
        events.push_back(
            {window_tag, target, event.event_id,
             resolve_method(asm_tag, event)});
    };
    for (const model::WindowModel& window : windows.windows) {
        for (const model::EntryEvent& event : window.events) {
            append_one(window.object_tag, window.self_tag, window.asm_tag,
                       event);
        }
        for (const model::Control& control : window.controls) {
            for (const model::EntryEvent& event : control.events) {
                append_one(window.object_tag, control.tag, window.asm_tag,
                           event);
            }
        }
        for (const model::Menu& menu : window.menus) {
            for (const model::EntryEvent& event : menu.events) {
                append_one(window.object_tag, menu.tag, window.asm_tag,
                           event);
            }
        }
    }
}


// B100 R6 Q1：窗口引用（`载入` 第 1 实参）→ 该窗口的事件方法 TAG。
// ECL 只把被可达 `载入` 引用的窗口的事件方法当作编译根；这里只做事件表
// 归组，不判断可达性（由 return_check 的 BFS 调用）。
WindowEventMethodLookup make_window_event_method_lookup(
    const model::WindowSet& windows,
    std::span<const model::EventRecord> events) {
    if (events.empty()) return {};
    // 窗口对象 TAG 是 0x0A 事件表的主键；自身 TAG 归一到对象 TAG（窗口
    // 加载器两者的引用都可能出现）。name 回退用于纯文本工程/重绑定。
    std::unordered_map<std::uint32_t, std::uint32_t> canonical;
    std::unordered_map<std::string, std::uint32_t> object_tag_by_name;
    canonical.reserve(windows.windows.size() * 2 + 1);
    object_tag_by_name.reserve(windows.windows.size());
    // form JSON 无 `原始标识` 的纯文本工程：窗口对象/自身 TAG 均为 0，
    // 无法按 TAG 归组。唯一的零 TAG 窗口接收零 TAG 事件（单窗口工程的
    // 常见形态）；多个零 TAG 窗口时保守放弃。
    std::size_t zero_tag_count = 0;
    for (const model::WindowModel& window : windows.windows) {
        if (window.object_tag != 0) {
            canonical.emplace(window.object_tag, window.object_tag);
            if (window.self_tag != 0) {
                canonical.emplace(window.self_tag, window.object_tag);
            }
        }
        if (!window.name.empty()) {
            object_tag_by_name.emplace(window.name, window.object_tag);
        }
        if (window.object_tag == 0 && window.self_tag == 0) ++zero_tag_count;
    }
    const bool zero_tag_ok = zero_tag_count == 1;
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> methods;
    methods.reserve(events.size() * 2 + 1);
    for (const model::EventRecord& event : events) {
        if (event.method_tag == 0) continue;
        if (event.window_tag == 0 && !zero_tag_ok) continue;
        std::uint32_t key = event.window_tag;
        const auto canon = canonical.find(key);
        if (canon != canonical.end()) key = canon->second;
        std::vector<std::uint32_t>& list = methods[key];
        if (std::find(list.begin(), list.end(), event.method_tag) ==
            list.end()) {
            list.push_back(event.method_tag);
        }
    }
    return [canonical = std::move(canonical),
            object_tag_by_name = std::move(object_tag_by_name),
            methods = std::move(methods)](std::uint32_t tag,
                                          std::string_view name) {
        std::uint32_t key = tag;
        const auto canon = canonical.find(key);
        if (canon != canonical.end()) key = canon->second;
        auto found = methods.find(key);
        if (found == methods.end() && !name.empty()) {
            const auto named = object_tag_by_name.find(std::string(name));
            if (named != object_tag_by_name.end()) {
                found = methods.find(named->second);
            }
        }
        if (found == methods.end()) return std::vector<std::uint32_t>{};
        return found->second;
    };
}


WindowEventMethodLookup make_txt_window_event_method_lookup(
    const ast::Program& program, const model::WindowSet& windows,
    const std::vector<std::string>& window_class_names,
    std::string_view project_dir) {
    if (windows.windows.empty()) return {};
    struct State {
        const ast::Program* program = nullptr;
        const model::WindowSet* windows = nullptr;
        const std::vector<std::string>* window_class_names = nullptr;
        std::string project_dir;
        bool built = false;
        WindowEventMethodLookup lookup;
    };
    auto state = std::make_shared<State>();
    state->program = &program;
    state->windows = &windows;
    state->window_class_names = &window_class_names;
    state->project_dir = std::string(project_dir);
    return [state](std::uint32_t tag, std::string_view name)
               -> std::vector<std::uint32_t> {
        if (!state->built) {
            state->built = true;
            // bind 前 form JSON 可能没有 `原始标识`：window.asm_tag 为 0，
            // collect_txt_window_events 的“窗口程序集 == 方法 owner”判定
            // 会把事件全部跳过。这里只在副本上按 parse_txt 记录的窗口类名
            // 解析程序集 TAG（不修改 program/window_set）。
            model::WindowSet resolved = *state->windows;
            std::unordered_map<std::string, std::uint32_t> asm_by_name;
            asm_by_name.reserve(state->program->assemblies.size());
            for (const ast::Assembly& assembly :
                 state->program->assemblies) {
                if (assembly.name == 0) continue;
                asm_by_name.emplace(
                    std::string(
                        ast::string_at(*state->program, assembly.name)),
                    assembly.tag);
            }
            for (std::size_t i = 0; i < resolved.windows.size(); ++i) {
                model::WindowModel& window = resolved.windows[i];
                if (window.asm_tag != 0) continue;
                if (i >= state->window_class_names->size()) continue;
                const auto found = asm_by_name.find(
                    (*state->window_class_names)[i]);
                if (found != asm_by_name.end()) {
                    window.asm_tag = found->second;
                }
            }
            std::vector<writer::FromTxtEvent> txt_events;
            append_form_window_events(*state->program, resolved, txt_events);
            collect_txt_window_events(*state->program, resolved,
                                      state->project_dir, txt_events);
            std::vector<model::EventRecord> events;
            events.reserve(txt_events.size());
            for (const writer::FromTxtEvent& event : txt_events) {
                model::EventRecord record;
                record.window_tag = event.window_tag;
                record.target_tag = event.target_tag;
                record.event_id = event.event_id;
                record.method_tag = event.method_tag;
                events.push_back(record);
            }
            state->lookup =
                make_window_event_method_lookup(resolved, events);
        }
        if (!state->lookup) return {};
        return state->lookup(tag, name);
    };
}


// B123：事件方法 TAG 判定。见 cli_internal.h 声明。
std::function<bool(std::uint32_t)> make_event_method_predicate(
    const std::vector<model::EventRecord>& events) {
    if (events.empty()) return {};
    auto tags = std::make_shared<std::unordered_set<std::uint32_t>>();
    tags->reserve(events.size() * 2 + 1);
    for (const model::EventRecord& event : events) {
        if (event.method_tag != 0) tags->insert(event.method_tag);
    }
    if (tags->empty()) return {};
    return [tags](std::uint32_t tag) {
        return tag != 0 && tags->count(tag) != 0;
    };
}

std::function<bool(std::uint32_t)> make_event_method_predicate(
    WindowEventMethodLookup lookup, const model::WindowSet& windows) {
    if (!lookup || windows.windows.empty()) return {};
    struct State {
        WindowEventMethodLookup lookup;
        const model::WindowSet* windows = nullptr;
        bool built = false;
        std::unordered_set<std::uint32_t> tags;
    };
    auto state = std::make_shared<State>();
    state->lookup = std::move(lookup);
    state->windows = &windows;
    return [state](std::uint32_t tag) -> bool {
        if (tag == 0) return false;
        if (!state->built) {
            state->built = true;
            // txt 通路的 lookup 在 bind 分配方法 TAG 后才解析方法名；谓词
            // 只在 check_return（bind 之后）首次调用，因此此处拿到的都是
            // 最终 TAG。按窗口对象/自身 TAG + 名字查询以覆盖零 TAG 回退。
            for (const model::WindowModel& window : state->windows->windows) {
                for (const std::uint32_t key :
                     {window.object_tag, window.self_tag}) {
                    for (const std::uint32_t method :
                         state->lookup(key, window.name)) {
                        if (method != 0) state->tags.insert(method);
                    }
                }
            }
        }
        return state->tags.count(tag) != 0;
    };
}


// form.json `事件` 方法名无法解析：check 必须报 error、t2e 必须拒绝写出
// 绑定无效（方法 TAG 0）的 `.e`。解析口径与 relocate_form_method_tags /
// append_form_window_events 一致：先按 (方法名, 窗口程序集 TAG) 精确匹配，
// 再回退工程内唯一方法名。
std::vector<FormEventMethodIssue> unresolved_form_event_methods(
    const ast::Program& program, const model::WindowSet& windows,
    const std::vector<std::string>& window_class_names,
    const std::vector<std::string>& window_files) {
    std::vector<FormEventMethodIssue> issues;
    if (windows.windows.empty()) return issues;
    std::unordered_map<std::string, std::uint32_t> by_name;
    std::unordered_map<std::string, std::uint32_t> by_name_owner;
    by_name.reserve(program.methods.size() * 2 + 1);
    by_name_owner.reserve(program.methods.size() * 2 + 1);
    std::unordered_map<std::string, std::uint32_t> asm_by_name;
    std::unordered_map<std::uint32_t, std::string> asm_name_by_tag;
    for (const ast::Assembly& assembly : program.assemblies) {
        if (assembly.name == 0) continue;
        const std::string name(ast::string_at(program, assembly.name));
        if (name.empty()) continue;
        asm_by_name.emplace(name, assembly.tag);
        asm_name_by_tag.emplace(assembly.tag, name);
    }
    for (const ast::Method& method : program.methods) {
        const std::string name(ast::string_at(program, method.name));
        if (name.empty()) continue;
        by_name.emplace(name, method.tag);
        by_name_owner.emplace(name + '\n' + std::to_string(method.owner),
                              method.tag);
    }
    const auto resolved = [&](std::uint32_t owner,
                              const model::EntryEvent& event) {
        if (event.method_name.empty()) return true;
        // e2t 已携带原方法 TAG（如模块窗口事件）：名字无法在文本方法表
        // 解析时可以保留原 TAG，不会写出 method_tag=0 的坏绑定。缺失
        // 模块/模块窗口方法由导入期/`.e` 检查负责。
        if (event.method_tag != 0) return true;
        if (by_name_owner.find(event.method_name + '\n' +
                               std::to_string(owner)) !=
            by_name_owner.end()) {
            return true;
        }
        return by_name.find(event.method_name) != by_name.end();
    };
    for (std::size_t wi = 0; wi < windows.windows.size(); ++wi) {
        const model::WindowModel& window = windows.windows[wi];
        std::uint32_t owner = window.asm_tag;
        std::string asm_name;
        if (owner == 0 && wi < window_class_names.size() &&
            !window_class_names[wi].empty()) {
            const auto found = asm_by_name.find(window_class_names[wi]);
            if (found != asm_by_name.end()) {
                owner = found->second;
                asm_name = window_class_names[wi];
            }
        }
        if (asm_name.empty()) {
            const auto found = asm_name_by_tag.find(owner);
            if (found != asm_name_by_tag.end()) asm_name = found->second;
        }
        if (asm_name.empty() && wi < window_class_names.size()) {
            asm_name = window_class_names[wi];
        }
        // 窗口程序集本身无法解析（典型：t2e 容错通路里模块缺失，类名
        // 对应程序集不存在）时，不能把事件方法判成“不存在”——那属于
        // 更早的模块/程序集告警，不是单个事件绑定错误。
        if (owner == 0) continue;
        const std::string file =
            wi < window_files.size() ? window_files[wi] : std::string();
        const auto check = [&](const std::vector<model::EntryEvent>& events) {
            for (const model::EntryEvent& event : events) {
                if (resolved(owner, event)) continue;
                FormEventMethodIssue issue;
                issue.file = file;
                issue.path = event.json_path;
                issue.message = "事件方法 “" + event.method_name + "” 不存在";
                if (!asm_name.empty()) {
                    issue.message += "（窗口程序集 “" + asm_name + "”）";
                } else {
                    issue.message += "（窗口程序集未知）";
                }
                issues.push_back(std::move(issue));
            }
        };
        check(window.events);
        for (const model::Control& control : window.controls) {
            check(control.events);
        }
        for (const model::Menu& menu : window.menus) {
            check(menu.events);
        }
    }
    return issues;
}


// form JSON `事件` 的旧方法 TAG → 新方法 TAG（按方法名解析），再对条目
// 原始字节 unknown28/扩展/尾/头/菜单中段做与 module_import 相同的按值
// 重定位。名字无法解析时保持原 TAG 并告警（回退旧行为）。
std::size_t relocate_form_method_tags(const ast::Program& program,
                                      model::WindowSet& windows,
                                      std::ostream& err) {
    std::unordered_map<std::string, std::uint32_t> by_name;
    std::unordered_map<std::string, std::uint32_t> by_name_owner;
    by_name.reserve(program.methods.size() * 2 + 1);
    by_name_owner.reserve(program.methods.size() * 2 + 1);
    for (const ast::Method& method : program.methods) {
        const std::string name(ast::string_at(program, method.name));
        if (name.empty()) continue;
        by_name.emplace(name, method.tag);
        by_name_owner.emplace(name + '\n' + std::to_string(method.owner),
                              method.tag);
    }
    const auto resolve = [&](std::uint32_t owner,
                             const model::EntryEvent& event,
                             std::uint32_t& out) {
        if (!event.method_name.empty()) {
            const auto exact = by_name_owner.find(
                event.method_name + '\n' + std::to_string(owner));
            if (exact != by_name_owner.end()) {
                out = exact->second;
                return true;
            }
            const auto named = by_name.find(event.method_name);
            if (named != by_name.end()) {
                out = named->second;
                return true;
            }
        }
        return false;
    };
    std::unordered_map<std::uint32_t, std::uint32_t> method_map;
    const auto collect = [&](std::uint32_t owner,
                             const std::vector<model::EntryEvent>& events) {
        for (const model::EntryEvent& event : events) {
            std::uint32_t tag = 0;
            if (resolve(owner, event, tag)) {
                if (event.method_tag != 0 && event.method_tag != tag) {
                    method_map[event.method_tag] = tag;
                }
            } else if (!event.method_name.empty()) {
                err << "t2e: warning: 事件方法未解析，保留原方法 TAG 0x"
                    << hex_u32(event.method_tag).substr(2) << "："
                    << event.method_name << "\n";
            }
        }
    };
    for (const model::WindowModel& window : windows.windows) {
        collect(window.asm_tag, window.events);
        for (const model::Control& control : window.controls) {
            collect(window.asm_tag, control.events);
        }
        for (const model::Menu& menu : window.menus) {
            collect(window.asm_tag, menu.events);
        }
    }
    if (method_map.empty()) return 0;
    std::size_t relocated = 0;
    for (model::WindowModel& window : windows.windows) {
        relocated += bind::relocate_method_tag_bytes(
            window.self_entry.unknown28, method_map);
        relocated += bind::relocate_method_tag_bytes(
            window.self_entry.extension_raw, method_map);
        relocated += bind::relocate_method_tag_bytes(
            window.self_entry.tail_raw, method_map);
        relocated += bind::relocate_method_tag_bytes(
            window.self_entry.header_raw, method_map);
        for (model::Control& control : window.controls) {
            relocated += bind::relocate_method_tag_bytes(control.unknown28,
                                                         method_map);
            relocated += bind::relocate_method_tag_bytes(control.extension_raw,
                                                         method_map);
            relocated += bind::relocate_method_tag_bytes(control.tail_raw,
                                                         method_map);
            relocated += bind::relocate_method_tag_bytes(control.header_raw,
                                                         method_map);
        }
        for (model::Menu& menu : window.menus) {
            relocated +=
                bind::relocate_method_tag_bytes(menu.mid_raw, method_map);
            relocated +=
                bind::relocate_method_tag_bytes(menu.header_raw, method_map);
        }
    }
    return relocated;
}


// 文本工程窗口/控件预绑定（W25/P1）：t2e / check <dir> / exe <dir> 共用。
//
// 窗口对象名在表达式里按变量书写；先标成 Window 引用，让 bind 走
// resolve_window。控件名同样按变量书写（`按钮1.标题 ＝ “B”`），控件不是
// 变量/参数，bind 无法解析，整条语句会被 rewrite_unbound_as_text 降级为
// 文本。这里在 bind 前把 Member 的基址引用直接绑到控件 TAG（编号规则与
// text::assign_window_tags 一致：0x16 空间、按窗口/控件顺序从 0x010001
// 递增），并把接收者库类型码写入 Member.u32a，供 codegen 的属性读写路径
// 识别。只处理未绑定、名字恰好是控件名的 Ref。控件成员命令接收者同理。
void prebind_txt_window_controls(text::ParseTxtProject& project,
                                 std::string_view project_dir,
                                 std::string_view tool_name,
                                 std::ostream& err) {
    ast::Program& program = project.program;
    {
        std::unordered_set<std::string> window_names;
        window_names.reserve(program.windows.size() * 2 + 1);
        for (const ast::Window& window : program.windows) {
            const std::string name(
                ast::string_at(program, window.name));
            if (!name.empty()) window_names.insert(name);
        }
        if (!window_names.empty()) {
            for (ast::Ref& ref : program.arena.refs) {
                if (ref.bound != 0 ||
                    ref.kind != ast::RefKind::Variable) {
                    continue;
                }
                if (window_names.find(
                        std::string(ast::string_at(program, ref.name))) !=
                    window_names.end()) {
                    ref.kind = ast::RefKind::Window;
                    ref.lib = 0;
                }
            }
        }
    }

    if (project.window_set.windows.empty()) return;
    struct TextControlRef {
        std::uint32_t tag = 0;
        std::uint32_t type_code = 0;
    };
    std::unordered_map<std::string, TextControlRef> control_refs;
    // 窗口名 → (控件名 → 引用)：`窗口1.按钮1` 扁平化需要窗口限定。
    std::unordered_map<
        std::string, std::unordered_map<std::string, TextControlRef>>
        window_control_refs;
    // 严格回环 T3：form.json `原始标识.TAG` 已存在时优先保留；预绑定
    // 只给缺 TAG 的控件分配（并避开已保留的低 24 位），否则
    // text::assign_window_tags 看到的控件 TAG 与资源段/方法体引用不一致。
    std::unordered_set<std::uint32_t> used_control_tags;
    used_control_tags.reserve(project.window_set.windows.size() * 8 + 16);
    for (const model::WindowModel& window : project.window_set.windows) {
        for (const model::Control& control : window.controls) {
            if (control.tag != 0) used_control_tags.insert(control.tag);
        }
        for (const model::Menu& menu : window.menus) {
            if (menu.tag != 0) used_control_tags.insert(menu.tag);
        }
    }
    std::uint32_t ordinal = 0x010001u;
    const auto next_control_tag = [&used_control_tags,
                                   &ordinal]() -> std::uint32_t {
        for (;;) {
            const std::uint32_t tag = (0x16u << 24) | (ordinal & 0xFFFFFFu);
            ++ordinal;
            if (used_control_tags.insert(tag).second) return tag;
        }
    };
    std::uint32_t menu_ordinal = 0x010001u;
    const auto next_menu_tag = [&used_control_tags,
                                &menu_ordinal]() -> std::uint32_t {
        for (;;) {
            const std::uint32_t tag = (0x26u << 24) | (menu_ordinal & 0xFFFFFFu);
            ++menu_ordinal;
            if (used_control_tags.insert(tag).second) return tag;
        }
    };
    for (model::WindowModel& window : project.window_set.windows) {
        auto& per_window = window_control_refs[window.name];
        for (model::Control& control : window.controls) {
            if (!control.name.empty()) {
                TextControlRef item;
                item.tag = control.tag != 0 ? control.tag
                                            : next_control_tag();
                item.type_code = control.type_code;
                control_refs.emplace(control.name, item);
                per_window.emplace(control.name, item);
                // 记录预绑定实际使用的 TAG 到窗口模型：后续
                // text::assign_window_tags 按旧→新映射同步方法体引用
                // （保留 TAG 时映射为恒等）。
                control.tag = item.tag;
            }
        }
        // 菜单（0x26 空间）与控件同列：e2t 输出 `窗口1.菜单1` 时，
        // `窗口1.菜单1` 需能被扁平化为菜单对象 RefExpr；菜单属性名不输出，
        // 故这里只登记对象名/TAG，不参与属性表绑定。
        for (model::Menu& menu : window.menus) {
            if (!menu.name.empty()) {
                TextControlRef item;
                item.tag = menu.tag != 0 ? menu.tag : next_menu_tag();
                item.type_code = menu.type_code;
                control_refs.emplace(menu.name, item);
                per_window.emplace(menu.name, item);
                menu.tag = item.tag;
            }
        }
    }
    std::unordered_set<std::string> window_names;
    window_names.reserve(program.windows.size() * 2 + 1);
    for (const ast::Window& window : program.windows) {
        const std::string name(ast::string_at(program, window.name));
        if (!name.empty()) window_names.insert(name);
    }
    // 控件 TAG → 类型码：`窗口X.[成员:<0x16 TAG>]` 与控件属性/成员命令
    // 的接收者静态类型（bind 的 expr_type 使用）。无名控件也要登记
    // （e2t 对被引用的控件只写 TAG，名字可能为空）。
    std::unordered_map<std::uint32_t, std::uint32_t> control_types;
    // 菜单（0x26）TAG → 类型码：既用于显式 `[TAG:menu].[成员:TAG]` 的
    // `Member.u32a` 回填（A3），也放进 `project.control_types` 供接收者
    // 定型（B101 S6：`菜单1.标题` 属性 / 成员命令 36 需要知道接收者类型；
    // 菜单没有命令表，未知名成员命令因此按 ECL 报 36）。
    std::unordered_map<std::uint32_t, std::uint32_t> menu_types;
    std::unordered_map<std::string, std::uint32_t> window_object_tags;
    window_object_tags.reserve(project.window_set.windows.size() * 2 + 1);
    for (const model::WindowModel& window : project.window_set.windows) {
        if (!window.name.empty() && window.object_tag != 0) {
            window_object_tags.emplace(window.name, window.object_tag);
        }
        for (const model::Control& control : window.controls) {
            if (control.tag != 0 && control.type_code != 0) {
                control_types.emplace(control.tag, control.type_code);
            }
        }
        for (const model::Menu& menu : window.menus) {
            if (menu.tag != 0 && menu.type_code != 0) {
                menu_types.emplace(menu.tag, menu.type_code);
            }
        }
    }
    for (const auto& [tag, type] : control_types) {
        project.control_types.emplace(tag, type);
    }
    for (const auto& [tag, type] : menu_types) {
        project.control_types.emplace(tag, type);
    }
    // 6.1：bind 早于 assign_window_tags，此时 ast::Window 还没有程序集 TAG。
    // 提前把窗口程序集 TAG 写入 `ast::Window::asm_tag`，bind 才能把
    // `窗口.方法()` 的接收者（0x52 窗口对象 TAG）解析到窗口程序集方法，
    // 而不是把窗口自身 TAG 当成类型码报“没有成员命令”。
    // 优先严格 form JSON 的 `程序集TAG`；缺失（非严格产物）时按类名/
    // `_<窗口名>_` 前缀匹配（与 text::assign_window_tags 同口径）。
    // 作用域解析（裸控件名）也要用这张表，故声明在块外。
    std::unordered_map<std::string, std::uint32_t> asm_by_window;
    {
        asm_by_window.reserve(project.window_set.windows.size() * 2 + 1);
        for (const model::WindowModel& window : project.window_set.windows) {
            if (!window.name.empty() && window.asm_tag != 0) {
                asm_by_window.emplace(window.name, window.asm_tag);
            }
        }
        std::unordered_map<std::string, std::string> class_by_window;
        for (const text::ParseTxtWindow& window : project.windows) {
            if (!window.name.empty() && !window.class_name.empty()) {
                class_by_window.emplace(window.name, window.class_name);
            }
        }
        std::unordered_map<std::string, std::uint32_t> assembly_by_name;
        for (const ast::Assembly& assembly : program.assemblies) {
            assembly_by_name.emplace(
                std::string(ast::string_at(program, assembly.name)),
                assembly.tag);
        }
        // 两阶段：先确定需要前缀兜底的窗口，再让每个窗口只扫一遍
        // program.methods，标记“有 `_<窗口名>_` 前缀方法的 owner 程序集
        // TAG”，最后按 program.assemblies 原顺序取首个被标记的程序集。
        // 与原“逐程序集 × 逐方法”实现等价：首个命中按程序集顺序
        // （不是方法顺序），前缀要求 `method_name.size() > prefix.size()`。
        std::vector<const model::WindowModel*> prefix_windows;
        for (const model::WindowModel& window : project.window_set.windows) {
            if (window.name.empty() ||
                asm_by_window.find(window.name) != asm_by_window.end()) {
                continue;
            }
            const auto cls = class_by_window.find(window.name);
            if (cls != class_by_window.end()) {
                const auto assembly =
                    assembly_by_name.find(cls->second);
                if (assembly != assembly_by_name.end()) {
                    asm_by_window.emplace(window.name, assembly->second);
                    continue;
                }
            }
            prefix_windows.push_back(&window);
        }
        for (const model::WindowModel* window : prefix_windows) {
            // 同名窗口的后续条目在原实现里会看到前面已 emplace 的结果。
            if (asm_by_window.find(window->name) != asm_by_window.end()) {
                continue;
            }
            const std::string prefix = "_" + window->name + "_";
            std::unordered_set<std::uint32_t> matched_owners;
            for (const ast::Method& method : program.methods) {
                if (matched_owners.find(method.owner) !=
                    matched_owners.end()) {
                    continue;
                }
                const std::string_view method_name =
                    ast::string_at(program, method.name);
                if (method_name.size() > prefix.size() &&
                    method_name.compare(0, prefix.size(), prefix) == 0) {
                    matched_owners.insert(method.owner);
                }
            }
            if (matched_owners.empty()) continue;
            for (const ast::Assembly& assembly : program.assemblies) {
                if (matched_owners.find(assembly.tag) !=
                    matched_owners.end()) {
                    asm_by_window.emplace(window->name, assembly.tag);
                    break;
                }
            }
        }
        for (ast::Window& decl : program.windows) {
            if (decl.asm_tag != 0) continue;
            const auto found = asm_by_window.find(
                std::string(ast::string_at(program, decl.name)));
            if (found != asm_by_window.end()) decl.asm_tag = found->second;
        }
    }
    // 裸控件名作用域（2026-12-04 文本 exe 窗口错绑修复）：ECL 语义是
    // 裸组件名只在**所属窗口程序集**可见。这里按程序集 TAG 建控件名表，
    // 解析裸接收者时只查当前方法 owner 对应的窗口；禁止回退到全局
    // first-wins（否则 `标签1` 会被绑到同名别窗口的控件，运行期访问未
    // 载入窗口 → “指定窗口或窗口组件不存在或尚未载入”）。
    std::unordered_map<std::uint32_t,
                       std::unordered_map<std::string, TextControlRef>>
        control_refs_by_asm;
    // 同一程序集挂多个窗口且控件同名时无法无歧义解析，记入此表。
    std::unordered_map<std::uint32_t, std::unordered_set<std::string>>
        ambiguous_controls_by_asm;
    // 有窗口上下文的程序集 TAG；以及控件名 → 所属窗口的引用（仅在方法
    // 没有窗口上下文时用于“全工程唯一”回退，非 first-wins）。
    std::unordered_set<std::uint32_t> window_asm_tags;
    std::unordered_map<std::string, std::vector<const TextControlRef*>>
        controls_by_name;
    for (const model::WindowModel& window : project.window_set.windows) {
        const auto asm_found = asm_by_window.find(window.name);
        const bool has_asm =
            asm_found != asm_by_window.end() && asm_found->second != 0;
        if (has_asm) window_asm_tags.insert(asm_found->second);
        const auto refs = window_control_refs.find(window.name);
        if (refs == window_control_refs.end()) continue;
        if (has_asm) {
            auto& table = control_refs_by_asm[asm_found->second];
            auto& ambiguous = ambiguous_controls_by_asm[asm_found->second];
            for (const auto& [name, item] : refs->second) {
                const auto inserted = table.emplace(name, item);
                if (!inserted.second &&
                    inserted.first->second.tag != item.tag) {
                    ambiguous.insert(name);
                }
            }
        }
        for (const auto& [name, item] : refs->second) {
            controls_by_name[name].push_back(&item);
        }
    }
    // 裸控件引用 Ref → 方法 owner 程序集 TAG。同一控件名可能出现在多个
    // 窗口，必须先知道该引用属于哪个程序集才能按作用域解析。
    std::unordered_map<ast::RefId, std::uint32_t> bare_ref_owner;
    {
        class BareOwnerCollector final : public ast::RecursiveVisitor {
        public:
            BareOwnerCollector(
                const ast::Program& program,
                const std::unordered_map<std::string, TextControlRef>&
                    all_controls,
                std::unordered_map<ast::RefId, std::uint32_t>& out)
                : ast::RecursiveVisitor(program),
                  all_controls_(all_controls),
                  out_(out) {}
            void set_owner(std::uint32_t owner) { owner_ = owner; }

        protected:
            void enter_expr(ast::ExprId id, const ast::Expr& expr) override {
                (void)id;
                if (expr.kind != ast::ExprKind::RefExpr || expr.ref == 0 ||
                    expr.ref > program().arena.refs.size()) {
                    return;
                }
                const ast::Ref& ref = program().arena.refs[expr.ref - 1];
                if (ref.kind != ast::RefKind::Variable || ref.bound != 0 ||
                    ref.tag != 0) {
                    return;
                }
                // 只登记“名字确实是某个窗口控件”的引用；其余变量名
                // 交给 bind 正常解析，不产生额外诊断。
                if (all_controls_.find(std::string(
                        ast::string_at(program(), ref.name))) ==
                    all_controls_.end()) {
                    return;
                }
                out_.emplace(expr.ref, owner_);
            }

        private:
            const std::unordered_map<std::string, TextControlRef>&
                all_controls_;
            std::unordered_map<ast::RefId, std::uint32_t>& out_;
            std::uint32_t owner_ = 0;
        };
        BareOwnerCollector collector(program, control_refs,
                                     bare_ref_owner);
        for (const ast::Method& method : program.methods) {
            if (method.body == 0) continue;
            collector.set_owner(method.owner);
            collector.visit_stmt(method.body);
            collector.reset();
        }
    }
    // 作用域内控件解析：owner 程序集的控件表里唯一命中时返回；名字属于
    // 其他窗口（或本程序集内重名）时返回 nullptr，由调用方警告并保持
    // 未绑定。禁止回退全局 first-wins。
    const auto scoped_control =
        [&](ast::RefId ref_id, const std::string& name,
            bool& ambiguous) -> const TextControlRef* {
        ambiguous = false;
        const auto owner = bare_ref_owner.find(ref_id);
        if (owner == bare_ref_owner.end()) return nullptr;
        const bool has_window_context =
            window_asm_tags.find(owner->second) != window_asm_tags.end();
        if (has_window_context) {
            const auto table = control_refs_by_asm.find(owner->second);
            if (table == control_refs_by_asm.end()) return nullptr;
            const auto hit = table->second.find(name);
            const auto ambiguous_table =
                ambiguous_controls_by_asm.find(owner->second);
            ambiguous =
                ambiguous_table != ambiguous_controls_by_asm.end() &&
                ambiguous_table->second.count(name) != 0;
            if (hit == table->second.end() || ambiguous) return nullptr;
            return &hit->second;
        }
        // 方法没有窗口上下文（如 `_启动子程序` 在普通程序集里操作控件）：
        // 仅当名字全工程唯一时才绑定；跨窗口重名保持未绑定，不猜。
        const auto names = controls_by_name.find(name);
        if (names == controls_by_name.end()) return nullptr;
        if (names->second.size() != 1) {
            ambiguous = true;
            return nullptr;
        }
        return names->second.front();
    };
    const auto scope_unresolved_message =
        [&](ast::RefId ref_id, const std::string& name,
            bool ambiguous) -> std::string {
        const auto owner = bare_ref_owner.find(ref_id);
        const bool has_window_context =
            owner != bare_ref_owner.end() &&
            window_asm_tags.find(owner->second) != window_asm_tags.end();
        if (has_window_context) {
            return ambiguous
                       ? "控件 \"" + name +
                             "\" 在当前窗口程序集的多个窗口中重名，"
                             "无法按裸名解析"
                       : "控件 \"" + name +
                             "\" 不在当前窗口程序集的作用域内，未绑定";
        }
        return "控件 \"" + name +
               "\" 在多个窗口重名，方法无窗口上下文，未绑定";
    };
    // 窗口名 → 该窗口程序集的成员变量名：`窗口X.程序集成员名`（IDE 编码为
    // `Member(窗口对象TAG, 成员TAG)`）由 bind 解析；prebind 只需避免把
    // 这些名字当成“窗口没有属性”而告警。
    std::unordered_map<std::string, std::unordered_set<std::string>>
        window_member_names;
    {
        std::unordered_map<std::string, std::size_t> assembly_by_name;
        assembly_by_name.reserve(program.assemblies.size() * 2 + 1);
        for (std::size_t i = 0; i < program.assemblies.size(); ++i) {
            assembly_by_name.emplace(
                std::string(ast::string_at(program,
                                           program.assemblies[i].name)),
                i);
        }
        const auto assembly_members_for =
            [&](std::string_view window_name) -> const ast::Assembly* {
            // 类名优先；缺失时按 `<任意前缀>_<窗口名>` 回退（与
            // text::assign_window_tags 的关联规则一致）。
            for (const text::ParseTxtWindow& window : project.windows) {
                if (window.name != window_name || window.class_name.empty()) {
                    continue;
                }
                const auto found = assembly_by_name.find(window.class_name);
                if (found != assembly_by_name.end()) {
                    return &program.assemblies[found->second];
                }
            }
            for (const ast::Assembly& assembly : program.assemblies) {
                const std::string name(
                    ast::string_at(program, assembly.name));
                if (name == window_name ||
                    (name.size() > window_name.size() + 1 &&
                     name[name.size() - window_name.size() - 1] == '_' &&
                     name.compare(name.size() - window_name.size(),
                                  window_name.size(), window_name) == 0)) {
                    return &assembly;
                }
            }
            return nullptr;
        };
        for (const model::WindowModel& window : project.window_set.windows) {
            const ast::Assembly* assembly = assembly_members_for(window.name);
            if (assembly == nullptr) continue;
            auto& names = window_member_names[window.name];
            for (std::uint32_t i = 0; i < assembly->members.count; ++i) {
                const std::size_t index = assembly->members.begin + i;
                if (index >= program.vars.size()) break;
                const std::string member(
                    ast::string_at(program, program.vars[index].name));
                if (!member.empty()) names.insert(member);
            }
        }
    }
    // 类型码 → 支持库属性表（按需从 .fne 读，进程内缓存）。
    std::unordered_map<std::uint64_t,
                       std::vector<window::krnln::ControlPropertyInfo>>
        property_cache;
    const auto type_properties =
        [&](std::uint32_t type_code)
        -> const std::vector<window::krnln::ControlPropertyInfo>* {
        const std::uint32_t high = (type_code >> 16) & 0xFFFFu;
        const std::uint32_t low = type_code & 0xFFFFu;
        if (low == 0) return nullptr;
        const std::uint32_t lib_index = high <= 1 ? 0 : high - 1;
        if (lib_index >= project.support_libs.size()) return nullptr;
        const std::uint64_t key =
            (static_cast<std::uint64_t>(lib_index) << 32) | (low - 1);
        auto found = property_cache.find(key);
        if (found == property_cache.end()) {
            found = property_cache
                        .emplace(key,
                                 window::krnln::load_control_properties(
                                     project.support_libs[lib_index],
                                     low - 1))
                        .first;
        }
        return &found->second;
    };
    const auto find_property =
        [](
            const std::vector<window::krnln::ControlPropertyInfo>& properties,
            std::string_view name) -> int {
        if (name.empty()) return -1;
        for (std::size_t i = 0; i < properties.size(); ++i) {
            if (properties[i].name == name) {
                return static_cast<int>(i);
            }
        }
        for (std::size_t i = 0; i < properties.size(); ++i) {
            if (!properties[i].eg_name.empty() &&
                common::ascii_iequal(properties[i].eg_name, name)) {
                return static_cast<int>(i);
            }
        }
        return -1;
    };
    const std::vector<window::krnln::ControlPropertyInfo>* window_properties =
        type_properties(0x00010001u);  // krnln 类型 0：窗口

    // P1：`窗口1.按钮1` 是“窗口限定控件对象”，不是窗口属性（ECL 的
    // OBJ 证明它与直接写 `按钮1` 生成相同属性写序列）。把内层
    // Member(RefExpr(窗口), 控件名) 原地扁平化为控件 RefExpr；外层
    // 属性/成员命令继续走既有逻辑。
    if (!window_control_refs.empty()) {
        for (ast::Expr& expr : program.arena.exprs) {
            if (expr.kind != ast::ExprKind::Member || expr.expr_a == 0 ||
                expr.ref == 0 || expr.ref > program.arena.refs.size()) {
                continue;
            }
            const ast::Expr* base = ast::expr_at(program, expr.expr_a);
            if (base == nullptr || base->kind != ast::ExprKind::RefExpr ||
                base->ref == 0 || base->ref > program.arena.refs.size()) {
                continue;
            }
            const ast::Ref& base_ref =
                program.arena.refs[base->ref - 1];
            if (base_ref.kind != ast::RefKind::Window) continue;
            const std::string base_name(
                ast::string_at(program, base_ref.name));
            const auto window = window_control_refs.find(base_name);
            if (window == window_control_refs.end()) continue;
            ast::Ref& member = program.arena.refs[expr.ref - 1];
            if (member.bound != 0) continue;
            const std::string member_name(
                ast::string_at(program, member.name));
            const auto control = window->second.find(member_name);
            if (control == window->second.end()) continue;
            member.kind = ast::RefKind::Variable;
            member.tag = control->second.tag;
            member.bound = 1;
            expr.kind = ast::ExprKind::RefExpr;
            expr.expr_a = 0;
            expr.u32a = 0;
        }
    }

    std::unordered_set<std::string> warned_unresolved_controls;
    if (!control_refs.empty() || !window_names.empty()) {
        for (std::size_t expr_index = 0;
             expr_index < program.arena.exprs.size(); ++expr_index) {
            ast::Expr& expr = program.arena.exprs[expr_index];
            if (expr.kind != ast::ExprKind::Member || expr.expr_a == 0) {
                continue;
            }
            const ast::Expr* base = ast::expr_at(program, expr.expr_a);
            if (base == nullptr || base->kind != ast::ExprKind::RefExpr ||
                base->ref == 0 ||
                base->ref > program.arena.refs.size()) {
                continue;
            }
            ast::Ref& ref = program.arena.refs[base->ref - 1];
            const std::string base_name(
                ast::string_at(program, ref.name));
            const std::vector<window::krnln::ControlPropertyInfo>* properties =
                nullptr;
            bool is_control = false;
            std::uint32_t receiver_type_code = 0;
            if (ref.kind == ast::RefKind::Variable && ref.bound == 0 &&
                ref.tag == 0) {
                // 裸控件名 ≠ 全局变量：只在本方法 owner 所属窗口程序集的
                // 控件表里查找。找不到时不得回退到别窗口的同名控件。
                bool ambiguous = false;
                const TextControlRef* control =
                    scoped_control(base->ref, base_name, ambiguous);
                const auto owner = bare_ref_owner.find(base->ref);
                if (control != nullptr) {
                    is_control = true;
                    receiver_type_code = control->type_code;
                    properties = type_properties(control->type_code);
                    if (properties != nullptr) {
                        ref.tag = control->tag;
                        ref.bound = 1;
                        expr.u32a = control->type_code;
                    }
                } else if (owner != bare_ref_owner.end()) {
                    // 该名字是某窗口的控件，但不属于当前方法 owner 的
                    // 窗口程序集：不跨窗口猜，交给 bind 报未定义/未找到
                    // 成员（ECL 语义下裸组件名不可见）。
                    const std::string message =
                        scope_unresolved_message(base->ref, base_name,
                                                 ambiguous);
                    const std::string key =
                        std::to_string(owner->second) + "\x1f" + message;
                    if (warned_unresolved_controls.insert(key).second) {
                        err << tool_name << ": warning: " << message << "\n";
                    }
                    continue;
                } else if (window_names.find(base_name) !=
                           window_names.end()) {
                    properties = window_properties;
                } else {
                    continue;
                }
            } else if (ref.kind == ast::RefKind::Variable &&
                       ref.bound != 0) {
                // 已扁平化的 `窗口1.按钮1` 或此前登记的控件接收者：
                // TAG 已工程唯一，按 TAG 查类型；同名控件不会串窗口。
                const auto found = control_types.find(ref.tag);
                if (found == control_types.end()) continue;
                is_control = true;
                receiver_type_code = found->second;
                properties = type_properties(found->second);
                if (properties != nullptr) {
                    expr.u32a = found->second;
                }
            } else if (ref.kind == ast::RefKind::Window &&
                       window_names.find(base_name) !=
                           window_names.end()) {
                properties = window_properties;
            } else {
                continue;
            }
            if (properties == nullptr || expr.ref == 0 ||
                expr.ref > program.arena.refs.size()) {
                continue;
            }
            ast::Ref& member = program.arena.refs[expr.ref - 1];
            // e2t 显式成员 `[成员:TAG]`：TAG 已经是最终值（控件 TAG /
            // 属性号），不再按名字查属性表。控件接收者补 `39` 的类型码
            // （Member.u32a = 接收者类型码）。
            if (member.bound != 0) {
                if (receiver_type_code != 0) {
                    expr.u32a = receiver_type_code;
                }
                continue;
            }
            const std::string property_name(
                ast::string_at(program, member.name));
            // `窗口X.程序集成员名`：不是窗口属性，交给 bind 的
            // 窗口程序集成员解析；这里不能告警/降级为文本。
            if (!is_control) {
                const auto members = window_member_names.find(base_name);
                if (members != window_member_names.end() &&
                    members->second.count(property_name) != 0) {
                    continue;
                }
            }
            const int property_index = find_property(*properties,
                                                     property_name);
            if (property_index < 0) {
                err << tool_name << ": warning: "
                    << (is_control ? "控件" : "窗口") << " \""
                    << base_name << "\" 没有属性 \""
                    << property_name << "\"\n";
                // 不绑定属性名 → rewrite_unbound_as_text 会保留为文本行，
                // 避免写出错误的属性号。
                if (is_control) {
                    ref.bound = 0;
                    ref.tag = 0;
                    expr.u32a = 0;
                }
                continue;
            }
            // Member.tag 是 1 基属性号（typeinfos 属性表下标 +1）。
            member.tag = static_cast<std::uint32_t>(property_index + 1);
            member.bound = 1;
        }
    }

    // `39 <成员TAG> <接收者类型码>`：控件接收者（`[成员:<0x16 TAG>]`）
    // 的类型码来自窗口模型，bind 的 expr_type 无法从 AST 推出；对
    // `窗口X.[成员:控件TAG].[成员:属性]` 这类外层成员直接补上。
    if (!control_types.empty() || !menu_types.empty()) {
        for (ast::Expr& expr : program.arena.exprs) {
            if (expr.kind != ast::ExprKind::Member || expr.expr_a == 0) {
                continue;
            }
            const ast::Expr* base = ast::expr_at(program, expr.expr_a);
            if (base == nullptr) continue;
            std::uint32_t receiver_tag = 0;
            if (base->kind == ast::ExprKind::RefExpr) {
                const ast::Ref* ref = ast::ref_at(program, base->ref);
                if (ref != nullptr) receiver_tag = ref->tag;
            } else if (base->kind == ast::ExprKind::Member) {
                const ast::Ref* ref = ast::ref_at(program, base->ref);
                if (ref != nullptr) receiver_tag = ref->tag;
            }
            if (receiver_tag == 0) continue;
            const auto control = control_types.find(receiver_tag);
            if (control != control_types.end()) {
                if (expr.u32a == 0) expr.u32a = control->second;
                continue;
            }
            // 显式 `[TAG:menu].[成员:TAG]`（A3）：t2e 不按名字绑定菜单，
            // 这里按窗口菜单类型表回填接收者类型码（0x00010003），否则
            // `Member.u32a` 丢失导致严格回环字节不一致。
            const auto menu = menu_types.find(receiver_tag);
            if (menu == menu_types.end()) continue;
            if (expr.u32a == 0) expr.u32a = menu->second;
        }
    }

    // P1：控件成员命令（`按钮1.取窗口句柄()`、`窗口1.按钮1.移动(...)`
    // 及其语句形态）。控件接收者不是变量/参数，bind 会报
    // BIND_RECEIVER_UNKNOWN 并把整行降级为 TEXT；这里在 bind 前把
    // 接收者 RefExpr 绑到控件 TAG。命令名通常已由 parse_txt 按全局
    // 命令表解析；若仍是未绑定用户方法名，再按控件类型的命令表
    // （.fne cmd_indices）补齐，同名命令以控件类型为准。
    struct ControlCommandRef {
        std::uint16_t lib = 0;
        std::uint32_t tag = 0;
    };
    std::unordered_map<
        std::uint32_t,
        std::unordered_map<std::string, ControlCommandRef>>
        command_cache;
    const auto type_commands =
        [&](std::uint32_t type_code)
        -> const std::unordered_map<std::string, ControlCommandRef>* {
        auto found = command_cache.find(type_code);
        if (found != command_cache.end()) return &found->second;
        auto& entry = command_cache[type_code];
        const std::uint32_t high = (type_code >> 16) & 0xFFFFu;
        const std::uint32_t low = type_code & 0xFFFFu;
        if (low == 0) return &entry;
        const std::uint32_t lib_index = high <= 1 ? 0 : high - 1;
        if (lib_index >= project.support_libs.size()) return &entry;
        libmeta::LoadOptions load_options;
        load_options.project_dir = project_dir;
        auto loaded = libmeta::load_library(
            project.support_libs[lib_index], load_options);
        if (!loaded.ok()) return &entry;
        const libmeta::LibraryInfo& info = *loaded.value();
        const std::uint32_t type_index = low - 1;
        if (type_index >= info.types.size()) return &entry;
        for (const std::uint32_t index :
             info.types[type_index].cmd_indices) {
            if (index >= info.commands.size()) continue;
            const libmeta::CommandInfo& command = info.commands[index];
            ControlCommandRef item;
            item.lib = static_cast<std::uint16_t>(lib_index);
            item.tag = command.index;
            if (!command.name.empty()) entry.emplace(command.name, item);
            if (!command.eg_name.empty()) {
                entry.emplace(command.eg_name, item);
            }
        }
        return &entry;
    };
    const auto find_command = [](
        const std::unordered_map<std::string, ControlCommandRef>& controls,
        const std::string& name) -> const ControlCommandRef* {
        const auto exact = controls.find(name);
        if (exact != controls.end()) return &exact->second;
        for (const auto& [key, item] : controls) {
            if (common::ascii_iequal(key, name)) return &item;
        }
        return nullptr;
    };
    // 控件接收者识别：`按钮1`（RefExpr 名字）与 `窗口X.[成员:<0x16 TAG>]`
    // （显式控件 TAG）两种形态。返回值空表示接收者不是控件。
    std::unordered_map<std::uint32_t, TextControlRef> member_control_cache;
    const auto control_receiver = [&](ast::ExprId receiver,
                                      bool bind_ref) -> const TextControlRef* {
        if (receiver == 0) return nullptr;
        ast::Expr* recv = ast::expr_at(program, receiver);
        if (recv == nullptr) return nullptr;
        if (recv->kind == ast::ExprKind::RefExpr) {
            if (recv->ref == 0 ||
                recv->ref > program.arena.refs.size()) {
                return nullptr;
            }
            ast::Ref& recv_ref = program.arena.refs[recv->ref - 1];
            const std::string recv_name(
                ast::string_at(program, recv_ref.name));
            // 已由属性/扁平化逻辑绑定的接收者：按 TAG 定型（TAG 工程
            // 唯一，同名控件不会串窗口）。
            if (recv_ref.bound != 0) {
                const auto type = control_types.find(recv_ref.tag);
                if (type == control_types.end()) return nullptr;
                auto& cached = member_control_cache[recv_ref.tag];
                cached.tag = recv_ref.tag;
                cached.type_code = type->second;
                return &cached;
            }
            // 未绑定：只在本方法 owner 所属窗口程序集内解析裸控件名。
            bool ambiguous = false;
            const TextControlRef* control =
                scoped_control(recv->ref, recv_name, ambiguous);
            if (control == nullptr) {
                const auto owner = bare_ref_owner.find(recv->ref);
                if (owner != bare_ref_owner.end()) {
                    const std::string message =
                        scope_unresolved_message(recv->ref, recv_name,
                                                 ambiguous);
                    const std::string key =
                        std::to_string(owner->second) + "\x1f" + message;
                    if (warned_unresolved_controls.insert(key).second) {
                        err << tool_name << ": warning: " << message
                            << "\n";
                    }
                }
                return nullptr;
            }
            if (bind_ref) {
                recv_ref.kind = ast::RefKind::Variable;
                recv_ref.tag = control->tag;
                recv_ref.bound = 1;
            }
            return control;
        }
        if (recv->kind == ast::ExprKind::Member) {
            const ast::Ref* member = ast::ref_at(program, recv->ref);
            if (member == nullptr) return nullptr;
            const auto found = control_types.find(member->tag);
            if (found == control_types.end()) return nullptr;
            auto& cached = member_control_cache[member->tag];
            cached.tag = member->tag;
            cached.type_code = found->second;
            return &cached;
        }
        return nullptr;
    };
    const auto bind_control_receiver = [&](ast::RefId call_ref_id,
                                           ast::ExprId receiver) {
        const TextControlRef* control = control_receiver(receiver, true);
        if (control == nullptr) return;
        if (call_ref_id == 0 ||
            call_ref_id > program.arena.refs.size()) {
            return;
        }
        ast::Ref& call_ref = program.arena.refs[call_ref_id - 1];
        const auto* commands = type_commands(control->type_code);
        if (commands == nullptr) return;
        const ControlCommandRef* command = find_command(
            *commands,
            std::string(ast::string_at(program, call_ref.name)));
        if (command == nullptr) return;
        if (call_ref.bound == 0 && call_ref.kind == ast::RefKind::Method) {
            // 名字未解析为命令：按控件类型的命令表绑定。
        } else if (call_ref.kind == ast::RefKind::Core ||
                   call_ref.kind == ast::RefKind::Lib) {
            // 同名命令以控件类型表优先（ECL 成员命令按接收者类型编号）。
        } else {
            return;
        }
        call_ref.kind = command->lib == 0 ? ast::RefKind::Core
                                          : ast::RefKind::Lib;
        call_ref.lib = command->lib;
        call_ref.tag = command->tag;
        call_ref.bound = 1;
    };
    for (ast::Expr& expr : program.arena.exprs) {
        if (expr.kind != ast::ExprKind::CallExpr) continue;
        bind_control_receiver(expr.ref, expr.expr_a);
    }
    for (ast::Stmt& stmt : program.arena.stmts) {
        if (stmt.kind != ast::StmtKind::CallStmt) continue;
        bind_control_receiver(stmt.ref, stmt.expr_a);
    }

    // §4.4 裸控件值预绑定：控件名作为**值**出现在调用/库实参位置
    // （`探针 (按钮1)`、`复制窗口组件 (按钮1, dst)`）。控件不是变量/参数，
    // bind 会报 BIND_NOT_FOUND 并把整条语句降级为文本；ECL 把它绑定为
    // 8B 组件值（用户方法实参 {窗口对象 TAG, 控件 TAG}，库实参 MDATA
    // {lo,hi,dt=控件类型码}，docs/reference/backlog-ecl-repro4.md §4.2）。
    //
    // 绑定规则：
    //   - 只处理 RefExpr/未绑定/Variable/name 命中控件或菜单；
    //   - 仅当名字在**当前方法所属窗口**内唯一时绑定；
    //   - 方法无窗口上下文时，仅在名字全工程唯一（单窗口内也唯一）时绑定，
    //     跨窗口重名保持未绑定并 warning；
    //   - 同名真实变量（参数/局部/程序集成员/全局）优先，保持未绑定；
    //   - 作为 Member 基址的 Ref 已由上面的属性/成员命令逻辑处理，跳过。
    {
        const std::size_t window_count = project.window_set.windows.size();
        struct BareComponentRef {
            std::uint32_t tag = 0;
            std::uint32_t type_code = 0;
        };
        // 窗口下标 → (控件/菜单名 → 候选)：同窗口同名会有多个候选。
        // TAG 优先沿用 form.json `原始标识.TAG`（与上方具名预绑定
        // control_refs 同一口径，见 2962-2988）：严格回环时资源段、成员
        // 接收者与裸组件实参必须共用同一 TAG，否则 t2e 会把方法体里的
        // 裸实参重新编号（C21-2b：client `弹出菜单 (Menu主界面, , )`）。
        // 窗口模型没有 TAG（非严格文本工程）时才按既有声明顺序分配。
        std::unordered_set<std::uint32_t> bare_used_tags;
        bare_used_tags.reserve(window_count * 8 + 16);
        for (const model::WindowModel& window : project.window_set.windows) {
            for (const model::Control& control : window.controls) {
                if (control.tag != 0) bare_used_tags.insert(control.tag);
            }
            for (const model::Menu& menu : window.menus) {
                if (menu.tag != 0) bare_used_tags.insert(menu.tag);
            }
        }
        std::vector<std::unordered_map<std::string,
                                       std::vector<BareComponentRef>>>
            window_components(window_count);
        std::unordered_map<std::string, std::vector<std::size_t>>
            component_windows;
        component_windows.reserve(32);
        std::uint32_t bare_control_ordinal = 0x010001u;
        std::uint32_t bare_menu_ordinal = 0x010001u;
        const auto next_bare_tag = [&bare_used_tags](std::uint32_t space,
                                                     std::uint32_t& ordinal) {
            for (;;) {
                const std::uint32_t tag =
                    (space << 24) | (ordinal & 0xFFFFFFu);
                ++ordinal;
                if (bare_used_tags.insert(tag).second) return tag;
            }
        };
        for (std::size_t wi = 0; wi < window_count; ++wi) {
            const model::WindowModel& window =
                project.window_set.windows[wi];
            for (const model::Control& control : window.controls) {
                if (!control.name.empty()) {
                    BareComponentRef item;
                    item.tag = control.tag != 0
                                   ? control.tag
                                   : next_bare_tag(0x16u,
                                                   bare_control_ordinal);
                    item.type_code = control.type_code;
                    window_components[wi][control.name].push_back(item);
                    component_windows[control.name].push_back(wi);
                }
                ++bare_control_ordinal;
            }
            for (const model::Menu& menu : window.menus) {
                if (!menu.name.empty()) {
                    BareComponentRef item;
                    item.tag = menu.tag != 0
                                   ? menu.tag
                                   : next_bare_tag(0x26u,
                                                   bare_menu_ordinal);
                    item.type_code = menu.type_code;
                    window_components[wi][menu.name].push_back(item);
                    component_windows[menu.name].push_back(wi);
                }
                ++bare_menu_ordinal;
            }
        }

        if (!component_windows.empty() &&
            project.windows.size() == window_count) {
            // 程序集 TAG → 窗口下标（窗口类名 = 窗口程序集名）。同一程序
            // 集关联多个窗口时视为无法确定上下文。
            std::unordered_map<std::string, std::uint32_t> assembly_by_name;
            assembly_by_name.reserve(program.assemblies.size() * 2 + 1);
            for (const ast::Assembly& assembly : program.assemblies) {
                if (assembly.tag == 0) continue;
                assembly_by_name.emplace(
                    std::string(ast::string_at(program, assembly.name)),
                    assembly.tag);
            }
            std::unordered_map<std::uint32_t, std::size_t> window_by_assembly;
            std::unordered_set<std::uint32_t> shared_assembly;
            for (std::size_t wi = 0; wi < window_count; ++wi) {
                const std::string& class_name =
                    project.windows[wi].class_name;
                if (class_name.empty()) continue;
                const auto found = assembly_by_name.find(class_name);
                if (found == assembly_by_name.end()) continue;
                if (!window_by_assembly.emplace(found->second, wi).second) {
                    shared_assembly.insert(found->second);
                }
            }
            for (const std::uint32_t tag : shared_assembly) {
                window_by_assembly.erase(tag);
            }
            std::unordered_map<std::uint32_t, ast::Range> assembly_members;
            assembly_members.reserve(program.assemblies.size() * 2 + 1);
            for (const ast::Assembly& assembly : program.assemblies) {
                assembly_members.emplace(assembly.tag, assembly.members);
            }

            // 收集方法体内全部表达式（一次分配，reset 为 O(1) 代际）。
            std::vector<ast::ExprId> method_exprs;
            class ExprCollector : public ast::RecursiveVisitor {
            public:
                ExprCollector(const ast::Program& program,
                              std::vector<ast::ExprId>& out)
                    : ast::RecursiveVisitor(program), out_(out) {}

            protected:
                void enter_expr(ast::ExprId id, const ast::Expr&) override {
                    out_.push_back(id);
                }

            private:
                std::vector<ast::ExprId>& out_;
            };
            ExprCollector collector(program, method_exprs);

            // 作为 Member 基址的 Ref 由既有属性/成员命令逻辑处理。
            std::unordered_set<ast::RefId> member_base_refs;
            member_base_refs.reserve(program.arena.exprs.size() / 8 + 1);
            for (const ast::Expr& expr : program.arena.exprs) {
                if (expr.kind != ast::ExprKind::Member ||
                    expr.expr_a == 0) {
                    continue;
                }
                const ast::Expr* base =
                    ast::expr_at(program, expr.expr_a);
                if (base != nullptr &&
                    base->kind == ast::ExprKind::RefExpr &&
                    base->ref != 0) {
                    member_base_refs.insert(base->ref);
                }
            }

            std::unordered_set<std::string> warned;
            // 同名真实变量判定只做成员测试，不需要持有名字副本：键指向
            // `program.vars[*].name` 的 arena 字符串（本函数内 arena 不
            // 重分配，生命周期覆盖整个循环）。全局变量名与每个程序集的
            // 成员名集合都在方法循环外各建一次，避免逐方法全量复制；
            // 每个方法只重建自己的参数/局部集合。
            const auto add_visible =
                [&](std::unordered_set<std::string_view>& set,
                    ast::Range range) {
                    if (range.begin >= program.vars.size()) return;
                    const std::uint64_t end =
                        static_cast<std::uint64_t>(range.begin) + range.count;
                    const std::size_t stop = static_cast<std::size_t>(
                        std::min<std::uint64_t>(end, program.vars.size()));
                    for (std::size_t i = range.begin; i < stop; ++i) {
                        const std::string_view name =
                            ast::string_at(program, program.vars[i].name);
                        if (!name.empty()) set.insert(name);
                    }
                };
            std::unordered_set<std::string_view> global_vars;
            global_vars.reserve(
                static_cast<std::size_t>(program.globals.count) + 1);
            add_visible(global_vars, program.globals);
            std::unordered_map<std::uint32_t,
                               std::unordered_set<std::string_view>>
                member_vars;
            member_vars.reserve(assembly_members.size() * 2 + 1);
            for (const auto& entry : assembly_members) {
                auto& set = member_vars[entry.first];
                set.reserve(
                    static_cast<std::size_t>(entry.second.count) + 1);
                add_visible(set, entry.second);
            }
            std::unordered_set<std::string_view> method_vars;
            method_vars.reserve(64);
            const auto warn_once = [&](std::string message) {
                if (!warned.insert(message).second) return;
                err << tool_name << ": warning: " << message << "\n";
            };

            for (const ast::Method& method : program.methods) {
                std::size_t window_index = static_cast<std::size_t>(-1);
                if (const auto found =
                        window_by_assembly.find(method.owner);
                    found != window_by_assembly.end()) {
                    window_index = found->second;
                } else if (window_count == 1) {
                    // 单窗口工程（含非窗口程序集）没有歧义。
                    window_index = 0;
                }

                // 同名真实变量优先：参数/局部 + 所属程序集成员 + 全局。
                // 等价于原可见集合的成员测试（并集），全局/成员集合已
                // 预建，不再逐方法复制。
                method_vars.clear();
                add_visible(method_vars, method.params);
                add_visible(method_vars, method.locals);
                const std::unordered_set<std::string_view>* members = nullptr;
                if (const auto found = member_vars.find(method.owner);
                    found != member_vars.end()) {
                    members = &found->second;
                }

                method_exprs.clear();
                collector.reset();
                collector.visit_stmt(method.body);
                for (const ast::ExprId id : method_exprs) {
                    if (id == 0 || id > program.arena.exprs.size()) {
                        continue;
                    }
                    const ast::Expr& expr = program.arena.exprs[id - 1];
                    if (expr.kind != ast::ExprKind::RefExpr ||
                        expr.ref == 0 ||
                        expr.ref > program.arena.refs.size()) {
                        continue;
                    }
                    if (member_base_refs.find(expr.ref) !=
                        member_base_refs.end()) {
                        continue;
                    }
                    ast::Ref& ref = program.arena.refs[expr.ref - 1];
                    if (ref.bound != 0 ||
                        ref.kind != ast::RefKind::Variable ||
                        ref.tag != 0) {
                        continue;
                    }
                    const std::string_view raw_name =
                        ast::string_at(program, ref.name);
                    if (raw_name.empty() ||
                        method_vars.find(raw_name) != method_vars.end() ||
                        global_vars.find(raw_name) != global_vars.end() ||
                        (members != nullptr &&
                         members->find(raw_name) != members->end())) {
                        continue;
                    }
                    // 控件表（window_components / component_windows）以
                    // std::string 为键；只在通过可见性判定后分配一次。
                    const std::string name(raw_name);
                    BareComponentRef candidate;
                    if (window_index != static_cast<std::size_t>(-1)) {
                        const auto found =
                            window_components[window_index].find(name);
                        if (found ==
                            window_components[window_index].end()) {
                            continue;  // 不是本窗口控件：留给 bind 报错。
                        }
                        if (found->second.size() != 1) {
                            warn_once(
                                "窗口 \"" +
                                project.window_set.windows[window_index]
                                    .name +
                                "\" 内控件/菜单名 \"" + name +
                                "\" 重名，无法确定引用目标，保持未绑定");
                            continue;
                        }
                        candidate = found->second.front();
                    } else {
                        const auto windows = component_windows.find(name);
                        if (windows == component_windows.end()) continue;
                        if (windows->second.size() != 1) {
                            warn_once(
                                "控件/菜单名 \"" + name +
                                "\" 在多个窗口重名，方法 \"" +
                                std::string(ast::string_at(
                                    program, method.name)) +
                                "\" 无法确定所属窗口，保持未绑定");
                            continue;
                        }
                        const std::size_t target =
                            windows->second.front();
                        const auto found =
                            window_components[target].find(name);
                        if (found == window_components[target].end() ||
                            found->second.size() != 1) {
                            warn_once(
                                "控件/菜单名 \"" + name +
                                "\" 在窗口内重名，保持未绑定");
                            continue;
                        }
                        candidate = found->second.front();
                    }
                    ref.kind = ast::RefKind::Variable;
                    ref.tag = candidate.tag;
                    ref.bound = 1;
                }
            }
        }
    }

}


}  // namespace ecxx::cli
