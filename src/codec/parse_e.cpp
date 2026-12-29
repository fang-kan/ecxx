#include "codec/parse_e.h"

#include "common/encoding.h"
#include "common/hex.h"
#include "model/module_segment.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ecxx::codec {
namespace {

// .e 输入路径（W9d）：由 CLI 在 parse_e 前设置；仅用于诊断定位。
thread_local std::string g_default_source_path;

// W13c：段 5 解析阶段的稳定诊断码。二进制没有行列，位置用
// `<文件>:seg<段>@<段内偏移>` 表示（作为消息后缀）。
constexpr std::string_view kParseBlockInvalid = "PARSE_BLOCK_INVALID";
constexpr std::string_view kParseLoopTailMissing = "PARSE_LOOP_TAIL_MISSING";
constexpr std::string_view kParseDisguisedCode = "PARSE_DISGUISED_CODE";

using ast::AstBuilder;
using ast::AstArena;
using ast::Case;
using ast::Expr;
using ast::ExprId;
using ast::ExprKind;
using ast::IndexKind;
using ast::LitKind;
using ast::MemberStyle;
using ast::Method;
using ast::MethodExtra;
using ast::NodeExtra;
using ast::Range;
using ast::Ref;
using ast::RefId;
using ast::RefKind;
using ast::Seg1Rec;
using ast::Stmt;
using ast::StmtId;
using ast::StmtKind;
using ast::StringId;

constexpr std::uint16_t kLibUser = 0xFFFEu;
constexpr std::uint16_t kLibDll = 0xFFFDu;
constexpr std::uint16_t kLibEmpty = 0xFFFFu;
constexpr std::uint32_t kMaxNoteLength = 1u << 22;
constexpr std::uint32_t kMaxDepth = 512;

// ---------- 小端读取 ----------

std::uint16_t load_u16(const std::uint8_t* p) {
    return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}

std::uint32_t load_u32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

std::uint64_t load_u64(const std::uint8_t* p) {
    std::uint64_t value = 0;
    for (int i = 7; i >= 0; --i) {
        value = (value << 8) | p[i];
    }
    return value;
}

double load_f64(const std::uint8_t* p) {
    const std::uint64_t bits = load_u64(p);
    double value = 0.0;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

std::uint64_t double_bits(double value) {
    std::uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

std::string hex_byte(std::uint8_t value) {
    return common::format_hex_u32(value, 2, "0x");
}

std::string hex_u32(std::uint32_t value) {
    return common::format_hex_u32(value, 8, "0x");
}

// ---------- 运算符表 ----------

const char* operator_name(std::uint32_t tag) {
    switch (tag) {
        case 15: return "乘";
        case 16: return "除";
        case 17: return "整除";
        case 18: return "取余";
        case 19: return "加";
        case 20: return "减";
        case 21: return "负";
        case 38: return "等于";
        case 39: return "不等于";
        case 40: return "小于";
        case 41: return "大于";
        case 42: return "小于等于";
        case 43: return "大于等于";
        case 44: return "约等于";
        case 45: return "且";
        case 46: return "或";
        case 47: return "取反";
        default: return nullptr;
    }
}

bool is_operator(std::uint32_t tag) { return operator_name(tag) != nullptr; }

bool is_unary(std::uint32_t tag) { return tag == 21 || tag == 47; }

// ---------- 名称表 ----------

struct NameTables {
    std::unordered_map<std::uint32_t, StringId> variables;
    // 全工程数组变量（TAG → 维数，值为 1 表示“数组标志但无维数”）：参数/
    // 局部/全局/程序集成员/类型成员的并集。`3A 21` 链基是否为数组的判定
    // 不能只看本方法局部（B98-R7 只覆盖局部数组）；程序集变量/类成员数组
    // 同样只能下标、不能作成员调用接收者。缺失时会把 `X[M()]` 误读为
    // `X.M()`。无维数的“数组”参数（dims==0、flags bit3 置位）也要计入。
    std::unordered_map<std::uint32_t, std::uint8_t> variable_dims_all;
    std::unordered_map<std::uint32_t, StringId> methods;
    std::unordered_map<std::uint32_t, StringId> constants;
    std::unordered_map<std::uint32_t, StringId> dlls;
    // 0x500 符号名（模块/未整理代码）：方法表/变量表查不到时的名字来源。
    std::unordered_map<std::uint32_t, StringId> symbols;
    std::vector<StringId> libraries;
    // 文本/备注驻留缓存：键指向本次 parse_e 生命周期内稳定的字节
    // （model 字符串或方法段 5 的 span），值为已驻留 StringId。
    // 真实模块的文本字面量/备注重复率极高（client 最大模块 26,966 个文本
    // 仅 6,016 个唯一，15,947 条备注仅 206 个唯一）。StringInterner::intern
    // 每次命中也会构造临时 std::string，GBK 解码还要走两次 Win32 转换；
    // 这里按原始字节先去重，命中时完全跳过解码与临时字符串。
    mutable std::unordered_map<std::string_view, StringId> text_cache;
    // 核心命令无运算符名时的 "core#<tag>" 与 libconst/typeenum 名字缓存。
    mutable std::unordered_map<std::uint32_t, StringId> core_names;
    mutable std::unordered_map<std::uint64_t, StringId> libconst_names;
    mutable std::unordered_map<std::uint64_t, StringId> typeenum_names;
};

// 稳定 string_view 的驻留缓存（键必须活到本次 parse_e 结束）。
StringId intern_cached(const NameTables& names, AstBuilder& builder,
                       std::string_view text) {
    if (text.empty()) return 0;
    auto& cache = names.text_cache;
    const auto found = cache.find(text);
    if (found != cache.end()) return found->second;
    const StringId id = builder.intern(text);
    cache.emplace(text, id);
    return id;
}

// GBK 原始字节 → 去重 → 解码 → 驻留。重复内容命中时跳过 GBK 转换和
// StringInterner 的临时 std::string 构造。
StringId intern_gbk_cached(const NameTables& names, AstBuilder& builder,
                           std::span<const std::uint8_t> bytes) {
    if (bytes.empty()) return 0;
    const std::string_view key(reinterpret_cast<const char*>(bytes.data()),
                               bytes.size());
    auto& cache = names.text_cache;
    const auto found = cache.find(key);
    if (found != cache.end()) return found->second;
    const StringId id = builder.intern(common::gbk_to_utf8_lossy(bytes));
    cache.emplace(key, id);
    return id;
}

// ---------- 段 0/2/3/4 偏移登记 ----------

class OffsetRegistry {
public:
    void load(std::span<const std::uint8_t> bytes) {
        original.clear();
        sorted.clear();
        used.clear();
        const std::size_t count = bytes.size() / 4;
        original.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            original.push_back(load_u32(bytes.data() + i * 4));
        }
        sorted.reserve(count);
        for (std::size_t i = 0; i < original.size(); ++i) {
            sorted.emplace_back(original[i], static_cast<std::uint32_t>(i));
        }
        std::sort(sorted.begin(), sorted.end(),
                  [](const auto& left, const auto& right) {
                      if (left.first != right.first) return left.first < right.first;
                      return left.second < right.second;
                  });
        used.assign(original.size(), 0);
    }

    bool contains(std::uint32_t offset) const {
        const std::size_t index = lower(offset);
        return index < sorted.size() && sorted[index].first == offset;
    }

    bool take(std::uint32_t offset) {
        std::size_t index = lower(offset);
        while (index < sorted.size() && sorted[index].first == offset) {
            const std::uint32_t original_index = sorted[index].second;
            if (used[original_index] == 0) {
                used[original_index] = 1;
                return true;
            }
            ++index;
        }
        return false;
    }

    // 消费 (low, high) 区间内的全部登记，按偏移升序返回。
    void take_between(std::uint32_t low, std::uint32_t high,
                      std::vector<std::uint32_t>& out) {
        std::size_t index = lower(low + 1);
        while (index < sorted.size() && sorted[index].first < high) {
            const std::uint32_t original_index = sorted[index].second;
            if (used[original_index] == 0) {
                used[original_index] = 1;
                out.push_back(sorted[index].first);
            }
            ++index;
        }
    }

    // 大于等于 from 的最小登记偏移；没有返回 kNoOffset。
    std::uint32_t next_at_or_after(std::uint32_t from) const {
        const std::size_t index = lower(from);
        return index < sorted.size() ? sorted[index].first : ast::kNoOffset;
    }

    std::size_t consumed_count() const {
        return static_cast<std::size_t>(
            std::count(used.begin(), used.end(), static_cast<std::uint8_t>(1)));
    }

    std::size_t count() const { return original.size(); }

    const std::vector<std::uint32_t>& offsets() const { return original; }
    const std::vector<std::uint8_t>& used_flags() const { return used; }

private:
    std::size_t lower(std::uint32_t offset) const {
        return static_cast<std::size_t>(
            std::lower_bound(sorted.begin(), sorted.end(), offset,
                             [](const auto& item, std::uint32_t value) {
                                 return item.first < value;
                             }) -
            sorted.begin());
    }

    std::vector<std::uint32_t> original;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> sorted;  // offset, index
    std::vector<std::uint8_t> used;
};

// ---------- 段 1 登记 ----------

class Seg1Registry {
public:
    void load(std::span<const std::uint8_t> bytes) {
        records.clear();
        used.clear();
        const std::size_t count = bytes.size() / 9;
        records.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            const std::uint8_t* p = bytes.data() + i * 9;
            Seg1Rec record;
            record.type = p[0];
            record.start = load_u32(p + 1);
            record.end_plus1 = load_u32(p + 5);
            records.push_back(record);
        }
        used.assign(records.size(), 0);
        order.resize(records.size());
        for (std::size_t i = 0; i < records.size(); ++i) {
            order[i] = static_cast<std::uint32_t>(i);
        }
        std::sort(order.begin(), order.end(), [&](std::uint32_t left,
                                                  std::uint32_t right) {
            if (records[left].start != records[right].start) {
                return records[left].start < records[right].start;
            }
            return left < right;
        });
    }

    // 返回记录序号（1 基）；0 表示未找到。exact 表示起止完全匹配。
    std::uint32_t take(std::uint8_t type, std::uint32_t start,
                       std::uint32_t end_plus1, bool& exact) {
        exact = false;
        auto it = std::lower_bound(
            order.begin(), order.end(), start,
            [&](std::uint32_t index, std::uint32_t value) {
                return records[index].start < value;
            });
        std::uint32_t fallback = 0;
        for (; it != order.end() && records[*it].start == start; ++it) {
            const std::uint32_t index = *it;
            if (used[index] != 0 || records[index].type != type) continue;
            if (records[index].end_plus1 == end_plus1) {
                used[index] = 1;
                exact = true;
                return index + 1;
            }
            if (fallback == 0) fallback = index + 1;
        }
        if (fallback != 0) {
            used[fallback - 1] = 1;
            return fallback;
        }
        return 0;
    }

    std::size_t count() const { return records.size(); }
    std::size_t consumed_count() const {
        return static_cast<std::size_t>(
            std::count(used.begin(), used.end(), static_cast<std::uint8_t>(1)));
    }
    const std::vector<Seg1Rec>& all() const { return records; }
    const std::vector<std::uint8_t>& used_flags() const { return used; }

private:
    std::vector<Seg1Rec> records;
    std::vector<std::uint8_t> used;
    std::vector<std::uint32_t> order;
};

// ---------- 方法解析器 ----------

struct Stop {
    std::uint8_t first = 0;
    std::uint8_t second = 0;  // 0 表示单字节停止串
};

// ECXX_STAGE_TRACE 分段累计（仅调试；默认 nullptr 不做任何计时）。
struct ParsePhaseTotals {
    double registries_ms = 0;
    double body_ms = 0;
    double append_ms = 0;
    double unconsumed_ms = 0;
};

class MethodParser {
public:
    MethodParser(const model::Method& method, ast::Program& program,
                 std::uint32_t method_index, AstBuilder& builder,
                 const NameTables& names, const ParseEOptions& options,
                 ParsePhaseTotals* trace)
        : method_(method),
          program_(program),
          arena_(program.arena),
          builder_(builder),
          names_(names),
          options_(options),
          method_index_(method_index),
          trace_(trace),
          code_(method.sections.data[5].data(), method.sections.data[5].size()) {}

    void parse() {
        const auto phase_start = trace_ == nullptr
                                     ? std::chrono::steady_clock::time_point{}
                                     : std::chrono::steady_clock::now();
        load_registries();
        extra_offsets_begin_ =
            static_cast<std::uint32_t>(arena_.seg0_extra_offsets.size());
        const auto phase_body = trace_ == nullptr
                                    ? phase_start
                                    : std::chrono::steady_clock::now();
        StmtId body = 0;
        if (!code_.empty()) {
            std::vector<StmtId> statements;
            std::uint32_t next = 0;
            int term = -1;
            parse_body(0, nullptr, 0, statements, next, term);
            if (next < code_.size()) {
                const Range raw = builder_.add_blob(code_.subspan(next));
                Stmt raw_stmt;
                raw_stmt.kind = StmtKind::RawStmt;
                raw_stmt.offset = next;
                raw_stmt.kids = raw;
                statements.push_back(builder_.add_stmt(raw_stmt));
                diag(5, next, "方法尾部剩余字节，已生成 RawStmt");
            }
            const Range children =
                builder_.add_stmt_children(std::span<const StmtId>(statements));
            body = make_root_block(children);
        } else {
            body = make_root_block({});
        }
        const auto phase_append = trace_ == nullptr
                                      ? phase_start
                                      : std::chrono::steady_clock::now();
        ast::Method& target = program_.methods[method_index_];
        target.body = body;
        target.extra.code_len = static_cast<std::uint32_t>(code_.size());
        target.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromE);
        target.extra.seg0 = append_offsets(reg0_);
        target.extra.seg1 = append_seg1();
        target.extra.seg2 = append_offsets(reg2_);
        target.extra.seg3 = append_offsets(reg3_);
        target.extra.seg4 = append_offsets(reg4_);
        target.extra.seg0_extra.begin = extra_offsets_begin_;
        target.extra.seg0_extra.count =
            static_cast<std::uint32_t>(arena_.seg0_extra_offsets.size()) -
            extra_offsets_begin_;
        const auto phase_unconsumed = trace_ == nullptr
                                          ? phase_start
                                          : std::chrono::steady_clock::now();
        report_unconsumed();
        if (trace_ != nullptr) {
            const auto phase_end = std::chrono::steady_clock::now();
            const auto ms = [](auto from, auto to) {
                return std::chrono::duration<double, std::milli>(to - from)
                    .count();
            };
            trace_->registries_ms += ms(phase_start, phase_body);
            trace_->body_ms += ms(phase_body, phase_append);
            trace_->append_ms += ms(phase_append, phase_unconsumed);
            trace_->unconsumed_ms += ms(phase_unconsumed, phase_end);
        }
    }

private:
    // ---- 基础 ----

    bool need(std::uint32_t position, std::uint32_t length) {
        if (static_cast<std::uint64_t>(position) + length > code_.size()) {
            return fail(position, "段 5 越界: 需要 " + std::to_string(length) +
                                      " 字节");
        }
        return true;
    }

    bool read_u16(std::uint32_t position, std::uint16_t& value) {
        if (!need(position, 2)) return false;
        value = load_u16(code_.data() + position);
        return true;
    }

    bool read_u32(std::uint32_t position, std::uint32_t& value) {
        if (!need(position, 4)) return false;
        value = load_u32(code_.data() + position);
        return true;
    }

    bool read_f64(std::uint32_t position, double& value) {
        if (!need(position, 8)) return false;
        value = load_f64(code_.data() + position);
        return true;
    }

    bool fail(std::uint32_t offset, std::string message) {
        if (!failed_) {
            failed_ = true;
            error_offset_ = offset;
            error_message_ = std::move(message);
        }
        return false;
    }

    void clear_error() {
        failed_ = false;
        error_offset_ = 0;
        error_message_.clear();
    }

    void diag(std::uint8_t segment, std::uint32_t offset, std::string message) {
        if (!options_.collect_diagnostics) return;
        ast::Diagnostic diagnostic;
        diagnostic.segment = segment;
        diagnostic.offset = offset;
        diagnostic.method = method_index_ + 1;
        diagnostic.message = std::move(message);
        program_.diagnostics.push_back(std::move(diagnostic));
    }

    // W13c：`文件:seg<段>@<偏移>`。.e 无行列信息，用段内偏移定位。
    std::string location_label(std::uint8_t segment,
                               std::uint32_t offset) const {
        std::string text = g_default_source_path.empty()
                               ? std::string("<e>")
                               : g_default_source_path;
        text += ":seg";
        text += std::to_string(segment);
        text += "@";
        text += std::to_string(offset);
        return text;
    }

    void diag_code(std::uint8_t segment, std::uint32_t offset,
                   std::string_view code, std::string message) {
        diag(segment, offset, std::string(code) + ": " + std::move(message) +
                                 " [" + location_label(segment, offset) + "]");
    }

    bool fail_code(std::uint32_t offset, std::string_view code,
                   std::string message) {
        return fail(offset, std::string(code) + ": " + std::move(message));
    }

