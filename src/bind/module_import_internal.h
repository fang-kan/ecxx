// ecxx — .ec 模块导入内部共享声明（批 55 纯移动拆分）
//
// 本文件由原 src/bind/module_import.cpp 的匿名 namespace 拆分而来：
// 类型/常量定义与跨 TU helper 声明集中于此；定义见同目录 module_import_*.cpp。
// 所有名称位于 ecxx::bind::module_import_detail，避免与其它 TU 的
// 匿名 namespace helper 冲突。
#pragma once

#include "bind/module_import.h"

#include "ast/visit.h"
#include "bind/stage_trace.h"
#include "codec/parse_e.h"
#include "codegen/mem_trace.h"
#include "common/encoding.h"
#include "common/file_io.h"
#include "common/hash.h"
#include "common/hex.h"
#include "common/text_util.h"
#include "container/container.h"
#include "libmeta/reader.h"
#include "model/module_public.h"
#include "model/module_segment.h"
#include "model/program_segment.h"
#include "model/resource_segment.h"
#include "text/project_meta.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <functional>
#include <iterator>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ecxx::bind {
namespace module_import_detail {

// ---- 常量 / using ----

using ast::Range;

using ast::StringId;


constexpr std::uint32_t kModuleTagBaseLow = 0x00E00001u;

constexpr std::uint16_t kLibUser = 0xFFFEu;

// 0x0D 易包信息段1（与 writer/codegen 的 kEpkgTag 同值）。
constexpr std::uint32_t kEpkgSegmentTypeTag = 0x0D007319u;


// krnln 核心库 `载入` 命令（窗口）的 TAG。
constexpr std::uint32_t kLoadWindowCoreTag = 200;


constexpr std::uint32_t kNoInlineIndex = 0xFFFFFFFFu;


using TagRanges = std::vector<std::pair<std::uint32_t, std::uint32_t>>;


// 类型码高 16 位是 1 基支持库下标（低 16 位是类型下标+1；0x20000000 是
// 数组标志）。模块 `.ec` 的下标是模块自己的库表：合并后必须按短名映射到
// 消费者库表；消费者未声明的库用内部编码 `kModuleLibTypeBase + 内部库
// 下标` 表示（0 基，指向 Program::module_libraries）。
//
// 注意不能按方案草稿用 0x8000：`0x80000000/0x80000301/0x80000005` 是
// ECL 的通用型/整数/字节集系统类型，高 16 位恰好就是 0x8000。0x4000
// 区间不与消费者库下标（远小于 0x4000）、数组标志（0x2000）和系统类型
// 冲突；只允许出现在合并后的内部 AST，不得写回 `.e`/txt。
constexpr std::uint32_t kModuleLibTypeBase = 0x4000u;

constexpr std::uint32_t kTypeArrayFlag = 0x20000000u;

// ---- 类型前置声明 ----
struct TransparentStringHash;
struct ImportSplitTimings;
struct ModuleSplitScope;
struct SearchLocation;
struct TagAllocator;
struct ModuleUiScanInfo;
struct UndeclaredLocalUsageCollector;
struct ConsumerLibrarySet;
struct ModuleLibraryDeps;
struct InlineSymbolIndex;
struct ConsumerDeclarations;
struct ModuleDeclRanges;
struct ClaimedDeclarations;
struct SameNameImplementation;
struct SameNameGroup;
struct SameNamePairingIndex;
struct StubPairing;
struct StubPairingFailure;
struct StubSignatureMismatch;
struct ModuleParamTypes;
struct ReleaseTrimLookup;
struct MethodCallScanner;
struct ModuleLiveGraph;
struct ImportedTags;
struct ArenaBases;
struct EntryEventPair;
struct MenuEventTag;
struct MergedMethod;
struct StubTarget;
struct PrivateStubAlias;
struct MergedType;
struct MergedConst;
struct MergedGlobal;
struct MergedDll;
struct MergedAssembly;
struct ExternalCallShape;
struct MergedExternalStub;
struct PrivateClassClosure;
struct ModuleLiveDeclarations;
struct ModuleBodyWalker;
struct DeclClassAssembly;
struct DeclType;
struct ProjectSourceLines;

// ---- 跨 TU helper 声明 ----
bool is_constant_space(std::uint32_t space) noexcept;
double split_merge_sum(const ImportSplitTimings& split);
void shrink_program_slack(ast::Program& program);
std::string hex8(std::uint32_t value);
std::string file_name_of(std::string_view path);
std::string stem_of(std::string_view path);
bool is_absolute_path(std::string_view path);
std::vector<std::string> split_paths(std::string_view text);
std::string canonical_module_key(std::string_view path);
std::string candidate_list_text(const ModuleFileResolution& resolution,
                                std::size_t begin);
std::vector<std::string> module_env_directories();
ModuleFileResolution resolve_module_impl(
    std::string_view spec, std::string_view project_dir,
    const std::vector<std::string>* search_dirs,
    std::uint32_t record_file_size, std::uint64_t record_file_time);
std::string resolve_module_path(
    std::string_view spec, std::string_view project_dir,
    const std::vector<std::string>* search_dirs = nullptr);
std::size_t find_segment(const container::Container& container,
                         std::uint32_t type_tag);
bool assembly_is_window(const ast::Program& program, std::uint32_t owner);
bool method_has_implementation(const ast::Program& program,
                               const ast::Method& method);
bool ref_is_load_call(const ast::Program& program, ast::RefId id);
ModuleUiMethodKind classify_module_ui_method_impl(
    const ast::Program& program, const ast::Method& method,
    const ModuleUiScanInfo* info);
bool module_type_has_members(const ast::Program& module,
                             std::uint32_t owner,
                             const std::vector<std::uint32_t>& member_tags);
void append_default_return(ast::Program& program, ast::Method& method,
                           bool keep_ret = false);
std::string normalize_library_guid(std::string_view guid);
std::uint16_t register_module_library(ast::Program& consumer,
                                      std::string_view short_name,
                                      std::string_view guid = {});
ConsumerLibrarySet build_consumer_library_set(const ast::Program& consumer,
                                              std::string_view project_dir);
std::string module_library_guid(const ast::Program& module,
                                std::size_t index);
ModuleLibraryDeps analyze_module_library_deps(
    const ast::Program& program, const ConsumerLibrarySet* consumer_libs);
std::string hidden_name(std::size_t module_index, const char* kind,
                        std::uint32_t old_tag);
std::string hidden_stub_key(std::string_view name, char kind);
std::string normalized_name(std::string_view text);
std::string strip_dollar(std::string_view path);
bool consumer_has_module_record(std::string_view module_path,
                                std::string_view module_name);
InlineSymbolIndex build_inline_index(const ast::Program& program);
ConsumerDeclarations build_consumer_declarations(const ast::Program& consumer,
                                                 std::size_t method_count);
bool in_tag_ranges(const TagRanges& ranges, std::uint32_t tag);
ModuleDeclRanges build_module_decl_ranges(const model::ModuleRecord& record);
const model::ModuleRecord* find_consumer_module_record(
    std::string_view module_path, std::string_view module_name);
SameNamePairingIndex build_same_name_pairing_index(
    const ast::Program& module);
std::size_t match_stub_method(
    const ConsumerDeclarations& declarations, const ModuleDeclRanges& ranges,
    const ClaimedDeclarations& claimed, std::uint32_t module_tag,
    std::uint32_t module_param_count, std::string_view name,
    std::string_view owner_norm, bool owner_qualifiable, bool* ambiguous,
    const StubPairing* pairing = nullptr,
    std::vector<StubSignatureMismatch>* signature_mismatches = nullptr,
    ModuleParamTypes* module_param_types = nullptr,
    const std::unordered_map<std::uint32_t, std::string_view>*
        module_type_names = nullptr,
    std::vector<StubSignatureMismatch>* type_mismatches = nullptr,
    std::vector<StubPairingFailure>* pairing_failures = nullptr);
std::string format_pairing_failures(
    const std::vector<StubPairingFailure>& failures);
common::Status parse_epk_method_map(
    std::span<const std::uint8_t> data,
    const std::vector<std::uint32_t>& method_tags,
    std::unordered_map<std::uint32_t, std::string>& out,
    const std::string& path);
std::string module_assembly_display_name(const ast::Program& program,
                                         std::uint32_t owner);
void collect_external_epk_calls(
    const ast::Program& module, std::size_t module_index,
    const std::string& module_name,
    const std::unordered_map<std::uint32_t, std::string>& epk_methods,
    const ConsumerDeclarations& declarations,
    const ModuleDeclRanges& decl_ranges, ModuleImportResult& result,
    const ModuleLiveGraph* graph = nullptr,
    const ReleaseTrimLookup* release_trim = nullptr,
    const SameNamePairingIndex* same_name_index = nullptr);
std::uint32_t match_declared_tag(
    const std::unordered_map<std::string, std::vector<std::uint32_t>>& by_name,
    const TagRanges& ranges, const std::unordered_set<std::uint32_t>& claimed,
    std::string_view name, bool* ambiguous);
std::uint32_t match_module_decl_stub(
    const std::unordered_map<std::string, std::vector<std::uint32_t>>& by_name,
    const std::unordered_map<std::string, std::vector<std::uint32_t>>&
        hidden_by_key,
    const TagRanges& ranges, const std::unordered_set<std::uint32_t>& claimed,
    std::string_view clone_name, std::string_view hidden_key,
    const std::unordered_map<std::uint32_t, std::uint16_t>* flags,
    std::uint16_t marker, bool* ambiguous);
std::uint32_t find_inline_method(
    const ast::Program& consumer, const InlineSymbolIndex& index,
    const ImportedTags& imported, const TagRanges* ranges,
    std::string_view name);
TagRanges module_tag_ranges();
TagRanges build_submodule_tag_ranges(const model::ModuleInfo& info);
void add_module_mapping(ModuleImportResult& result, std::uint32_t old_tag,
                        std::uint32_t new_tag, ast::RefKind kind,
                        bool apply_to_consumer = true);
bool skip_inlined_module(
    ast::Program& consumer, const ast::Program& module,
    const std::string& path, const std::string& name,
    std::size_t module_index, const InlineSymbolIndex& index,
    const ImportedTags& imported,
    const std::unordered_map<std::uint32_t, std::string>& epk_methods,
    std::uint32_t module_startup_tag, ModuleImportResult& result);
void shift_range(Range& range, std::size_t base);
// 摊销式扩容：仅当 needed 超过当前容量时按约 1.5x 几何增长预留，避免
// “每个模块按精确大小 reserve”导致导入期每次都对整个 arena 重新分配+拷贝
//（O(模块数 × 累计规模)）。容量不进入 .e/txt/obj 产物，语义不变。
template <typename T>
void reserve_arena_growth(std::vector<T>& vec, std::size_t needed) {
    if (needed <= vec.capacity()) return;
    std::size_t target = vec.capacity();
    if (target == 0) target = 64;
    while (target < needed) target += target / 2 + 8;
    vec.reserve(target);
}
StringId map_string(const std::vector<StringId>& map, StringId id);
void remap_loc(ast::SourceLoc& loc, const std::vector<StringId>& map);
void remap_type_code(
    std::uint32_t& code,
    const std::unordered_map<std::uint32_t, std::uint32_t>& type_map);
void remap_type_library(std::uint32_t& code,
                        const std::vector<std::uint16_t>& lib_map,
                        const std::vector<std::uint16_t>& module_lib_map);
// B126/C：把模块方法的真实签名（形参类型/flags/维数、返回类型）回填进
// 消费者声明桩。模块 UI/外库方法被跳过填充时，消费者桩保留 `.e` 的
// `type=0` 形参；ECL 按模块 `.ec` 签名检查调用，ecxx 必须用同一签名，
// 否则 10044/10042/10043 误报。形参数不一致时不回填（桩无对应签名）。
void backfill_stub_signature(
    ast::Program& consumer, const ast::Program& module, ast::Method& stub,
    const ast::Method& method,
    const std::unordered_map<std::uint32_t, std::uint32_t>& type_map);
std::size_t relocate_method_tags(
    std::vector<std::uint8_t>& bytes,
    const std::unordered_map<std::uint32_t, std::uint32_t>& method_map);
std::vector<EntryEventPair> parse_entry_event_table(
    const model::Control& entry,
    const std::unordered_set<std::uint32_t>& method_tags, bool& malformed);
std::vector<MenuEventTag> parse_menu_event_table(
    const model::Menu& menu,
    const std::unordered_set<std::uint32_t>& method_tags, bool& malformed);
std::vector<StringId> build_string_map(ast::Program& consumer,
                                       const ast::Program& module);
void clone_arena(ast::Program& consumer, const ast::Program& module,
                 const std::vector<StringId>& string_map,
                 const std::unordered_map<std::uint32_t, std::uint32_t>& tag_map,
                 const std::unordered_map<std::uint32_t, std::uint32_t>& type_map,
                 const std::vector<std::uint16_t>& lib_map,
                 const std::vector<std::uint16_t>& module_lib_map,
                 const ArenaBases& bases);
void collect_external_calls(
    const ast::Program& program,
    const std::unordered_set<std::uint32_t>& dangling,
    std::unordered_map<std::uint32_t, ExternalCallShape>& shapes,
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>>&
        receiverless_owners);
void collect_method_refs(const ast::Program& program, ast::StmtId body,
                         std::vector<std::uint32_t>& out);
void clone_arena_live(
    ast::Program& consumer, const ast::Program& module,
    const std::vector<MergedMethod>& methods,
    const std::vector<StringId>& string_map,
    const std::unordered_map<std::uint32_t, std::uint32_t>& tag_map,
    const std::unordered_map<std::uint32_t, std::uint32_t>& type_map,
    const std::vector<std::uint16_t>& lib_map,
    const std::vector<std::uint16_t>& module_lib_map,
    const ArenaBases& bases,
    std::vector<ast::StmtId>& body_map);
PrivateClassClosure compute_private_class_closure(
    const ast::Program& module,
    const std::unordered_set<std::uint32_t>& imported_methods,
    const std::unordered_set<std::uint32_t>& roots,
    const std::unordered_set<std::uint32_t>& forced_methods,
    bool clone_filled_roots, bool override_chain,
    std::size_t* override_added,
    std::unordered_set<std::uint32_t>* virtual_named_methods,
    const std::unordered_map<std::uint32_t, std::size_t>& assembly_by_old,
    const std::vector<MergedAssembly>& assemblies,
    std::unordered_map<std::uint32_t, ModuleUiMethodKind>* ui_kind_cache,
    const ModuleLiveGraph* graph = nullptr);
std::size_t prune_dead_module_methods(
    const ast::Program& module, std::vector<MergedMethod>& methods,
    const std::vector<MergedAssembly>& assemblies,
    const std::unordered_map<std::uint32_t, std::size_t>& assembly_by_old,
    const std::vector<std::uint32_t>& event_old_tags,
    const std::vector<std::uint32_t>& event_new_tags,
    const std::unordered_map<std::uint32_t, ModuleUiMethodKind>& ui_kinds,
    const std::unordered_set<std::uint32_t>& consumer_tags,
    const std::unordered_set<std::uint32_t>& consumer_symbol_tags,
    const std::unordered_set<std::string>& consumer_names,
    bool collect_declarations, ModuleLiveDeclarations* live_decls,
    std::size_t module_index, std::uint32_t module_startup_tag = 0);
common::Status merge_one_module(
    ast::Program& consumer, ast::Program& module,
    const model::WindowSet& module_window_set,
    const std::vector<model::WindowHeader>& module_windows,
    const std::vector<model::EventRecord>& module_events,
    std::size_t module_index, std::string_view module_name,
    TagAllocator& allocator, const ConsumerDeclarations& declarations,
    const ModuleDeclRanges& decl_ranges,
    const TagRanges& submodule_tag_ranges,
    const ConsumerLibrarySet& consumer_libs, ClaimedDeclarations& claimed,
    const std::unordered_map<std::uint32_t, std::string>* epk_methods,
    std::unordered_set<std::string>& hidden_seen, bool continue_public,
    const std::unordered_set<std::uint32_t>& consumer_tags,
    const std::unordered_set<std::uint32_t>& consumer_symbol_tags,
    const std::unordered_set<std::string>& consumer_names, bool lazy_allowed,
    bool lazy_body_gate, const ModuleLiveGraph* live_graph,
    const SameNamePairingIndex* same_name_index, ModuleImportResult& result,
    std::uint32_t module_startup_tag = 0,
    ImportSplitTimings* split_timings = nullptr);
std::unordered_set<std::uint32_t> collect_consumer_tags(
    const ast::Program& consumer);
std::unordered_set<std::uint32_t> collect_consumer_symbol_tags(
    const ast::Program& consumer);
std::unordered_set<std::string> collect_consumer_symbol_names(
    const ast::Program& consumer);
bool env_flag_value(const char* raw);
bool module_fill_enabled();
bool module_fill_foreign_enabled();
bool module_private_class_enabled();
bool module_stub_chain_enabled();
bool module_method_alias_enabled();
bool module_override_chain_enabled();
bool class_model_vtable_enabled();
bool lazy_merge_enabled();
bool lazy_methods_enabled();
bool lazy_declarations_enabled();
bool lazy_bodies_enabled();
bool lazy_body_parse_enabled();
bool lazy_graph_enabled();
bool lazy_name_seed_gate_enabled();
bool lazy_class_stub_fallback_gate_enabled();
bool is_dynamic_class_method_helper_name(std::string_view name);
void parse_lazy_module_bodies(
    ast::Program& module, const model::ProgramSegment& program,
    const model::ResourceSegment* resource,
    const ConsumerDeclarations& declarations,
    const std::unordered_set<std::uint32_t>& consumer_tags,
    const std::unordered_set<std::uint32_t>& consumer_symbol_tags,
    const std::unordered_set<std::string>& consumer_names,
    const std::vector<model::EventRecord>& module_events,
    std::size_t module_index, ModuleLiveGraph* graph = nullptr,
    const ReleaseTrimLookup* release_trim = nullptr,
    std::uint32_t module_startup_tag = 0,
    ImportSplitTimings* split_timings = nullptr);
bool has_name_only_module_refs(const ast::Program& consumer);
bool module_shares_consumer_tags(
    const ast::Program& module,
    const std::unordered_set<std::uint32_t>& consumer_tags);
bool module_declares_consumer_symbols(
    const ConsumerDeclarations& declarations, const ModuleDeclRanges& ranges);
common::Status merge_module_declarations(
    ast::Program& consumer, const ast::Program& module,
    std::size_t module_index, TagAllocator& allocator,
    std::unordered_map<std::string, std::uint32_t>& consumer_const_by_name,
    std::unordered_map<std::string, std::uint32_t>& consumer_type_by_name,
    std::unordered_map<std::string, std::uint32_t>& consumer_dll_by_name,
    const ConsumerLibrarySet& consumer_libs, bool continue_public,
    const std::unordered_set<std::uint32_t>& public_class_tags,
    const std::vector<model::ModuleSpace>& module_imported_ranges,
    ModuleImportResult& result);
common::Status merge_module_file(ast::Program& consumer,
                                 const std::string& path,
                                 std::size_t module_index,
                                 TagAllocator& allocator,
                                 const ConsumerDeclarations& declarations,
                                 const ModuleDeclRanges& decl_ranges,
                                 const ConsumerLibrarySet& consumer_libs,
                                 ClaimedDeclarations& claimed,
                                 const InlineSymbolIndex& inline_index,
                                 const ImportedTags& imported_tags,
                                 const std::unordered_set<std::uint32_t>&
                                     consumer_tags,
                                 const std::unordered_set<std::uint32_t>&
                                     consumer_symbol_tags,
                                 const std::unordered_set<std::string>&
                                     consumer_names,
                                 bool prune_disjoint_modules,
                                 bool declaration_only,
                                 std::unordered_map<std::string,
                                                    std::uint32_t>&
                                     consumer_const_by_name,
                                 std::unordered_map<std::string,
                                                    std::uint32_t>&
                                     consumer_type_by_name,
                                 std::unordered_map<std::string,
                                                    std::uint32_t>&
                                     consumer_dll_by_name,
                                 std::unordered_set<std::string>& hidden_seen,
                                 bool continue_public, bool* skipped_merge,
                                 bool lazy_allowed,
                                 ModuleImportResult& result,
                                 const ReleaseTrimTable* release_trim =
                                     nullptr,
                                 ImportSplitTimings* split_timings = nullptr,
                                 bool shrink_allowed = true);
void remap_consumer_type_codes(ast::Program& consumer,
                               const ModuleImportResult& result);
std::string trim_ascii(std::string_view text);
std::string declared_type_name(std::string_view line);
void resolve_consumer_module_type_names(
    ast::Program& consumer, ModuleImportResult& result,
    std::size_t var_count, std::size_t method_count, std::size_t dll_count,
    std::string_view project_dir);
bool needs_assembly_method_normalization(const ast::Program& consumer);
void promote_self_placeholder_receivers(
    ast::Program& program,
    const std::unordered_set<std::uint32_t>& imported_tags);
void normalize_assembly_method_ranges(ast::Program& consumer);

// ---- 类型定义（保持原文件相对顺序） ----

// P3：按方法名查找声明桩时避免每个方法构造临时 std::string。
// 哈希统一走 string_view 重载（std::string 隐式转换），插入/查找同桶；
// 相等比较用 std::equal_to<>（string ↔ string_view 透明）。
struct TransparentStringHash {
    using is_transparent = void;
    std::size_t operator()(std::string_view value) const noexcept {
        return std::hash<std::string_view>{}(value);
    }
};


// 调试用阶段计时（ECXX_STAGE_TRACE）：只写 stderr，不改变产物/退出码。
// 模块解析是 client 级工程的第二大耗时点，需要按模块/阶段定位。
// `stage_trace_enabled`/`stage_ms`/`StageClock` 见 bind/stage_trace.h。

// 批 49：module-import 汇总拆分（仅 ECXX_STAGE_TRACE 时累加/输出）。
// 各项定义：
//   preload     = 模块解析/装载 + 惰性闭包索引/seed（body 解析与 BFS 扫描除外）
//   body-parse  = ParseEBodySession::parse 自身
//   bfs-scan    = BFS 活性图遍历（body 解析以外的部分）
//   merge.*     = merge_one_module 内部（methods/windows/consts/clone/other）
//   post        = 全部模块合并后的收尾（类型码重映射/名称回填/区间归一/提升）
// 合计恒等于 import total（残差计入 preload，见 merge_module_file 的
// ModuleSplitScope）。
struct ImportSplitTimings {
    double preload_ms = 0;
    double body_parse_ms = 0;
    double bfs_scan_ms = 0;
    double merge_methods_ms = 0;
    double merge_windows_ms = 0;
    double merge_consts_ms = 0;
    double merge_clone_ms = 0;
    double merge_other_ms = 0;
    double post_ms = 0;
};


// 把一个模块在 merge_module_file 内的全部时间归入 preload：
// 已单独计量的 body/bfs/merge 除外，其余（容器/模型/parse_e/window/meta、
// 跳过/内联判定、解析缺口统计）都算 preload。RAII 保证所有 return 路径
// 都结算，且各项之和 == 模块总耗时。
struct ModuleSplitScope {
    explicit ModuleSplitScope(ImportSplitTimings* timings)
        : split(timings), start(StageClock::now()) {
        if (split != nullptr) {
            body0 = split->body_parse_ms;
            bfs0 = split->bfs_scan_ms;
            merge0 = split_merge_sum(*split);
        }
    }
    ~ModuleSplitScope() {
        if (split == nullptr) return;
        const double total = stage_ms(start, StageClock::now());
        const double measured = (split->body_parse_ms - body0) +
                                (split->bfs_scan_ms - bfs0) +
                                (split_merge_sum(*split) - merge0);
        const double residual = total - measured;
        if (residual > 0) split->preload_ms += residual;
    }
    ImportSplitTimings* split = nullptr;
    StageClock::time_point start;
    double body0 = 0;
    double bfs0 = 0;
    double merge0 = 0;
};


struct SearchLocation {
    std::string directory;
    ModuleSource source;
    // 安装目录只按 basename 搜索；工程目录/--module-dir 还按记录里的相对
    // 子路径搜索（保持既有行为）。
    bool name_only = false;
};


// 确定性 TAG 分配：每个空间低 24 位从 0xE00000 起，避开文本绑定器的
// 0x010001 顺延，也避开 ECL 0xC 原型基址（0xE00000）以外的区域。
struct TagAllocator {
    std::unordered_map<std::uint32_t, std::uint32_t> next_low;
    std::unordered_set<std::uint32_t> used;
    // 按模块记录 TAG 空间区间（0x0C 模块记录）。merge_one_module 开始时
    // 清空、成功合并后取出；allocate 在返回前记录首 TAG 并累加数量。
    bool track_module_spaces = false;
    std::vector<ModuleTagSpace> module_spaces;
    // 声明/导入模式：一个模块的所有 TAG 空间共用同一段连续低 24 位
    // （ECL 模块源 `.e` 的 0x0C 记录即如此：各空间首 TAG 的低 24 位按
    // 分配顺序递增、互不重叠）。按空间各自从 0xE00001 起会让多个空间
    // 落在同一低 24 位区间，ECL 名称连接阶段无法据此定位模块符号。
    std::uint32_t next_module_low = kModuleTagBaseLow;

