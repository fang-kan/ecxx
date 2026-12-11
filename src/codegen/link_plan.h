// ecxx — 可达性裁剪计划 LinkPlan（W34）
//
// 普通编译与静态编译共用同一份可达性结果：从根集合（启动方法、窗口事件
// 方法、显式导出；EPK/模块模式另含公开非类导出）出发，沿用户方法调用、
// 子程序指针、常量/全局/类型/DLL 引用、类实例构造/析构、虚覆盖、库命令
// 求传递闭包，得到 keep 集合。阶段 1 只做 keep/skip，不重编号 TAG/符号。
//
// 图遍历复用 ast::RecursiveVisitor（visit.*），不自写 kind 分派。
#pragma once

#include "ast/ast.h"
#include "common/result.h"
#include "window/backend.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_set>
#include <vector>

namespace ecxx::codegen {

enum class LinkPlanMode : std::uint8_t {
    Normal = 0,  // 普通 `.e`/txt 程序：启动 + 窗口事件 + 显式导出
    Module = 1,  // EPK/易模块：公开非类方法导出为根；公开类/公开全局不导出
};

struct LinkPlanOptions {
    LinkPlanMode mode = LinkPlanMode::Normal;
    // 指定启动方法 TAG；0 = 自动选择（_启动子程序 → 启动子程序 → 第一个）。
    std::uint32_t startup_tag = 0;
    // 窗口事件方法（0x0A）根；无窗口时为空。
    const window::WindowImage* window_image = nullptr;
    // 显式导出（普通编译）：DLL 导出表、模块启动方法、EPK 派发补根、
    // 调试版 `_临时子程序`。D1 后普通公开子程序不再自动入根，需要保留的
    // 必须经由本集合提供；类方法由 D2 按“类可达 ⇒ 公开方法保活”处理。
    std::vector<std::uint32_t> explicit_exports;
    // 模块模式：0x0C 模块导入的方法 TAG（声明桩/克隆/别名）。这些不是
    // 本工程公开接口，不作为 EPK 导出根；只能经本工程可达代码间接保留。
    const std::vector<std::uint32_t>* excluded_method_tags = nullptr;
    // B104/T6：本次编译由 0x0C 模块导入/复用的全局 TAG。Normal 合成启动
    // （无显式 `_启动子程序` 的窗口工程）只无条件保留非导入全局的生命周期
    // 根；导入全局仅在可达方法/导出/事件引用时由 keep_data_var 保留
    // （ECL test3 var=16B，不初始化 48 个模块全局）。nullptr = 旧行为。
    const std::unordered_set<std::uint32_t>* imported_global_tags = nullptr;
    // R15-8：类无动态方法取址时，只保留从根可达的类方法（调用图 +
    // 虚覆盖 + 生命周期链），不再“类被用到 ⇒ 整类方法保留”。
    // 有 `取类方法地址`/`调用类方法`/类方法 SubPtr 等动态取址用途的类
    // 仍整类保留（见实现）。默认开启；`ECXX_PRUNE_CLASS_METHODS=0` 回退。
    // 仅 Normal 模式生效；Module 模式见 prune_module_class_methods。
    bool prune_class_methods = true;
    // C24-7（b24-epk-prune §3.1）：Module/EPK 模式的类方法可达性裁剪。
    // 默认 false，保持既有 EPK/LinkImage 整类保留 ABI；由 epk /
    // link-image --module 显式开启。被裁方法的 vtable 槽由 codegen 用
    // 共享 `xor eax,eax; xor edx,edx; ret N` 槽桩保持槽序。
    bool prune_module_class_methods = false;
    // C24-7：声明 `.ec` 会公开的类 TAG 集合（0x0B action=1；无源容器
    // 时回退 attr&1 的 0x49 类程序集）。这些类必须整类保留：消费者按
    // 声明 vtable 调用，不能命中槽桩。nullptr = 无（只按动态取址判定）。
    const std::unordered_set<std::uint32_t>* exported_class_tags = nullptr;
    // C25-1：当前编译模式。发布版（false）下 `是否为调试版` 常量假、
    // state bit4 命令整条删除、`_临时子程序` 方法体不编译；静态局部
    // 的引用面按这些规则裁剪。调试版保持保留语义。
    bool debug_build = false;
};

struct LinkPlanCounts {
    std::size_t methods = 0;
    std::size_t methods_kept = 0;
    std::size_t globals = 0;
    std::size_t globals_kept = 0;
    std::size_t consts = 0;
    std::size_t consts_kept = 0;
    std::size_t types = 0;
    std::size_t types_kept = 0;
    std::size_t dlls = 0;
    std::size_t dlls_kept = 0;
    std::size_t libs = 0;
    std::size_t libs_kept = 0;
    // R15-8：类方法（owner 为 0x49 类程序集）总数/保留数。差额即本次
    // “无动态取址类”按可达性裁掉的方法数。
    std::size_t class_methods = 0;
    std::size_t class_methods_kept = 0;
    // 估算字节（方法按原六段 code_len，其余按声明记录的粗估）。
    std::size_t estimated_kept_bytes = 0;
    std::size_t estimated_removed_bytes = 0;
};

// 阶段 1 的裁剪结果。method_keep 按 Program.methods 下标；其余集合按 TAG。
// 不提供重编号表（阶段 1 明确不重编号），故 TAG/符号保持原值。
struct LinkPlan {
    LinkPlanMode mode = LinkPlanMode::Normal;
    bool enabled = true;
    // R15-8：本次计划是否启用了“类方法按可达性裁剪”。codegen 用该标志
    // 为被裁方法的 vtable 槽生成轻量桩（保持槽序/ABI）。
    bool prune_class_methods = false;
    // 动态取址（整类保留）的类数量；`ECXX_PRUNE_CLASS_DIAG` 可打印明细。
    std::size_t dynamic_class_count = 0;
    // 动态取址 helper（取类方法地址/调用类方法）的调用点数量。
    std::size_t dynamic_helper_sites = 0;
    std::uint32_t startup_tag = 0;
    std::uint32_t startup_index = 0;