    bool byte_is(std::uint32_t position, std::uint8_t value) const {
        return position < code_.size() && code_[position] == value;
    }

    // ---- 名称/Ref ----

    StringId intern(std::string_view text) { return builder_.intern(text); }

    StringId intern_text(std::string_view text) {
        return intern_cached(names_, builder_, text);
    }

    StringId intern_gbk(std::span<const std::uint8_t> bytes) {
        return intern_gbk_cached(names_, builder_, bytes);
    }

    // 无运算符名的核心命令：`core#<tag>` 只构造一次。
    StringId core_name(std::uint32_t tag) {
        auto& cache = names_.core_names;
        const auto found = cache.find(tag);
        if (found != cache.end()) return found->second;
        const StringId id = builder_.intern("core#" + std::to_string(tag));
        cache.emplace(tag, id);
        return id;
    }

    StringId libconst_name(std::uint16_t lib, std::uint32_t index) {
        const std::uint64_t key =
            (static_cast<std::uint64_t>(lib) << 32) | index;
        auto& cache = names_.libconst_names;
        const auto found = cache.find(key);
        if (found != cache.end()) return found->second;
        const StringId id = builder_.intern("lib" + std::to_string(lib) +
                                            ".const" + std::to_string(index));
        cache.emplace(key, id);
        return id;
    }

    StringId typeenum_name(std::uint16_t lib, std::uint32_t type_index) {
        const std::uint64_t key =
            (static_cast<std::uint64_t>(lib) << 32) | type_index;
        auto& cache = names_.typeenum_names;
        const auto found = cache.find(key);
        if (found != cache.end()) return found->second;
        const StringId id = builder_.intern("lib" + std::to_string(lib) +
                                            ".type" +
                                            std::to_string(type_index) +
                                            ".enum");
        cache.emplace(key, id);
        return id;
    }

    StringId variable_name(std::uint32_t tag) const {
        const auto found = names_.variables.find(tag);
        return found == names_.variables.end() ? 0 : found->second;
    }

    StringId method_name(std::uint32_t tag) const {
        const auto found = names_.methods.find(tag);
        return found == names_.methods.end() ? 0 : found->second;
    }

    // 0x500 名字回填：只对声明表查不到的 TAG 使用，避免覆盖真实声明名。
    StringId symbol_name(std::uint32_t tag) const {
        const auto found = names_.symbols.find(tag);
        return found == names_.symbols.end() ? 0 : found->second;
    }

    RefId make_call_ref(std::uint16_t lib, std::uint32_t tag, bool expr_hint) {
        Ref ref;
        ref.tag = tag;
        ref.lib = lib;
        ref.bound = 1;
        if (lib == 0) {
            ref.kind = RefKind::Core;
            const char* op = expr_hint ? operator_name(tag) : nullptr;
            ref.name = op != nullptr ? intern_text(op) : core_name(tag);
        } else if (lib == kLibEmpty) {
            ref.kind = RefKind::Core;
            ref.name = intern_text("empty");
        } else if (lib == kLibUser) {
            const StringId declared = method_name(tag);
            if (declared != 0) {
                ref.kind = RefKind::Method;
                ref.name = declared;
            } else if (const StringId symbol = symbol_name(tag); symbol != 0) {
                // 方法表里没有、但 0x500 有名字：模块符号（W22 代码生成前）。
                ref.kind = RefKind::Module;
                ref.name = symbol;
                ref.symbol_named = 1;
            } else {
                ref.kind = (tag >> 24) == 0x04 ? RefKind::Method : RefKind::Module;
            }
        } else if (lib == kLibDll) {
            ref.kind = RefKind::Dll;
            const auto found = names_.dlls.find(tag);
            if (found != names_.dlls.end()) {
                ref.name = found->second;
            } else if (const StringId symbol = symbol_name(tag); symbol != 0) {
                // DLL 声明表里没有、但 0x500 有名字（旧 DLL TAG）：
                // 回填符号名供 exe/check 按名回绑到现行声明（与常量/方法同口径）。
                ref.name = symbol;
                ref.symbol_named = 1;
            } else {
                ref.name = intern("dll#" + std::to_string(tag));
            }
        } else if (lib != 0 && lib < names_.libraries.size()) {
            ref.kind = RefKind::Lib;
            ref.name = names_.libraries[lib];
        } else {
            ref.kind = RefKind::Lib;
            ref.name = intern("lib" + std::to_string(lib) + "#" +
                              std::to_string(tag));
        }
        return builder_.add_ref(ref);
    }

    RefId make_variable_ref(std::uint32_t tag) {
        Ref ref;
        ref.tag = tag;
        ref.lib = 0;
        ref.bound = 1;
        ref.kind = RefKind::Variable;
        ref.name = variable_name(tag);
        if (ref.name == 0) {
            ref.name = symbol_name(tag);
            if (ref.name != 0) ref.symbol_named = 1;
        }
        return builder_.add_ref(ref);
    }

    RefId make_member_ref(std::uint32_t tag) {
        Ref ref;
        ref.tag = tag;
        ref.lib = 0;
        ref.bound = 1;
        ref.kind = RefKind::Member;
        ref.name = variable_name(tag);
        if (ref.name == 0) {
            ref.name = symbol_name(tag);
            if (ref.name != 0) ref.symbol_named = 1;
        }
        return builder_.add_ref(ref);
    }

    RefId make_constant_ref(std::uint32_t tag) {
        Ref ref;
        ref.tag = tag;
        ref.lib = 0;
        ref.bound = 1;
        ref.kind = RefKind::Constant;
        const auto found = names_.constants.find(tag);
        ref.name = found == names_.constants.end() ? 0 : found->second;
        if (ref.name == 0) {
            ref.name = symbol_name(tag);
            if (ref.name != 0) ref.symbol_named = 1;
        }
        return builder_.add_ref(ref);
    }

    RefId make_subptr_ref(std::uint32_t tag) {
        Ref ref;
        ref.tag = tag;
        ref.lib = kLibUser;
        ref.bound = 1;
        ref.kind = RefKind::SubPtr;
        ref.name = method_name(tag);
        if (ref.name == 0) {
            ref.name = symbol_name(tag);
            if (ref.name != 0) ref.symbol_named = 1;
        }
        return builder_.add_ref(ref);
    }

    RefId make_libconst_ref(std::uint32_t code, std::uint16_t& lib,
                            std::uint32_t& index) {
        lib = static_cast<std::uint16_t>((code & 0xFFFF) - 1);
        index = ((code >> 16) & 0xFFFF) - 1;
        Ref ref;
        ref.tag = code;
        ref.lib = lib;
        ref.bound = 1;
        ref.kind = RefKind::LibConst;
        if (options_.fill_names) {
            ref.name = libconst_name(lib, index);
        }
        return builder_.add_ref(ref);
    }

    RefId make_typeenum_ref(std::uint32_t code, std::uint16_t& lib,
                            std::uint32_t& type_index, std::uint32_t& element) {
        lib = static_cast<std::uint16_t>(((code >> 16) & 0xFFFF) - 1);
        type_index = (code & 0xFFFF) - 1;
        Ref ref;
        ref.tag = code;
        ref.lib = lib;
        ref.bound = 1;
        ref.kind = RefKind::TypeEnum;
        if (options_.fill_names) {
            ref.name = typeenum_name(lib, type_index);
        }
        return builder_.add_ref(ref);
    }

    // 接收者值 = `38 <根变量TAG> chain* 37`：链根可以是 RefExpr 之外的
    // Member/Index（`arr[i].方法()`、`a.b.方法()`）。普通实参的链根是
    // `1D`，因此“链根裸 38”足以区分接收者形态。
    //
    // 链调用结果作接收者：`o.读属性(x).取字节集()` 的 ECL 形态是
    //   `21 取字节集 <无 36> 38 0500FFFE 3A 21 读属性 <args> 01 37 16 01`
    // （外层调用的首实参就是 `38 … 3A 21 … 37` 链调用，链根仍裸 38）。
    // 该首实参必须识别为接收者，否则 parse_e 退回平铺调用、bind 报
    // ECL_10029。ECL 1.2.5.7 实测可编译（tmp/c104b1_ecl，ObjGetProperty →
    // VariantGetBin），见 docs/reference/c104b1-chain-receiver.md。
    // 只认 ChainMember（`38 base 3A 21 …`）：普通 `21 … 01` 调用表达式
    // 不是接收者形态（`f().m()` 仍走专用诊断）。
    bool is_bare_receiver(ExprId id) const {
        const Expr* expr = ast::expr_at(program_, id);
        while (expr != nullptr) {
            if (expr->kind == ExprKind::RefExpr) {
                return expr->source == 0x38;
            }
            if (expr->kind == ExprKind::CallExpr) {
                const NodeExtra* extra =
                    ast::extra_at(program_, expr->extra);
                if (extra == nullptr ||
                    static_cast<ast::CallKind>(extra->call_kind) !=
                        ast::CallKind::ChainMember) {
                    return false;
                }
                expr = ast::expr_at(program_, expr->expr_a);
                continue;
            }
            if (expr->kind != ExprKind::Member &&
                expr->kind != ExprKind::Index) {
                return false;
            }
            expr = ast::expr_at(program_, expr->expr_a);
        }
        return false;
    }

    // 链基是具体对象（裸 38 根的 Ref/Member/Index 链，且不是隐式 self 占位
    // 0x0500FFFE）：`38 <对象> 3A 21 <命令>` 的链基就是成员命令接收者。
    bool is_concrete_chain_base(ExprId id) const {
        const Expr* expr = ast::expr_at(program_, id);
        if (expr == nullptr) return false;
        if (expr->kind == ExprKind::RefExpr) {
            const Ref* ref = ast::ref_at(program_, expr->ref);
            if (ref != nullptr && ref->tag == 0x0500FFFEu) return false;
        }
        return is_bare_receiver(id);
    }

    // ---- 备注 ----

    bool parse_note(std::uint32_t position, std::uint32_t& next,
                    StringId& text, Range& raw) {
        std::uint32_t length = 0;
        if (!read_u32(position, length)) return false;
        if (length > kMaxNoteLength) {
            return fail(position, "备注长度异常: " + std::to_string(length));
        }
        if (!need(position + 4, length)) return false;
        const auto bytes = code_.subspan(position + 4, length);
        raw = builder_.add_blob(bytes);
        if (length != 0) {
            std::span<const std::uint8_t> content = bytes;
            if (content.back() == 0) content = content.first(content.size() - 1);
            text = intern_gbk(content);
        } else {
            text = 0;
        }
        next = position + 4 + length;
        return true;
    }

    // ---- 参数表 ----

    bool parse_args(std::uint32_t position, bool& had_sep,
                    std::vector<ExprId>& args, std::uint32_t& next) {
        had_sep = false;
        std::uint32_t p = position;
        if (p < code_.size() && code_[p] == 0x36) {
            had_sep = true;
            ++p;
        }
        while (p < code_.size() && code_[p] != 0x01) {
            ExprId expr = 0;
            std::uint32_t q = p;
            if (!parse_value(p, expr, q)) return false;
            args.push_back(expr);
            p = q;
        }
        if (p >= code_.size()) {
            return fail(p, "参数表缺少终止符 01");
        }
        next = p + 1;
        return true;
    }

    Range add_expr_range(const std::vector<ExprId>& args) {
        return builder_.add_expr_children(std::span<const ExprId>(args));
    }

    Range add_stmt_range(const std::vector<StmtId>& statements) {
        return builder_.add_stmt_children(std::span<const StmtId>(statements));
    }

    Range add_header(std::uint32_t position, std::uint32_t length) {
        return builder_.add_blob(code_.subspan(position, length));
    }

    // ---- 值 ----

    // `21 … 01` 表达式调用结果后的成员链：`39 <TAG> <类型码> … 37`。
    // 只有在链尾存在 37 时才按链解析，避免把“下一个实参恰为独立 39”
    // 误并进当前值。
    bool parse_call_result_chain(ExprId& out, std::uint32_t& next) {
        std::uint32_t q = next;
        while (q < code_.size() && code_[q] == 0x39) q += 9;
        if (q == next || q >= code_.size() || code_[q] != 0x37) return true;
        std::uint32_t p = next;
        ExprId base = out;
        while (p < code_.size() && code_[p] == 0x39) {
            std::uint32_t tag = 0;
            std::uint32_t type_code = 0;
            if (!read_u32(p + 1, tag) || !read_u32(p + 5, type_code)) {
                return false;
            }
            Expr member;
            member.kind = ExprKind::Member;
            member.offset = p;
            member.expr_a = base;
            member.ref = make_member_ref(tag);
            member.u32a = type_code;
            base = builder_.add_expr(member);
            p += 9;
        }
        if (p < code_.size() && code_[p] == 0x37) ++p;
        out = base;
        next = p;
        return true;
    }

    bool parse_value(std::uint32_t position, ExprId& out, std::uint32_t& next) {
        if (depth_ >= kMaxDepth) {
            diag(5, position, "值递归深度超限，已生成 RawExpr");
            return make_raw_expr(position, out, next);
        }
        if (!need(position, 1)) return false;
        ++depth_;
        const std::uint8_t first = code_[position];
        bool ok = false;
        switch (first) {
            case 0x16: ok = parse_literal_empty(position, out, next); break;
            case 0x17: ok = parse_literal_double(position, out, next); break;
            case 0x18: ok = parse_literal_bool(position, out, next); break;
            case 0x19: ok = parse_literal_date(position, out, next); break;
            case 0x1A: ok = parse_literal_text(position, out, next); break;
            case 0x1B: ok = parse_literal_const(position, out, next); break;
            case 0x1C: ok = parse_literal_libconst(position, out, next); break;
            case 0x1D:
            case 0x38: ok = parse_variable(position, out, next); break;
            case 0x1E: ok = parse_literal_subptr(position, out, next); break;
            case 0x1F: ok = parse_array_literal(position, out, next); break;
            case 0x21: {
                bool receiver_form = false;
                bool had_sep = false;
                ok = parse_call_expr(position, false, out, next, receiver_form,
                                     had_sep);
                // `调用().成员`：ECL 对表达式调用结果继续链式取成员时，
                // 21 实参表以 01 结束后紧跟 39 链项，链尾可选 37：
                //   `21 … 36 01 39 <成员TAG> <类型码> 37`
                // （实样：国家单一窗口类::SetCardStatus 的
                //   `json.置文本 (“Session”, getSession ().oriJson)`）。
                if (ok) ok = parse_call_result_chain(out, next);
                break;
            }
            case 0x23: ok = parse_literal_typeenum(position, out, next); break;
            case 0x39: ok = parse_standalone_member(position, out, next); break;
            case 0x3A: {
                bool terminated = false;
                ok = parse_index_like(position, 0, out, next, terminated);
                break;
            }
            case 0x01:
            case 0x20:
            case 0x36:
            case 0x37:
            case 0x3B:
                ok = fail(position, "结构字节 " + hex_byte(first) +
                                        " 出现在值位置");
                break;
            default:
                diag(5, position, "未知值字节 " + hex_byte(first) +
                                      "，已生成 RawExpr");
                ok = make_raw_expr(position, out, next);
                break;
        }
        --depth_;
        return ok;
    }

    bool make_raw_expr(std::uint32_t position, ExprId& out,
                       std::uint32_t& next) {
        if (!need(position, 1)) return false;
        Expr expr;
        expr.kind = ExprKind::RawExpr;
        expr.offset = position;
        expr.kids = builder_.add_blob(code_.subspan(position, 1));
        out = builder_.add_expr(expr);
        next = position + 1;
        return true;
    }

    bool parse_literal_empty(std::uint32_t position, ExprId& out,
                             std::uint32_t& next) {
        Expr expr;
        expr.kind = ExprKind::Literal;
        expr.lit_kind = static_cast<std::uint8_t>(LitKind::Empty);
        expr.offset = position;
        out = builder_.add_expr(expr);
        next = position + 1;
        return true;
    }

    bool parse_literal_double(std::uint32_t position, ExprId& out,
                              std::uint32_t& next) {
        double value = 0.0;
        if (!read_f64(position + 1, value)) return false;
        Expr expr;
        expr.kind = ExprKind::Literal;
        expr.lit_kind = static_cast<std::uint8_t>(LitKind::Double);
        expr.offset = position;
        expr.value = double_bits(value);
        out = builder_.add_expr(expr);
        next = position + 9;
        return true;
    }

    bool parse_literal_date(std::uint32_t position, ExprId& out,
                            std::uint32_t& next) {
        double value = 0.0;
        if (!read_f64(position + 1, value)) return false;
        Expr expr;
        expr.kind = ExprKind::Literal;
        expr.lit_kind = static_cast<std::uint8_t>(LitKind::Date);
        expr.offset = position;
        expr.value = double_bits(value);
        out = builder_.add_expr(expr);
        next = position + 9;
        return true;
    }

    bool parse_literal_bool(std::uint32_t position, ExprId& out,
                            std::uint32_t& next) {
        std::uint16_t value = 0;
        if (!read_u16(position + 1, value)) return false;
        Expr expr;
        expr.kind = ExprKind::Literal;
        expr.lit_kind = static_cast<std::uint8_t>(LitKind::Bool);
        expr.offset = position;
        expr.value = value;
        out = builder_.add_expr(expr);
        next = position + 3;
        return true;
    }