    void begin_module_tracking() {
        track_module_spaces = true;
        module_spaces.clear();
    }

    std::vector<ModuleTagSpace> take_module_spaces() {
        track_module_spaces = false;
        return std::move(module_spaces);
    }

    std::uint32_t allocate(std::uint32_t space) {
        std::uint32_t& low = next_low[space];
        if (low == 0) low = kModuleTagBaseLow;
        for (;;) {
            const std::uint32_t source_low =
                track_module_spaces ? next_module_low++ : low;
            const std::uint32_t tag =
                (space << 24) | (source_low & 0xFFFFFFu);
            if (!track_module_spaces) ++low;
            if (!used.insert(tag).second) continue;
            if (track_module_spaces) {
                // 0x0C 记录只描述“连续低 24 位区间”。ECL 把相邻的
                // 0x18/0x28 常量合并成一条记录（f1：186 条 0x18 + 10 条
                // 0x28 = `0x1871ED37:196`），这里按 low24 相邻合并，避免
                // 同一段常量被拆成两条记录（t2e-strict-roundtrip-plan §4.6）。
                const auto is_const_space = [](std::uint32_t value) {
                    return value == 0x18u || value == 0x28u;
                };
                const std::uint32_t low = tag & 0xFFFFFFu;
                bool found = false;
                for (ModuleTagSpace& entry : module_spaces) {
                    const std::uint32_t entry_space = entry.tag >> 24;
                    if (entry_space == space) {
                        ++entry.count;
                        found = true;
                        break;
                    }
                    if (is_const_space(entry_space) && is_const_space(space) &&
                        ((entry.tag & 0xFFFFFFu) + entry.count) == low) {
                        ++entry.count;
                        found = true;
                        break;
                    }
                }
                if (!found) module_spaces.push_back({tag, 1});
            }
            return tag;
        }
    }
};


// 附加可编译性护栏的模块侧信息（可选）。为空时只做纯 UI 分类，供对外
// 自测/诊断使用；填充/克隆路径传入模块常量表与变量类型以便提前拒绝
// “填了也必然失败”的方法，避免把既有 codegen 缺口变成新增降级。
struct ModuleUiScanInfo {
    const std::unordered_set<std::uint32_t>* constants = nullptr;
    const std::unordered_map<std::uint32_t, std::uint32_t>* var_types =
        nullptr;
};


// 批 3e 收尾 / W50k：收集模块方法体中引用、但不在模块任何变量表里的
// 0x25 局部/参数 TAG，并记录使用形态（数组实参/下标基址、Member 基址）。
// ECL 对声明式/EPK 模块（如电子口岸开放平台类）默认不编译这些实现体，
// 因此 `.ec` 里可能存在残缺引用；ecxx 静态合并实现时若不处理会在 codegen
// 报 unknown variable tag。调用方按使用形态给模块级静态占位定型：
//   - 数组 → flags|=8（动态数组，元素 Int）；
//   - Member 基址 → 占位类型 = owner 类型（成员表校验通过时）；
//   - 冲突/无法确定 → 保持 Int。
class UndeclaredLocalUsageCollector : public ast::RecursiveVisitor {
public:
    UndeclaredLocalUsageCollector(
        const ast::Program& program,
        const std::unordered_set<std::uint32_t>& known_vars,
        std::unordered_map<std::uint32_t, UndeclaredLocalUsage>& out)
        : ast::RecursiveVisitor(program),
          program_(program),
          known_vars_(known_vars),
          out_(out) {}