    std::vector<std::uint8_t> method_keep;
    std::unordered_set<std::uint32_t> keep_methods;
    std::unordered_set<std::uint32_t> keep_globals;
    std::unordered_set<std::uint32_t> keep_consts;
    std::unordered_set<std::uint32_t> keep_types;
    std::unordered_set<std::uint32_t> keep_dlls;
    std::unordered_set<std::uint16_t> keep_libs;
    // 数据区实际要保留的变量 TAG：全局、程序集成员、可达方法的静态局部。
    std::unordered_set<std::uint32_t> keep_data_vars;
    // C25-1：只在发布期死分支/被删除命令里出现的静态局部。死分支代码
    // 仍会发射（符号必须可解析），因此数据槽照常放置；但启动构造与退出
    // 清理必须跳过，对齐 ECL（死分支运行期不执行）。
    std::unordered_set<std::uint32_t> suppress_lifecycle_data_vars;

    // R13-5/P4：大型工程移除项可达 6.7 万条，而 CLI/report 只打印前 20
    // 条。`removals` 只保留前 kStoredRemovals 条完整文本（诊断逐字不变），
    // `removals_total` 记录总数用于“…… 其余 N 条”汇总。
    static constexpr std::size_t kStoredRemovals = 20;
    std::vector<std::string> roots;
    std::vector<std::string> removals;
    std::size_t removals_total = 0;
    std::vector<std::string> warnings;
    std::size_t external_method_refs = 0;  // lib=0xFFFE 等未落到本地方法表
    LinkPlanCounts counts;

    bool method_kept(std::size_t index) const noexcept {
        return index < method_keep.size() && method_keep[index] != 0;
    }
    bool method_tag_kept(std::uint32_t tag) const noexcept {
        return keep_methods.find(tag) != keep_methods.end();
    }
    bool global_kept(std::uint32_t tag) const noexcept {
        return keep_globals.find(tag) != keep_globals.end();
    }

    // `methods=k/t globals=k/t consts=k/t types=k/t bytes=k/t`
    std::string summary() const;
    // 多行报告：数量、根、删除项（最多 max_items 条，其余汇总）。
    std::string report(std::size_t max_items = 20) const;
};

// R20/D-9：`tag` 是否为模块导入合成的“接收者悬空 stub 承载类”。
// 只认 `Assembly::internal_stub` 标志（0x49 类空间校验保留）；不按程序集
// 名字前缀/子串猜测，因此用户类同名不会被误判。未找到程序集返回 false。
bool is_internal_stub_class(const ast::Program& program, std::uint32_t tag);

// 构建裁剪计划；普通编译/静态编译共用。失败只来自无方法/启动 TAG 不存在
// 等无法继续的输入错误；对不可达但公开的类只给 warning。
common::Result<LinkPlan> build_link_plan(
    const ast::Program& program, const LinkPlanOptions& options = {});

// 易模块/EPK 的导出方法 TAG 集合：attr&8 的公开普通子程序，排除 0x0C
// 模块导入方法（excluded_method_tags）与类程序集方法。与 LinkPlan 模块
// 模式根、emit_link_image 的 export 记录同口径。
std::vector<std::uint32_t> module_export_method_tags(
    const ast::Program& program,
    const std::vector<std::uint32_t>* excluded_method_tags = nullptr);

// 按 keep 集合移除不可达的常量/类型/DLL 声明（原地）。方法由 codegen 的
// keep 下标跳过；全局变量由 build_program_data_layout 的 keep 集合过滤；
// 支持库表阶段 1 不重编号（Ref.lib 索引必须保持稳定）。
void prune_program_declarations(ast::Program& program, const LinkPlan& plan);

}  // namespace ecxx::codegen
