// ecxx — 严格回环 `工程.tagmap.json` 回填（批 53 从 parse_txt.cpp 拆出）。
#include "text/tagmap_apply.h"

#include "common/file_io.h"
#include "common/string_hash.h"
#include "text/parse_txt_internal.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ecxx::text {

using ast::ExprId;
using ast::Method;
using ast::Range;
using ast::StringId;
using common::json::Value;

namespace {

std::uint32_t tagmap_value(const common::json::Value& value) {
    if (value.is_number()) {
        return static_cast<std::uint32_t>(value.as_int64());
    }
    if (!value.is_string()) return 0;
    const std::string& text = value.as_string();
    std::string_view digits(text);
    if (digits.size() > 2 && digits[0] == '0' &&
        (digits[1] == 'x' || digits[1] == 'X')) {
        digits.remove_prefix(2);
    }
    if (digits.empty() || digits.size() > 8) return 0;
    std::uint32_t result = 0;
    for (const char ch : digits) {
        std::uint32_t nibble = 0;
        if (ch >= '0' && ch <= '9') {
            nibble = static_cast<std::uint32_t>(ch - '0');
        } else if (ch >= 'a' && ch <= 'f') {
            nibble = static_cast<std::uint32_t>(ch - 'a') + 10u;
        } else if (ch >= 'A' && ch <= 'F') {
            nibble = static_cast<std::uint32_t>(ch - 'A') + 10u;
        } else {
            return 0;
        }
        result = (result << 4) | nibble;
    }
    return result;
}

std::string tagmap_name(const common::json::Value& object) {
    if (const common::json::Value* name = object.find("名");
        name != nullptr && name->is_string()) {
        return name->as_string();
    }
    return {};
}

const common::json::Value* tagmap_array(const common::json::Value& root,
                                        const char* key) {
    const common::json::Value* value = root.find(key);
    return value != nullptr && value->is_array() ? value : nullptr;
}

}  // namespace

TagmapApplier::TagmapApplier(
    ParseTxtProject& result, ast::AstBuilder& builder,
    std::string_view project_dir, bool strict,
    const std::vector<std::string>& assembly_file_order,
    const std::unordered_map<std::string, std::uint32_t>& type_ids,
    const std::vector<std::unordered_map<std::string, std::uint32_t>>&
        module_type_ids,
    std::vector<std::uint32_t>& class_assembly_tags)
    : result_(&result),
      builder_(builder),
      project_dir_(project_dir),
      strict_(strict),
      assembly_file_order_(assembly_file_order),
      type_ids_(type_ids),
      module_type_ids_(module_type_ids),
      class_assembly_tags_(class_assembly_tags) {}