    void enter_stmt(ast::StmtId, const ast::Stmt& stmt) override {
        note_ref(stmt.ref);
    }

    void enter_expr(ast::ExprId, const ast::Expr& expr) override {
        note_ref(expr.ref);
        switch (expr.kind) {
            case ast::ExprKind::CallExpr: {
                // Core(56)=取数组成员数：实参必须按数组解析。
                const ast::Ref* callee =
                    ast::ref_at(program_, expr.ref);
                if (callee == nullptr || callee->kind != ast::RefKind::Core ||
                    callee->tag != 56u) {
                    break;
                }
                const ast::Range range = expr.kids;
                if (range.begin > program_.arena.expr_children.size() ||
                    range.count > program_.arena.expr_children.size() -
                                      range.begin) {
                    break;
                }
                for (std::uint32_t i = 0; i < range.count; ++i) {
                    std::uint32_t tag = 0;
                    if (undeclared_variable(
                            program_.arena.expr_children[range.begin + i],
                            tag)) {
                        out_[tag].used_as_array = true;
                    }
                }
                break;
            }
            case ast::ExprKind::Index: {
                std::uint32_t tag = 0;
                if (undeclared_variable(expr.expr_a, tag)) {
                    out_[tag].used_as_array = true;
                }
                break;
            }
            case ast::ExprKind::Member: {
                std::uint32_t tag = 0;
                if (!undeclared_variable(expr.expr_a, tag)) break;
                UndeclaredLocalUsage& usage = out_[tag];
                usage.has_member_base = true;
                if (usage.member_owner == 0) {
                    usage.member_owner = expr.u32a;
                } else if (usage.member_owner != expr.u32a) {
                    usage.member_owner_conflict = true;
                }
                if (const ast::Ref* member =
                        ast::ref_at(program_, expr.ref);
                    member != nullptr) {
                    usage.member_tags.push_back(member->tag);
                }
                break;
            }
            default:
                break;
        }
    }

private:
    bool undeclared_variable(ast::ExprId id, std::uint32_t& tag) const {
        if (id == 0) return false;
        const ast::Expr* expr = ast::expr_at(program_, id);
        if (expr == nullptr || expr->kind != ast::ExprKind::RefExpr) {
            return false;
        }
        return undeclared_ref_tag(expr->ref, tag);
    }