    bool parse_literal_text(std::uint32_t position, ExprId& out,
                            std::uint32_t& next) {
        std::uint32_t length = 0;
        if (!read_u32(position + 1, length)) return false;
        if (length > kMaxNoteLength) {
            return fail(position, "文本常量长度异常: " + std::to_string(length));
        }
        if (!need(position + 5, length)) return false;
        const auto bytes = code_.subspan(position + 5, length);
        Expr expr;
        expr.kind = ExprKind::Literal;
        expr.lit_kind = static_cast<std::uint8_t>(LitKind::Text);
        expr.offset = position;
        expr.kids = builder_.add_blob(bytes);
        if (length != 0) {
            std::span<const std::uint8_t> content = bytes;
            if (content.back() == 0) content = content.first(content.size() - 1);
            expr.text = intern_gbk(content);
        }
        out = builder_.add_expr(expr);
        next = position + 5 + length;
        return true;
    }

    bool parse_literal_const(std::uint32_t position, ExprId& out,
                             std::uint32_t& next) {
        std::uint32_t tag = 0;
        if (!read_u32(position + 1, tag)) return false;
        reg4_.take(position);
        Expr expr;
        expr.kind = ExprKind::Literal;
        expr.lit_kind = static_cast<std::uint8_t>(LitKind::Const);
        expr.offset = position;
        expr.ref = make_constant_ref(tag);
        out = builder_.add_expr(expr);
        next = position + 5;
        return true;
    }

    bool parse_literal_libconst(std::uint32_t position, ExprId& out,
                                std::uint32_t& next) {
        std::uint32_t code = 0;
        if (!read_u32(position + 1, code)) return false;
        Expr expr;
        expr.kind = ExprKind::Literal;
        expr.lit_kind = static_cast<std::uint8_t>(LitKind::LibConst);
        expr.offset = position;
        std::uint16_t lib = 0;
        std::uint32_t index = 0;
        expr.ref = make_libconst_ref(code, lib, index);
        expr.u32b = index;
        out = builder_.add_expr(expr);
        next = position + 5;
        return true;
    }

    bool parse_literal_subptr(std::uint32_t position, ExprId& out,
                              std::uint32_t& next) {
        std::uint32_t tag = 0;
        if (!read_u32(position + 1, tag)) return false;
        reg2_.take(position);
        Expr expr;
        expr.kind = ExprKind::Literal;
        expr.lit_kind = static_cast<std::uint8_t>(LitKind::SubPtr);
        expr.offset = position;
        expr.ref = make_subptr_ref(tag);
        out = builder_.add_expr(expr);
        next = position + 5;
        return true;
    }

    bool parse_literal_typeenum(std::uint32_t position, ExprId& out,
                                std::uint32_t& next) {
        std::uint32_t code = 0;
        std::uint16_t lo = 0;
        std::uint16_t hi = 0;
        if (!read_u32(position + 1, code) ||
            !read_u16(position + 5, lo) || !read_u16(position + 7, hi)) {
            return false;
        }
        Expr expr;
        expr.kind = ExprKind::Literal;
        expr.lit_kind = static_cast<std::uint8_t>(LitKind::TypeEnum);
        expr.offset = position;
        std::uint16_t lib = 0;
        std::uint32_t type_index = 0;
        std::uint32_t raw_element =
            (static_cast<std::uint32_t>(hi) << 16) | lo;
        expr.ref = make_typeenum_ref(code, lib, type_index, raw_element);
        expr.u32b = type_index;
        // R23-4：u32c 保存 0x23 的**原始**元素字段（0=缺省，非 0 为 1 基）。
        // 旧实现把 raw 0/1 都归一成 0，emit_e 又按“0 不 +1”写回，导致
        // raw=1（元素 0）被写成 0（other.e emit-e 非字节回环）。codegen 在
        // resolve_type_enum_value 里把非 0 值减 1 还原为 0 基元素下标。
        expr.u32c = raw_element;
        out = builder_.add_expr(expr);
        next = position + 9;
        return true;
    }

    bool parse_array_literal(std::uint32_t position, ExprId& out,
                             std::uint32_t& next) {
        std::uint32_t p = position + 1;
        std::vector<ExprId> elements;
        while (p < code_.size() && code_[p] != 0x20 && code_[p] != 0x01) {
            ExprId element = 0;
            std::uint32_t q = p;
            if (!parse_value(p, element, q)) return false;
            elements.push_back(element);
            p = q;
        }
        if (p >= code_.size()) {
            return fail(position, "数组字面量缺少 20/01 终止符");
        }
        const std::uint8_t close = code_[p];
        ++p;
        Expr expr;
        expr.kind = ExprKind::Array;
        expr.offset = position;
        expr.kids = add_expr_range(elements);
        expr.u8a = close;
        expr.u8b = static_cast<std::uint8_t>(ast::ArrayHint::Unknown);
        out = builder_.add_expr(expr);
        next = p;
        return true;
    }

    // 变量值：1D/38 后接 TAG 与链，37 结束。
    bool parse_variable(std::uint32_t position, ExprId& out,
                        std::uint32_t& next) {
        const std::uint32_t start = position;
        const std::uint8_t prefix = code_[position];
        std::uint32_t p = position;
        if (prefix == 0x1D) {
            reg3_.take(p);
            ++p;
        }
        if (!need(p, 1) || code_[p] != 0x38) {
            return fail(start, "变量引用缺少 38");
        }
        ++p;
        std::uint32_t tag = 0;
        if (!read_u32(p, tag)) return false;
        p += 4;
        Expr base;
        base.kind = ExprKind::RefExpr;
        base.offset = start;
        base.source = prefix;
        base.ref = make_variable_ref(tag);
        const ExprId base_id = builder_.add_expr(base);
        if (!parse_chain(p, base_id, out, next)) return false;
        if (next == 0 || code_[next - 1] != 0x37) {
            return fail(next, "变量链缺少终止符 37");
        }
        return true;
    }

    bool parse_chain(std::uint32_t position, ExprId base, ExprId& out,
                     std::uint32_t& next) {
        std::uint32_t p = position;
        while (true) {
            if (p >= code_.size()) return fail(p, "变量链越界");
            const std::uint8_t first = code_[p];
            if (first == 0x37) {
                out = base;
                next = p + 1;
                return true;
            }
            if (first == 0x01) {
                out = base;
                next = p;
                return true;
            }
            if (first == 0x39) {
                std::uint32_t tag = 0;
                std::uint32_t type_code = 0;
                if (!read_u32(p + 1, tag) || !read_u32(p + 5, type_code)) {
                    return false;
                }
                Expr member;
                member.kind = ExprKind::Member;
                member.offset = p;
                member.expr_a = base;
                member.ref = make_member_ref(tag);
                member.u32a = type_code;
                base = builder_.add_expr(member);
                p += 9;
                continue;
            }
            if (first == 0x3A) {
                ExprId item = 0;
                std::uint32_t q = p;
                bool terminated = false;
                if (!parse_index_like(p, base, item, q, terminated)) return false;
                base = item;
                if (terminated) {
                    out = base;
                    next = q;
                    return true;
                }
                p = q;
                continue;
            }
            return fail(p, "变量链终止字节非法: " + hex_byte(first));
        }
    }

    bool parse_standalone_member(std::uint32_t position, ExprId& out,
                                 std::uint32_t& next) {
        std::uint32_t tag = 0;
        std::uint32_t type_code = 0;
        if (!read_u32(position + 1, tag) ||
            !read_u32(position + 5, type_code)) {
            return false;
        }
        Expr member;
        member.kind = ExprKind::Member;
        member.offset = position;
        member.expr_a = 0;
        member.ref = make_member_ref(tag);
        member.u32a = type_code;
        out = builder_.add_expr(member);
        next = position + 9;
        return true;
    }

    // 本方法参数/局部变量是否为数组。数组标志有两处：flags bit3（声明为
    // “数组”但无维数时 dims==0）与 type bit 0x20000000（参考数组），
    // 与 bind 的数组判定口径一致（bind_check.cpp 的 is_array）。非本方法
    // 变量返回 false。
    bool variable_is_array(std::uint32_t tag) const {
        const auto is_array = [](const model::Variable& var) {
            return var.dims != 0 || (var.flags & 8u) != 0 ||
                   (var.type_code & 0x20000000u) != 0;
        };
        for (const model::Variable& parameter : method_.params.vars) {
            if (parameter.tag == tag) return is_array(parameter);
        }
        for (const model::Variable& local : method_.locals.vars) {
            if (local.tag == tag) return is_array(local);
        }
        return false;
    }

    // 任意声明变量（局部/参数/全局/程序集成员/类型成员）是否为数组。
    // 先查本方法模型（解析期已存在），再查全工程数组变量表。
    bool declared_is_array(std::uint32_t tag) const {
        if (variable_is_array(tag)) return true;
        return names_.variable_dims_all.find(tag) !=
               names_.variable_dims_all.end();
    }

    bool is_method_variable(std::uint32_t tag) const {
        for (const model::Variable& parameter : method_.params.vars) {
            if (parameter.tag == tag) return true;
        }
        for (const model::Variable& local : method_.locals.vars) {
            if (local.tag == tag) return true;
        }
        return false;
    }

    // `3A 21` 链基是否为数组变量。数组只能下标，不能作为成员调用接收者：
    // ECL 对 `X[M(a,b)]` 与 `X.M(a,b)` 使用同一字节形态 `38 X 3A 21 <M> …`，
    // 仅靠段 2 无法区分（两者都登记 21 位置）。数组基 + 段 3 未登记
    // 成员写法时按下标调用解释（B98-R7：模块方法 0x042271BB 的
    // `局部数组[自由函数(…)] = 值`）。见 docs/reference/b98-real-project-blockers.md §8。
    bool chain_base_is_array(ExprId base) const {
        const ast::Expr* expr = ast::expr_at(program_, base);
        if (expr == nullptr) return false;
        // 只有“整个链基就是数组变量/成员数组”才强制下标解释。
        // 注意 `arr[i]`（Index 基）是元素，不是数组本身：`arr[i].m()`
        // 是合法成员调用，不能因根变量是数组就把外层 `3A 21` 当下标。
        // 多维下标 `arr[i][j]` 由连续的 `3A` 自然递归解析，无需在此展开。
        if (expr->kind == ExprKind::RefExpr) {
            const ast::Ref* ref = ast::ref_at(program_, expr->ref);
            if (ref == nullptr || ref->kind != ast::RefKind::Variable) {
                return false;
            }
            return declared_is_array(ref->tag);
        }
        if (expr->kind == ExprKind::Member) {
            const ast::Ref* ref = ast::ref_at(program_, expr->ref);
            return ref != nullptr && declared_is_array(ref->tag);
        }
        return false;
    }

    // 3A：常量下标 / 下标表达式 / 3A 21 链调用或下标调用。
    bool parse_index_like(std::uint32_t position, ExprId base, ExprId& out,
                          std::uint32_t& next, bool& terminated) {
        const std::uint32_t start = position;
        std::uint32_t p = position + 1;
        if (!need(p, 1)) return false;
        const std::uint8_t second = code_[p];
        terminated = false;
        if (second == 0x3B) {
            std::uint32_t constant_index = 0;
            if (!read_u32(p + 1, constant_index)) return false;
            p += 5;
            const bool trailing = p < code_.size() && code_[p] == 0x37;
            if (trailing) ++p;
            Expr index;
            index.kind = ExprKind::Index;
            index.offset = start;
            index.expr_a = base;
            index.u8a = static_cast<std::uint8_t>(IndexKind::Const);
            index.u32a = constant_index;
            index.u8b = trailing ? 1 : 0;
            out = builder_.add_expr(index);
            next = p;
            terminated = trailing;
            return true;
        }
        if (second == 0x21) {
            // 21 首字节相对 3A 为 +1；段 2 的用户链登记也在此处。
            ExprId call = 0;
            std::uint32_t q = p;
            bool receiver_form = false;
            bool had_sep = false;
            if (!parse_call_expr(p, true, call, q, receiver_form, had_sep)) {
                return false;
            }
            // 数组基（变量/成员数组）不可能作成员调用接收者，`3A 21`
            // 只能是 `数组[调用结果]` 下标。这个判定优先于段 2/3 与
            // 接收者形态：`X[obj.m()]` 的下标表达式本身可能是点号成员
            // 调用并登记段 3，若不优先按下标解释，会把 `X[obj.m()]`
            // 误读成 `X.m(obj)`（回编 10041/10044）。
            const bool force_index = chain_base_is_array(base);
            const bool is_member =
                !force_index && (receiver_form || reg2_.contains(p));
            Expr* call_expr = ast::expr_at(program_, call);
            if (is_member) {
                if (call_expr != nullptr) {
                    call_expr->expr_a = base;
                    NodeExtra* extra =
                        call_expr->extra != 0
                            ? &arena_.extras[call_expr->extra - 1]
                            : nullptr;
                    if (extra != nullptr) {
                        extra->call_kind =
                            static_cast<std::uint8_t>(ast::CallKind::ChainMember);
                    }
                }
                out = call;
                next = q;
                return true;
            }
            if (call_expr != nullptr) {
                const ast::Ref* callee = ast::ref_at(program_, call_expr->ref);
                const bool operator_shape =
                    callee != nullptr && callee->lib == 0 &&
                    is_operator(callee->tag) &&
                    call_expr->kids.count ==
                        (is_unary(callee->tag) ? 1u : 2u);
                // `38 <真实接收者> 3A 21 <库命令> args`：链根是具体对象的
                // 成员命令调用（ecxx t2e 对模块克隆体发射的形态）。链基就是
                // 接收者，实参表只含显式参数；与占位基（0x0500FFFE，接收者
                // 在实参表首位）不同，不能走 ChainIndex（会丢接收者）。
                // ECL 侧的合法形态见 docs/reference/c104b1-chain-receiver.md。
                if (!operator_shape && !force_index &&
                    is_concrete_chain_base(base)) {
                    call_expr->expr_a = base;
                    if (NodeExtra* chain_extra =
                            call_expr->extra != 0
                                ? &arena_.extras[call_expr->extra - 1]
                                : nullptr;
                        chain_extra != nullptr) {
                        chain_extra->call_kind = static_cast<std::uint8_t>(
                            ast::CallKind::ChainMember);
                    }
                    out = call;
                    next = q;
                    return true;
                }
                if (operator_shape) {
                    call_expr->kind = is_unary(callee->tag)
                                          ? ExprKind::Unary
                                          : ExprKind::Binary;
                    call_expr->u16a =
                        static_cast<std::uint16_t>(callee->tag);
                }
                NodeExtra* extra =
                    call_expr->extra != 0
                        ? &arena_.extras[call_expr->extra - 1]
                        : nullptr;
                if (extra != nullptr) {
                    // 下标表达式本身是接收者形态调用时（`X[obj.m()]`），
                    // 保持 ReceiverExpr：接收者在 expr_a 且仍在 kids[0]，
                    // bind 按 receiver_in_args 扣减实参数；写成 ChainIndex
                    // 会把接收者重复算作显式实参（回编 10041）。
                    extra->call_kind = static_cast<std::uint8_t>(
                        receiver_form ? ast::CallKind::ReceiverExpr
                                      : ast::CallKind::ChainIndex);
                }
            }
            Expr index;
            index.kind = ExprKind::Index;
            index.offset = start;
            index.expr_a = base;
            index.expr_b = call;
            index.u8a = static_cast<std::uint8_t>(IndexKind::Call);
            out = builder_.add_expr(index);
            next = q;
            return true;
        }
        ExprId index_expr = 0;
        std::uint32_t q = p;
        if (!parse_value(p, index_expr, q)) return false;
        const bool trailing = q < code_.size() && code_[q] == 0x37;
        if (trailing) ++q;
        Expr index;
        index.kind = ExprKind::Index;
        index.offset = start;
        index.expr_a = base;
        index.expr_b = index_expr;
        index.u8a = static_cast<std::uint8_t>(IndexKind::Expr);
        index.u8b = trailing ? 1 : 0;
        out = builder_.add_expr(index);
        next = q;
        terminated = trailing;
        return true;
    }

