// ecxx — 严格回环 `工程.tagmap.json` 回填（批 53 从 parse_txt.cpp 拆出）。
//
// 只在 `_e2t模式:"0xE"` 时运行；缺失/损坏时仅记录结果错误并保持现有
// TAG 分配行为。TAG 回填顺序、声明匹配规则、块头/引用侧表语义与原实现
// 逐条一致。
#pragma once

#include "ast/ast.h"
#include "common/json.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ecxx::text {

struct ParseTxtProject;

class TagmapApplier {
public:
    TagmapApplier(
        ParseTxtProject& result, ast::AstBuilder& builder,
        std::string_view project_dir, bool strict,
        const std::vector<std::string>& assembly_file_order,
        const std::unordered_map<std::string, std::uint32_t>& type_ids,
        const std::vector<
            std::unordered_map<std::string, std::uint32_t>>& module_type_ids,
        std::vector<std::uint32_t>& class_assembly_tags);

    void run();

private:
    void apply_block_headers(ast::Method& method,
                             const common::json::Value& entry);
    void apply_method_ref_tags(ast::Method& method,
                               const common::json::Value& entry);

    ParseTxtProject* result_;
    ast::AstBuilder& builder_;
    std::string project_dir_;
    bool strict_;
    const std::vector<std::string>& assembly_file_order_;
    const std::unordered_map<std::string, std::uint32_t>& type_ids_;
    const std::vector<std::unordered_map<std::string, std::uint32_t>>&
        module_type_ids_;
    std::vector<std::uint32_t>& class_assembly_tags_;
};

}  // namespace ecxx::text