    bool undeclared_ref_tag(ast::RefId id, std::uint32_t& tag) const {
        if (id == 0) return false;
        const ast::Ref* ref = ast::ref_at(program_, id);
        if (ref == nullptr || ref->kind != ast::RefKind::Variable) {
            return false;
        }
        if ((ref->tag >> 24) != 0x25u || ref->tag == 0) return false;
        if (known_vars_.find(ref->tag) != known_vars_.end()) return false;
        tag = ref->tag;
        return true;
    }

    void note_ref(ast::RefId id) {
        std::uint32_t tag = 0;
        if (undeclared_ref_tag(id, tag)) out_[tag];
    }

    const ast::Program& program_;
    const std::unordered_set<std::uint32_t>& known_vars_;
    std::unordered_map<std::uint32_t, UndeclaredLocalUsage>& out_;
};


// 消费者已声明的支持库表。模块方法引用的库只有“消费者确实声明过”才可
// 安全填充：merge_one_module 的 lib_map 按短名把模块库下标映射到消费者
// 库表，消费者没有的库只能映射到越界下标（相关方法单点降级）。短名匹配
// 与 lib_map 完全一致；GUID 兜底用于同一库换短名/版本（ECL 按 GUID 识别
// 支持库），版本号不参与拒绝——同一 GUID 视为同一库。
struct ConsumerLibrarySet {
    static constexpr std::size_t kNoIndex = static_cast<std::size_t>(-1);
    // 原短名（下标 = 消费者库表下标），供 libmeta 兜底按原名加载。
    std::vector<std::string> names;
    // 短名（ASCII 小写）→ 消费者库表下标。
    std::unordered_map<std::string, std::size_t> name_index;
    // 规范化 GUID → 消费者库表下标（`.e` 库表优先，libmeta 兜底）。
    mutable std::unordered_map<std::string, std::size_t> guid_index;
    std::string project_dir;
    mutable bool guids_loaded = false;
    // 同一 GUID 对应多个消费者短名（歧义）：保留精确短名优先，否则用
    // 最小下标，并向调用方给出一次明确诊断（不静默）。
    mutable std::unordered_set<std::string> ambiguous_guids;
    mutable std::unordered_set<std::string> warned_guids;

    static std::string normalize_guid(std::string_view guid) {
        return normalize_library_guid(guid);
    }

    void add(std::string_view short_name, std::string_view guid,
             std::size_t index) {
        if (!short_name.empty()) {
            const std::string lower =
                common::ascii_lower_copy(std::string(short_name));
            name_index.emplace(lower, index);
        }
        const std::string normalized = normalize_guid(guid);
        if (normalized.empty()) return;
        const auto inserted = guid_index.emplace(normalized, index);
        if (!inserted.second && inserted.first->second != index) {
            ambiguous_guids.insert(normalized);
        }
    }

    // `.e`/模块库表缺失 GUID 时按短名读本机 .fne（libmeta 进程内缓存）。
    void load_guids() const {
        if (guids_loaded) return;
        guids_loaded = true;
        libmeta::LoadOptions options;
        options.project_dir = project_dir;
        for (std::size_t i = 0; i < names.size(); ++i) {
            if (names[i].empty()) continue;
            auto loaded = libmeta::load_library(names[i], options);
            if (!loaded.ok()) continue;
            const std::string normalized =
                normalize_guid(loaded.value()->guid);
            if (normalized.empty()) continue;
            const auto inserted = guid_index.emplace(normalized, i);
            if (!inserted.second && inserted.first->second != i) {
                ambiguous_guids.insert(normalized);
            }
        }
    }

    std::size_t lookup_index(std::string_view short_name,
                             std::string_view guid) const {
        if (!short_name.empty()) {
            const auto by_name =
                name_index.find(common::ascii_lower_copy(
                    std::string(short_name)));
            if (by_name != name_index.end()) return by_name->second;
        }
        const std::string wanted = normalize_guid(guid);
        if (wanted.empty()) return kNoIndex;
        auto by_guid = guid_index.find(wanted);
        if (by_guid == guid_index.end()) {
            load_guids();
            by_guid = guid_index.find(wanted);
        }
        if (by_guid == guid_index.end()) return kNoIndex;
        return by_guid->second;
    }

    bool contains(std::string_view short_name, std::string_view guid) const {
        return lookup_index(short_name, guid) != kNoIndex;
    }

    // 调用方只传 GUID 时的便捷入口；歧义诊断只报告一次。
    std::size_t lookup_guid(std::string_view guid,
                            std::string* warning) const {
        const std::string wanted = normalize_guid(guid);
        if (wanted.empty()) return kNoIndex;
        auto by_guid = guid_index.find(wanted);
        if (by_guid == guid_index.end()) {
            load_guids();
            by_guid = guid_index.find(wanted);
        }
        if (by_guid == guid_index.end()) return kNoIndex;
        if (warning != nullptr &&
            ambiguous_guids.find(wanted) != ambiguous_guids.end() &&
            warned_guids.insert(wanted).second) {
            *warning =
                "支持库 GUID " + wanted +
                " 在消费者库表中对应多个短名，按最小下标归并";
        }
        return by_guid->second;
    }
};


// 一次遍历模块方法体，记录“直接引用非 krnln 库命令”与用户方法调用边；
// 随后把外部库依赖沿调用图传播（填充方法调用的私有 helper 也可能引用
// 非 krnln 库，单个 helper 同样会把旧静态库 CRT 依赖带进链接）。
struct ModuleLibraryDeps {
    std::vector<char> foreign;                       // 传播后
    std::vector<std::vector<std::uint32_t>> callees;  // 方法 TAG
};


// 消费者自身声明的同名符号索引：用于判定模块是否已内联在 .e 中。
// R14-7/P2：键改为 string_view + 稳定键存储，避免 import 期间每次判定
// 都为模块方法名构造临时 std::string（client 44,608 个模块方法）。消费方
// AST 的 interner 在后续 merge 期间会继续 intern 新名字（SSO 字符串随
// vector 重分配失效），因此不能直接引用 arena；键字符串在 deque 中保存
// 一份副本，deque 的 push_back 不移动既有元素，view 在整个索引生命周期
// 内稳定。
struct InlineSymbolIndex {
    std::deque<std::string> key_storage;
    std::unordered_map<std::string_view, std::vector<std::uint32_t>> methods;
    std::unordered_map<std::string_view, std::uint32_t> types;
    std::unordered_map<std::string_view, std::uint32_t> consts;
    std::unordered_map<std::string_view, std::uint32_t> globals;
    std::unordered_map<std::string_view, std::uint32_t> dlls;
    std::unordered_map<std::string_view, std::uint32_t> assemblies;