    // 21 / 3A 21 调用表达式。chain=true 时接收者由链 base 提供。
    bool parse_call_expr(std::uint32_t position, bool chain, ExprId& out,
                         std::uint32_t& next, bool& receiver_form,
                         bool& had_sep) {
        if (!need(position, 17)) return false;
        const std::uint32_t tag = load_u32(code_.data() + position + 1);
        const std::uint16_t lib = load_u16(code_.data() + position + 5);
        const Range header = add_header(position, 17);
        std::uint32_t p = position + 17;
        std::vector<ExprId> args;
        if (!parse_args(p, had_sep, args, p)) return false;
        receiver_form = !args.empty() && is_bare_receiver(args[0]);
        if (!receiver_form && had_sep && !args.empty()) {
            // 旧版 ecxx t2e 对模块克隆体在链式接收者前多写了一个 36：
            // `21 取字节集 36 38 <对象> 3A 21 读属性 36 …`。ECL 自己的形态
            // 没有该 36（`21 取字节集 38 0500FFFE 3A 21 读属性 38 <对象> 37 …`），
            // 但两种字节的接收者语义一致：首实参链调用 `38 <对象> 3A 21 …`
            // 的具体链基就是接收者。这里按接收者形态解释以兼容旧产物，
            // 不改变 ECL 形态的解析（ECL 形态无 36，走上面的分支）。
            // 见 docs/reference/c104b1-chain-receiver.md。
            const Expr* first = ast::expr_at(program_, args[0]);
            if (first != nullptr && first->kind == ExprKind::CallExpr) {
                const NodeExtra* first_extra =
                    ast::extra_at(program_, first->extra);
                receiver_form =
                    first_extra != nullptr &&
                    static_cast<ast::CallKind>(first_extra->call_kind) ==
                        ast::CallKind::ChainMember &&
                    is_concrete_chain_base(first->expr_a);
            }
        }
        // 用户方法/DLL 的接收者形态参数表不带 36（emit_e 对 ReceiverExpr
        // 关闭 sep），普通 flat 调用（含零参）统一以 36 开头。因此“无 36
        // 且有实参”对用户方法/DLL 只可能是接收者形态，首实参即接收者。
        // 复杂接收者（`取文本(表_元素(...))`）没有裸 38 标记，
        // is_bare_receiver 返回 false，旧逻辑会把接收者当普通实参并丢
        // 接收者语义（回编 10002/10044）。
        // 库/核心命令不套用此规则：`f().命令()`（组件返回值作库成员命令
        // 接收者）需保持 receiver=0，交由 bind 报 ECL_CHAIN_RECEIVER（ECL
        // 该形态编译挂起/-9，见 component-return-remaining.md §5）。
        if (!receiver_form && !had_sep && !args.empty() &&
            (lib == kLibUser || lib == kLibDll)) {
            receiver_form = true;
        }
        const MemberStyle style =
            reg3_.take(position) ? MemberStyle::Dot : MemberStyle::Flat;
        if (lib == kLibUser || lib == kLibDll) reg2_.take(position);
        const RefId ref = make_call_ref(lib, tag, true);

        NodeExtra extra;
        extra.header_raw = header;
        extra.member_style = static_cast<std::uint8_t>(style);
        extra.end_offset = p;
        // W12：保存参数表是否有 36 起点（接收者形态可省略）。
        extra.reserved = had_sep ? 1u : 0u;

        Expr expr;
        expr.offset = position;
        expr.ref = ref;
        expr.kids = add_expr_range(args);
        // 核心运算符按元数折叠；实参数不符（真实样本存在 3 实参的 core#20）
        // 时保留为一般调用，避免生成非法 AST。
        const bool operator_shape =
            lib == 0 && is_operator(tag) &&
            args.size() == (is_unary(tag) ? 1u : 2u);
        if (!chain && operator_shape) {
            expr.kind = is_unary(tag) ? ExprKind::Unary : ExprKind::Binary;
            expr.u16a = static_cast<std::uint16_t>(tag);
            extra.call_kind = static_cast<std::uint8_t>(ast::CallKind::None);
        } else {
            expr.kind = ExprKind::CallExpr;
            if (receiver_form) {
                // 接收者同时保留在 args[0]，保证实参数量与源码/字节一致；
                // emit_e 依据 call_kind 不再重复写 36。
                expr.expr_a = args[0];
                extra.call_kind = static_cast<std::uint8_t>(
                    chain ? ast::CallKind::ChainMember
                          : ast::CallKind::ReceiverExpr);
            } else {
                extra.call_kind = static_cast<std::uint8_t>(
                    chain ? ast::CallKind::ChainMember : ast::CallKind::Expr);
            }
        }
        expr.extra = builder_.add_extra(extra);
        out = builder_.add_expr(expr);
        next = p;
        return true;
    }

    // ---- 语句 ----

    // ECL 模块/工程中 `调用 () ' 源码注释` 的注释可能序列化为紧跟调用
    // 语句后的“无 6A 调用头拷贝”：
    //   <idx u32> <lib u16=FFFE/FFFD> <flags u16=0> <u32 0>
    //   <note_len u32> <GBK 注释[NUL]> 36 01
    // 它没有 6A 语句操作码，属源码注释而非可执行语句（同文件其它表示：
    // 调用头 note 内联、或 idx=0/lib=FFFF 的注释语句；ECL 对注释均不生成
    // 代码）。只在前一条语句是同一 idx/lib 的 CallStmt 时识别，避免把任意
    // 未知字节误判为注释。表示为 TextCode（u16a=0x0020）：codegen 跳过、
    // emit_e 原样回写、t2e 输出为 `' ...` 注释行。
    // 实例：HP_Socket.ec `_启动子程序` 段5@19（“在初始化代码执行完毕后
    // 调用测试代码”），ECL 正常编译该模块。
    bool parse_trailing_call_note(std::uint32_t position, const ast::Ref& call,
                                  StmtId& out, std::uint32_t& next) {
        if (position + 22 > code_.size()) return false;
        if (load_u32(code_.data() + position) != call.tag) return false;
        const std::uint16_t lib = load_u16(code_.data() + position + 4);
        if (lib != call.lib || (lib != kLibUser && lib != kLibDll)) {
            return false;
        }
        if (load_u16(code_.data() + position + 6) != 0) return false;
        if (load_u32(code_.data() + position + 8) != 0) return false;
        const std::uint32_t length = load_u32(code_.data() + position + 12);
        if (length < 2 || length > 4096) return false;
        const std::uint64_t end64 =
            static_cast<std::uint64_t>(position) + 16 + length;
        if (end64 + 2 > code_.size()) return false;
        const std::size_t note_end = static_cast<std::size_t>(end64);
        if (code_[note_end - 1] != 0) return false;
        if (code_[note_end] != 0x36 || code_[note_end + 1] != 0x01) {
            return false;
        }
        const auto content =
            code_.subspan(static_cast<std::size_t>(position) + 16, length - 1);
        auto utf8 = common::gbk_to_utf8(std::string_view(
            reinterpret_cast<const char*>(content.data()), content.size()));
        if (!utf8.ok()) return false;  // 非合法注释文本：留给 RawStmt 诊断
        Stmt stmt;
        stmt.kind = StmtKind::TextCode;
        stmt.offset = position;
        stmt.u16a = 0x0020;  // 源码注释，codegen/伪装代码扫描跳过
        stmt.text = intern(utf8.value());
        stmt.kids = builder_.add_blob(
            code_.subspan(position, note_end + 2 - position));
        out = builder_.add_stmt(stmt);
        next = static_cast<std::uint32_t>(note_end + 2);
        return true;
    }

    bool parse_body(std::uint32_t position, const Stop* stops,
                    std::size_t stop_count, std::vector<StmtId>& out,
                    std::uint32_t& next, int& term) {
        std::uint32_t p = position;
        while (p < code_.size()) {
            bool matched = false;
            for (std::size_t i = 0; i < stop_count; ++i) {
                if (matches_stop(p, stops[i])) {
                    next = p;
                    term = static_cast<int>(i);
                    matched = true;
                    break;
                }
            }
            if (matched) return true;
            const std::uint32_t stmt_start = p;
            StmtId stmt = 0;
            std::uint32_t q = p;
            if (parse_stmt(p, stmt, q)) {
                const ast::Stmt* built = ast::stmt_at(program_, stmt);
                if (built != nullptr &&
                    built->kind == StmtKind::CallStmt && built->ref != 0) {
                    const ast::Ref* call = ast::ref_at(program_, built->ref);
                    StmtId note = 0;
                    std::uint32_t note_end = q;
                    if (call != nullptr &&
                        parse_trailing_call_note(q, *call, note, note_end)) {
                        out.push_back(stmt);
                        out.push_back(note);
                        p = note_end;
                        continue;
                    }
                }
                out.push_back(stmt);
                p = q;
                continue;
            }
            // 错误恢复：RawStmt 覆盖到失败字节 +1，再尝试跳到下一个段 0 登记。
            const std::uint32_t fail_offset = error_offset_;
            const std::string message = error_message_;
            clear_error();
            std::uint32_t raw_end =
                fail_offset < code_.size() ? fail_offset + 1 : code_.size();
            if (raw_end <= stmt_start) {
                raw_end = std::min(stmt_start + 1,
                                   static_cast<std::uint32_t>(code_.size()));
            }
            if (raw_end > code_.size()) raw_end = static_cast<std::uint32_t>(code_.size());
            Stmt raw_stmt;
            raw_stmt.kind = StmtKind::RawStmt;
            raw_stmt.offset = stmt_start;
            raw_stmt.kids = builder_.add_blob(
                code_.subspan(stmt_start, raw_end - stmt_start));
            out.push_back(builder_.add_stmt(raw_stmt));
            diag(5, fail_offset, "语句解析失败，已生成 RawStmt: " + message);
            std::uint32_t resume = raw_end;
            const std::uint32_t candidate = reg0_.next_at_or_after(resume);
            if (candidate != ast::kNoOffset && candidate < code_.size() &&
                candidate >= resume && !stop_between(resume, candidate, stops,
                                                     stop_count)) {
                resume = candidate;
            }
            if (resume <= p) resume = p + 1;
            p = resume;
        }
        next = p;
        term = -1;
        return true;
    }

    bool matches_stop(std::uint32_t position, const Stop& stop) const {
        if (position >= code_.size() || code_[position] != stop.first) {
            return false;
        }
        if (stop.second == 0) return true;
        return position + 1 < code_.size() &&
               code_[position + 1] == stop.second;
    }

    bool stop_between(std::uint32_t from, std::uint32_t to, const Stop* stops,
                      std::size_t stop_count) const {
        if (from >= to) return false;
        for (std::uint32_t p = from; p < to && p < code_.size(); ++p) {
            for (std::size_t i = 0; i < stop_count; ++i) {
                if (matches_stop(p, stops[i])) return true;
            }
        }
        return false;
    }

    // B98-R7：ECL 模块字节码中的“紧凑赋值尾部”块。
    // 每块 24B：
    //   `01 01 01 <varTag u32=0x25..> 39 <memberTag u32=0x35..>
    //    <typeCode u32=0x41..> 37 17 <8B> 01`
    // 实测：窗口滚动条.ec 方法 0x040100FB 段 5 偏移 1548/1572，
    // var=0x25010101、成员=0x35010158/0x3501015D、类型=0x41010157/0x4101015C。
    // 这些成员 TAG 不在该模块类型表中；ECL 编译该形态不生成任何指令
    // （对拍：重建的小 exe 中 `si.nMin=0` 与 `si.fMask=23` 两条存储之间无代码）。
    // 这里按空语句处理（TextCode 在 codegen 中不发射代码），保留原始字节
    // blob 供 emit-e 原样回写，并把被丢弃的成员 TAG 写进 warning 文本。
    // 详见 docs/reference/b98-real-project-blockers.md §8。
    bool parse_inert_assign_tail(std::uint32_t position, StmtId& out,
                                 std::uint32_t& next) {
        std::uint32_t p = position;
        std::string dropped;
        std::size_t chunks = 0;
        while (p + 24 <= code_.size()) {
            if (code_[p] != 0x01 || code_[p + 1] != 0x01 ||
                code_[p + 2] != 0x01) {
                break;
            }
            const std::uint32_t var_tag = load_u32(code_.data() + p);
            const std::uint32_t member_tag = load_u32(code_.data() + p + 5);
            const std::uint32_t type_code = load_u32(code_.data() + p + 9);
            if ((var_tag >> 24) != 0x25u || (member_tag >> 24) != 0x35u ||
                (type_code >> 24) != 0x41u) {
                break;
            }
            if (code_[p + 4] != 0x39 || code_[p + 13] != 0x37 ||
                code_[p + 14] != 0x17 || code_[p + 23] != 0x01) {
                break;
            }
            // 变量 TAG 必须是本方法参数/局部，避免把任意字节误识别成该形态。
            if (!is_method_variable(var_tag)) break;
            if (!dropped.empty()) dropped += "、";
            dropped += "成员 " + hex_u32(member_tag) + "（变量 " +
                       hex_u32(var_tag) + "，类型 " + hex_u32(type_code) +
                       "）";
            ++chunks;
            p += 24;
        }
        if (chunks == 0) return false;
        Stmt stmt;
        stmt.kind = StmtKind::TextCode;
        stmt.offset = position;
        stmt.kids = builder_.add_blob(code_.subspan(position, p - position));
        stmt.text = intern(
            "无法还原的紧凑赋值 " + std::to_string(chunks) +
            " 条，已按空语句处理（ECL 对该形态不生成代码）：" + dropped +
            "；段5@" + std::to_string(position) + ".." + std::to_string(p));
        seg0_hit(position, 1);
        out = builder_.add_stmt(stmt);
        next = p;
        return true;
    }

    bool parse_stmt(std::uint32_t position, StmtId& out, std::uint32_t& next) {
        if (depth_ >= kMaxDepth) {
            return fail(position, "语句递归深度超过 512");
        }
        if (!need(position, 1)) return false;
        ++depth_;
        bool ok = false;
        switch (code_[position]) {
            case 0x6A: ok = parse_stmt_call(position, out, next); break;
            case 0x6B:
            case 0x6C: ok = parse_if(position, code_[position], out, next); break;
            case 0x6D: ok = parse_judge(position, out, next); break;
            case 0x70: ok = parse_loop(position, out, next); break;
            case 0x50:
            case 0x51:
            case 0x52:
            case 0x54:
                ok = fail_code(position, kParseBlockInvalid,
                               "块中段/块尾字节 " +
                                   hex_byte(code_[position]) +
                                   " 出现在语句位置（块头错位/嵌套不匹配）");
                break;
            case 0x53:
                ok = fail_code(position, kParseBlockInvalid,
                               "判断块中段字节 53 出现在语句位置（嵌套不匹配）");
                break;
            case 0x55:
                ok = fail_code(position, kParseLoopTailMissing,
                               "循环尾字节 55 出现在语句位置（缺少循环头）");
                break;
            case 0x01:
                // B98-R7：ECL 模块的紧凑赋值尾部（见函数注释）。
                ok = parse_inert_assign_tail(position, out, next);
                if (!ok) {
                    ok = fail_code(position, kParseDisguisedCode,
                                   "未知语句字节 01（伪装语句）");
                }
                break;
            default:
                ok = fail_code(position, kParseDisguisedCode,
                               "未知语句字节 " + hex_byte(code_[position]) +
                                   "（伪装语句）");
                break;
        }
        --depth_;
        return ok;
    }

    bool seg0_hit(std::uint32_t position, std::uint32_t head_length) {
        if (head_length == 2 && reg0_.take(position + 1)) return true;
        return reg0_.take(position);
    }

    // 文本代码行（无 TAG）：flags=0x40 普通文本行 / 0x20 注释/调试文本行。
    // 两种 flags 字节布局相同，ECL 编译时都不产生可执行指令：
    //   新布局（e2t/当前 t2e）：len u32@+9, text@+13；
    //   旧 t2e 布局：reserved u32@+9, len u32@+13, text@+17。
    // 用尾部 `u32 0 + 36 01` 自洽校验选择；先试新布局，避免正常行被误判。
    // （真实样本：远程求助.e `edge_解析console_json` 的 4 条 0x20 行，
    //   ECL 1.2.5.7 编译通过且产物不含其文本。）
    // 纯布局探测（不设置失败状态）：新/旧布局尾部的 `u32 0 + 36 01` 自洽
    // 且文本以 NUL 结尾时返回 true，并给出 length（含尾部 NUL）/text_begin。
    // 供 idx 非 0 的文本代码行分流前做安全预检，避免把未知字节误判为文本行。
    bool text_code_layout_ok(std::uint32_t len,
                             std::uint64_t begin) const {
        const std::uint64_t end = begin + len;
        if (end + 6 > code_.size()) return false;
        const std::size_t text_end = static_cast<std::size_t>(end);
        if (len == 0) {
            // 空文本行：text_begin 直接就是固定零域 + 终止符。
            return code_[text_end] == 0 && code_[text_end + 1] == 0 &&
                   code_[text_end + 2] == 0 && code_[text_end + 3] == 0 &&
                   code_[text_end + 4] == 0x36 &&
                   code_[text_end + 5] == 0x01;
        }
        if (code_[text_end - 1] != 0) return false;
        return code_[text_end] == 0 && code_[text_end + 1] == 0 &&
               code_[text_end + 2] == 0 && code_[text_end + 3] == 0 &&
               code_[text_end + 4] == 0x36 && code_[text_end + 5] == 0x01;
    }

    bool probe_text_code(std::uint32_t position, std::uint32_t& length,
                         std::uint32_t& text_begin) const {
        const std::uint64_t new_pos = static_cast<std::uint64_t>(position) + 9;
        if (new_pos + 4 <= code_.size()) {
            const std::uint32_t len =
                load_u32(code_.data() + new_pos);
            if (text_code_layout_ok(
                    len, static_cast<std::uint64_t>(position) + 13)) {
                length = len;
                text_begin = position + 13;
                return true;
            }
        }
        const std::uint64_t old_pos = static_cast<std::uint64_t>(position) + 13;
        if (old_pos + 4 <= code_.size()) {
            const std::uint32_t len =
                load_u32(code_.data() + old_pos);
            if (text_code_layout_ok(
                    len, static_cast<std::uint64_t>(position) + 17)) {
                length = len;
                text_begin = position + 17;
                return true;
            }
        }
        return false;
    }

