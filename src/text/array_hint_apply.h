// ecxx — W11 字面量数组 ArrayHint 判定（批 53 从 parse_txt.cpp 拆出）。
//
// 按上下文（赋值目标/返回类型/形参类型/命令形参类型）给 `{...}` 字面量
// 数组打 ArrayHint（ByteSet/Array）。判定规则与顺序与原实现逐条一致。
#pragma once

#include "ast/ast.h"
#include "libmeta/view.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace ecxx::text {

class ArrayHintApplier {
public:
    ArrayHintApplier(ast::Program& program,
                     const std::vector<std::string>& library_names,
                     const libmeta::LibMetadataSet& libmeta);

    void run();

private:
    static constexpr std::uint32_t kBinaryType = 0x80000005u;
    static constexpr std::uint32_t kAllType = 0x80000000u;
    static constexpr std::uint32_t kArrayFlag = 0x20000000u;
    static constexpr std::uint16_t kUserLib = 0xFFFEu;

    static bool is_array_var(const ast::VarDecl& var);
    const ast::VarDecl* var_of_tag(std::uint32_t tag) const;
    bool is_byteset_literal(const ast::Expr& array) const;
    void mark_direct(ast::ExprId id, bool target_array, bool target_binary);
    void lvalue_hint(ast::ExprId id, bool& target_array,
                     bool& target_binary) const;
    void hint_param(std::uint32_t type, bool array_param, ast::ExprId arg_id);
    void hint_call(const ast::Ref& ref, ast::ExprId receiver, ast::Range args,
                   int depth);
    void hint_expr(ast::ExprId id, int depth);
    void hint_stmt(ast::StmtId id, std::uint32_t method_ret_type, int depth);

    ast::Program& program_;
    const std::vector<std::string>& library_names_;
    const libmeta::LibMetadataSet& libmeta_set_;

    std::unordered_map<std::uint32_t, const ast::Method*> methods_;
    std::unordered_map<std::uint32_t, const ast::DllDecl*> dlls_;
    std::unordered_map<std::uint32_t, const ast::VarDecl*> vars_;
    std::unordered_map<std::uint32_t, const ast::ConstDecl*> consts_;
    // 每库一次查找，避免每个调用点构造 std::string 查哈希表。
    std::vector<const libmeta::LibMetadata*> lib_metadata_;
};

}  // namespace ecxx::text