    std::string_view store(std::string_view name) {
        key_storage.emplace_back(name);
        return key_storage.back();
    }
};


// IDE 格式消费者（0x0C 记录 + `__HIDDEN_TEMP_MOD__`/类声明桩）已经在
// `.e` 内按模块原 TAG 声明了公开方法/类型/类/常量/DLL/全局。导入时必须
// 复用这些声明（同名同 TAG）并只填充方法体，不能再克隆一份新 TAG 的
// 副本：重复类型会让类布局指向不完整的克隆类型（错误 10019），重复
// 声明也会放大 AST/常量表并拖慢 codegen。
struct ConsumerDeclarations {
    bool ide_format = false;  // 存在 0x80 声明桩方法（IDE 0x0C 格式）
    // 消费者自身全部声明符号 TAG（方法/程序集/成员/类型/常量/DLL/全局）。
    // 非 IDE 通路下这些 TAG 与模块内部 TAG 是两套独立编号：数值相同不
    // 代表同一符号，模块导入的 consumer-facing Type/Member 映射不得覆盖
    // 消费者已声明 TAG（B16-3）。
    std::unordered_set<std::uint32_t> declared_tags;
    std::unordered_map<std::uint32_t, std::string> types;
    std::unordered_map<std::uint32_t, std::string> class_assemblies;
    std::unordered_map<std::uint32_t, std::string> window_assemblies;
    std::unordered_map<std::uint32_t, std::string> consts;
    std::unordered_map<std::uint32_t, std::string> dlls;
    std::unordered_map<std::uint32_t, std::string> globals;
    // 声明桩方法（attr bit 0x80）：tag → 消费者方法下标。
    std::unordered_map<std::uint32_t, std::size_t> stub_methods;
    std::unordered_map<std::uint32_t, std::string> stub_method_names;
    // 名字/序号匹配索引（IDE 0x0C 记录空间顺序）。真实 IDE 工程的消费者
    // 声明 TAG（0x04C6....）与模块 `.ec` 内部 TAG（0x0401....）不相等，
    // 只能按名字（优先）或记录空间序号定位；索引按名字一次建立，避免
    // 逐模块线性扫描（client 2435 个桩）。
    std::unordered_map<std::size_t, std::uint32_t> stub_tags;
    std::unordered_map<std::size_t, std::string> stub_owner_names;
    // 声明桩形参数：实现填充只在形参数一致时进行。消费者 `.e` 记录的是
    // 编译期接口；模块 `.ec` 升级后若新增必填参数，直接填充会让旧调用点
    // 变成“too few arguments”整方法降级（实测 jiedan 模块 #54）。ECL
    // 消费者按内嵌接口签名编译；这里保持同一口径，签名不一致的桩保持
    // 空实现，不跨签名猜测。
    std::unordered_map<std::size_t, std::uint32_t> stub_param_counts;
    // 声明桩形参类型码（按形参顺序）与类型名（自定义类型/类名）。v1 仅用于
    // 诊断：模块实现与声明桩形参类型不一致时给出证据，不改变填充语义。
    std::unordered_map<std::size_t, std::vector<std::uint32_t>>
        stub_param_types;
    std::unordered_map<std::size_t, std::vector<std::string>>
        stub_param_type_names;
    std::unordered_map<std::string, std::vector<std::size_t>,
                       TransparentStringHash, std::equal_to<>>
        stub_methods_by_name;
    // 类型/程序集/常量/DLL/全局的名字索引（值可能多份，用记录空间区间
    // 过滤到本模块后再判定唯一定位）。
    std::unordered_map<std::string, std::vector<std::uint32_t>>
        types_by_name;
    std::unordered_map<std::string, std::vector<std::uint32_t>>
        class_assemblies_by_name;
    std::unordered_map<std::string, std::vector<std::uint32_t>>
        window_assemblies_by_name;
    std::unordered_map<std::string, std::vector<std::uint32_t>>
        consts_by_name;
    std::unordered_map<std::string, std::vector<std::uint32_t>> dlls_by_name;
    std::unordered_map<std::string, std::vector<std::uint32_t>>
        globals_by_name;
    // R20/A5：非 IDE t2e 消费者的“本模块声明桩”正向证据。
    // 常量/全局/DLL 的导入标记位（按 TAG）：常量 4（导入常量）、
    // 全局 0x200（属于 0x0C 模块的全局）、DLL 4（导入命令）。
    std::unordered_map<std::uint32_t, std::uint16_t> const_flags;
    std::unordered_map<std::uint32_t, std::uint16_t> global_flags;
    std::unordered_map<std::uint32_t, std::uint16_t> dll_flags;
    // 隐藏名桩索引：键 = "<kind>_<HEX8(old_tag)>"（去掉 `__ecmod<序号>_`
    // 前缀）。工程增删模块会改变序号，但 kind/旧 TAG 不变；按该键匹配
    // 可容忍模块序号变化，且仍要求整串符合 hidden_name 格式。
    std::unordered_map<std::string, std::vector<std::uint32_t>> hidden_stubs;
    // 程序集/类型的成员名→TAG 表（复用消费者类/类型时按名映射模块成员）。
    // 不能保存 ast::Range：导入其他模块时全局变量插入 consumer.vars 会平移
    // 所有 Range，起始构建的区间会失效（实测 client 模块 29 全部成员匹配
    // 失败）。名字索引不受插入/平移影响。
    std::unordered_map<std::uint32_t,
                       std::unordered_map<std::string, std::uint32_t>>
        class_member_tags;
    std::unordered_map<std::uint32_t,
                       std::unordered_map<std::string, std::uint32_t>>
        type_member_tags;
};


// 消费者 0x0C 记录中属于“本模块”的符号 TAG 区间。真实 IDE 工程把每个
// 模块的符号连续分配到消费者空间（实测 client：模块 0 方法区间
// 0x04C613D9..+331，模块类 0x49C61524..+8），不同模块区间互不重叠，
// 因此可用区间把重名的声明桩/类/类型精确归属到模块，避免跨模块错配。
struct ModuleDeclRanges {
    TagRanges methods;      // 0x04
    TagRanges classes;      // 0x49
    TagRanges windows;      // 0x19
    TagRanges types;        // 0x41
    TagRanges consts;       // 0x18/0x28
    TagRanges dlls;         // 0x0A
    TagRanges globals;      // 0x05
    TagRanges assemblies;   // 0x09
    bool any = false;
};


// 本次导入中已被某个模块占用的消费者声明，防止两个模块的同名符号都填充
// 同一个桩（跨模块同名很常见：创建/清除/初始化）。
struct ClaimedDeclarations {
    std::unordered_set<std::size_t> methods;
    std::unordered_set<std::uint32_t> types;
    std::unordered_set<std::uint32_t> classes;
    std::unordered_set<std::uint32_t> windows;
    std::unordered_set<std::uint32_t> consts;
    std::unordered_set<std::uint32_t> dlls;
    std::unordered_set<std::uint32_t> globals;
};


// 同名多候选配对所需信息。ECL 的名称连接按 0x0C 记录/声明顺序解析；
// 当消费者同名桩数 N 与模块同名导出实现数 M 相等、签名一致时，第 i 个
// 桩对应第 i 个实现（见 docs/reference/b25-mod29-stubs.md §3/§4、
// backlog-ecl-repro2.md §8、B100-R8 Q4：ECL 对同签名重复实现也按模块
// 顺序取第一个，实现体是否等价不影响选择）。
//
// 只有“导出实现”（owner 高字节 0x09、attr&8、非 19B 声明桩）进入 N/M
// 统计：私有同名方法/模块内部声明桩不得把 M 抬高而意外关闭顺序配对。
struct SameNameImplementation {
    std::uint32_t method_tag = 0;
    std::uint32_t owner = 0;
    std::uint32_t param_count = 0;
};


struct SameNameGroup {
    // 模块同名导出实现，按方法表顺序（与 0x0C/声明顺序一致）。
    std::vector<SameNameImplementation> implementations;
};


struct SameNamePairingIndex {
    std::unordered_map<std::string_view, SameNameGroup> groups;

    const SameNameGroup* find(std::string_view name) const {
        const auto found = groups.find(name);
        return found == groups.end() ? nullptr : &found->second;
    }

    // 当前方法在组内的序号；不是该组的导出实现时返回 false。
    static bool ordinal_of(const SameNameGroup& group, std::uint32_t method_tag,
                           std::size_t* ordinal) {
        for (std::size_t i = 0; i < group.implementations.size(); ++i) {
            if (group.implementations[i].method_tag != method_tag) continue;
            if (ordinal != nullptr) *ordinal = i;
            return true;
        }
        return false;
    }
};


struct StubPairing {
    // 当前方法所属的同名组（仅导出实现）；空表示没有可配对信息。
    const SameNameGroup* group = nullptr;
    // 当前实现（module_tag）在 group 中的序号。
    std::size_t implementation_ordinal = 0;
    // 当前实现的 owner（诊断用：模块 TAG/owner ↔ 桩 TAG）。
    std::uint32_t module_owner = 0;
};


// 同名多候选告警的精确诊断（配对关闭/失败原因）。同一名字只输出一条。
struct StubPairingFailure {
    std::string name;
    std::uint32_t module_tag = 0;    // 当前模块实现 TAG
    std::uint32_t module_owner = 0;  // 当前模块实现 owner
    std::size_t stub_count = 0;      // N：本模块 0x0C 区间内同名声明桩数
    std::size_t implementation_count = 0;  // M：模块同名导出实现数
    std::vector<std::uint32_t> stub_tags;           // 消费者声明桩 TAG（前 4）
    std::vector<std::uint32_t> implementation_tags; // 模块实现 TAG（前 4）
    std::vector<std::uint32_t> implementation_owners;
    const char* reason = "";  // 静态字符串：失败原因
};


// `match_stub_method` 的“同名但形参个数不符”诊断记录：模块方法名在记录
// 区间内存在未占用的同名声明桩，但形参数没有一个满足（例如模块 `.ec`
// 升级新增参数）。只做诊断，不改变“不填充旧签名桩”的绑定语义。
struct StubSignatureMismatch {
    std::uint32_t stub_tag = 0;   // 消费者声明桩 TAG
    std::size_t stub_index = 0;   // 消费者方法下标（用于剔除已被填充的桩）
    std::string name;             // 声明桩/模块方法名（UTF-8）
    std::uint32_t stub_params = 0;    // 声明桩形参数
    std::uint32_t module_params = 0;  // 模块实现形参数
    // v1 类型诊断（仅提示，不改变填充）：形参个数一致但类型不同。
    bool type_mismatch = false;
    std::uint32_t param_index = 0;   // 第几个形参（0 基）
    std::uint32_t stub_type = 0;     // 消费者声明桩形参类型码
    std::uint32_t module_type = 0;   // 模块实现形参类型码（未重映射）
};


// P3：模块形参类型向量只在“形参个数相同但类型不同”诊断真正触发时才
// 构造。默认工作负载下 type_mismatches 为空，逐方法 reserve+填充
// （3548 个方法 × 形参数）纯属浪费。
struct ModuleParamTypes {
    const ast::Program& module;
    ast::Range params;
    std::vector<std::uint32_t> values;
    bool built = false;