    // flags=0 的源码注释行（真实样本 `窗口_单一窗口输单界面_自研webview2.e`
    // 方法 0x041057BA 段 5@345）：布局与 flags=0x40 新布局相同，只是 flags
    // 字段写 0（IDE 保存的注释行）。旧 flags=0 注释布局（reserved@+9=0,
    // note_len@+13, text@+17，尾部直接 36 01 无 4B 零域）继续走 parse_note。
    // 仅接受非空、新布局且尾部自洽的行，避免与 19B 空语句/旧注释布局混淆。
    bool probe_comment_text_code_new(std::uint32_t position,
                                     std::uint32_t& length,
                                     std::uint32_t& text_begin) const {
        const std::uint64_t new_pos = static_cast<std::uint64_t>(position) + 9;
        if (new_pos + 4 > code_.size()) return false;
        const std::uint32_t len = load_u32(code_.data() + new_pos);
        if (len == 0) return false;
        if (!text_code_layout_ok(
                len, static_cast<std::uint64_t>(position) + 13)) {
            return false;
        }
        length = len;
        text_begin = position + 13;
        return true;
    }

    bool parse_text_code(std::uint32_t position, StmtId& out,
                         std::uint32_t& next,
                         bool comment_semantics = false) {
        std::uint32_t length = 0;
        std::uint32_t text_begin = 0;
        if (!probe_text_code(position, length, text_begin)) {
            return fail_code(position, kParseDisguisedCode,
                             "文本代码行布局非法（新/旧布局均不匹配）");
        }
        const std::size_t text_end =
            static_cast<std::size_t>(text_begin) + length;
        // length 含末尾 NUL；空文本行 length==0，文本区为空（不得 length-1 下溢）。
        const std::size_t content_length = length == 0 ? 0 : length - 1;
        const auto content =
            code_.subspan(static_cast<std::size_t>(text_begin), content_length);
        Stmt stmt;
        stmt.kind = StmtKind::TextCode;
        stmt.offset = position;
        stmt.text = intern_gbk(content);
        stmt.kids = builder_.add_blob(
            code_.subspan(position, text_end + 6 - position));
        // flags=0 新布局注释行：原始 flags 为 0，用 u16a 标记注释语义，
        // 供 e2t 输出 `' ...`、bind/check 跳过伪装代码扫描、codegen 零发射。
        if (comment_semantics) stmt.u16a = 0x0020;
        seg0_hit(position, 1);
        out = builder_.add_stmt(stmt);
        next = static_cast<std::uint32_t>(text_end + 6);
        return true;
    }

    bool parse_stmt_call(std::uint32_t position, StmtId& out,
                         std::uint32_t& next) {
        if (!need(position, 17)) return false;
        const std::uint32_t idx = load_u32(code_.data() + position + 1);
        const std::uint16_t lib = load_u16(code_.data() + position + 5);
        const std::uint16_t flags = load_u16(code_.data() + position + 7);
        // 文本代码行（无 TAG）：6A lib=0xFFFF，
        //   flags=0x0040（普通文本行）或 0x0020（注释/调试文本行），
        //   新布局 text_len u32（含 NUL）@+9 | text GBK[NUL] @+13 | u32 0 | 36 01；
        //   旧 t2e 布局 reserved u32@+9 | len@+13 | text@+17 | u32 0 | 36 01。
        // idx 通常为 0；IDE 也可能写入非 0 行标识（真实样本 0x00972AF4，
        // `邮件认领(数据库版-)同步服务端(E2EE).e` 0x04972A56）。idx 非 0 时
        // 先做纯布局预检，自洽才按文本代码行处理，否则保持普通 6A 失败/恢复
        // 路径，避免把未知字节误判。必须在按普通 6A 读 +13 note_len 之前
        // 分流，否则短行会静默吞掉后续字节。
        // flags=0 的新布局注释行（见 probe_comment_text_code_new）同样在
        // 读 note 之前自洽分流为注释语义 TextCode；旧 flags=0 注释布局
        // 保持下方 parse_note 路径（解析为 Comment）。
        if (lib == kLibEmpty && (flags == 0x0040u || flags == 0x0020u)) {
            std::uint32_t probe_length = 0;
            std::uint32_t probe_begin = 0;
            if (idx == 0 ||
                probe_text_code(position, probe_length, probe_begin)) {
                return parse_text_code(position, out, next);
            }
        } else if (lib == kLibEmpty && flags == 0) {
            std::uint32_t probe_length = 0;
            std::uint32_t probe_begin = 0;
            if (probe_comment_text_code_new(position, probe_length,
                                            probe_begin)) {
                return parse_text_code(position, out, next, true);
            }
        }
        const Range header = add_header(position, 17);
        std::uint32_t p = position + 13;
        StringId note_text = 0;
        Range note_raw;
        if (!parse_note(p, p, note_text, note_raw)) return false;
        std::vector<ExprId> args;
        bool had_sep = false;
        if (!parse_args(p, had_sep, args, p)) return false;

        seg0_hit(position, 1);
        // 与表达式调用同一口径：用户方法/DLL 的无 36 且有实参 = 接收者
        // 形态（首实参即接收者，复杂接收者无裸 38）；库/核心命令仍按
        // 裸 38 接收者判定，保留 `f().命令()` 的 ECL_CHAIN_RECEIVER 诊断。
        const bool receiver_form =
            !had_sep && !args.empty() &&
            (is_bare_receiver(args[0]) || lib == kLibUser ||
             lib == kLibDll);
        const MemberStyle style =
            reg3_.take(position) ? MemberStyle::Dot : MemberStyle::Flat;
        if (lib == kLibUser || lib == kLibDll) reg2_.take(position);

        NodeExtra extra;
        extra.header_raw = header;
        extra.note_raw = note_raw;
        extra.flags = flags;
        extra.member_style = static_cast<std::uint8_t>(style);
        extra.call_kind = static_cast<std::uint8_t>(ast::CallKind::Stmt);
        extra.end_offset = p;
        // W12：保存参数表是否有 36 起点（真实样本存在省略 36 的零参调用）。
        extra.reserved = had_sep ? 1u : 0u;
        if (flags != 0) {
            const std::uint32_t begin =
                static_cast<std::uint32_t>(arena_.seg0_extra_offsets.size());
            reg0_.take_between(position, p, arena_.seg0_extra_offsets);
            extra.seg0_extra.begin = begin;
            extra.seg0_extra.count =
                static_cast<std::uint32_t>(arena_.seg0_extra_offsets.size()) -
                begin;
        }

        Stmt stmt;
        stmt.offset = position;
        stmt.text = note_text;
        if (lib == kLibEmpty && idx == 0) {
            stmt.kind = note_text != 0 ? StmtKind::Comment : StmtKind::Empty;
            stmt.kids = add_expr_range(args);
        } else if (lib == 0 && idx == 52) {
            if (args.size() != 2) {
                return fail(position, "赋值语句实参数为 " +
                                          std::to_string(args.size()) + "（期望 2）");
            }
            stmt.kind = StmtKind::Assign;
            stmt.expr_a = args[0];
            stmt.expr_b = args[1];
        } else if (lib == 0 && idx == 53) {
            if (args.size() < 2) {
                return fail(position, "连续赋值实参数为 " +
                                          std::to_string(args.size()) + "（期望 >=2）");
            }
            stmt.kind = StmtKind::AssignChain;
            stmt.expr_a = args[0];
            stmt.kids = add_expr_range(
                std::vector<ExprId>(args.begin() + 1, args.end()));
        } else if (lib == 0 && idx == 13) {
            stmt.kind = StmtKind::Return;
            stmt.expr_a = args.empty() ? 0 : args[0];
            stmt.kids = add_expr_range(args);
            if (args.size() > 1) {
                diag(5, position, "返回语句实参数大于 1，已全部保留");
            }
        } else if (lib == 0 && idx == 11) {
            // krnln 5.7 元数据：idx 11 = 到循环尾（Continue）。
            stmt.kind = StmtKind::Continue;
            stmt.ref = make_call_ref(lib, idx, false);
            stmt.kids = add_expr_range(args);
        } else if (lib == 0 && idx == 12) {
            // krnln 5.7 元数据：idx 12 = 跳出循环（Break）。
            stmt.kind = StmtKind::Break;
            stmt.ref = make_call_ref(lib, idx, false);
            stmt.kids = add_expr_range(args);
        } else {
            stmt.kind = StmtKind::CallStmt;
            stmt.ref = make_call_ref(lib, idx, false);
            stmt.expr_a = receiver_form ? args[0] : 0;
            stmt.kids = add_expr_range(args);
            if (receiver_form) {
                extra.call_kind = static_cast<std::uint8_t>(
                    ast::CallKind::ReceiverStmt);
            }
        }
        stmt.extra = builder_.add_extra(extra);
        out = builder_.add_stmt(stmt);
        next = p;
        return true;
    }

    // 6B/6C/70 的 17B 头：opcode + 12B kind/zeros + u32 nlen + note。
    bool parse_block_head(std::uint32_t position, std::uint8_t opcode,
                          std::uint16_t& kind, StringId& note_text,
                          Range& note_raw, std::vector<ExprId>& args,
                          bool& had_sep, std::uint32_t& next) {
        if (!need(position, 17)) return false;
        std::uint32_t p = position + 1;
        if (opcode == 0x6B) {
            kind = 0;
        } else {
            std::uint32_t header_kind = 0;
            if (!read_u32(p, header_kind)) return false;
            kind = static_cast<std::uint16_t>(header_kind);
        }
        p = position + 13;
        if (!parse_note(p, p, note_text, note_raw)) return false;
        if (!parse_args(p, had_sep, args, p)) return false;
        seg0_hit(position, 1);
        next = p;
        return true;
    }

    // 源码形态块头（IDE 只读源码方法）：6C/6B 走布局 A（与 6A 文本行同构，
    // idx 字段存块 kind、lib=0、flags=0x0040、text 为块首源码行）。真实样本
    // `客户端自用版本 - 关检融合版.e` 方法 0x04C6D524 @2989：
    // `6C 01000000 0000 4000 17000000 "如果真 (flag_数据不全)\0" 00000000 36 01`。
    // 执行形态块头（kind@+1, block_flags@+5, note_len@+13）的 flags@+7
    // 不为 0x0040，故按 flags + 尾部自洽探测安全分流。
    bool is_source_block_head(std::uint32_t position,
                              std::uint32_t& length,
                              std::uint32_t& text_begin) {
        if (!need(position, 13)) return false;
        if (load_u16(code_.data() + position + 5) != 0) return false;
        if (load_u16(code_.data() + position + 7) != 0x0040u) return false;
        return probe_text_code(position, length, text_begin);
    }

    std::string trim_source_text(std::string_view text) const {
        std::size_t begin = 0;
        std::size_t end = text.size();
        const auto is_space = [](char c) {
            return c == ' ' || c == '\t' || c == '\r' || c == '\n';
        };
        while (begin < end && is_space(text[begin])) ++begin;
        while (end > begin && is_space(text[end - 1])) --end;
        return std::string(text.substr(begin, end - begin));
    }

    bool is_simple_source_name(std::string_view text) const {
        if (text.empty()) return false;
        for (const char raw : text) {
            const unsigned char c = static_cast<unsigned char>(raw);
            if (c >= 0x80) continue;  // UTF-8 标识符字节
            const bool ascii_word = (c >= '0' && c <= '9') ||
                                    (c >= 'a' && c <= 'z') ||
                                    (c >= 'A' && c <= 'Z') || c == '_';
            if (!ascii_word) return false;
        }
        return true;
    }

    // `.e` 的 exe/check 通路没有按名绑定阶段（parse_e 直接按 TAG 绑定），
    // 源码块头的裸标识符必须在这里解析成 TAG：先查当前方法参数/局部，
    // 再在全变量表里按唯一同名兜底（同名局部跨方法复用时不猜）。
    std::uint32_t resolve_source_variable(std::string_view name) {
        std::vector<std::uint32_t> hits;
        const auto scan = [&](const model::VariableTable& table) {
            for (const model::Variable& var : table.vars) {
                if (var.name == name && var.tag != 0) hits.push_back(var.tag);
            }
        };
        scan(method_.params);
        scan(method_.locals);
        if (!hits.empty()) {
            return hits.size() == 1 ? hits.front() : 0;
        }
        const StringId id = intern(name);
        if (id == 0) return 0;
        for (const auto& [tag, var_name] : names_.variables) {
            if (var_name == id && tag != 0) hits.push_back(tag);
        }
        return hits.size() == 1 ? hits.front() : 0;
    }

    // 把源码块头 `如果真 (flag_x)` 的括号内简单条件转成表达式：
    // 裸标识符 → 未绑定 Variable RefExpr（binder 按名解析）；`真`/`假`
    // → 逻辑字面量；空 → 无条件。复杂条件暂不支持（诚实报解析失败）。
    bool make_source_condition(std::string_view header, std::uint32_t position,
                               ExprId& cond, bool& unsupported) {
        cond = 0;
        unsupported = false;
        const std::size_t open = header.find('(');
        const std::size_t close = header.rfind(')');
        if (open == std::string_view::npos || close == std::string_view::npos ||
            close <= open) {
            return true;
        }
        const std::string inner =
            trim_source_text(header.substr(open + 1, close - open - 1));
        if (inner.empty()) return true;
        if (inner == "真" || inner == "假") {
            Expr expr;
            expr.kind = ExprKind::Literal;
            expr.lit_kind = static_cast<std::uint8_t>(LitKind::Bool);
            expr.offset = position;
            expr.value = inner == "真" ? 1u : 0u;
            cond = builder_.add_expr(expr);
            return true;
        }
        if (!is_simple_source_name(inner)) {
            unsupported = true;
            return false;
        }
        const std::uint32_t tag = resolve_source_variable(inner);
        if (tag == 0) {
            // 无法静态解析成唯一变量 TAG：`.e` 通路没有按名绑定阶段，
            // 不能留下未绑定 Ref（会在 codegen 报 tag 0），诚实报解析失败。
            unsupported = true;
            return false;
        }
        Expr expr;
        expr.kind = ExprKind::RefExpr;
        expr.source = 0x1D;
        expr.offset = position;
        expr.ref = make_variable_ref(tag);
        cond = builder_.add_expr(expr);
        return true;
    }

    bool parse_source_if(std::uint32_t position, std::uint8_t opcode,
                         std::uint32_t length, std::uint32_t text_begin,
                         StmtId& out, std::uint32_t& next) {
        const std::size_t text_end =
            static_cast<std::size_t>(text_begin) + length;
        const std::size_t content_length = length == 0 ? 0 : length - 1;
        const std::string header = common::gbk_to_utf8_lossy(
            code_.subspan(static_cast<std::size_t>(text_begin),
                          content_length));
        const std::uint16_t kind =
            static_cast<std::uint16_t>(load_u32(code_.data() + position + 1));
        ExprId cond = 0;
        bool unsupported = false;
        if (!make_source_condition(header, position, cond, unsupported)) {
            (void)unsupported;
            return fail_code(position, kParseDisguisedCode,
                             "源码形态块头条件暂不支持: " + header);
        }
        std::uint32_t p = static_cast<std::uint32_t>(text_end + 6);
        const Stop closer = opcode == 0x6B ? Stop{0x51, 0x72}
                                           : Stop{0x52, 0x73};
        Stop stops[2] = {Stop{0x50, 0}, closer};
        std::vector<StmtId> then_body;
        std::uint32_t q = p;
        int term = -1;
        parse_body(p, stops, 2, then_body, q, term);
        std::vector<StmtId> else_body;
        std::uint32_t else_offset = ast::kNoOffset;
        if (term == 0) {
            else_offset = q;
            ++q;
            term = -1;
            parse_body(q, &closer, 1, else_body, q, term);
        }
        const bool found_closer = matches_stop(q, closer);
        const std::uint32_t closer_offset = q;
        if (found_closer) {
            q += 2;
        } else {
            diag_code(5, q, kParseBlockInvalid,
                      "如果块缺少结束字节（缺块尾）");
        }
        bool exact = false;
        const std::uint8_t seg1_type = opcode == 0x6B ? 1 : 2;
        const std::uint32_t block_end =
            found_closer ? closer_offset + 1
                         : static_cast<std::uint32_t>(code_.size());
        const std::uint32_t seg1_index =
            record_block(seg1_type, position, block_end, exact);

        NodeExtra extra;
        extra.block_kind = kind;
        extra.block_seg1 = static_cast<std::uint16_t>(seg1_index);
        extra.end_offset = q;
        Stmt stmt;
        stmt.kind = opcode == 0x6B ? StmtKind::If : StmtKind::IfTrue;
        stmt.offset = position;
        // 源码块首行不是备注：条件已进入 kids，e2t 从表达式渲染 `如果真
        // (...)`；若写到 stmt.text，emit_txt 会把它当块备注再追加一条注释。
        stmt.text = 0;
        stmt.u16a = kind;
        stmt.kids = cond != 0
                        ? builder_.add_expr_children(
                              std::span<const ExprId>(&cond, 1))
                        : Range{};
        stmt.kids2 = add_stmt_range(then_body);
        stmt.kids3 = add_stmt_range(else_body);
        stmt.aux = else_offset;
        stmt.extra = builder_.add_extra(extra);
        seg0_hit(position, 1);
        out = builder_.add_stmt(stmt);
        next = q;
        return true;
    }