void TagmapApplier::run() {
    if (!strict_) return;
    const std::string path =
        common::path_join(project_dir_, "工程.tagmap.json");
    const auto strict_error = [this](std::string message) {
        result_->errors.push_back(std::move(message));
    };
    if (!common::path_exists(path)) {
        strict_error("严格回环：缺少 工程.tagmap.json（声明 TAG 无法恢复）");
        return;
    }
    auto text = read_text_file(path);
    if (!text.ok()) {
        strict_error("严格回环：工程.tagmap.json 读取失败: " +
                     text.status().to_string());
        return;
    }
    auto parsed = common::json::parse(text.value());
    if (!parsed.ok() || !parsed.value().is_object()) {
        strict_error("严格回环：工程.tagmap.json 解析失败");
        return;
    }
    ast::Program& program = result_->program;
    // 方法按 owner TAG 一次性分桶（桶内保持 program.methods 物理顺序），
    // 避免每个程序集都扫描全部方法；随后每个 owner 内再建“名字 → 位置”
    // 索引，tagmap 条目按名字二分查找，替代 O(k²) 线性回退。
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>>
        methods_by_owner;
    methods_by_owner.reserve(program.assemblies.size() + 1);
    for (std::uint32_t mi = 0; mi < program.methods.size(); ++mi) {
        methods_by_owner[program.methods[mi].owner].push_back(mi);
    }
    const std::vector<std::uint32_t> kNoOwnedMethods;
    const common::json::Value& root = parsed.value();
    const auto record = [this](std::uint32_t tag) {
        if (tag != 0) result_->fixed_tags.push_back(tag);
    };
    const auto name_matches = [&program](ast::StringId id,
                                         const std::string& name) {
        return id != 0 && ast::string_at(program, id) == name;
    };
    // 严格模式：tagmap 数组顺序必须与声明表顺序逐项一致；不匹配（含条目
    // 数量）直接失败，不做模糊回退。
    const auto strict_position = [&](const char* kind, std::size_t index,
                                     std::size_t total, ast::StringId id,
                                     const std::string& name) {
        if (!strict_) return true;
        if (index >= total) {
            strict_error(std::string("严格回环：tagmap 的") + kind +
                         "条目多于声明（" + name + "）");
            return false;
        }
        // 空名字的 `@SENTINEL` 常量按“空=空”匹配（name_matches 要求
        // StringId 非 0，不能直接复用）。
        const std::string_view expected =
            id != 0 ? ast::string_at(program, id) : std::string_view();
        if (expected == name) return true;
        strict_error(std::string("严格回环：") + kind + "顺序/名字不匹配：tagmap[" +
                     std::to_string(index) + "]=" + name + "，声明=" +
                     std::string(expected));
        return false;
    };

    // 程序集（顺序 = 程序表顺序；“名字 + 出现序号”匹配）。
    std::vector<std::pair<std::size_t, std::uint32_t>> pending_bases;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> assembly_tag_changes;
    // parse_txt 的 `.数据类型` 先分配 1..N 占位类型码；严格 tagmap 把类型
    // 固定为 0x41 TAG 后，变量/参数/成员/返回类型的占位码需同步重映射。
    std::vector<std::pair<std::uint32_t, std::uint32_t>> type_tag_changes;
    // 变量记录 fidelity：文本只能表达“数组”标志，丢固定维长（如 `"0"`）；
    // flags/备注中的逗号也会被字段拆分改变。严格回环以 tagmap 原值为准。
    const auto apply_var_fidelity = [&program, this](
                                        const common::json::Value& var,
                                        std::size_t index) {
        if (index >= program.vars.size()) return;
        ast::VarDecl& decl = program.vars[index];
        if (const common::json::Value* flags = var.find("标志");
            flags != nullptr && flags->is_number()) {
            decl.flags = static_cast<std::uint32_t>(flags->as_int64());
        }
        if (const common::json::Value* remark = var.find("备注");
            remark != nullptr && remark->is_string()) {
            decl.remark = builder_.intern(remark->as_string());
        }
        if (const common::json::Value* dims = var.find("维度");
            dims != nullptr && dims->is_array()) {
            std::vector<std::uint32_t> lengths;
            lengths.reserve(dims->items().size());
            for (const common::json::Value& length : dims->items()) {
                lengths.push_back(
                    length.is_number()
                        ? static_cast<std::uint32_t>(length.as_int64())
                        : 0u);
            }
            decl.dims = static_cast<std::uint8_t>(lengths.size());
            decl.dim_lens = builder_.add_dim_lens(lengths);
        }
        // 变量记录尾随字节（hex）。
        if (const common::json::Value* tail = var.find("尾");
            tail != nullptr && tail->is_string()) {
            const std::string& text = tail->as_string();
            std::vector<std::uint8_t> bytes;
            bytes.reserve(text.size() / 2);
            const auto digit = [](char ch) -> int {
                if (ch >= '0' && ch <= '9') return ch - '0';
                if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
                if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
                return -1;
            };
            bool valid = text.size() % 2 == 0;
            for (std::size_t i = 0; valid && i + 1 < text.size(); i += 2) {
                const int high = digit(text[i]);
                const int low = digit(text[i + 1]);
                if (high < 0 || low < 0) {
                    valid = false;
                    break;
                }
                bytes.push_back(
                    static_cast<std::uint8_t>((high << 4) | low));
            }
            if (valid && !bytes.empty()) {
                decl.extra_bytes = builder_.add_blob(bytes);
            }
        }
    };
    if (const common::json::Value* assemblies = tagmap_array(root, "程序集");
        assemblies != nullptr) {
        // 严格 e2t 的 `保真.程序集文件` 与 tagmap 程序集、声明表三者同序。
        // 同名程序集按名字无法唯一匹配；三者计数一致时按序号对齐。
        const bool assemblies_by_index =
            strict_ && !assembly_file_order_.empty() &&
            assembly_file_order_.size() == program.assemblies.size() &&
            assemblies->items().size() == program.assemblies.size();
        std::size_t next = 0;
        std::size_t ordinal = 0;
        for (const common::json::Value& item : assemblies->items()) {
            if (!item.is_object()) {
                if (strict_) {
                    strict_error("严格回环：tagmap 程序集条目不是对象");
                }
                continue;
            }
            const std::string name = tagmap_name(item);
            std::size_t index = kNone;
            if (assemblies_by_index) {
                index = ordinal;
                if (strict_) {
                    const ast::StringId id =
                        ordinal < program.assemblies.size()
                            ? program.assemblies[ordinal].name
                            : 0;
                    const std::string_view expected =
                        id != 0 ? ast::string_at(program, id)
                                : std::string_view();
                    // 空名程序集在文本/tagmap 中都是占位 `程序集`：按
                    // 空=占位匹配，其余仍要求逐字一致。
                    const bool placeholder_empty =
                        expected.empty() && name == "程序集";
                    if (!placeholder_empty) {
                        (void)strict_position(
                            "程序集", ordinal, program.assemblies.size(), id,
                            name);
                    }
                }
            } else {
                if (strict_) {
                    (void)strict_position(
                        "程序集", ordinal, program.assemblies.size(),
                        ordinal < program.assemblies.size()
                            ? program.assemblies[ordinal].name
                            : 0,
                        name);
                }
                for (std::size_t i = next; i < program.assemblies.size(); ++i) {
                    if (name_matches(program.assemblies[i].name, name)) {
                        index = i;
                        break;
                    }
                }
                if (index == kNone) {
                    for (std::size_t i = 0; i < next; ++i) {
                        if (name_matches(program.assemblies[i].name, name)) {
                            index = i;
                            break;
                        }
                    }
                }
            }
            ++ordinal;
            if (index == kNone) continue;
            next = index + 1;
            ast::Assembly& assembly = program.assemblies[index];
            const std::uint32_t old_assembly_tag = assembly.tag;
            const std::uint32_t tag =
                item.find("TAG") != nullptr ? tagmap_value(*item.find("TAG"))
                                            : 0;
            if (tag != 0) {
                assembly.tag = tag;
                record(tag);
                if (old_assembly_tag != 0 && old_assembly_tag != tag) {
                    assembly_tag_changes.emplace_back(old_assembly_tag, tag);
                }
            }
            // 备注：文本用逗号分隔字段，备注中的 ASCII 逗号会被拆成多个
            // 字段并以 `, ` 重连（长度变化）。严格回环以 tagmap 原文为准。
            if (const common::json::Value* remark = item.find("备注");
                remark != nullptr && remark->is_string()) {
                assembly.remark = builder_.intern(remark->as_string());
            }
            if (const common::json::Value* attr = item.find("属性");
                attr != nullptr && attr->is_number()) {
                // 程序集 `公开` 文本只能表达 0x0B 公开动作，不是 attr 位；
                // attr 必须原样携带，否则 0x300 程序集记录字节不同。
                assembly.attr = static_cast<std::uint32_t>(attr->as_int64());
            }
            if (const common::json::Value* base = item.find("基类TAG");
                base != nullptr) {
                pending_bases.emplace_back(index,
                                           tagmap_value(*base));
            }
            // 方法：按名字（同程序集内唯一），回填 TAG 与参数/局部。
            if (const common::json::Value* methods = item.find("方法");
                methods != nullptr && methods->is_array()) {
                const auto owned_it = methods_by_owner.find(old_assembly_tag);
                const std::vector<std::uint32_t>& owned =
                    owned_it != methods_by_owner.end()
                        ? owned_it->second
                        : kNoOwnedMethods;
                // 同程序集内同名方法保留物理顺序（位置升序）。
                std::unordered_map<std::string, std::vector<std::uint32_t>,
                                   common::TransparentStringHash,
                                   common::TransparentStringEqual>
                    owned_by_name;
                owned_by_name.reserve(owned.size());
                for (std::uint32_t position = 0;
                     position < owned.size(); ++position) {
                    const ast::StringId name_id =
                        program.methods[owned[position]].name;
                    // name_matches 要求 StringId 非 0（空名方法不会命中）。
                    if (name_id == 0) continue;
                    owned_by_name
                        .emplace(std::string(ast::string_at(program, name_id)),
                                 std::vector<std::uint32_t>())
                        .first->second.push_back(position);
                }
                std::size_t next_method = 0;  // owned 内的位置
                std::size_t method_ordinal = 0;
                for (const common::json::Value& entry : methods->items()) {
                    if (!entry.is_object()) {
                        if (strict_) {
                            strict_error("严格回环：tagmap 方法条目不是对象");
                        }
                        continue;
                    }
                    const std::string method_name = tagmap_name(entry);
                    if (strict_) {
                        (void)strict_position(
                            "方法", method_ordinal, owned.size(),
                            method_ordinal < owned.size()
                                ? program.methods[owned[method_ordinal]].name
                                : 0,
                            method_name);
                    }
                    ++method_ordinal;
                    std::size_t position = kNone;
                    const auto name_it = owned_by_name.find(method_name);
                    if (name_it != owned_by_name.end()) {
                        const std::vector<std::uint32_t>& positions =
                            name_it->second;
                        auto match = std::lower_bound(
                            positions.begin(), positions.end(),
                            static_cast<std::uint32_t>(next_method));
                        // 向后找不到时回到最早的匹配（原线性回退语义）。
                        if (match == positions.end()) match = positions.begin();
                        position = *match;
                    }
                    if (position == kNone) continue;
                    next_method = position + 1;
                    const std::size_t chosen = owned[position];
                    ast::Method& method = program.methods[chosen];
                    method.owner = assembly.tag;
                    if (const common::json::Value* value = entry.find("TAG");
                        value != nullptr) {
                        const std::uint32_t method_tag = tagmap_value(*value);
                        if (method_tag != 0) {
                            method.tag = method_tag;
                            record(method_tag);
                        }
                    }
                    // 方法属性：0x80 模块声明桩（文本只能表达 0x8 公开位）。
                    if (const common::json::Value* attr = entry.find("属性");
                        attr != nullptr && attr->is_number()) {
                        method.attr =
                            static_cast<std::uint32_t>(attr->as_int64());
                    }
                    // 备注原文（避免含逗号备注被字段拆分改变字节）。
                    if (const common::json::Value* remark = entry.find("备注");
                        remark != nullptr && remark->is_string()) {
                        method.remark = builder_.intern(remark->as_string());
                    }
                    // 非升序 seg3 登记原样携带（t2e 现算按 AST 顺序）。
                    if (const common::json::Value* seg3 = entry.find("段3");
                        seg3 != nullptr && seg3->is_string() &&
                        method.tag != 0) {
                        const std::string& text = seg3->as_string();
                        std::vector<std::uint8_t> bytes;
                        bytes.reserve(text.size() / 2);
                        const auto digit = [](char ch) -> int {
                            if (ch >= '0' && ch <= '9') return ch - '0';
                            if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
                            if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
                            return -1;
                        };
                        bool valid = text.size() % 4 == 0;
                        for (std::size_t i = 0; valid && i + 1 < text.size();
                             i += 2) {
                            const int high = digit(text[i]);
                            const int low = digit(text[i + 1]);
                            if (high < 0 || low < 0) {
                                valid = false;
                                break;
                            }
                            bytes.push_back(
                                static_cast<std::uint8_t>((high << 4) | low));
                        }
                        if (valid && !bytes.empty()) {
                            result_->fixed_seg3[method.tag] = std::move(bytes);
                        }
                    }
                    // 非升序 seg2 调用登记原样携带（ECL 模块编译不重算该表，
                    // 无法从 AST 推导 IDE 的登记顺序；见 C10-2 报告）。
                    if (const common::json::Value* seg2 = entry.find("段2");
                        seg2 != nullptr && seg2->is_string() &&
                        method.tag != 0) {
                        const std::string& text = seg2->as_string();
                        std::vector<std::uint8_t> bytes;
                        bytes.reserve(text.size() / 2);
                        const auto digit = [](char ch) -> int {
                            if (ch >= '0' && ch <= '9') return ch - '0';
                            if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
                            if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
                            return -1;
                        };
                        bool valid = text.size() % 4 == 0;
                        for (std::size_t i = 0; valid && i + 1 < text.size();
                             i += 2) {
                            const int high = digit(text[i]);
                            const int low = digit(text[i + 1]);
                            if (high < 0 || low < 0) {
                                valid = false;
                                break;
                            }
                            bytes.push_back(
                                static_cast<std::uint8_t>((high << 4) | low));
                        }
                        if (valid && !bytes.empty()) {
                            result_->fixed_seg2[method.tag] = std::move(bytes);
                        }
                    }
                    const auto apply_vars = [&program, &record, &entry,
                                             &name_matches, &strict_position,
                                             &strict_error,
                                             &apply_var_fidelity, this](
                                                const char* key,
                                                ast::Range& range) {
                        const common::json::Value* list = entry.find(key);
                        if (list == nullptr || !list->is_array()) return;
                        std::size_t next_var = 0;
                        std::size_t var_ordinal = 0;
                        for (const common::json::Value& var : list->items()) {
                            if (!var.is_object()) {
                                if (strict_) {
                                    strict_error(
                                        "严格回环：tagmap 变量条目不是对象");
                                }
                                continue;
                            }
                            const std::string var_name = tagmap_name(var);
                            if (strict_) {
                                const std::size_t expect =
                                    var_ordinal < range.count
                                        ? range.begin + var_ordinal
                                        : program.vars.size();
                                (void)strict_position(
                                    "变量", var_ordinal, range.count,
                                    expect < program.vars.size()
                                        ? program.vars[expect].name
                                        : 0,
                                    var_name);
                            }
                            ++var_ordinal;
                            const common::json::Value* value = var.find("TAG");
                            const std::uint32_t var_tag =
                                value != nullptr ? tagmap_value(*value) : 0;
                            std::size_t chosen = static_cast<std::size_t>(-1);
                            for (std::size_t i = next_var; i < range.count; ++i) {
                                const std::size_t index = range.begin + i;
                                if (index >= program.vars.size()) break;
                                if (name_matches(program.vars[index].name,
                                                 var_name)) {
                                    chosen = index;
                                    break;
                                }
                            }
                            if (chosen == static_cast<std::size_t>(-1)) {
                                for (std::size_t i = 0; i < next_var; ++i) {
                                    const std::size_t index = range.begin + i;
                                    if (index >= program.vars.size()) break;
                                    if (name_matches(program.vars[index].name,
                                                     var_name)) {
                                        chosen = index;
                                        break;
                                    }
                                }
                            }
                            if (chosen == static_cast<std::size_t>(-1)) continue;
                            next_var = chosen - range.begin + 1;
                            if (var_tag == 0) continue;
                            program.vars[chosen].tag = var_tag;
                            record(var_tag);
                            apply_var_fidelity(var, chosen);
                        }
                    };
                    apply_vars("参数", method.params);
                    apply_vars("局部", method.locals);
                    // 非默认语句块头（严格模式；非严格 tagmap 不产生该字段）。
                    apply_block_headers(method, entry);
                    // R14-6：同名多声明引用的源 TAG（严格模式专属）。
                    apply_method_ref_tags(method, entry);
                }
                if (strict_ && method_ordinal != owned.size()) {
                    strict_error("严格回环：程序集方法条目数 " +
                                 std::to_string(method_ordinal) +
                                 " != 声明方法数 " +
                                 std::to_string(owned.size()));
                }
            }
            // 程序集成员变量。
            if (const common::json::Value* members = item.find("成员");
                members != nullptr && members->is_array()) {
                std::size_t next_var = 0;
                std::size_t member_ordinal = 0;
                for (const common::json::Value& var : members->items()) {
                    if (!var.is_object()) {
                        if (strict_) {
                            strict_error(
                                "严格回环：tagmap 程序集成员条目不是对象");
                        }
                        continue;
                    }
                    const std::string var_name = tagmap_name(var);
                    if (strict_) {
                        const std::size_t expect =
                            member_ordinal < assembly.members.count
                                ? assembly.members.begin + member_ordinal
                                : program.vars.size();
                        (void)strict_position(
                            "程序集成员", member_ordinal,
                            assembly.members.count,
                            expect < program.vars.size()
                                ? program.vars[expect].name
                                : 0,
                            var_name);
                    }
                    ++member_ordinal;
                    const common::json::Value* value = var.find("TAG");
                    if (value == nullptr) continue;
                    const std::uint32_t var_tag = tagmap_value(*value);
                    if (var_tag == 0) continue;
                    std::size_t chosen = static_cast<std::size_t>(-1);
                    for (std::size_t i = next_var;
                         i < assembly.members.count; ++i) {
                        const std::size_t index = assembly.members.begin + i;
                        if (index >= program.vars.size()) break;
                        if (name_matches(program.vars[index].name, var_name)) {
                            chosen = index;
                            break;
                        }
                    }
                    if (chosen == static_cast<std::size_t>(-1)) {
                        for (std::size_t i = 0; i < next_var; ++i) {
                            const std::size_t index = assembly.members.begin + i;
                            if (index >= program.vars.size()) break;
                            if (name_matches(program.vars[index].name,
                                             var_name)) {
                                chosen = index;
                                break;
                            }
                        }
                    }
                    if (chosen == static_cast<std::size_t>(-1)) continue;
                    next_var = chosen - assembly.members.begin + 1;
                    program.vars[chosen].tag = var_tag;
                    record(var_tag);
                    apply_var_fidelity(var, chosen);
                }
            }
        }
        if (strict_ && ordinal != program.assemblies.size()) {
            strict_error("严格回环：tagmap 程序集条目数 " +
                         std::to_string(ordinal) + " != 声明程序集数 " +
                         std::to_string(program.assemblies.size()));
        }
    }
    for (const auto& [index, base] : pending_bases) {
        if (index >= program.assemblies.size() || base == 0) continue;
        program.assemblies[index].base = base;
    }
    // 程序集 TAG 变化时同步方法 owner / 其他程序集 base（类型码不在此
    // 重映射：自定义类型码与占位 TAG 数值域重叠，严格 tagmap 不会改类 TAG）。
    if (!assembly_tag_changes.empty()) {
        const auto remap = [&assembly_tag_changes](std::uint32_t tag) {
            for (const auto& [old_tag, new_tag] : assembly_tag_changes) {
                if (tag == old_tag) return new_tag;
            }
            return tag;
        };
        // 6.2 守卫：类型占位码与程序集占位码共用 1..N 数字域。返回类型
        // 为自定义类型占位码时（如 0x32），不得被程序集 TAG 重映射劫持；
        // 类型重映射在下方 `type_tag_changes` 单独处理。owner/base 确定
        // 是程序集 TAG，仍无条件重映射。
        std::unordered_set<std::uint32_t> type_placeholder_tags;
        type_placeholder_tags.reserve(type_ids_.size() + 32);
        for (const auto& [name, code] : type_ids_) {
            if (code != 0) type_placeholder_tags.insert(code);
        }
        for (const auto& scoped : module_type_ids_) {
            for (const auto& [name, code] : scoped) {
                if (code != 0) type_placeholder_tags.insert(code);
            }
        }
        const auto remap_ret = [&remap, &type_placeholder_tags](
                                   std::uint32_t code) {
            if (code != 0 && type_placeholder_tags.count(code) != 0) {
                return code;  // 类型占位码：留给 type_tag_changes。
            }
            return remap(code);
        };
        for (ast::Method& method : program.methods) {
            method.owner = remap(method.owner);
            // 返回类型也可能指向类占位 TAG（构造/工厂方法返回自身类）。
            method.ret_type = remap_ret(method.ret_type);
        }
        for (ast::Assembly& other : program.assemblies) {
            if (other.base != 0 && other.base != 0xFFFFFFFFu) {
                other.base = remap(other.base);
            }
        }
        for (ast::DllDecl& dll : program.dlls) {
            dll.ret_type = remap_ret(dll.ret_type);
        }
        // 变量类型码若指向被回填的类程序集占位 TAG，同步重映射。
        for (ast::VarDecl& var : program.vars) {
            if ((var.type >> 24) == 0x49u) {
                var.type = remap(var.type);
            }
        }
    }

    const auto apply_vars_by_name =
        [&program, &name_matches, &record, &strict_position, &strict_error,
         &apply_var_fidelity, this](const common::json::Value* list,
                                    ast::Range range) {
            if (list == nullptr || !list->is_array()) return;
            std::size_t next_var = 0;
            std::size_t var_ordinal = 0;
            for (const common::json::Value& var : list->items()) {
                if (!var.is_object()) {
                    if (strict_) {
                        strict_error("严格回环：tagmap 变量条目不是对象");
                    }
                    continue;
                }
                const std::string var_name = tagmap_name(var);
                if (strict_) {
                    const std::size_t expect =
                        var_ordinal < range.count ? range.begin + var_ordinal
                                                  : program.vars.size();
                    (void)strict_position(
                        "变量", var_ordinal, range.count,
                        expect < program.vars.size() ? program.vars[expect].name
                                                     : 0,
                        var_name);
                }
                ++var_ordinal;
                const common::json::Value* value = var.find("TAG");
                if (value == nullptr) continue;
                const std::uint32_t var_tag = tagmap_value(*value);
                if (var_tag == 0) continue;
                std::size_t chosen = static_cast<std::size_t>(-1);
                for (std::size_t i = next_var; i < range.count; ++i) {
                    const std::size_t index = range.begin + i;
                    if (index >= program.vars.size()) break;
                    if (name_matches(program.vars[index].name, var_name)) {
                        chosen = index;
                        break;
                    }
                }
                if (chosen == static_cast<std::size_t>(-1)) {
                    for (std::size_t i = 0; i < next_var; ++i) {
                        const std::size_t index = range.begin + i;
                        if (index >= program.vars.size()) break;
                        if (name_matches(program.vars[index].name, var_name)) {
                            chosen = index;
                            break;
                        }
                    }
                }
                if (chosen == static_cast<std::size_t>(-1)) continue;
                next_var = chosen - range.begin + 1;
                program.vars[chosen].tag = var_tag;
                record(var_tag);
                apply_var_fidelity(var, chosen);
            }
        };

    // 用户数据类型。
    if (const common::json::Value* types = tagmap_array(root, "类型");
        types != nullptr) {
        std::size_t next_type = 0;
        std::size_t type_ordinal = 0;
        for (const common::json::Value& item : types->items()) {
            if (!item.is_object()) {
                if (strict_) {
                    strict_error("严格回环：tagmap 类型条目不是对象");
                }
                continue;
            }
            const std::string name = tagmap_name(item);
            if (strict_) {
                (void)strict_position(
                    "类型", type_ordinal, program.types.size(),
                    type_ordinal < program.types.size()
                        ? program.types[type_ordinal].name
                        : 0,
                    name);
            }
            ++type_ordinal;
            std::size_t index = static_cast<std::size_t>(-1);
            for (std::size_t i = next_type; i < program.types.size(); ++i) {
                if (name_matches(program.types[i].name, name)) {
                    index = i;
                    break;
                }
            }
            if (index == static_cast<std::size_t>(-1)) {
                for (std::size_t i = 0; i < next_type; ++i) {
                    if (name_matches(program.types[i].name, name)) {
                        index = i;
                        break;
                    }
                }
            }
            if (index == static_cast<std::size_t>(-1)) continue;
            next_type = index + 1;
            ast::TypeDecl& type = program.types[index];
            const std::uint32_t old_type_tag = type.tag;
            if (const common::json::Value* value = item.find("TAG");
                value != nullptr) {
                const std::uint32_t tag = tagmap_value(*value);
                if (tag != 0) {
                    type.tag = tag;
                    record(tag);
                    if (old_type_tag != 0 && old_type_tag != tag) {
                        // parse_txt 先用 1..N 占位类型码（不是 TAG 空间）；
                        // 固定为 0x41 TAG 后必须同步所有类型码引用。
                        type_tag_changes.emplace_back(old_type_tag, tag);
                    }
                }
            }
            // 类型 marker（0x1 公开 / 0x2 模块导入）文本无法表达。
            if (const common::json::Value* value = item.find("标志");
                value != nullptr && value->is_number()) {
                type.flag = static_cast<std::uint32_t>(value->as_int64());
            }
            if (const common::json::Value* remark = item.find("备注");
                remark != nullptr && remark->is_string()) {
                type.remark = builder_.intern(remark->as_string());
            }
            if (const common::json::Value* members = item.find("成员");
                members != nullptr) {
                apply_vars_by_name(members, type.members);
            }
        }
        if (strict_ && type_ordinal != program.types.size()) {
            strict_error("严格回环：tagmap 类型条目数 " +
                         std::to_string(type_ordinal) + " != 声明类型数 " +
                         std::to_string(program.types.size()));
        }
    }
    if (!type_tag_changes.empty()) {
        const auto remap_type = [&type_tag_changes](std::uint32_t& code) {
            if (code == 0) return;
            for (const auto& [old_tag, new_tag] : type_tag_changes) {
                if (code == old_tag) {
                    code = new_tag;
                    return;
                }
            }
        };
        for (ast::VarDecl& var : program.vars) remap_type(var.type);
        for (ast::Method& method : program.methods) {
            remap_type(method.ret_type);
        }
        for (ast::DllDecl& dll : program.dlls) remap_type(dll.ret_type);
    }

    // DLL 命令。
    if (const common::json::Value* dlls = tagmap_array(root, "DLL");
        dlls != nullptr) {
        std::size_t next_dll = 0;
        std::size_t dll_ordinal = 0;
        for (const common::json::Value& item : dlls->items()) {
            if (!item.is_object()) {
                if (strict_) {
                    strict_error("严格回环：tagmap DLL 条目不是对象");
                }
                continue;
            }
            const std::string name = tagmap_name(item);
            if (strict_) {
                (void)strict_position(
                    "DLL", dll_ordinal, program.dlls.size(),
                    dll_ordinal < program.dlls.size()
                        ? program.dlls[dll_ordinal].name
                        : 0,
                    name);
            }
            ++dll_ordinal;
            std::size_t index = static_cast<std::size_t>(-1);
            for (std::size_t i = next_dll; i < program.dlls.size(); ++i) {
                if (name_matches(program.dlls[i].name, name)) {
                    index = i;
                    break;
                }
            }
            if (index == static_cast<std::size_t>(-1)) {
                for (std::size_t i = 0; i < next_dll; ++i) {
                    if (name_matches(program.dlls[i].name, name)) {
                        index = i;
                        break;
                    }
                }
            }
            if (index == static_cast<std::size_t>(-1)) continue;
            next_dll = index + 1;
            ast::DllDecl& dll = program.dlls[index];
            if (const common::json::Value* value = item.find("TAG");
                value != nullptr) {
                const std::uint32_t tag = tagmap_value(*value);
                if (tag != 0) {
                    dll.tag = tag;
                    record(tag);
                }
            }
            // DLL flag（0x2 公开 / 0x4 模块导入）文本只能表达公开位。
            if (const common::json::Value* value = item.find("标志");
                value != nullptr && value->is_number()) {
                dll.flag = static_cast<std::uint32_t>(value->as_int64());
            }
            if (const common::json::Value* remark = item.find("备注");
                remark != nullptr && remark->is_string()) {
                dll.remark = builder_.intern(remark->as_string());
            }
            if (const common::json::Value* params = item.find("参数");
                params != nullptr) {
                apply_vars_by_name(params, dll.params);
            }
        }
        if (strict_ && dll_ordinal != program.dlls.size()) {
            strict_error("严格回环：tagmap DLL 条目数 " +
                         std::to_string(dll_ordinal) + " != 声明 DLL 数 " +
                         std::to_string(program.dlls.size()));
        }
    }

    // 全局变量。
    if (const common::json::Value* globals = tagmap_array(root, "全局");
        globals != nullptr) {
        if (strict_ && globals->items().size() != program.globals.count) {
            strict_error("严格回环：tagmap 全局变量条目数 " +
                         std::to_string(globals->items().size()) +
                         " != 声明全局变量数 " +
                         std::to_string(program.globals.count));
        }
        apply_vars_by_name(globals, program.globals);
    }

    // 常量。
    if (const common::json::Value* constants = tagmap_array(root, "常量");
        constants != nullptr) {
        std::size_t next_const = 0;
        std::size_t const_ordinal = 0;
        for (const common::json::Value& item : constants->items()) {
            if (!item.is_object()) {
                if (strict_) {
                    strict_error("严格回环：tagmap 常量条目不是对象");
                }
                continue;
            }
            const std::string name = tagmap_name(item);
            if (strict_) {
                (void)strict_position(
                    "常量", const_ordinal, program.consts.size(),
                    const_ordinal < program.consts.size()
                        ? program.consts[const_ordinal].name
                        : 0,
                    name);
            }
            ++const_ordinal;
            const common::json::Value* value = item.find("TAG");
            if (value == nullptr) continue;
            const std::uint32_t tag = tagmap_value(*value);
            if (tag == 0) continue;
            // 空名常量（`@SENTINEL`）按“空=空 + 出现序号”匹配，不能用
            // name_matches（它要求 StringId 非 0）。
            const auto const_name_ok = [this, &program, &name_matches,
                                        &name](std::uint32_t index) {
                const ast::StringId id = program.consts[index].name;
                if (name.empty()) return id == 0;
                return name_matches(id, name);
            };
            std::size_t chosen = static_cast<std::size_t>(-1);
            for (std::size_t i = next_const; i < program.consts.size(); ++i) {
                if (const_name_ok(i)) {
                    chosen = i;
                    break;
                }
            }
            if (chosen == static_cast<std::size_t>(-1)) {
                for (std::size_t i = 0; i < next_const; ++i) {
                    if (const_name_ok(i)) {
                        chosen = i;
                        break;
                    }
                }
            }
            if (chosen == static_cast<std::size_t>(-1)) continue;
            next_const = chosen + 1;
            program.consts[chosen].tag = tag;
            record(tag);
            // 常量 flags（0x2 公开 / 0x4 模块导入 / 0x10 文本型）无法从
            // 文本重建，严格回环原样恢复。
            if (const common::json::Value* flags = item.find("标志");
                flags != nullptr && flags->is_number()) {
                program.consts[chosen].flags = static_cast<std::uint16_t>(
                    flags->as_int64());
            }
            if (const common::json::Value* remark = item.find("备注");
                remark != nullptr && remark->is_string()) {
                program.consts[chosen].remark =
                    builder_.intern(remark->as_string());
            }
            // 文本常量原文（文本文件里的 CR/LF/TAB 已被可读化替换）。
            if (const common::json::Value* text = item.find("文本");
                text != nullptr && text->is_string()) {
                program.consts[chosen].kind = ast::LitKind::Text;
                program.consts[chosen].text =
                    builder_.intern(text->as_string());
            }
            // 空二进制资源常量：恢复完整原始常量块（含 flags/名字/载荷）。
            if (const common::json::Value* data = item.find("原始");
                data != nullptr && data->is_string()) {
                const std::string& hex = data->as_string();
                std::vector<std::uint8_t> bytes;
                const auto digit = [](char ch) -> int {
                    if (ch >= '0' && ch <= '9') return ch - '0';
                    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
                    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
                    return -1;
                };
                bool valid = hex.size() % 2 == 0;
                for (std::size_t i = 0; valid && i + 1 < hex.size(); i += 2) {
                    const int high = digit(hex[i]);
                    const int low = digit(hex[i + 1]);
                    if (high < 0 || low < 0) {
                        valid = false;
                        break;
                    }
                    bytes.push_back(
                        static_cast<std::uint8_t>((high << 4) | low));
                }
                if (valid && !bytes.empty()) {
                    program.consts[chosen].raw = builder_.add_blob(bytes);
                }
            }
        }
        if (strict_ && const_ordinal != program.consts.size()) {
            strict_error("严格回环：tagmap 常量条目数 " +
                         std::to_string(const_ordinal) + " != 声明常量数 " +
                         std::to_string(program.consts.size()));
        }
    }

    // e2t 对无名符号写合成名 `__E2TMP_<TAG>`；严格回环时若名字恰好等于
    // 该符号 TAG 的合成名，则恢复为空名，避免把占位名写回成真实声明
    // （会改变 0x300 记录长度）。
    {
        const auto synthetic = [](std::uint32_t tag) {
            static constexpr char kHex[] = "0123456789ABCDEF";
            std::string text = "__E2TMP_";
            for (int shift = 28; shift >= 0; shift -= 4) {
                text.push_back(kHex[(tag >> shift) & 0xFu]);
            }
            return text;
        };
        const auto clear = [&program, &synthetic](std::string_view name,
                                                  std::uint32_t tag) {
            if (name.empty() || tag == 0) return false;
            return name == synthetic(tag);
        };
        for (ast::VarDecl& var : program.vars) {
            if (var.name != 0 &&
                clear(ast::string_at(program, var.name), var.tag)) {
                var.name = 0;
            }
        }
        for (ast::Method& method : program.methods) {
            if (method.name != 0 &&
                clear(ast::string_at(program, method.name), method.tag)) {
                method.name = 0;
            }
        }
        for (ast::TypeDecl& type : program.types) {
            if (type.name != 0 &&
                clear(ast::string_at(program, type.name), type.tag)) {
                type.name = 0;
            }
        }
        for (ast::DllDecl& dll : program.dlls) {
            if (dll.name != 0 &&
                clear(ast::string_at(program, dll.name), dll.tag)) {
                dll.name = 0;
            }
        }
    }

    // 保持 class_assembly_tags_ 与实际类程序集一致（tagmap 可改 TAG）。
    std::vector<std::uint32_t> class_tags;
    for (const ast::Assembly& assembly : program.assemblies) {
        if ((assembly.tag >> 24) == 0x49u) class_tags.push_back(assembly.tag);
    }
    class_assembly_tags_ = std::move(class_tags);
}