    const std::vector<std::uint32_t>& get() {
        if (!built) {
            built = true;
            if (params.begin <= module.vars.size() &&
                params.count <= module.vars.size() - params.begin) {
                values.reserve(params.count);
                for (std::uint32_t p = 0; p < params.count; ++p) {
                    values.push_back(module.vars[params.begin + p].type);
                }
            }
        }
        return values;
    }
};


// R17-5b：发布版删除命令（state bit4）的 per-module 快速索引。按
// lib/module_lib 下标预解析为命令序号向量指针，逐引用判定是 O(log n)
// 二分，避免在 client 数千万字节的模块方法体扫描里反复做名字查找。
class ReleaseTrimLookup {
public:
    ReleaseTrimLookup() = default;
    ReleaseTrimLookup(const ast::Program& module,
                      const ReleaseTrimTable* table) {
        if (table == nullptr) return;
        table_ = table;
        by_lib_.reserve(module.libraries.size());
        by_debug_lib_.reserve(module.libraries.size());
        for (const ast::StringId id : module.libraries) {
            const std::string name(ast::string_at(module, id));
            by_lib_.push_back(table->find(name));
            by_debug_lib_.push_back(table->find_debug_version(name));
        }
        by_module_lib_.reserve(module.module_libraries.size());
        by_debug_module_lib_.reserve(module.module_libraries.size());
        for (const ast::StringId id : module.module_libraries) {
            const std::string name(ast::string_at(module, id));
            by_module_lib_.push_back(table->find(name));
            by_debug_module_lib_.push_back(
                table->find_debug_version(name));
        }
    }

    bool active() const noexcept { return table_ != nullptr; }

    // ref 指向“发布版删除”的命令：整棵子树不参与调用边/可达性。
    bool disabled(const ast::Ref& ref) const noexcept {
        return contains(commands_for(ref), ref.tag);
    }

    // R18-R4：ref 是否为 `是否为调试版`：-1=不是（保守遍历）；0=发布版
    // 常量假；1=调试版常量真。复合条件由调用方用
    // ast::constant_bool_condition 求值，这里只判定引用本身。
    int debug_version_status(const ast::Ref& ref) const noexcept {
        if (table_ == nullptr) return -1;
        if (ref.kind != ast::RefKind::Core &&
            ref.kind != ast::RefKind::Lib) {
            return -1;
        }
        const std::vector<std::uint32_t>* commands = nullptr;
        if (ref.module_lib != ast::kNoModuleLibrary) {
            if (ref.module_lib < by_debug_module_lib_.size()) {
                commands = by_debug_module_lib_[ref.module_lib];
            }
        } else if (ref.lib < by_debug_lib_.size()) {
            commands = by_debug_lib_[ref.lib];
        }
        if (!contains(commands, ref.tag)) return -1;
        return table_->debug_build ? 1 : 0;
    }

private:
    static bool contains(const std::vector<std::uint32_t>* commands,
                         std::uint32_t tag) noexcept {
        if (commands == nullptr || commands->empty()) return false;
        return std::binary_search(commands->begin(), commands->end(), tag);
    }

    const std::vector<std::uint32_t>* commands_for(
        const ast::Ref& ref) const noexcept {
        if (table_ == nullptr) return nullptr;
        if (ref.kind != ast::RefKind::Core &&
            ref.kind != ast::RefKind::Lib) {
            return nullptr;
        }
        if (ref.module_lib != ast::kNoModuleLibrary) {
            return ref.module_lib < by_module_lib_.size()
                       ? by_module_lib_[ref.module_lib]
                       : nullptr;
        }
        return ref.lib < by_lib_.size() ? by_lib_[ref.lib] : nullptr;
    }

    const ReleaseTrimTable* table_ = nullptr;
    std::vector<const std::vector<std::uint32_t>*> by_lib_;
    std::vector<const std::vector<std::uint32_t>*> by_module_lib_;
    std::vector<const std::vector<std::uint32_t>*> by_debug_lib_;
    std::vector<const std::vector<std::uint32_t>*> by_debug_module_lib_;
};


// 扫描单个方法体内全部 RefKind::Method 用户方法调用点（0x0D EPK 边与
// 模块内部调用图为同一次遍历的结果）。
class MethodCallScanner : public ast::RecursiveVisitor {
public:
    explicit MethodCallScanner(const ast::Program& program,
                               const ReleaseTrimLookup* release_trim = nullptr)
        : ast::RecursiveVisitor(program),
          program_(program),
          release_trim_(release_trim) {}

    void set_output(std::vector<std::uint32_t>& out) { out_ = &out; }

    void enter_expr(ast::ExprId, const ast::Expr& expr) override {
        if (trimmed(expr.ref)) skip_children();
    }
    void enter_stmt(ast::StmtId, const ast::Stmt& stmt) override {
        if (trimmed(stmt.ref)) {
            skip_children();
            return;
        }
        // R18-R4/C19-6：`如果/如果真 (是否为调试版 ())` 及其
        // 且/或/取反/选择 复合常量条件只遍历活跃分支；无法证明时保守
        // 遍历全部分支。
        trim_debug_version_branch(stmt);
    }

    void leave_expr(ast::ExprId, const ast::Expr& expr) override {
        note(expr.ref);
    }
    void leave_stmt(ast::StmtId, const ast::Stmt& stmt) override {
        note(stmt.ref);
    }

private:
    // 条件与活跃分支手工遍历后跳过默认子节点顺序。返回 true 表示已处理。
    bool trim_debug_version_branch(const ast::Stmt& stmt) {
        if (release_trim_ == nullptr) return false;
        if (stmt.kind != ast::StmtKind::If &&
            stmt.kind != ast::StmtKind::IfTrue) {
            return false;
        }
        const int value = ast::constant_bool_condition(
            program_, stmt.kids, [this](ast::RefId id) {
                const ast::Ref* ref = ast::ref_at(program_, id);
                return ref != nullptr ? release_trim_->debug_version_status(*ref)
                                      : -1;
            });
        if (value < 0) return false;
        const auto& exprs = program_.arena.expr_children;
        for (std::uint32_t i = 0; i < stmt.kids.count; ++i) {
            const std::size_t index = stmt.kids.begin + i;
            if (index < exprs.size()) visit_expr(exprs[index]);
        }
        const ast::Range& branch = value != 0 ? stmt.kids2 : stmt.kids3;
        const auto& stmts = program_.arena.stmt_children;
        for (std::uint32_t i = 0; i < branch.count; ++i) {
            const std::size_t index = branch.begin + i;
            if (index < stmts.size()) visit_stmt(stmts[index]);
        }
        skip_children();
        return true;
    }

    bool trimmed(ast::RefId id) const {
        if (release_trim_ == nullptr || id == 0) return false;
        const ast::Ref* ref = ast::ref_at(program_, id);
        return ref != nullptr && release_trim_->disabled(*ref);
    }

    void note(ast::RefId id) {
        if (id == 0 || out_ == nullptr) return;
        const ast::Ref* ref = ast::ref_at(program_, id);
        if (ref == nullptr || ref->kind != ast::RefKind::Method ||
            ref->tag == 0) {
            return;
        }
        out_->push_back(ref->tag);
    }

    const ast::Program& program_;
    const ReleaseTrimLookup* release_trim_ = nullptr;
    std::vector<std::uint32_t>* out_ = nullptr;
};


// 在默认裁剪之前扫描模块方法体，记录 caller→callee（0x0D 外部易包）边，
// 并尽量把 caller 映射到消费者侧的声明桩 TAG：静态编译时 CLI 只需检查
// 该 TAG 是否在 LinkPlan 可达集合内，避免“整模块 0x0D 非空就报错”。
// R15-10：模块活性图。R15-9 的 body 闭包扫描与 R15-5 的 M0/D1 活性分析
// 原先各自遍历一遍模块方法/类型/活方法体；这里在 body 闭包扫描时把每个
// 活方法的“调用边 / 类型码 / 声明引用”一次记录下来，merge 阶段的
// prune_dead_module_methods 直接复用，避免第二次全量遍历。
//
// 只有活方法（`live[i] != 0`，即 body 已被闭包解析）具有边区间；未解析
// 方法的 body 为空，没有边需要记录。`ECXX_LAZY_BODY_PARSE/GRAPH=0` 时图
// 为空，各阶段退回自行遍历。
struct ModuleLiveGraph {
    static constexpr std::uint32_t kNoSpan = 0xFFFFFFFFu;
    std::size_t method_count = 0;
    // 按模块方法下标：调用边区间（kNoSpan = 未扫描）。
    std::vector<std::uint32_t> call_begin;
    std::vector<std::uint32_t> call_end;
    std::vector<std::uint32_t> call_tags;  // lib=kLibUser Method/SubPtr TAG
    // 仅 RefKind::Method（0x0D EPK 边扫描口径），与 call_tags 平行。
    std::vector<std::uint32_t> method_begin;
    std::vector<std::uint32_t> method_end;
    std::vector<std::uint32_t> method_tags;
    // 模块方法索引（parse_lazy 一次建立）：TAG → 方法下标、owner → 方法下标。
    // 供私有类闭包复用，避免它再次遍历全部模块方法。
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> by_tag;
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> by_owner;