    std::uint32_t record_block(std::uint8_t type, std::uint32_t start,
                               std::uint32_t end_plus1, bool& exact) {
        const std::uint32_t index = reg1_.take(type, start, end_plus1, exact);
        if (index == 0) {
            diag_code(1, start, kParseBlockInvalid, "块缺少段 1 记录");
        } else if (!exact) {
            diag_code(1, start, kParseBlockInvalid, "段 1 记录起止与块不匹配");
        }
        return index;
    }

    bool parse_if(std::uint32_t position, std::uint8_t opcode, StmtId& out,
                  std::uint32_t& next) {
        std::uint32_t source_length = 0;
        std::uint32_t source_begin = 0;
        if (is_source_block_head(position, source_length, source_begin)) {
            return parse_source_if(position, opcode, source_length,
                                   source_begin, out, next);
        }
        std::uint16_t kind = 0;
        StringId note_text = 0;
        Range note_raw;
        std::vector<ExprId> cond;
        bool had_sep = false;
        std::uint32_t p = position;
        if (!parse_block_head(position, opcode, kind, note_text, note_raw, cond,
                              had_sep, p)) {
            return false;
        }
        const Stop closer = opcode == 0x6B ? Stop{0x51, 0x72} : Stop{0x52, 0x73};
        Stop stops[2] = {Stop{0x50, 0}, closer};
        std::vector<StmtId> then_body;
        std::uint32_t q = p;
        int term = -1;
        parse_body(p, stops, 2, then_body, q, term);
        std::vector<StmtId> else_body;
        std::uint32_t else_offset = ast::kNoOffset;
        if (term == 0) {
            else_offset = q;
            ++q;
            term = -1;
            parse_body(q, &closer, 1, else_body, q, term);
        }
        bool found_closer = matches_stop(q, closer);
        std::uint32_t closer_offset = q;
        if (found_closer) {
            q += 2;
        } else {
            diag_code(5, q, kParseBlockInvalid,
                      "如果块缺少结束字节（缺块尾）");
        }
        bool exact = false;
        const std::uint8_t seg1_type = opcode == 0x6B ? 1 : 2;
        const std::uint32_t block_end =
            found_closer ? closer_offset + 1
                         : static_cast<std::uint32_t>(code_.size());
        const std::uint32_t seg1_index =
            record_block(seg1_type, position, block_end, exact);

        NodeExtra extra;
        extra.header_raw = add_header(position + 1, 12);
        // 第二个 u32（6B/6C 头）；0x200000 = IDE 注释块。
        extra.block_flags = load_u32(code_.data() + position + 5);
        extra.note_raw = note_raw;
        extra.block_kind = kind;
        extra.block_seg1 = static_cast<std::uint16_t>(seg1_index);
        extra.end_offset = q;
        extra.reserved = had_sep ? 1u : 0u;
        Stmt stmt;
        stmt.kind = opcode == 0x6B ? StmtKind::If : StmtKind::IfTrue;
        stmt.offset = position;
        stmt.text = note_text;
        stmt.u16a = kind;
        stmt.kids = add_expr_range(cond);
        stmt.kids2 = add_stmt_range(then_body);
        stmt.kids3 = add_stmt_range(else_body);
        stmt.aux = else_offset;
        stmt.extra = builder_.add_extra(extra);
        out = builder_.add_stmt(stmt);
        next = q;
        return true;
    }

    bool parse_judge(std::uint32_t position, StmtId& out,
                     std::uint32_t& next) {
        if (!need(position, 18)) return false;
        if (code_[position + 1] != 0x6E) {
            return fail_code(position, kParseBlockInvalid,
                             "判断块缺少 6E（块头错位）");
        }
        const std::uint32_t header_kind = load_u32(code_.data() + position + 2);
        const Range header_raw = add_header(position + 2, 12);
        StringId note_text = 0;
        Range note_raw;
        std::uint32_t p = position + 14;
        if (!parse_note(p, p, note_text, note_raw)) return false;
        std::vector<ExprId> head_cond;
        bool head_had_sep = false;
        if (!parse_args(p, head_had_sep, head_cond, p)) return false;
        seg0_hit(position, 2);

        const Stop stops[3] = {Stop{0x53, 0x6E}, Stop{0x53, 0x6F},
                               Stop{0x54, 0x74}};
        std::vector<StmtId> head_body;
        std::uint32_t q = p;
        int term = -1;
        parse_body(p, stops, 3, head_body, q, term);

        std::vector<Case> cases;
        bool found_closer = false;
        while (q < code_.size()) {
            if (matches_stop(q, Stop{0x54, 0x74})) {
                found_closer = true;
                break;
            }
            if (matches_stop(q, Stop{0x53, 0x6E})) {
                const std::uint32_t case_offset = q;
                if (!need(q, 18)) break;
                seg0_hit(case_offset, 2);
                const std::uint32_t case_kind =
                    load_u32(code_.data() + q + 2);
                Case item;
                item.offset = case_offset;
                item.header_kind = case_kind;
                item.block_flags = load_u32(code_.data() + q + 6);
                item.zeros_raw = add_header(q + 6, 8);
                std::uint32_t r = q + 14;
                if (!parse_note(r, r, item.text, item.note_raw)) return false;
                std::vector<ExprId> cond;
                bool had_sep = false;
                if (!parse_args(r, had_sep, cond, r)) return false;
                item.had_sep = had_sep ? 1 : 0;
                item.cond = add_expr_range(cond);
                std::vector<StmtId> body;
                int body_term = -1;
                parse_body(r, stops, 3, body, r, body_term);
                item.body = add_stmt_range(body);
                cases.push_back(item);
                q = r;
                continue;
            }
            if (matches_stop(q, Stop{0x53, 0x6F})) {
                const std::uint32_t default_offset = q;
                q += 2;
                Case item;
                item.offset = default_offset;
                item.is_default = 1;
                std::vector<StmtId> body;
                int body_term = -1;
                parse_body(q, &stops[2], 1, body, q, body_term);
                item.body = add_stmt_range(body);
                cases.push_back(item);
                if (matches_stop(q, Stop{0x54, 0x74})) {
                    found_closer = true;
                }
                break;
            }
            diag_code(5, q, kParseBlockInvalid,
                      "判断块出现意外字节，已截断（嵌套不匹配）");
            break;
        }
        std::uint32_t closer_offset = q;
        if (found_closer) {
            q += 2;
        } else {
            diag_code(5, q, kParseBlockInvalid,
                      "判断块缺少结束字节 54 74（缺块尾）");
        }
        bool exact = false;
        const std::uint32_t block_end =
            found_closer ? closer_offset + 1
                         : static_cast<std::uint32_t>(code_.size());
        const std::uint32_t seg1_index =
            record_block(4, position, block_end, exact);

        NodeExtra extra;
        extra.header_raw = header_raw;
        // 第二个 u32（6D 6E 头）；0x200000 = IDE 注释块。
        extra.block_flags = load_u32(code_.data() + position + 6);
        extra.note_raw = note_raw;
        extra.block_kind = static_cast<std::uint16_t>(header_kind);
        extra.block_seg1 = static_cast<std::uint16_t>(seg1_index);
        extra.end_offset = q;
        extra.reserved = head_had_sep ? 1u : 0u;
        Stmt stmt;
        stmt.kind = StmtKind::Judge;
        stmt.offset = position;
        stmt.text = note_text;
        stmt.u16a = static_cast<std::uint16_t>(header_kind);
        stmt.kids = add_expr_range(head_cond);
        stmt.kids3 = add_stmt_range(head_body);
        stmt.kids2 = builder_.add_cases(std::span<const Case>(cases));
        stmt.extra = builder_.add_extra(extra);
        out = builder_.add_stmt(stmt);
        next = q;
        return true;
    }

    bool parse_loop(std::uint32_t position, StmtId& out, std::uint32_t& next) {
        if (!need(position, 17)) return false;
        const std::uint32_t loop_kind = load_u32(code_.data() + position + 1);
        const Range header_raw = add_header(position + 1, 12);
        StringId note_text = 0;
        Range note_raw;
        std::uint32_t p = position + 13;
        if (!parse_note(p, p, note_text, note_raw)) return false;
        std::vector<ExprId> head_args;
        bool head_had_sep = false;
        if (!parse_args(p, head_had_sep, head_args, p)) return false;
        seg0_hit(position, 1);

        const Stop closer{0x55, 0x71};
        std::vector<StmtId> body;
        std::uint32_t q = p;
        int term = -1;
        parse_body(p, &closer, 1, body, q, term);
        std::uint32_t tail_kind = 0;
        std::uint32_t tail_flags = 0;
        Range tail_zeros;
        std::vector<ExprId> tail_args;
        bool tail_had_sep = false;
        std::uint32_t tail_offset = q;
        if (matches_stop(q, closer)) {
            // 源码形态循环尾：`55` + 一条 opcode=71 的布局 A 文本行
            // （kind@+2、lib=0、flags=0x0040、len@+q+10、text@q+14）。
            // 真实样本 0x04C6D524 @2955/@3083：`55 71 08000000 0000 4000
            // 0e000000 "计次循环尾 ()\0" 00000000 36 01`。尾行文本只是
            // 结构标记，不产生代码；按文本行长度推进，避免把文本字节
            // 误当实参（旧逻辑从 q+18 起 parse_args，会吞掉整行）。
            std::uint32_t source_length = 0;
            std::uint32_t source_begin = 0;
            const bool source_tail =
                need(q, 13) &&
                load_u16(code_.data() + q + 8) == 0x0040u &&
                probe_text_code(q + 1, source_length, source_begin);
            if (source_tail) {
                tail_kind = load_u32(code_.data() + q + 2);
                tail_flags = load_u16(code_.data() + q + 8);
                std::uint32_t r = static_cast<std::uint32_t>(
                    static_cast<std::size_t>(source_begin) + source_length + 6);
                reg0_.take(tail_offset + 1);
                q = r;
            } else {
                if (!need(q, 18)) return false;
                tail_kind = load_u32(code_.data() + q + 2);
                tail_flags = load_u32(code_.data() + q + 6);
                tail_zeros = add_header(q + 6, 12);
                std::uint32_t r = q + 18;
                if (!parse_args(r, tail_had_sep, tail_args, r)) return false;
                reg0_.take(tail_offset + 1);
                q = r;
            }
        } else {
            diag_code(5, q, kParseLoopTailMissing,
                      "循环块缺少结束字节 55 71（缺循环尾）");
        }
        bool exact = false;
        const std::uint32_t block_end =
            matches_stop(tail_offset, closer)
                ? tail_offset + 1
                : static_cast<std::uint32_t>(code_.size());
        const std::uint32_t seg1_index =
            record_block(3, position, block_end, exact);

        NodeExtra extra;
        extra.header_raw = header_raw;
        // 第二个 u32（70 头）与 55 71 尾的第二个 u32；0x200000 = IDE 注释块。
        extra.block_flags = load_u32(code_.data() + position + 5);
        extra.tail_kind = tail_kind;
        extra.tail_flags = tail_flags;
        extra.note_raw = note_raw;
        extra.block_kind = static_cast<std::uint16_t>(loop_kind);
        extra.block_seg1 = static_cast<std::uint16_t>(seg1_index);
        extra.end_offset = q;
        extra.reserved = head_had_sep ? 1u : 0u;
        Stmt stmt;
        stmt.kind = StmtKind::Loop;
        stmt.offset = position;
        stmt.text = note_text;
        stmt.u16a = static_cast<std::uint16_t>(loop_kind);
        stmt.u16b = static_cast<std::uint16_t>(tail_kind);
        stmt.u8a = tail_had_sep ? 1 : 0;
        // W12：循环尾 55 71 的原始偏移，供 emit_e 恢复 seg0 登记顺序。
        stmt.aux2 = tail_offset;
        stmt.kids = add_expr_range(head_args);
        stmt.kids2 = add_stmt_range(body);
        stmt.kids3 = add_expr_range(tail_args);
        stmt.blob = tail_zeros;
        stmt.extra = builder_.add_extra(extra);
        out = builder_.add_stmt(stmt);
        next = q;
        return true;
    }

    // ---- 登记/收尾 ----

    void load_registries() {
        const auto& sections = method_.sections;
        reg0_.load(sections.data[0]);
        reg2_.load(sections.data[2]);
        reg3_.load(sections.data[3]);
        reg4_.load(sections.data[4]);
        reg1_.load(sections.data[1]);
        if (sections.data[0].size() % 4 != 0) {
            diag(0, 0, "段 0 长度不是 4 的倍数");
        }
        if (sections.data[1].size() % 9 != 0) {
            diag(1, 0, "段 1 长度不是 9 的倍数");
        }
        if (sections.data[2].size() % 4 != 0) {
            diag(2, 0, "段 2 长度不是 4 的倍数");
        }
        if (sections.data[3].size() % 4 != 0) {
            diag(3, 0, "段 3 长度不是 4 的倍数");
        }
        if (sections.data[4].size() % 4 != 0) {
            diag(4, 0, "段 4 长度不是 4 的倍数");
        }
    }

    StmtId make_root_block(Range children) {
        NodeExtra extra;
        extra.end_offset = static_cast<std::uint32_t>(code_.size());
        Stmt root;
        root.kind = StmtKind::Block;
        root.offset = 0;
        root.kids = children;
        root.extra = builder_.add_extra(extra);
        return builder_.add_stmt(root);
    }

    Range append_offsets(const OffsetRegistry& registry) {
        Range range;
        range.begin = static_cast<std::uint32_t>(arena_.seg_offsets.size());
        range.count = static_cast<std::uint32_t>(registry.count());
        arena_.seg_offsets.insert(arena_.seg_offsets.end(),
                                  registry.offsets().begin(),
                                  registry.offsets().end());
        return range;
    }

    Range append_seg1() {
        Range range;
        range.begin = static_cast<std::uint32_t>(arena_.seg1_records.size());
        range.count = static_cast<std::uint32_t>(reg1_.count());
        for (const Seg1Rec& record : reg1_.all()) {
            arena_.seg1_records.push_back(record);
        }
        return range;
    }

    void report_unconsumed() {
        auto report = [&](std::uint8_t segment, const OffsetRegistry& registry) {
            const auto& flags = registry.used_flags();
            const auto& offsets = registry.offsets();
            for (std::size_t i = 0; i < flags.size(); ++i) {
                if (flags[i] == 0) {
                    diag(segment, offsets[i],
                         "未消费的段 " + std::to_string(segment) + " 登记");
                }
            }
            program_.registry.entries[segment] +=
                static_cast<std::uint32_t>(registry.count());
            program_.registry.consumed[segment] +=
                static_cast<std::uint32_t>(registry.consumed_count());
        };
        report(0, reg0_);
        report(2, reg2_);
        report(3, reg3_);
        report(4, reg4_);
        const auto& flags = reg1_.used_flags();
        for (std::size_t i = 0; i < flags.size(); ++i) {
            if (flags[i] == 0) {
                diag(1, reg1_.all()[i].start, "未消费的段 1 登记");
            }
        }
        program_.registry.entries[1] +=
            static_cast<std::uint32_t>(reg1_.count());
        program_.registry.consumed[1] +=
            static_cast<std::uint32_t>(reg1_.consumed_count());
    }

    const model::Method& method_;
    ast::Program& program_;
    AstArena& arena_;
    AstBuilder& builder_;
    const NameTables& names_;
    const ParseEOptions& options_;
    std::uint32_t method_index_;
    ParsePhaseTotals* trace_ = nullptr;
    std::span<const std::uint8_t> code_;
    OffsetRegistry reg0_;
    OffsetRegistry reg2_;
    OffsetRegistry reg3_;
    OffsetRegistry reg4_;
    Seg1Registry reg1_;
    std::uint32_t extra_offsets_begin_ = 0;
    std::uint32_t depth_ = 0;
    bool failed_ = false;
    std::uint32_t error_offset_ = 0;
    std::string error_message_;
};

// ---------- 声明转换 ----------

ast::VarDecl make_var_decl(const model::Variable& variable, AstBuilder& builder,
                           NameTables& names, StringId file_id) {
    ast::VarDecl decl;
    decl.tag = variable.tag;
    decl.type = variable.type_code;
    decl.flags = variable.flags;
    decl.dims = variable.dims;
    decl.dim_lens = builder.add_dim_lens(variable.dim_lengths);
    decl.name = intern_cached(names, builder, variable.name);
    decl.remark = intern_cached(names, builder, variable.remark);
    decl.extra_bytes = builder.add_blob(variable.extra);
    decl.loc.file_id = file_id;
    decl.loc.byte_offset = static_cast<std::uint32_t>(variable.raw_offset);
    return decl;
}