// 严格 tagmap `块头`：按方法体语句先序（stmt_preorder.h，Block 不计数）
// 回填 12B 头原文；Judge 分支零域（`分支序号`）与 Loop 尾（`尾标志`）
// 也由同一先序序号定位。任何序号/类型/长度失配都写 result_->errors
// （cli 输出后退出 3），不得静默写 0。
void TagmapApplier::apply_block_headers(ast::Method& method,
                                        const common::json::Value& entry) {
    if (!strict_) return;
    const common::json::Value* blocks = entry.find("块头");
    if (blocks == nullptr) return;
    ast::Program& program = result_->program;
    const auto strict_error = [this](std::string message) {
        result_->errors.push_back(std::move(message));
    };
    if (!blocks->is_array()) {
        strict_error("严格回环：块头 不是数组");
        return;
    }
    const auto parse_hex = [](const common::json::Value& value,
                              std::size_t expected,
                              std::vector<std::uint8_t>& out) {
        if (!value.is_string()) return false;
        const std::string& text = value.as_string();
        if (text.size() != expected * 2) return false;
        const auto digit = [](char ch) -> int {
            if (ch >= '0' && ch <= '9') return ch - '0';
            if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
            if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
            return -1;
        };
        out.clear();
        out.reserve(expected);
        for (std::size_t i = 0; i + 1 < text.size(); i += 2) {
            const int high = digit(text[i]);
            const int low = digit(text[i + 1]);
            if (high < 0 || low < 0) return false;
            out.push_back(static_cast<std::uint8_t>((high << 4) | low));
        }
        return out.size() == expected;
    };

    std::vector<ast::StmtId> order;
    detail::collect_stmt_preorder(program, method.body, order);
    // (序号, 类型, 分支) 去重：同一语句允许“头 + 尾”两条，不允许重复同类。
    std::unordered_set<std::uint64_t> seen;
    const auto mark_seen = [&seen](std::size_t ordinal, std::size_t type,
                                   std::size_t branch) {
        const std::uint64_t key =
            (static_cast<std::uint64_t>(ordinal) << 40) |
            (static_cast<std::uint64_t>(type) << 32) |
            static_cast<std::uint64_t>(branch + 1);
        return seen.insert(key).second;
    };

    for (const common::json::Value& item : blocks->items()) {
        if (!item.is_object()) {
            strict_error("严格回环：块头条目不是对象");
            continue;
        }
        const common::json::Value* seq = item.find("序号");
        if (seq == nullptr || !seq->is_number()) {
            strict_error("严格回环：块头条目缺少 序号");
            continue;
        }
        const std::int64_t ordinal_value = seq->as_int64();
        if (ordinal_value < 0 ||
            static_cast<std::uint64_t>(ordinal_value) >= order.size()) {
            strict_error("严格回环：块头序号 " + std::to_string(ordinal_value) +
                         " 越界（方法 " + std::to_string(method.tag) +
                         " 语句数 " + std::to_string(order.size()) + "）");
            continue;
        }
        const std::size_t ordinal =
            static_cast<std::size_t>(ordinal_value);
        ast::Stmt* stmt = ast::stmt_at(program, order[ordinal]);
        if (stmt == nullptr) {
            strict_error("严格回环：块头序号 " + std::to_string(ordinal) +
                         " 指向的语句不存在");
            continue;
        }
        // 有头/尾条目时才需要 NodeExtra；分支零域直接在 Case 上。
        const auto ensure_extra = [&]() -> ast::NodeExtra* {
            if (stmt->extra != 0 && stmt->extra <= program.arena.extras.size()) {
                return &program.arena.extras[stmt->extra - 1];
            }
            ast::NodeExtra fresh;
            stmt->extra = builder_.add_extra(fresh);
            return &program.arena.extras[stmt->extra - 1];
        };

        const common::json::Value* head = item.find("头");
        const common::json::Value* branch = item.find("分支序号");
        if (branch == nullptr) branch = item.find("分支");
        const common::json::Value* tail = item.find("尾标志");
        if (tail == nullptr) tail = item.find("尾");
        if (head == nullptr && branch == nullptr && tail == nullptr) {
            strict_error("严格回环：块头条目既无 头/分支序号/尾标志（序号 " +
                         std::to_string(ordinal) + "）");
            continue;
        }

        if (head != nullptr) {
            std::vector<std::uint8_t> raw;
            if (!parse_hex(*head, 12, raw)) {
                strict_error("严格回环：块头 头 不是 24 位十六进制（序号 " +
                             std::to_string(ordinal) + "）");
                continue;
            }
            if (!mark_seen(ordinal, 0, 0)) {
                strict_error("严格回环：块头 序号 重复（" +
                             std::to_string(ordinal) + "）");
                continue;
            }
            if (stmt->kind != StmtKind::If && stmt->kind != StmtKind::IfTrue &&
                stmt->kind != StmtKind::Judge &&
                stmt->kind != StmtKind::Loop) {
                strict_error("严格回环：块头序号 " +
                             std::to_string(ordinal) +
                             " 对应语句不是 If/IfTrue/Judge/Loop");
                continue;
            }
            const std::span<const std::uint8_t> raw_span(raw.data(),
                                                         raw.size());
            ast::NodeExtra* extra = ensure_extra();
            extra->header_raw = builder_.add_blob(raw);
            extra->block_flags = detail::load_u32_le(raw_span, 4);
            if (stmt->kind == StmtKind::IfTrue ||
                stmt->kind == StmtKind::Judge ||
                stmt->kind == StmtKind::Loop) {
                // 6C/6D6E/70 的 raw kind 必须成为 emit 的语义 kind
                // （check_header_override 才能一致）；6B 首 u32 不是 kind。
                const std::uint32_t kind = detail::load_u32_le(raw_span, 0);
                if (kind > 0xFFFFu) {
                    strict_error("严格回环：块头 kind 超出 u16（" +
                                 std::to_string(kind) + "）");
                    continue;
                }
                stmt->u16a = static_cast<std::uint16_t>(kind);
            }
        }

        if (branch != nullptr) {
            if (!branch->is_number()) {
                strict_error("严格回环：分支序号 不是数字（序号 " +
                             std::to_string(ordinal) + "）");
                continue;
            }
            const std::int64_t branch_value = branch->as_int64();
            if (stmt->kind != StmtKind::Judge) {
                strict_error("严格回环：分支序号 指向非 Judge 语句（序号 " +
                             std::to_string(ordinal) + "）");
                continue;
            }
            if (branch_value < 0 ||
                static_cast<std::uint64_t>(branch_value) >= stmt->kids2.count) {
                strict_error("严格回环：分支序号 " +
                             std::to_string(branch_value) + " 越界（序号 " +
                             std::to_string(ordinal) + "，分支数 " +
                             std::to_string(stmt->kids2.count) + "）");
                continue;
            }
            const std::size_t branch_index =
                static_cast<std::size_t>(branch_value);
            if (!mark_seen(ordinal, 1, branch_index)) {
                strict_error("严格回环：块头 分支序号 重复（序号 " +
                             std::to_string(ordinal) + "，分支 " +
                             std::to_string(branch_value) + "）");
                continue;
            }
            const std::size_t case_index = stmt->kids2.begin + branch_index;
            if (case_index >= program.arena.cases.size()) {
                strict_error("严格回环：Judge 分支区间越界（序号 " +
                             std::to_string(ordinal) + "）");
                continue;
            }
            ast::Case& item_case = program.arena.cases[case_index];
            if (item_case.is_default != 0) {
                strict_error("严格回环：分支序号 不能指向默认分支（序号 " +
                             std::to_string(ordinal) + "）");
                continue;
            }
            const common::json::Value* zeros = item.find("零域");
            std::vector<std::uint8_t> raw;
            if (zeros == nullptr || !parse_hex(*zeros, 8, raw)) {
                strict_error("严格回环：零域 不是 16 位十六进制（序号 " +
                             std::to_string(ordinal) + "，分支 " +
                             std::to_string(branch_value) + "）");
                continue;
            }
            item_case.zeros_raw = builder_.add_blob(raw);
            item_case.block_flags =
                detail::load_u32_le(std::span<const std::uint8_t>(raw.data(),
                                                                  raw.size()),
                                    0);
            if (const common::json::Value* kind = item.find("种类");
                kind != nullptr && kind->is_number()) {
                item_case.header_kind =
                    static_cast<std::uint32_t>(kind->as_int64());
            }
        }

        if (tail != nullptr) {
            std::vector<std::uint8_t> raw;
            if (!parse_hex(*tail, 16, raw)) {
                strict_error("严格回环：尾标志 不是 32 位十六进制（序号 " +
                             std::to_string(ordinal) + "）");
                continue;
            }
            if (!mark_seen(ordinal, 2, 0)) {
                strict_error("严格回环：尾标志 重复（序号 " +
                             std::to_string(ordinal) + "）");
                continue;
            }
            if (stmt->kind != StmtKind::Loop) {
                strict_error("严格回环：尾标志 指向非 Loop 语句（序号 " +
                             std::to_string(ordinal) + "）");
                continue;
            }
            const std::span<const std::uint8_t> raw_span(raw.data(),
                                                         raw.size());
            ast::NodeExtra* extra = ensure_extra();
            extra->tail_kind = detail::load_u32_le(raw_span, 0);
            extra->tail_flags = detail::load_u32_le(raw_span, 4);
            stmt->blob = builder_.add_blob(
                std::span<const std::uint8_t>(raw.data() + 4, 12));
        }
    }
}

