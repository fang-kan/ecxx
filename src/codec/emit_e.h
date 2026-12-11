// ecxx — 绑定态 AST → 方法六段（段 5 + 段 0/1/2/3/4）
//
// 依据 docs/reference/bytecode.md 与 docs/reference/ast-design.md §6/§9/§10。
// 编码器只读 AST 语义字段与 NodeExtra 保真字段，不接触原始段 5 字节；
// 对 origin=FromE 的 AST，登记顺序按 MethodExtra 原始顺序重排，
// 因此 parse_e → emit_e 可逐字节回环。
#pragma once

#include "ast/ast.h"
#include "common/result.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ecxx::codec {

// 方法六段字节；seg0..seg5 与 .e 中 [u32 len][data] 的 data 一一对应。
struct MethodCodeBytes {
    std::vector<std::uint8_t> seg0;
    std::vector<std::uint8_t> seg1;
    std::vector<std::uint8_t> seg2;
    std::vector<std::uint8_t> seg3;
    std::vector<std::uint8_t> seg4;
    std::vector<std::uint8_t> seg5;

    std::size_t segment_size(std::size_t index) const noexcept {
        switch (index) {
            case 0: return seg0.size();
            case 1: return seg1.size();
            case 2: return seg2.size();
            case 3: return seg3.size();
            case 4: return seg4.size();
            case 5: return seg5.size();
            default: return 0;
        }
    }
};

// 可选报告：FromE 输入的六段是否与 MethodExtra 完全一致。
// 编码器始终以 AST 语义生成字节；报告的差异说明 AST 已被修改或
// 原登记无法由语义规则重建（例如未知 flags 扩展）。
struct EmitMethodReport {
    bool registry_identical = true;      // seg0..seg4 与 MethodExtra 逐字节一致
    bool code_len_matches = true;        // seg5.size() == method.extra.code_len
    bool header_semantic_override = false;  // 语义头字段覆盖了原始头字节
    std::string detail;                  // 首个差异说明（可为空）
};

// 把单个方法还原成六段。origin=FromE 时按 MethodExtra 的原始登记顺序输出；
// origin=FromTxt 时按源码顺序登记。
// 硬性拒绝：未绑定 Ref、越界/非法 AST、Raw 空区间、方法 body 非 Block。
// 错误消息带方法 TAG/名称与偏移，Status.offset() 为方法内代码偏移。
// lossy_gbk=true 时备注/文本常量的 GBK 不可表示字符替换为 '?'；
// 默认 false 保持严格（旧调用行为不变）。
common::Result<MethodCodeBytes> emit_method_code(
    const ast::Program& program, const ast::Method& method,
    EmitMethodReport* report = nullptr, bool lossy_gbk = false);

}  // namespace ecxx::codec