ast::VarDecl make_var_decl(const model::GlobalVar& variable, AstBuilder& builder,
                           NameTables& names, StringId file_id) {
    ast::VarDecl decl;
    decl.tag = variable.tag;
    decl.type = variable.type_code;
    decl.flags = variable.flags;
    decl.dims = variable.dims;
    decl.dim_lens = builder.add_dim_lens(variable.dim_lengths);
    decl.name = intern_cached(names, builder, variable.name);
    decl.remark = intern_cached(names, builder, variable.remark);
    decl.extra_bytes = builder.add_blob(variable.extra);
    decl.loc.file_id = file_id;
    decl.loc.byte_offset = static_cast<std::uint32_t>(variable.raw_offset);
    return decl;
}

// W9d：.e 节点只有方法内偏移；补上文件与 byte_offset，行/列保持 0。
void assign_body_locations(ast::Program& program, StringId file_id) {
    const auto set_ref = [&program, file_id](RefId id, std::uint32_t offset) {
        if (id == 0 || id > program.arena.ref_locs.size()) return;
        ast::SourceLoc& loc = program.arena.ref_locs[id - 1];
        if (loc.known()) return;  // 保留更精确的位置
        loc.file_id = file_id;
        loc.byte_offset = offset;
    };
    for (Stmt& stmt : program.arena.stmts) {
        stmt.loc.file_id = file_id;
        stmt.loc.byte_offset = stmt.offset;
        set_ref(stmt.ref, stmt.offset);
    }
    for (Expr& expr : program.arena.exprs) {
        expr.loc.file_id = file_id;
        expr.loc.byte_offset = expr.offset;
        set_ref(expr.ref, expr.offset);
    }
}

LitKind lit_from_constant(model::ConstantKind kind) {
    switch (kind) {
        case model::ConstantKind::Number: return LitKind::Double;
        case model::ConstantKind::Bool: return LitKind::Bool;
        case model::ConstantKind::Date: return LitKind::Date;
        case model::ConstantKind::Text: return LitKind::Text;
        case model::ConstantKind::Resource: return LitKind::ByteSet;
        case model::ConstantKind::Unknown: return LitKind::Empty;
    }
    return LitKind::Empty;
}

}  // namespace

// 由 CLI 在 parse_e 前设置 .e 路径（W9d）。未设置时 SourceLoc.file_id=0。
void set_default_source_path(std::string_view path) {
    g_default_source_path.assign(path.data(), path.size());
}

common::Result<ast::Program> parse_e(
    const model::ProgramSegment& program,
    const model::ResourceSegment* resource,
    const ParseEOptions& options) {
    const bool trace = std::getenv("ECXX_STAGE_TRACE") != nullptr;
    const auto trace_begin = std::chrono::steady_clock::now();
    double trace_decl_ms = 0;
    double trace_body_ms = 0;
    double trace_finish_ms = 0;
    ast::Program result;
    AstBuilder builder(result.arena);
    NameTables names;
    const StringId source_file =
        g_default_source_path.empty() ? 0 : builder.intern(g_default_source_path);

    std::size_t code_bytes = 0;
    std::size_t seg_offset_estimate = 0;
    std::size_t seg1_estimate = 0;
    for (const model::Method& method : program.methods) {
        code_bytes += method.sections.data[5].size();
        seg_offset_estimate +=
            (method.sections.data[0].size() + method.sections.data[2].size() +
             method.sections.data[3].size() + method.sections.data[4].size()) /
            4;
        seg1_estimate += method.sections.data[1].size() / 9;
    }
    result.arena.reserve(code_bytes / 8 + program.methods.size() * 2 + 64,
                         code_bytes / 6 + 64, code_bytes / 24 + 64);
    // arena 的六段登记/维长表不在 AstArena::reserve 的估算内；提前按模型
    // 精确量预留，避免逐方法 append 时反复整块扩容拷贝。
    result.arena.seg_offsets.reserve(seg_offset_estimate + 8);
    result.arena.seg1_records.reserve(seg1_estimate + 8);
    // 变量区间与声明向量：真实模块可达数万变量，先算总量一次预留。
    std::size_t var_estimate =
        program.globals.size() + program.methods.size();
    std::size_t dim_estimate = 0;
    const auto count_vars = [&var_estimate, &dim_estimate](
                                const auto& table) {
        var_estimate += table.vars.size();
        for (const auto& var : table.vars) {
            dim_estimate += var.dim_lengths.size();
        }
    };
    for (const model::Assembly& assembly : program.assemblies) {
        count_vars(assembly.members);
    }
    for (const model::TypeDecl& type : program.types) {
        count_vars(type.members);
    }
    for (const model::Method& method : program.methods) {
        count_vars(method.params);
        count_vars(method.locals);
    }
    for (const model::DllCommand& dll : program.dlls) {
        count_vars(dll.params);
    }
    // 类型成员在 declarations/TypeDecl 两处各追加一次（保持原行为）。
    for (const model::TypeDecl& type : program.types) {
        var_estimate += type.members.vars.size();
    }
    result.vars.reserve(var_estimate);
    result.arena.dim_lens.reserve(dim_estimate + 8);
    result.methods.reserve(program.methods.size());
    result.assemblies.reserve(program.assemblies.size());
    result.consts.reserve(resource == nullptr ? 0 : resource->constants.size());
    result.dlls.reserve(program.dlls.size());
    result.windows.reserve(resource == nullptr ? 0 : resource->windows.size());
    // 诊断数量与未消费登记同量级（client 最大模块约 2×方法数）。
    result.diagnostics.reserve(program.methods.size() * 2 + 32);
    // 文本/备注缓存按唯一文本量级预留（实测唯一率约 1/4～1/20）。
    names.text_cache.reserve(program.methods.size() * 2 + 64);

    // 支持库短名：libs[0]=krnln 占位；核心命令用 lib=0。
    names.libraries.reserve(program.support_libs.size());
    result.library_declarations.reserve(program.support_libs.size());
    for (std::size_t i = 0; i < program.support_libs.size(); ++i) {
        const model::SupportLib& library = program.support_libs[i];
        names.libraries.push_back(
            intern_cached(names, builder, library.short_name));
        // 0x300 库表声明：只供后续支持库加载校验，不写回 .e/txt/obj。
        ast::SupportLibDeclaration declaration;
        declaration.index = static_cast<std::uint32_t>(i);
        declaration.short_name = names.libraries.back();
        declaration.guid = builder.intern(library.guid);
        declaration.major = builder.intern(library.major);
        declaration.minor = builder.intern(library.minor);
        declaration.command_count_limit = library.command_count_limit;
        result.library_declarations.push_back(declaration);
    }
    result.libraries = names.libraries;

    // 0x500 符号名：本模块段由 CLI 在 parse_e 前解析并置为活动上下文。
    if (const model::ModuleInfo* modules = model::active_module_info()) {
        names.symbols.reserve(modules->symbols.entries.size());
        for (const model::SymbolName& symbol : modules->symbols.entries) {
            if (symbol.name.empty()) continue;
            names.symbols.emplace(
                symbol.tag, intern_cached(names, builder, symbol.name));
        }
    }

    auto add_variable = [&](const auto& variable) -> ast::VarDecl {
        ast::VarDecl decl =
            make_var_decl(variable, builder, names, source_file);
        if (options.fill_names) {
            names.variables[decl.tag] = decl.name;
        }
        // `3A 21` 链基判定需要全工程数组变量（含全局/程序集成员/类型成员；
        // 无维数但带数组标志的参数/变量也要计入）。
        if (decl.tag != 0 &&
            (decl.dims != 0 || (decl.flags & 8u) != 0 ||
             (decl.type & 0x20000000u) != 0)) {
            names.variable_dims_all[decl.tag] = decl.dims != 0 ? decl.dims : 1;
        }
        return decl;
    };

    // 全局变量
    {
        // R20/A4：旧 t2e（<=253b1ff）把项目自身的公开全局写成 0x200；而在
        // `.e` 中 0x200 的真实语义是“属于 0x0C 记录里的依赖模块”。读取时
        // 按本文件所有 0x0C 记录的 0x05（全局）区间区分：
        //   - TAG 落在任一模块的 0x05 区间 → 模块全局，保留 0x200；
        //   - 否则 → 旧编码的自身公开，归一到 0x100。
        // 迁移发生在 AST 入口，随后 e2t/ec/exe/check 统一看到 0x100。
        // 区间数通常 <100、全局数同量级，线性扫描足够（无 O(n²) 风险）。
        std::vector<std::pair<std::uint32_t, std::uint32_t>> module_globals;
        if (const model::ModuleInfo* info = model::active_module_info()) {
            for (const model::ModuleRecord& record : info->modules.modules) {
                for (const model::ModuleSpace& space : record.spaces) {
                    if ((space.tag >> 24) != 0x05u || space.count == 0) {
                        continue;
                    }
                    if ((space.tag & 0x00FFFF00u) == 0) continue;  // 占位
                    module_globals.emplace_back(space.tag, space.count);
                }
            }
        }
        const auto owned_by_module = [&module_globals](std::uint32_t tag) {
            for (const auto& [first, count] : module_globals) {
                if (tag >= first && tag - first < count) return true;
            }
            return false;
        };
        Range globals;
        globals.begin = static_cast<std::uint32_t>(result.vars.size());
        for (const model::GlobalVar& global : program.globals) {
            ast::VarDecl decl = add_variable(global);
            if ((decl.flags & 0x200u) != 0 && !owned_by_module(decl.tag)) {
                decl.flags = (decl.flags & ~0x200u) | 0x100u;
            }
            result.vars.push_back(std::move(decl));
        }
        globals.count =
            static_cast<std::uint32_t>(result.vars.size()) - globals.begin;
        result.globals = globals;
    }

    // 方法名/DLL 名先建表，供 Ref.name 回填。
    for (const model::Method& method : program.methods) {
        names.methods[method.tag] =
            intern_cached(names, builder, method.name);
    }
    for (const model::DllCommand& dll : program.dlls) {
        names.dlls[dll.tag] = intern_cached(names, builder, dll.name);
    }

    // 常量表（资源段 0x400）
    if (resource != nullptr) {
        result.consts.reserve(resource->constants.size());
        for (const model::Constant& constant : resource->constants) {
            ast::ConstDecl decl;
            decl.tag = constant.tag;
            decl.flags = constant.flags;
            decl.kind = lit_from_constant(constant.kind);
            decl.name = intern_cached(names, builder, constant.name);
            decl.remark = intern_cached(names, builder, constant.remark);
            if (constant.kind == model::ConstantKind::Number ||
                constant.kind == model::ConstantKind::Date) {
                decl.value = double_bits(constant.double_value);
            } else if (constant.kind == model::ConstantKind::Bool) {
                decl.value = constant.bool_value ? 0xFFFFu : 0;
            } else if (constant.kind == model::ConstantKind::Text) {
                decl.text =
                    intern_cached(names, builder, constant.text_utf8);
            } else {
                decl.bytes = builder.add_blob(constant.bytes);
            }
            decl.raw = builder.add_blob(constant.raw_block);
            decl.loc.file_id = source_file;
            decl.loc.byte_offset = static_cast<std::uint32_t>(constant.raw_offset);
            result.consts.push_back(decl);
            if (options.fill_names) {
                names.constants[decl.tag] = decl.name;
            }
        }
    }

    // 程序集成员 + 类型成员 + 方法参数/局部变量。
    std::vector<std::pair<Range, Range>> method_var_ranges(program.methods.size());
    for (const model::Assembly& assembly : program.assemblies) {
        for (const model::Variable& member : assembly.members.vars) {
            result.vars.push_back(add_variable(member));
        }
    }
    for (const model::TypeDecl& type : program.types) {
        for (const model::Variable& member : type.members.vars) {
            (void)add_variable(member);
        }
    }
    for (std::size_t i = 0; i < program.methods.size(); ++i) {
        const model::Method& method = program.methods[i];
        Range params;
        params.begin = static_cast<std::uint32_t>(result.vars.size());
        for (const model::Variable& parameter : method.params.vars) {
            result.vars.push_back(add_variable(parameter));
        }
        params.count =
            static_cast<std::uint32_t>(result.vars.size()) - params.begin;
        Range locals;
        locals.begin = static_cast<std::uint32_t>(result.vars.size());
        for (const model::Variable& local : method.locals.vars) {
            result.vars.push_back(add_variable(local));
        }
        locals.count = static_cast<std::uint32_t>(result.vars.size()) - locals.begin;
        method_var_ranges[i] = {params, locals};
    }

    // 类型 / DLL / 窗口声明。
    result.types.reserve(program.types.size());
    for (const model::TypeDecl& type : program.types) {
        ast::TypeDecl decl;
        decl.tag = type.tag;
        decl.flag = type.flag;
        decl.name = intern_cached(names, builder, type.name);
        decl.remark = intern_cached(names, builder, type.remark);
        decl.loc.file_id = source_file;
        decl.loc.byte_offset = static_cast<std::uint32_t>(type.raw_offset);
        decl.members.begin = static_cast<std::uint32_t>(result.vars.size());
        for (const model::Variable& member : type.members.vars) {
            result.vars.push_back(
                make_var_decl(member, builder, names, source_file));
        }
        decl.members.count =
            static_cast<std::uint32_t>(result.vars.size()) - decl.members.begin;
        result.types.push_back(decl);
    }

    // 0x500 符号名类型别名：`.e` 的方法体可能用符号 TAG 引用一个实际由
    // 另一 TAG 声明的类型（名称连接阶段按名绑定）。只登记当前类型表/
    // 0x49 类程序集里存在且同名的唯一声明；不写回 `.e`/txt，只供
    // data_layout 建布局索引、模块调用回绑与 LinkPlan 依赖解析时复用
    // （Program::type_code_aliases）。
    {
        std::unordered_map<StringId, std::uint32_t> type_by_name;
        std::unordered_set<StringId> duplicate_names;
        std::unordered_set<std::uint32_t> declared_tags;
        type_by_name.reserve(result.types.size() * 2 + 1);
        declared_tags.reserve(result.types.size() * 2 + 1);
        for (const ast::TypeDecl& type : result.types) {
            declared_tags.insert(type.tag);
            if (type.name == 0) continue;
            if (!type_by_name.emplace(type.name, type.tag).second) {
                duplicate_names.insert(type.name);
            }
        }
        for (const auto& [tag, name] : names.symbols) {
            if ((tag >> 24) != 0x41u || tag == 0) continue;
            if (declared_tags.find(tag) != declared_tags.end()) continue;
            if (duplicate_names.find(name) != duplicate_names.end()) continue;
            const auto found = type_by_name.find(name);
            if (found == type_by_name.end() || found->second == tag) continue;
            result.type_code_aliases.emplace_back(tag, found->second);
        }

        // 0x49 旧类程序集别名：方法体里的类变量/接收者可能仍用旧导入 TAG
        // （0x500 符号段），而当前声明的类程序集使用新 TAG。只登记“当前
        // 0x49 程序集中该名字唯一”的映射；同名多候选/无候选一律不猜。
        // 必须遍历模型 program.assemblies：result.assemblies 稍后才构造。
        {
            std::unordered_map<StringId, std::uint32_t> assembly_by_name;
            std::unordered_set<StringId> duplicate_assembly_names;
            std::unordered_set<std::uint32_t> declared_assembly_tags;
            assembly_by_name.reserve(program.assemblies.size() * 2 + 1);
            declared_assembly_tags.reserve(program.assemblies.size() * 2 + 1);
            for (const model::Assembly& assembly : program.assemblies) {
                if ((assembly.tag >> 24) != 0x49u || assembly.tag == 0) {
                    continue;
                }
                declared_assembly_tags.insert(assembly.tag);
                if (assembly.name.empty()) continue;
                const StringId name =
                    intern_cached(names, builder, assembly.name);
                if (name == 0) continue;
                if (!assembly_by_name.emplace(name, assembly.tag).second) {
                    duplicate_assembly_names.insert(name);
                }
            }
            for (const auto& [tag, name] : names.symbols) {
                if ((tag >> 24) != 0x49u || tag == 0) continue;
                if (declared_assembly_tags.find(tag) !=
                    declared_assembly_tags.end()) {
                    continue;
                }
                if (duplicate_assembly_names.find(name) !=
                    duplicate_assembly_names.end()) {
                    continue;
                }
                const auto found = assembly_by_name.find(name);
                if (found == assembly_by_name.end() ||
                    found->second == tag ||
                    (found->second >> 24) != 0x49u) {
                    continue;
                }
                result.type_code_aliases.emplace_back(tag, found->second);
            }
        }
        std::sort(result.type_code_aliases.begin(),
                  result.type_code_aliases.end());
        result.type_code_aliases.erase(
            std::unique(result.type_code_aliases.begin(),
                        result.type_code_aliases.end()),
            result.type_code_aliases.end());
    }
    result.dlls.reserve(program.dlls.size());
    for (const model::DllCommand& dll : program.dlls) {
        ast::DllDecl decl;
        decl.tag = dll.tag;
        decl.flag = dll.flag;
        decl.ret_type = dll.return_type;
        decl.name = intern_cached(names, builder, dll.name);
        decl.remark = intern_cached(names, builder, dll.remark);
        decl.dll_name = intern_cached(names, builder, dll.dll_name);
        decl.func_name = intern_cached(names, builder, dll.function_name);
        decl.loc.file_id = source_file;
        decl.loc.byte_offset = static_cast<std::uint32_t>(dll.raw_offset);
        decl.params.begin = static_cast<std::uint32_t>(result.vars.size());
        for (const model::Variable& parameter : dll.params.vars) {
            result.vars.push_back(
                make_var_decl(parameter, builder, names, source_file));
        }
        decl.params.count =
            static_cast<std::uint32_t>(result.vars.size()) - decl.params.begin;
        result.dlls.push_back(decl);
    }
    if (resource != nullptr) {
        result.windows.reserve(resource->windows.size());
        for (const model::WindowHeader& window : resource->windows) {
            ast::Window decl;
            decl.asm_tag = window.asm_tag;
            decl.self_tag = window.self_tag;
            decl.name = intern_cached(names, builder, window.name);
            decl.remark = intern_cached(names, builder, window.remark);
            result.windows.push_back(decl);
        }
    }

    // 按程序集分组方法，保证 Assembly.methods 是连续区间。
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> by_owner;
    by_owner.reserve(program.assemblies.size() * 2 + 1);
    for (std::size_t i = 0; i < program.methods.size(); ++i) {
        by_owner[program.methods[i].owner].push_back(
            static_cast<std::uint32_t>(i));
    }
    std::vector<std::uint8_t> method_used(program.methods.size(), 0);
    std::vector<const model::Method*> method_models;
    method_models.reserve(program.methods.size());
    result.assemblies.reserve(program.assemblies.size());
    for (const model::Assembly& assembly : program.assemblies) {
        ast::Assembly decl;
        decl.tag = assembly.tag;
        decl.attr = assembly.attr;
        decl.base = assembly.base;
        decl.loc.file_id = source_file;
        decl.loc.byte_offset = static_cast<std::uint32_t>(assembly.raw_offset);
        decl.name = intern_cached(names, builder, assembly.name);
        decl.remark = intern_cached(names, builder, assembly.remark);
        decl.members.begin = 0;
        decl.members.count = 0;
        // 成员区间：前面已按程序集连续追加，重新定位。
        // 用累加器记录每个程序集的成员起点，避免二次扫描整个 vars。
        // （成员在下方单独补全。）
        Range methods;
        methods.begin = static_cast<std::uint32_t>(result.methods.size());
        const auto found = by_owner.find(assembly.tag);
        if (found != by_owner.end()) {
            for (const std::uint32_t index : found->second) {
                const model::Method& source = program.methods[index];
                ast::Method method;
                method.name = intern_cached(names, builder, source.name);
                method.remark = intern_cached(names, builder, source.remark);
                method.tag = source.tag;
                method.owner = source.owner;
                method.attr = source.attr;
                method.ret_type = source.return_type;
                method.loc.file_id = source_file;
                method.loc.byte_offset =
                    static_cast<std::uint32_t>(source.raw_offset);
                method.params = method_var_ranges[index].first;
                method.locals = method_var_ranges[index].second;
                // R15-9：header-only 解析也要能判定 19B 声明桩
                // （method_has_implementation）并给增量 body 解析留下映射。
                method.extra.origin =
                    static_cast<std::uint8_t>(ast::Origin::FromE);
                method.extra.code_len = static_cast<std::uint32_t>(
                    source.sections.data[5].size());
                method.extra.seg0.count =
                    static_cast<std::uint32_t>(source.sections.data[0].size() / 4);
                method.extra.seg1.count =
                    static_cast<std::uint32_t>(source.sections.data[1].size() / 9);
                method.extra.seg2.count =
                    static_cast<std::uint32_t>(source.sections.data[2].size() / 4);
                method.extra.seg3.count =
                    static_cast<std::uint32_t>(source.sections.data[3].size() / 4);
                method.extra.seg4.count =
                    static_cast<std::uint32_t>(source.sections.data[4].size() / 4);
                result.methods.push_back(method);
                result.method_model_indices.push_back(
                    static_cast<std::uint32_t>(index));
                method_models.push_back(&source);
                method_used[index] = 1;
            }
        }
        methods.count =
            static_cast<std::uint32_t>(result.methods.size()) - methods.begin;
        decl.methods = methods;
        // 保留 .e/.ec 程序集方法表的声明序 TAG 表：模块 .ec 的方法记录
        // 物理顺序不可靠（ECL 编译期重排），类 vtable 必须按此表恢复。
        decl.method_decl_tags = assembly.method_tags;
        result.assemblies.push_back(decl);
    }
    // 未归属方法兜底。
    {
        Range unowned;
        unowned.begin = static_cast<std::uint32_t>(result.methods.size());
        for (std::size_t i = 0; i < program.methods.size(); ++i) {
            if (method_used[i] != 0) continue;
            const model::Method& source = program.methods[i];
            ast::Method method;
            method.name = intern_cached(names, builder, source.name);
            method.remark = intern_cached(names, builder, source.remark);
            method.tag = source.tag;
            method.owner = source.owner;
            method.attr = source.attr;
            method.ret_type = source.return_type;
            method.loc.file_id = source_file;
            method.loc.byte_offset =
                static_cast<std::uint32_t>(source.raw_offset);
            method.params = method_var_ranges[i].first;
            method.locals = method_var_ranges[i].second;
            method.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromE);
            method.extra.code_len =
                static_cast<std::uint32_t>(source.sections.data[5].size());
            method.extra.seg0.count =
                static_cast<std::uint32_t>(source.sections.data[0].size() / 4);
            method.extra.seg1.count =
                static_cast<std::uint32_t>(source.sections.data[1].size() / 9);
            method.extra.seg2.count =
                static_cast<std::uint32_t>(source.sections.data[2].size() / 4);
            method.extra.seg3.count =
                static_cast<std::uint32_t>(source.sections.data[3].size() / 4);
            method.extra.seg4.count =
                static_cast<std::uint32_t>(source.sections.data[4].size() / 4);
            result.methods.push_back(method);
            result.method_model_indices.push_back(
                static_cast<std::uint32_t>(i));
            method_models.push_back(&source);
        }
        unowned.count =
            static_cast<std::uint32_t>(result.methods.size()) - unowned.begin;
        result.unowned_methods = unowned;
    }

    // 成员区间补全：成员在全局变量之后、按程序集顺序连续追加。
    {
        std::size_t cursor = result.globals.begin + result.globals.count;
        for (std::size_t i = 0; i < program.assemblies.size(); ++i) {
            result.assemblies[i].members.begin =
                static_cast<std::uint32_t>(cursor);
            result.assemblies[i].members.count = static_cast<std::uint32_t>(
                program.assemblies[i].members.vars.size());
            cursor += program.assemblies[i].members.vars.size();
        }
    }

    const auto trace_decl_done = std::chrono::steady_clock::now();
    trace_decl_ms = std::chrono::duration<double, std::milli>(
                        trace_decl_done - trace_begin)
                        .count();
    ParsePhaseTotals phase_totals;
    if (options.parse_bodies) {
        for (std::size_t i = 0; i < result.methods.size(); ++i) {
            MethodParser parser(*method_models[i], result,
                                static_cast<std::uint32_t>(i), builder, names,
                                options, trace ? &phase_totals : nullptr);
            parser.parse();
        }
    }
    const auto trace_body_done = std::chrono::steady_clock::now();
    trace_body_ms = std::chrono::duration<double, std::milli>(
                        trace_body_done - trace_decl_done)
                        .count();
    assign_body_locations(result, source_file);
    if (trace) {
        trace_finish_ms = std::chrono::duration<double, std::milli>(
                              std::chrono::steady_clock::now() -
                              trace_body_done)
                              .count();
        std::fprintf(stderr,
                     "stage-trace: parse_e phases registries=%.1fms "
                     "body=%.1fms append=%.1fms unconsumed=%.1fms\n",
                     phase_totals.registries_ms, phase_totals.body_ms,
                     phase_totals.append_ms, phase_totals.unconsumed_ms);
        {
            std::size_t ref_kinds[16] = {};
            for (const ast::Ref& ref : result.arena.refs) {
                const auto kind = static_cast<std::size_t>(ref.kind);
                if (kind < 16) ++ref_kinds[kind];
            }
            std::size_t call_exprs = 0;
            std::size_t text_literals = 0;
            std::unordered_set<StringId> unique_texts;
            std::size_t stmt_texts = 0;
            std::unordered_set<StringId> unique_stmt_texts;
            for (const ast::Expr& expr : result.arena.exprs) {
                if (expr.kind == ast::ExprKind::CallExpr) ++call_exprs;
                if (expr.kind == ast::ExprKind::Literal &&
                    expr.lit_kind == static_cast<std::uint8_t>(
                                         ast::LitKind::Text)) {
                    ++text_literals;
                    if (expr.text != 0) unique_texts.insert(expr.text);
                }
            }
            for (const ast::Stmt& stmt : result.arena.stmts) {
                if (stmt.text != 0) {
                    ++stmt_texts;
                    unique_stmt_texts.insert(stmt.text);
                }
            }
            std::fprintf(stderr,
                         "stage-trace: parse_e text literals=%zu unique=%zu "
                         "stmt_texts=%zu unique=%zu\n",
                         text_literals, unique_texts.size(), stmt_texts,
                         unique_stmt_texts.size());
            std::fprintf(
                stderr,
                "stage-trace: parse_e refs core=%zu lib=%zu libconst=%zu "
                "typeenum=%zu method=%zu variable=%zu member=%zu const=%zu "
                "dll=%zu subptr=%zu module=%zu calls=%zu texts=%zu\n",
                ref_kinds[static_cast<std::size_t>(ast::RefKind::Core)],
                ref_kinds[static_cast<std::size_t>(ast::RefKind::Lib)],
                ref_kinds[static_cast<std::size_t>(ast::RefKind::LibConst)],
                ref_kinds[static_cast<std::size_t>(ast::RefKind::TypeEnum)],
                ref_kinds[static_cast<std::size_t>(ast::RefKind::Method)],
                ref_kinds[static_cast<std::size_t>(ast::RefKind::Variable)],
                ref_kinds[static_cast<std::size_t>(ast::RefKind::Member)],
                ref_kinds[static_cast<std::size_t>(ast::RefKind::Constant)],
                ref_kinds[static_cast<std::size_t>(ast::RefKind::Dll)],
                ref_kinds[static_cast<std::size_t>(ast::RefKind::SubPtr)],
                ref_kinds[static_cast<std::size_t>(ast::RefKind::Module)],
                call_exprs, text_literals);
        }
        std::fprintf(
            stderr,
            "stage-trace: parse_e decl=%.1fms body=%.1fms finish=%.1fms "
            "methods=%zu vars=%zu strings=%zu diag=%zu\n"
            "stage-trace: parse_e arena stmt=%zu/%zu expr=%zu/%zu "
            "ref=%zu/%zu stmtc=%zu/%zu exprc=%zu/%zu extra=%zu/%zu "
            "case=%zu/%zu dim=%zu/%zu segoff=%zu/%zu seg1=%zu/%zu "
            "seg0x=%zu/%zu blob=%zu/%zu reg=%u/%u,%u/%u,%u/%u,%u/%u,%u/%u\n",
            trace_decl_ms, trace_body_ms, trace_finish_ms,
            result.methods.size(), result.vars.size(),
            result.arena.strings.size(), result.diagnostics.size(),
            result.arena.stmts.size(), result.arena.stmts.capacity(),
            result.arena.exprs.size(), result.arena.exprs.capacity(),
            result.arena.refs.size(), result.arena.refs.capacity(),
            result.arena.stmt_children.size(),
            result.arena.stmt_children.capacity(),
            result.arena.expr_children.size(),
            result.arena.expr_children.capacity(),
            result.arena.extras.size(), result.arena.extras.capacity(),
            result.arena.cases.size(), result.arena.cases.capacity(),
            result.arena.dim_lens.size(), result.arena.dim_lens.capacity(),
            result.arena.seg_offsets.size(),
            result.arena.seg_offsets.capacity(),
            result.arena.seg1_records.size(),
            result.arena.seg1_records.capacity(),
            result.arena.seg0_extra_offsets.size(),
            result.arena.seg0_extra_offsets.capacity(),
            result.arena.blobs.size(), result.arena.blobs.capacity(),
            result.registry.entries[0], result.registry.consumed[0],
            result.registry.entries[1], result.registry.consumed[1],
            result.registry.entries[2], result.registry.consumed[2],
            result.registry.entries[3], result.registry.consumed[3],
            result.registry.entries[4], result.registry.consumed[4]);
    }
    return result;
}