    bool active() const noexcept { return method_count != 0; }
    bool has_edges(std::size_t index) const noexcept {
        return index < call_begin.size() && call_begin[index] != kNoSpan;
    }
    std::pair<const std::uint32_t*, const std::uint32_t*> calls(
        std::size_t index) const noexcept {
        if (index >= call_begin.size() || call_begin[index] == kNoSpan) {
            return {nullptr, nullptr};
        }
        return {call_tags.data() + call_begin[index],
                call_tags.data() + call_end[index]};
    }
    bool has_method_refs(std::size_t index) const noexcept {
        return index < method_begin.size() &&
               method_begin[index] != kNoSpan;
    }
    std::pair<const std::uint32_t*, const std::uint32_t*> method_refs(
        std::size_t index) const noexcept {
        if (index >= method_begin.size() ||
            method_begin[index] == kNoSpan) {
            return {nullptr, nullptr};
        }
        return {method_tags.data() + method_begin[index],
                method_tags.data() + method_end[index]};
    }
};


// R13-5/P5：`preserved_tags` 是跨模块累积的向量（client 可达数万条），
// 原先每次 skip_inlined_module 都完整复制成 unordered_set，即使绝大多数
// 模块根本没有同名内联命中（client 全部 31 个模块 matched=0）。改为仅在
// 第一次真正需要判断时构建集合。
// R14-7/P2：集合提升为 import 全程共享，每次只增量插入上次之后的 TAG；
// 原实现即便懒构建，也会在每个模块的首个 contains 调用处整体重建一次，
// 31 个模块累计仍是 O(模块数 × 已导入 TAG 数)。
class ImportedTags {
public:
    explicit ImportedTags(const std::vector<std::uint32_t>& tags) : tags_(tags) {}

    bool contains(std::uint32_t tag) const {
        if (inserted_ < tags_.size()) {
            set_.insert(tags_.begin() + static_cast<std::ptrdiff_t>(inserted_),
                        tags_.end());
            inserted_ = tags_.size();
        }
        return set_.find(tag) != set_.end();
    }

private:
    const std::vector<std::uint32_t>& tags_;
    mutable std::unordered_set<std::uint32_t> set_;
    mutable std::size_t inserted_ = 0;
};


// 模块 ast 中各数组的追加起点。
struct ArenaBases {
    std::size_t stmts = 0;
    std::size_t exprs = 0;
    std::size_t refs = 0;
    std::size_t stmt_children = 0;
    std::size_t expr_children = 0;
    std::size_t extras = 0;
    std::size_t cases = 0;
    std::size_t dim_lens = 0;
    std::size_t seg_offsets = 0;
    std::size_t seg1_records = 0;
    std::size_t seg0_extra = 0;
    std::size_t blobs = 0;
};


// 条目事件区（真实模块 0x0A 为空，事件写在条目 unknown28/扩展数据的开头）：
//   [u32 0][u32 count][u32 首对事件号]
//   count × {u32 method_tag; u32 下一对事件号}
// 第二字段是**链上下一对的事件号**，不是本对的事件号：第 0 对的事件号取
// 头部第三字段，第 i 对取第 i-1 对的第二字段，末对第二字段为 0 链尾。
// 实测（多项选择模块.ec 窗口自身条目；ECL `jd-ecl.exe` eform 逐字段相同，
// 见 docs/reference/window-create-begin-event-chain.md）。事件号可为负数
// （超级列表框“左键单击表项”等控件事件）。
// 事件区从 unknown28 起点开始；count>2 时继续写在扩展数据里，因此两段必须
// 拼起来看。调用方在此之前已按值重定位方法 TAG。
struct EntryEventPair {
    std::uint32_t method_tag = 0;
    std::uint32_t event_id = 0;
};


// 菜单条目事件绑定（真实模块 0x0A 为空时的第二条通路）。
// 实测（内存画板 v1.1.ec、单一窗口报关单编辑.ec、纸质委托书模块.ec、
// 批量修改单一窗口提单号.ec）：
//   mid_raw = [u32 方法 TAG][16B 0][u32 条目链接]（部分条目只有 20B，无链接）。
// mid_raw[0] 为 0 表示无事件（父菜单/分隔符）；krnln 菜单只有「被选择」
// 一个事件，事件号恒 0，条目里不另存事件号。末尾 4B 是相邻条目链接，
// 不是事件数据。调用方在此之前已按 method_tag_map 重定位 mid_raw。
struct MenuEventTag {
    std::uint32_t method_tag = 0;
};


struct MergedMethod {
    const ast::Method* source = nullptr;
    std::uint32_t tag = 0;
    // 0 = 平坦程序集（稍后分配 0x09）；非 0 = 类/窗口程序集新 TAG。
    std::uint32_t owner = 0;
    std::string name;
    bool is_public = false;
    Range params;
    Range locals;
    // IDE 声明桩就地填充：不追加新方法，改写消费者已有方法（同 TAG）。
    bool fill_existing = false;
    std::size_t consumer_index = 0;
};


// 声明桩解析结果：某个消费者声明桩唯一对应本模块的某个实现方法。
struct StubTarget {
    std::uint32_t stub_tag = 0;
    std::size_t stub_index = 0;
};


// 私有类方法级别名记录：消费者桩 tag → 模块方法 old tag。第二遍为该
// 模块方法分配克隆 TAG 后再写入 result.tag_map，并把桩标 0x40（空声明，
// 不参与虚分派）。克隆失败（19B/窗口对象/未构造支持库对象）时回退到
// 旧的就地填充。
struct PrivateStubAlias {
    const ast::Method* source = nullptr;
    std::uint32_t stub_tag = 0;
    std::size_t stub_index = 0;
    std::uint32_t module_tag = 0;
    std::uint32_t owner_old = 0;
    bool ctor_dtor = false;
    std::string name;
};


struct MergedType {
    const ast::TypeDecl* source = nullptr;
    std::uint32_t tag = 0;
    std::string name;
    bool is_public = false;
    Range members;
    bool reuse_consumer = false;
};


struct MergedConst {
    const ast::ConstDecl* source = nullptr;
    std::uint32_t tag = 0;
    std::string name;
    bool is_public = false;
    bool reuse_consumer = false;
    // `继续公开` 模块的公开常量：声明 `.ec`/EPK 需要按源 flags（2/18）
    // 再导出（不是导入常量 flags=4）。
    bool reexport = false;
    std::uint32_t source_flags = 0;
};


struct MergedGlobal {
    const ast::VarDecl* source = nullptr;
    std::uint32_t tag = 0;
    std::string name;
    bool is_public = false;
    bool reuse_consumer = false;
};


struct MergedDll {
    const ast::DllDecl* source = nullptr;
    std::uint32_t tag = 0;
    std::string name;
    bool is_public = false;
    Range params;
    bool reuse_consumer = false;
    // C22-5：复用的消费者 DLL 在 consumer.dlls 中的下标（无则 npos）。
    // 消费者声明桩保留原样，但旧版本模块留下的签名类型码可能是悬空
    // 0x41 TAG，需要按本次 type_map 写回。
    std::size_t consumer_index = static_cast<std::size_t>(-1);
};


struct MergedAssembly {
    const ast::Assembly* source = nullptr;
    std::uint32_t tag = 0;
    std::uint32_t base = 0;
    // 0x19 窗口程序集的 attr 是窗口对象 TAG（0x52 空间）。合并后必须换成
    // 消费者 TAG 空间里的新 TAG，否则消费者窗口表与程序集属性对不上。
    std::uint32_t window_object_tag = 0;
    std::string name;
    Range members;
    Range methods;
    // IDE 格式：消费者已声明同名同 TAG 的类/窗口程序集，直接复用。
    bool reuse_consumer = false;
    // IDE 格式下消费者未声明的“模块私有类”：不参与消费者编译单元。
    // 其方法引用按悬空 TAG 降级为空实现（ECL 消费者同样看不到私有类）。
    bool skip = false;
    // 被按需闭包选中的私有类：仍不进入消费者命名空间，成员/类型不做
    // 对外 old→new 映射（避免同名 TAG 误改消费者成员引用）。
    bool private_class = false;
};


// 模块内引用了方法表里不存在的 TAG（旧版模块常见：死代码/跨模块残留）。
// 无法恢复真实实现时，按调用点形状生成显式空实现，保证编译继续。
struct ExternalCallShape {
    std::uint32_t max_args = 0;
    bool receiver = false;
    bool as_expression = false;
};


struct MergedExternalStub {
    std::uint32_t old_tag = 0;
    std::uint32_t tag = 0;
    std::uint32_t owner = 0;
    // 无接收者调用点所在的类（已重映射到消费者类 TAG）。若该悬空 TAG 只在
    // 类方法内以隐式 self 形式调用，stub 挂到同一个类上，codegen 的
    // “类方法调用必须有当前类”才能通过；否则只能退化到独立空类。
    std::uint32_t preferred_owner = 0;
    std::string name;
    ExternalCallShape shape;
    Range params;
};


// 模块私有类（IDE 消费者未声明的 0x49 程序集）按需克隆闭包。
//
// 根集合是消费者 0x0C 声明桩命中的模块方法（fill_existing）。BFS 只扩展
// “已导入的方法”与“私有类方法”两类节点；owner 属于被引用私有类的方法
// 进入 methods，类进入 classes。类的构造/析构、基类、成员/签名里引用的
// 私有类类型一并入队（对象块布局与生命周期需要）。
struct PrivateClassClosure {
    std::unordered_set<std::uint32_t> methods;
    std::unordered_set<std::uint32_t> classes;
};


// R15-5/D1：活方法体/签名实际引用的声明 TAG（常量/类型/DLL/变量）与
// 按名引用（0x500 符号名回绑）。声明克隆循环据此只处理活声明。
struct ModuleLiveDeclarations {
    std::unordered_set<std::uint32_t> types;
    std::unordered_set<std::uint32_t> consts;
    std::unordered_set<std::uint32_t> dlls;
    std::unordered_set<std::uint32_t> vars;
    std::unordered_set<std::string> names;
};


// 批 48（P2）：模块 BFS 的语句/表达式遍历。原实现是 std::function 相互
// 递归（每个节点一次间接调用），这里改成普通成员函数；add_index/add_tag/
// note_ref 一并内联，避免每个引用再来一次回调分配。遍历顺序、调用边记录
// 顺序、release_trim/常量 if 裁剪语义必须与迁移前逐行一致。
struct ModuleBodyWalker {
    ast::Program& module;
    const std::unordered_map<std::uint32_t,
                             std::vector<std::uint32_t>>& by_tag;
    std::size_t count;
    std::vector<std::uint8_t>& queued;
    std::vector<std::uint32_t>& queue;
    std::vector<std::uint32_t>& pending;
    const std::function<void(std::uint32_t)>& note_type;
    const std::function<void(std::uint32_t)>& live_class;
    bool& recording;
    ModuleLiveGraph* graph;
    const ReleaseTrimLookup* release_trim;