// R14-6：严格 tagmap `引用` 侧表。e2t 只记录“方法名/常量名/DLL 名存在
// 多个同类声明”的源引用 TAG；t2e 不改 AST，交给 bind 在按名解析产生歧义
// 时裁决（目标 TAG 必须是当前歧义候选之一），避免同名库命令/变量误配。
void TagmapApplier::apply_method_ref_tags(ast::Method& method,
                                          const common::json::Value& entry) {
    if (!strict_) return;
    const auto strict_error = [this](std::string message) {
        result_->errors.push_back(std::move(message));
    };
    const common::json::Value* refs = entry.find("引用");
    if (refs == nullptr || !refs->is_array()) return;

    std::vector<ParseTxtRefTag> pending;
    pending.reserve(refs->items().size());
    for (const common::json::Value& item : refs->items()) {
        if (!item.is_object()) {
            strict_error("严格回环：引用条目不是对象");
            continue;
        }
        const common::json::Value* name = item.find("名");
        const common::json::Value* kind = item.find("种类");
        const common::json::Value* tag = item.find("TAG");
        if (name == nullptr || !name->is_string() || kind == nullptr ||
            !kind->is_string() || tag == nullptr) {
            strict_error("严格回环：引用条目缺少 名/种类/TAG");
            continue;
        }
        ParseTxtRefTag pending_tag;
        pending_tag.name = name->as_string();
        pending_tag.tag = tagmap_value(*tag);
        const std::string& kind_name = kind->as_string();
        if (kind_name == "方法") {
            pending_tag.kind = ast::RefKind::Method;
        } else if (kind_name == "DLL命令") {
            pending_tag.kind = ast::RefKind::Dll;
        } else if (kind_name == "常量") {
            pending_tag.kind = ast::RefKind::Constant;
        } else {
            strict_error("严格回环：引用种类未知: " + kind_name);
            continue;
        }
        if (pending_tag.tag == 0) {
            strict_error("严格回环：引用 TAG 为 0: " + pending_tag.name);
            continue;
        }
        pending.push_back(std::move(pending_tag));
    }
    if (pending.empty()) return;
    if (method.tag == 0) {
        strict_error("严格回环：引用条目的方法 TAG 为 0: " +
                     std::string(ast::string_at(result_->program,
                                                method.name)));
        return;
    }
    result_->method_ref_tags.emplace(method.tag, std::move(pending));
}

}  // namespace ecxx::text