namespace {

// R15-9：增量 body 解析需要复用 header 解析建立的名称表。直接按已解析的
// AST 声明重建（StringId 已驻留，无 GBK 解码/去重开销）；0x500 符号名在
// 活动模块上下文仍有效时按原文重新驻留（StringInterner 去重，ID 不变）。
void rebuild_body_name_tables(const ast::Program& result, AstBuilder& builder,
                              NameTables& names) {
    names.methods.reserve(result.methods.size() * 2 + 1);
    for (const ast::Method& method : result.methods) {
        if (method.tag != 0) names.methods.emplace(method.tag, method.name);
    }
    names.variables.reserve(result.vars.size() * 2 + 1);
    names.variable_dims_all.reserve(result.vars.size() * 2 + 1);
    for (const ast::VarDecl& var : result.vars) {
        if (var.tag != 0) {
            names.variables.emplace(var.tag, var.name);
            if (var.dims != 0 || (var.flags & 8u) != 0 ||
                (var.type & 0x20000000u) != 0) {
                names.variable_dims_all.emplace(var.tag,
                                                var.dims != 0 ? var.dims : 1);
            }
        }
    }
    names.constants.reserve(result.consts.size() * 2 + 1);
    for (const ast::ConstDecl& decl : result.consts) {
        if (decl.tag != 0) names.constants.emplace(decl.tag, decl.name);
    }
    names.dlls.reserve(result.dlls.size() * 2 + 1);
    for (const ast::DllDecl& decl : result.dlls) {
        if (decl.tag != 0) names.dlls.emplace(decl.tag, decl.name);
    }
    names.libraries = result.libraries;
    if (const model::ModuleInfo* modules = model::active_module_info()) {
        names.symbols.reserve(modules->symbols.entries.size());
        for (const model::SymbolName& symbol : modules->symbols.entries) {
            if (symbol.name.empty()) continue;
            names.symbols.emplace(symbol.tag,
                                  intern_cached(names, builder, symbol.name));
        }
    }
}

}  // namespace

struct ParseEBodySession::Impl {
    Impl(const model::ProgramSegment& p, ast::Program& r,
         const ParseEOptions& o)
        : program(p), result(r), options(o), builder(r.arena) {
        rebuild_body_name_tables(result, builder, names);
    }

    const model::ProgramSegment& program;
    ast::Program& result;
    ParseEOptions options;
    AstBuilder builder;
    NameTables names;
};

ParseEBodySession::ParseEBodySession(const model::ProgramSegment& program,
                                     ast::Program& result,
                                     const ParseEOptions& options)
    : impl_(std::make_unique<Impl>(program, result, options)) {}

ParseEBodySession::~ParseEBodySession() = default;
ParseEBodySession::ParseEBodySession(ParseEBodySession&&) noexcept = default;
ParseEBodySession& ParseEBodySession::operator=(
    ParseEBodySession&&) noexcept = default;

common::Status ParseEBodySession::parse(
    const std::vector<std::uint32_t>& method_indices) {
    Impl& state = *impl_;
    if (state.result.method_model_indices.size() !=
        state.result.methods.size()) {
        return common::Status::failure(
            "parse_e_bodies: Program.method_model_indices 与方法表不一致");
    }
    const auto start = std::chrono::steady_clock::now();
    std::size_t parsed = 0;
    for (const std::uint32_t index : method_indices) {
        if (index >= state.result.methods.size()) continue;
        if (state.result.methods[index].body != 0) continue;  // 已解析
        const std::uint32_t model_index =
            state.result.method_model_indices[index];
        if (model_index >= state.program.methods.size()) continue;
        MethodParser parser(state.program.methods[model_index], state.result,
                            index, state.builder, state.names, state.options,
                            nullptr);
        parser.parse();
        ++parsed;
    }
    if (std::getenv("ECXX_STAGE_TRACE") != nullptr) {
        const double ms =
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - start)
                .count();
        std::fprintf(stderr,
                     "stage-trace: parse_e_bodies methods=%zu total=%zu "
                     "elapsed=%.1fms\n",
                     parsed, state.result.methods.size(), ms);
    }
    return common::Status{};
}

common::Status parse_e_bodies(
    const model::ProgramSegment& program, ast::Program& result,
    const std::vector<std::uint32_t>& method_indices,
    const ParseEOptions& options) {
    ParseEBodySession session(program, result, options);
    return session.parse(method_indices);
}

void parse_e_finish_bodies(ast::Program& result) {
    AstBuilder builder(result.arena);
    const StringId source_file =
        g_default_source_path.empty() ? 0 : builder.intern(g_default_source_path);
    assign_body_locations(result, source_file);
}

}  // namespace ecxx::codec