    void add_index(std::size_t index) const {
        if (index >= count || queued[index] != 0) return;
        queued[index] = 1;
        queue.push_back(static_cast<std::uint32_t>(index));
        pending.push_back(static_cast<std::uint32_t>(index));
    }
    void add_tag(std::uint32_t tag) const {
        const auto found = by_tag.find(tag);
        if (found == by_tag.end()) return;
        for (const std::uint32_t index : found->second) add_index(index);
    }
    // 模块内方法调用边：LinkPlan 的 DependencyCollector 不区分 lib（0 用户
    // 方法 / 0xFFFE 模块符号都可能承载类方法 TAG），闭包必须同样保守；
    // 只看 lib=kLibUser 会漏掉 `0xFFFE` 形式的类方法调用，导致被调类整类
    // 未解析、LinkPlan 丢失可达方法。
    void note_ref(const ast::Ref* ref) const {
        if (ref == nullptr) return;
        if (ref->kind == ast::RefKind::Type) {
            if (ref->tag != 0) note_type(ref->tag);
            return;
        }
        if (ref->tag != 0 && (ref->tag >> 24) == 0x49u) {
            live_class(ref->tag);
        }
        if (ref->kind == ast::RefKind::Method ||
            ref->kind == ast::RefKind::SubPtr ||
            ref->kind == ast::RefKind::Module) {
            if (ref->tag != 0) {
                if (recording && graph != nullptr) {
                    // 与 collect_method_refs 同口径（lib=kLibUser 的
                    // Method/SubPtr）；EPK 边另按 RefKind::Method 记录。
                    if (ref->lib == kLibUser &&
                        (ref->kind == ast::RefKind::Method ||
                         ref->kind == ast::RefKind::SubPtr)) {
                        graph->call_tags.push_back(ref->tag);
                    }
                    if (ref->kind == ast::RefKind::Method) {
                        graph->method_tags.push_back(ref->tag);
                    }
                }
                add_tag(ref->tag);
            }
        }
    }
    void walk_expr(ast::ExprId id, int depth) const {
        if (id == 0 || depth > 512) return;
        const ast::Expr* expr = ast::expr_at(module, id);
        if (expr == nullptr) return;
        // R17-5b：发布版删除命令整棵子树不产生调用边/类型引用。
        if (release_trim != nullptr && expr->ref != 0) {
            const ast::Ref* ref = ast::ref_at(module, expr->ref);
            if (ref != nullptr && release_trim->disabled(*ref)) return;
        }
        note_ref(ast::ref_at(module, expr->ref));
        if (expr->u32a != 0) note_type(expr->u32a);
        if (expr->u32c != 0) note_type(expr->u32c);
        if (expr->expr_a != 0) walk_expr(expr->expr_a, depth + 1);
        if (expr->expr_b != 0) walk_expr(expr->expr_b, depth + 1);
        ast::for_each_expr_child_node(
            module, *expr, [&](ast::ChildNodeKind, std::uint32_t child) {
                walk_expr(child, depth + 1);
            });
    }
    void walk_stmt(ast::StmtId id, int depth) const {
        if (id == 0 || depth > 512) return;
        const ast::Stmt* stmt = ast::stmt_at(module, id);
        if (stmt == nullptr) return;
        // R17-5b：发布版删除命令整棵子树不产生调用边/类型引用。
        if (release_trim != nullptr && stmt->ref != 0) {
            const ast::Ref* ref = ast::ref_at(module, stmt->ref);
            if (ref != nullptr && release_trim->disabled(*ref)) return;
        }
        // R18-R4/C19-6：可证明常量的 `如果/如果真` 条件只遍历活跃分支
        // （发布版 else、调试版 then）；无法证明时保守遍历全部。
        if (release_trim != nullptr &&
            (stmt->kind == ast::StmtKind::If ||
             stmt->kind == ast::StmtKind::IfTrue)) {
            const int value = ast::constant_bool_condition(
                module, stmt->kids, [&](ast::RefId ref_id) {
                    const ast::Ref* ref = ast::ref_at(module, ref_id);
                    return ref != nullptr
                               ? release_trim->debug_version_status(*ref)
                               : -1;
                });
            if (value >= 0) {
                const auto& exprs = module.arena.expr_children;
                for (std::uint32_t i = 0; i < stmt->kids.count; ++i) {
                    const std::size_t index = stmt->kids.begin + i;
                    if (index < exprs.size()) {
                        walk_expr(exprs[index], depth + 1);
                    }
                }
                const Range& branch =
                    value != 0 ? stmt->kids2 : stmt->kids3;
                const auto& stmts = module.arena.stmt_children;
                for (std::uint32_t i = 0; i < branch.count; ++i) {
                    const std::size_t index = branch.begin + i;
                    if (index < stmts.size()) {
                        walk_stmt(stmts[index], depth + 1);
                    }
                }
                return;
            }
        }
        note_ref(ast::ref_at(module, stmt->ref));
        ast::for_each_stmt_expr_child(*stmt, [&](ast::ExprId child) {
            walk_expr(child, depth + 1);
        });
        ast::for_each_stmt_child_node(
            module, *stmt, [&](ast::ChildNodeKind kind, std::uint32_t child) {
                if (kind == ast::ChildNodeKind::Stmt) {
                    walk_stmt(child, depth + 1);
                } else {
                    walk_expr(child, depth + 1);
                }
            });
    }
};


// ---------- 声明模式（t2e --module-decls） ----------
// 模块工程重建：只把依赖模块的公开接口写成声明桩（19B 空体 + attr 0x80），
// 不克隆任何方法体/私有方法/模块窗口。目标产物对齐 ECL 模块源 `.e`：
//   - 0x0C/0x0F 记录由调用方按 module_spaces 写出；
//   - 方法/类型/常量/DLL 的 TAG 在消费者空间重新分配并保留（bind 不重排）；
//   - 常量按名与工程已有常量合并，避免 DECL_DUPLICATE；
//   - 模块方法体不进入 arena，因此不产生模块侧 RawStmt/未绑定调用。
// 只克隆公开符号：attr&0x8 的方法、flag&0x1 的类型、有名字的常量/全局、
// flag&0x2 的 DLL；类/类型即使私有也登记（签名类型码需要），但私有类方法
// 不生成声明。
struct DeclClassAssembly {
    const ast::Assembly* source = nullptr;
    std::uint32_t tag = 0;
    std::uint32_t base_source = 0;
    std::uint32_t base = 0xFFFFFFFFu;
    std::size_t member_begin = 0;
    std::uint32_t member_count = 0;
};


struct DeclType {
    const ast::TypeDecl* source = nullptr;
    std::uint32_t tag = 0;
    bool visible = false;
    bool reuse_consumer = false;
    std::size_t member_begin = 0;
    std::uint32_t member_count = 0;
};


// 文本工程源行缓存：按 VarDecl/Method/DllDecl 的 SourceLoc 反查声明行。
// parse_txt 在模块导入前解析类型名，模块类型当时只能落成 0；导入后按
// 声明行的类型名把模块公开类/类型补回类型码。`.e` 通路 loc.file_id 通常
// 不是工程内相对路径，读取失败即跳过（`.e` 的类型码走 remap_consumer_type_codes）。
class ProjectSourceLines {
public:
    ProjectSourceLines(const ast::Program& program, std::string_view project_dir)
        : program_(program), project_dir_(project_dir) {}

    std::string line(const ast::SourceLoc& loc) {
        if (loc.file_id == 0 || loc.line == 0) return {};
        auto found = cache_.find(loc.file_id);
        if (found == cache_.end()) {
            found = cache_.emplace(loc.file_id, load(loc.file_id)).first;
        }
        const std::vector<std::string>& lines = found->second;
        if (loc.line > lines.size()) return {};
        return lines[loc.line - 1];
    }

private:
    std::vector<std::string> load(std::uint32_t file_id) {
        std::vector<std::string> lines;
        const std::string relative(ast::string_at(program_, file_id));
        if (relative.empty()) return lines;
        auto bytes = common::read_all(common::path_join(project_dir_, relative));
        if (!bytes.ok()) return lines;
        const std::vector<std::uint8_t>& data = bytes.value();
        std::size_t position = 0;
        if (data.size() >= 3 && data[0] == 0xEF && data[1] == 0xBB &&
            data[2] == 0xBF) {
            position = 3;
        }
        std::string current;
        for (; position < data.size(); ++position) {
            const std::uint8_t byte = data[position];
            if (byte == '\n') {
                lines.push_back(std::move(current));
                current.clear();
            } else if (byte == '\r') {
                if (position + 1 < data.size() && data[position + 1] == '\n') {
                    ++position;
                }
                lines.push_back(std::move(current));
                current.clear();
            } else {
                current.push_back(static_cast<char>(byte));
            }
        }
        if (!current.empty()) lines.push_back(std::move(current));
        return lines;
    }

    const ast::Program& program_;
    std::string project_dir_;
    std::unordered_map<std::uint32_t, std::vector<std::string>> cache_;
};

}  // namespace module_import_detail
}  // namespace ecxx::bind
