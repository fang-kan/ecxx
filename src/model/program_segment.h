// ecxx — 程序段 0x300 装载模型
//
// 只负责把程序段字节解析成结构视图（程序集/方法/变量/类型/DLL/全局），
// 不做 AST 语义绑定。所有记录保留段内原始偏移与长度，供后续 emit_e 保真。
//
// 布局事实（2026-11-07，6 个真实样本 + 合成样本复验）：
//   支持库区：head0,0x030BEF3F,[u32 4n],命令上限×n,[u32 2n],对象上限×n,
//             [u32 2n],常量上限×n,[u16 n],库名串×n,[2×u32],[u32 iconLen],
//             icon,[u32 extLen],ext
//   变量表：  [u32 n][u32 size][TAG×n][记录起点偏移×n][记录区]，
//             表总长 = 8 + size（size 从 TAG 表起算）。
//   记录：    [u32 步长][u32 类型码][u16 标志][u8 维数][维长×dims]
//             [NUL 名][NUL 备注]；步长 = 类型码起的定义体长度。
//   六段：    连续 6 个 [u32 len][len 字节]，顺序 seg0..seg5。
//   段尾：    固定 40 字节全零保留区（真实样本全部一致）。
#pragma once

#include "common/result.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace ecxx::model {

inline constexpr std::uint32_t kProgramSegmentMagic = 0x030BEF3Fu;
inline constexpr std::uint32_t kProgramSegmentTypeTag = 0x03007319u;
inline constexpr std::size_t kProgramTrailingSize = 40;

struct SupportLib {
    std::string short_name;
    std::string guid;
    std::string major;
    std::string minor;
    std::string display_name;
    std::uint32_t command_count_limit = 0;
    std::uint16_t object_ref_limit = 0;
    std::uint16_t constant_ref_limit = 0;
    std::size_t raw_offset = 0;  // 长度串起点
    std::size_t raw_size = 0;
};

struct Variable {
    std::uint32_t tag = 0;
    std::uint32_t type_code = 0;
    std::uint16_t flags = 0;
    std::uint8_t dims = 0;
    std::vector<std::uint32_t> dim_lengths;
    std::string name;
    std::string remark;
    // 记录在备注 NUL 之后、步长边界之前的多余字节（真实样本 test3 的 7 条
    // “指针”参数各带 4 字节 0；原样保留，不解释）。
    std::vector<std::uint8_t> extra;
    std::uint32_t step = 0;  // 定义体长度（不含步长字段）
    std::size_t raw_offset = 0;  // 记录起点（步长字段）
    std::size_t raw_size = 0;    // 4 + step
};

struct VariableTable {
    std::vector<Variable> vars;
    std::size_t raw_offset = 0;  // [u32 n] 起点
    std::size_t raw_size = 0;    // 8 + size
    std::uint32_t size_field = 0;
};

struct Assembly {
    std::uint32_t tag = 0;
    std::uint32_t attr = 0;
    std::uint32_t base = 0;
    std::string name;
    std::string remark;
    std::vector<std::uint32_t> method_tags;
    VariableTable members;
    std::size_t raw_offset = 0;
    std::size_t raw_size = 0;
};

struct MethodSections {
    std::array<std::vector<std::uint8_t>, 6> data;
    std::array<std::size_t, 6> data_offset{};  // 每段数据起点（段内偏移）
    std::size_t raw_offset = 0;  // 第一个段长字段起点
    std::size_t raw_size = 0;

    std::size_t length(std::size_t index) const {
        return index < data.size() ? data[index].size() : 0;
    }
};

struct Method {
    std::uint32_t tag = 0;
    std::uint32_t owner = 0;
    std::uint32_t attr = 0;
    std::uint32_t return_type = 0;
    std::string name;
    std::string remark;
    VariableTable locals;
    VariableTable params;
    MethodSections sections;
    std::size_t raw_offset = 0;
    std::size_t raw_size = 0;
};

struct TypeDecl {
    std::uint32_t tag = 0;
    std::uint32_t flag = 0;
    std::string name;
    std::string remark;
    VariableTable members;
    std::size_t raw_offset = 0;
    std::size_t raw_size = 0;
};

struct DllCommand {
    std::uint32_t tag = 0;
    std::uint32_t flag = 0;
    std::uint32_t return_type = 0;
    std::string name;
    std::string remark;
    std::string dll_name;
    std::string function_name;
    VariableTable params;
    std::size_t raw_offset = 0;
    std::size_t raw_size = 0;
};

struct GlobalVar {
    std::uint32_t tag = 0;
    std::uint32_t type_code = 0;
    std::uint16_t flags = 0;
    std::uint8_t dims = 0;
    std::vector<std::uint32_t> dim_lengths;
    std::string name;
    std::string remark;
    std::vector<std::uint8_t> extra;
    std::uint32_t step = 0;
    std::size_t raw_offset = 0;
    std::size_t raw_size = 0;
};

struct ProgramSegment {
    std::uint32_t head0 = 0;
    std::uint32_t magic = 0;
    std::vector<SupportLib> support_libs;
    std::vector<Assembly> assemblies;
    std::vector<Method> methods;
    std::vector<TypeDecl> types;
    std::vector<DllCommand> dlls;
    std::vector<GlobalVar> globals;

    // 支持库名串之后的两个 u32（真实样本恒 0）。
    std::array<std::uint32_t, 2> library_tail{};
    std::vector<std::uint8_t> icon;
    std::vector<std::uint8_t> extension;

    std::size_t globals_offset = 0;  // 全局变量表 [u32 n] 起点
    std::size_t types_offset = 0;
    std::size_t dlls_offset = 0;

    // 各表 TAG 列之后的第二列（IDE 写出的运行期指针样式值，FromE 原样保留；
    // 严格 t2e 回环按原样写回）。顺序与对应记录一一对应。
    std::vector<std::uint32_t> assembly_offsets;
    std::vector<std::uint32_t> method_offsets;
    std::vector<std::uint32_t> type_offsets;
    std::vector<std::uint32_t> dll_offsets;

    // 段尾未解释字节：真实样本恒为 40 字节全零。
    std::vector<std::uint8_t> trailing;
    std::size_t trailing_offset = 0;

    std::size_t raw_size = 0;

    // 支持库/程序集/方法/类型/DLL/全局/全部变量表的计数。
    std::size_t variable_count() const;
    std::size_t assembly_member_count() const;

    // 解析程序段 0x300。错误消息带段内偏移（相对传入 span）。
    static common::Result<ProgramSegment> parse(
        std::span<const std::uint8_t> data);
};

}  // namespace ecxx::model
