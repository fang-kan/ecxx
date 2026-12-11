// ecxx — 绑定（整理）：表达式/接收者归一化与未绑定语句改写
#include "bind/bind_internal.h"

namespace ecxx::bind {
namespace bind_detail {

// ---------- 窗口程序集隐式接收者 ----------
//
// ECL 在窗口程序集方法内把裸属性名（`标题 ＝ “X”`）绑定为窗口自身属性。
// 解析顺序严格为 局部 → 参数 → 程序集成员 → 全局；只有四级都不命中且
// 当前程序集关联窗口类时才改写为 Member(窗口对象, 属性)。非窗口程序集
// 保持原规则（BIND_NOT_FOUND），避免遮蔽/歧义。
//
// 这里只做 AST 改写（TAG 已由 assign_tags 分配）：
//   RefExpr(变量名) → Member(RefExpr(窗口), Ref(属性))
// 属性和窗口引用都直接写好 bound/tag；窗口程序集 TAG 在 t2e/exe 后续
// assign_window_tags 中被重映射（refs 全表扫描），因此这里用当前
// Window.self_tag 即可。

namespace {

// string_view 键集合：键指向符号表 / 字符串 arena 中稳定存在的 std::string，
// 生命周期覆盖本轮改写；集合本身不复制字符串。
using NameViewSet =
    std::unordered_set<std::string_view, std::hash<std::string_view>,
                       std::equal_to<std::string_view>>;

// 程序级窗口属性索引（每次 rewrite_implicit_receivers 构建一次）：
// 精确名 → 首个属性下标；eg_name → 首个属性下标（ASCII 大小写不敏感）。
// 查询顺序保持“精确名优先，其次 eg_name”；emplace 保留属性表中的首个
// 下标，因此与逐项两轮线性扫描的首个命中语义完全一致，且查询零分配。
class ImplicitReceiverPropertyIndex {
public:
    explicit ImplicitReceiverPropertyIndex(const libmeta::DataTypeInfo& type) {
        exact_.reserve(type.properties.size() * 2 + 1);
        eg_.reserve(type.properties.size() * 2 + 1);
        for (std::size_t i = 0; i < type.properties.size(); ++i) {
            const libmeta::DataTypePropertyInfo& property = type.properties[i];
            const auto index = static_cast<std::uint32_t>(i);
            if (!property.name.empty()) {
                exact_.emplace(std::string_view(property.name), index);
            }
            if (!property.eg_name.empty()) {
                eg_.emplace(std::string_view(property.eg_name), index);
            }
        }
    }

    bool find(std::string_view name, std::uint32_t& index) const {
        if (name.empty()) return false;
        const auto exact = exact_.find(name);
        if (exact != exact_.end()) {
            index = exact->second;
            return true;
        }
        if (eg_.empty()) return false;
        const auto folded = eg_.find(name);
        if (folded == eg_.end()) return false;
        index = folded->second;
        return true;
    }

private:
    // ascii_iequal 的规范化形式：仅折叠 'A'..'Z'，其余字节原样参与哈希；
    // 因此本表查询可直接用原始 string_view，无需分配小写副本。
    struct AsciiFoldHash {
        std::size_t operator()(std::string_view text) const noexcept {
            std::uint32_t hash = 2166136261u;
            for (const char raw : text) {
                unsigned char byte = static_cast<unsigned char>(raw);
                if (byte >= 'A' && byte <= 'Z') {
                    byte = static_cast<unsigned char>(byte - 'A' + 'a');
                }
                hash ^= byte;
                hash *= 16777619u;
            }
            return static_cast<std::size_t>(hash);
        }
    };
    struct AsciiFoldEqual {
        bool operator()(std::string_view left,
                        std::string_view right) const noexcept {
            return ascii_iequal(left, right);
        }
    };

    std::unordered_map<std::string_view, std::uint32_t,
                       std::hash<std::string_view>,
                       std::equal_to<std::string_view>>
        exact_;
    std::unordered_map<std::string_view, std::uint32_t, AsciiFoldHash,
                       AsciiFoldEqual>
        eg_;
};

// 方法可见名缓存：局部 ∪ 参数 ∪ 继承链程序集成员 ∪ 全局。与
// name_in_method_scope 的布尔或语义一致（method_index 越界时同样直接
// 返回 false，连全局也不查）。继承链成员按程序集缓存，避免逐 ref 复制
// assembly_chain() 的 vector 并重查链。
class ImplicitReceiverScopeCache {
public:
    ImplicitReceiverScopeCache(const ast::Program& program,
                               const Symbols& symbols)
        : program_(program), symbols_(symbols) {
        global_names_.reserve(symbols.global_names.size() * 2 + 1);
        for (const auto& entry : symbols.global_names) {
            global_names_.insert(std::string_view(entry.first));
        }
    }

    bool contains(std::uint32_t method_index, std::string_view name) {
        const NameViewSet* scope = method_scope(method_index);
        if (scope == nullptr) return false;
        if (scope->find(name) != scope->end()) return true;
        return global_names_.find(name) != global_names_.end();
    }

private:
    const NameViewSet* method_scope(std::uint32_t method_index) {
        auto found = method_scopes_.find(method_index);
        if (found != method_scopes_.end()) return found->second.get();
        std::unique_ptr<NameViewSet> scope;
        if (method_index < symbols_.locals_by_method.size()) {
            scope = std::make_unique<NameViewSet>();
            const auto& locals = symbols_.locals_by_method[method_index];
            scope->reserve(locals.size() * 2 + 1);
            for (const auto& entry : locals) {
                scope->insert(std::string_view(entry.first));
            }
            if (method_index < symbols_.params_by_method.size()) {
                for (const auto& entry :
                     symbols_.params_by_method[method_index]) {
                    scope->insert(std::string_view(entry.first));
                }
            }
            const std::uint32_t owner = program_.methods[method_index].owner;
            if (owner != 0) {
                const auto assembly = symbols_.assembly_by_tag.find(owner);
                if (assembly != symbols_.assembly_by_tag.end()) {
                    const NameViewSet& members =
                        ancestor_members(assembly->second);
                    scope->insert(members.begin(), members.end());
                }
            }
        }
        const NameViewSet* result = scope.get();
        method_scopes_.emplace(method_index, std::move(scope));
        return result;
    }

    const NameViewSet& ancestor_members(std::uint32_t assembly_index) {
        auto found = ancestor_members_.find(assembly_index);
        if (found != ancestor_members_.end()) return found->second;
        NameViewSet members;
        bool cycle = false;
        const std::vector<std::uint32_t> chain =
            symbols_.assembly_chain(assembly_index, cycle);
        members.reserve(chain.size() * 8 + 1);
        for (const std::uint32_t ancestor : chain) {
            if (ancestor >= symbols_.assembly_members.size()) continue;
            for (const auto& entry : symbols_.assembly_members[ancestor]) {
                members.insert(std::string_view(entry.first));
            }
        }
        return ancestor_members_.emplace(assembly_index, std::move(members))
            .first->second;
    }

    const ast::Program& program_;
    const Symbols& symbols_;
    NameViewSet global_names_;
    std::unordered_map<std::uint32_t, std::unique_ptr<NameViewSet>>
        method_scopes_;
    std::unordered_map<std::uint32_t, NameViewSet> ancestor_members_;
};

// 收集方法体里可作为隐式接收者属性的裸变量引用（unbound Variable）。
// 同一实例跨方法复用：RecursiveVisitor 的构造会按整个 arena 大小分配去重
// 向量，逐方法构造在大工程上是主要开销；begin_method 的代际递增与全新
// 实例的零初始化 seen 状态等价，访问顺序/次数不变。
class ImplicitReceiverScanner : public ast::RecursiveVisitor {
public:
    ImplicitReceiverScanner(const ast::Program& program,
                            const ImplicitReceiverPropertyIndex& properties,
                            ImplicitReceiverScopeCache& scope)
        : ast::RecursiveVisitor(program),
          program_(program),
          properties_(properties),
          scope_(scope) {}

    void begin_method(std::uint32_t method_index,
                      std::vector<ast::ExprId>& hits) {
        method_index_ = method_index;
        hits_ = &hits;
        reset();
    }

protected:
    void enter_expr(ast::ExprId id, const ast::Expr& expr) override {
        if (expr.kind != ast::ExprKind::RefExpr) return;
        const ast::Ref* ref = ast::ref_at(program_, expr.ref);
        if (ref == nullptr || ref->bound != 0 ||
            ref->kind != ast::RefKind::Variable || ref->name == 0) {
            return;
        }
        const std::string_view name = ast::string_at(program_, ref->name);
        if (name.empty() || scope_.contains(method_index_, name)) return;
        std::uint32_t index = 0;
        if (!properties_.find(name, index)) return;
        hits_->push_back(id);
    }

private:
    const ast::Program& program_;
    std::uint32_t method_index_ = 0;
    const ImplicitReceiverPropertyIndex& properties_;
    ImplicitReceiverScopeCache& scope_;
    std::vector<ast::ExprId>* hits_ = nullptr;
};

}  // namespace

void rewrite_implicit_receivers(ast::Program& program, const Symbols& symbols) {
    if (program.windows.empty()) return;
    // 类型码 0x00010001 是 krnln 窗口类型（库下标 0、类型下标 0）。
    const LibType* window_type = symbols.library_type(0, 0);
    if (window_type == nullptr || window_type->meta == nullptr) return;
    const libmeta::DataTypeInfo* meta = window_type->meta;
    if ((meta->state & 0x40u) == 0 || meta->properties.empty()) return;

    std::unordered_map<std::uint32_t, std::uint32_t> window_by_assembly;
    for (std::size_t i = 0; i < program.windows.size(); ++i) {
        const std::uint32_t assembly = assembly_index_for_window(
            program, symbols, static_cast<std::uint32_t>(i));
        if (assembly == kNoAssemblyIndex) continue;
        // 共享程序集按首个窗口处理（与 assign_window_tags 一致）。
        window_by_assembly.emplace(assembly, static_cast<std::uint32_t>(i));
    }
    if (window_by_assembly.empty()) return;

    const ImplicitReceiverPropertyIndex properties(*meta);
    ImplicitReceiverScopeCache scope(program, symbols);
    // 窗口方法才需要扫描；visitor 首次命中时创建，之后跨方法复用。
    std::unique_ptr<ImplicitReceiverScanner> scanner;

    for (std::uint32_t method_index = 0;
         method_index < program.methods.size(); ++method_index) {
        const ast::Method& method = program.methods[method_index];
        const auto owner = symbols.assembly_by_tag.find(method.owner);
        if (owner == symbols.assembly_by_tag.end()) continue;
        const auto window = window_by_assembly.find(owner->second);
        if (window == window_by_assembly.end()) continue;
        const ast::Window& window_decl = program.windows[window->second];
        // 文本工程 bind 早于 text::assign_window_tags，AST 窗口可能还没有
        // 自身 TAG；只要窗口程序集映射成立就仍可改写（P6）。base 窗口
        // 引用按窗口名交给 binder/codegen 解析（`find_window_ref` 有
        // 名字回退），不依赖此刻的 self_tag。

        std::vector<ast::ExprId> hits;
        if (!scanner) {
            scanner = std::make_unique<ImplicitReceiverScanner>(
                program, properties, scope);
        }
        scanner->begin_method(method_index, hits);
        scanner->visit_stmt(method.body);
        if (hits.empty()) continue;

        ast::AstBuilder builder(program.arena);
        for (const ast::ExprId id : hits) {
            if (id == 0 || id > program.arena.exprs.size()) continue;
            ast::Expr& target = program.arena.exprs[id - 1];
            if (target.kind != ast::ExprKind::RefExpr || target.ref == 0 ||
                target.ref > program.arena.refs.size()) {
                continue;
            }
            ast::Ref& property_ref = program.arena.refs[target.ref - 1];
            if (property_ref.bound != 0 ||
                property_ref.kind != ast::RefKind::Variable) {
                continue;
            }
            const std::string_view name =
                ast::string_at(program, property_ref.name);
            std::uint32_t index = 0;
            if (!properties.find(name, index)) continue;

            ast::Ref base_ref;
            base_ref.kind = ast::RefKind::Window;
            base_ref.name = window_decl.name;
            base_ref.tag = window_decl.self_tag;
            // self_tag 已分配时按 TAG 绑定；文本工程未分配时让 binder
            // 按窗口名解析（resolve_window）。
            base_ref.bound = window_decl.self_tag != 0 ? 1 : 0;
            const ast::RefId base_ref_id =
                builder.add_ref(base_ref, target.loc);
            ast::Expr base_expr;
            base_expr.kind = ast::ExprKind::RefExpr;
            base_expr.ref = base_ref_id;
            base_expr.loc = target.loc;
            const ast::ExprId base_expr_id = builder.add_expr(base_expr);

            target.kind = ast::ExprKind::Member;
            target.expr_a = base_expr_id;
            target.u32a = 0;
            property_ref.kind = ast::RefKind::Member;
            property_ref.bound = 1;
            property_ref.tag = index + 1u;
        }
    }
}
// ---------- t2e 容错：未绑定语句 → flags=0x40 文本代码行 ----------

struct UnboundScan {
    std::uint32_t refs = 0;
    std::string first_name;
};

void scan_ref(const ast::Program& program, ast::RefId id, UnboundScan& scan) {
    const ast::Ref* ref = ast::ref_at(program, id);
    if (ref == nullptr || ref->bound != 0) return;
    ++scan.refs;
    if (scan.first_name.empty()) {
        scan.first_name = text_of(program, ref->name);
    }
}

// 未绑定引用扫描：只统计 Ref；子节点区间语义由共享 visitor 解释。
class UnboundScanVisitor : public ast::RecursiveVisitor {
public:
    explicit UnboundScanVisitor(const ast::Program& program)
        : ast::RecursiveVisitor(program) {}

    void reset_scan() {
        scan_ = {};
        reset();
    }

    const UnboundScan& scan() const noexcept { return scan_; }

protected:
    void enter_stmt(ast::StmtId, const ast::Stmt& stmt) override {
        scan_ref(program(), stmt.ref, scan_);
    }

    void enter_expr(ast::ExprId, const ast::Expr& expr) override {
        scan_ref(program(), expr.ref, scan_);
    }

private:
    UnboundScan scan_;
};

std::string trim_copy(std::string_view text) {
    return common::trim_ascii_copy(text, common::TrimAscii::kSpaceTabCr);
}

class SourceLineCache {
public:
    SourceLineCache(const ast::Program& program, std::string_view project_dir)
        : program_(program), project_dir_(project_dir) {}

    std::string line(ast::SourceLoc loc) {
        if (loc.file_id == 0 || loc.line == 0) return {};
        auto found = cache_.find(loc.file_id);
        if (found == cache_.end()) {
            found = cache_.emplace(loc.file_id, load(loc.file_id)).first;
        }
        const std::vector<std::string>& lines = found->second;
        if (loc.line > lines.size()) return {};
        return trim_copy(lines[loc.line - 1]);
    }

private:
    std::vector<std::string> load(std::uint32_t file_id) {
        std::vector<std::string> lines;
        const std::string relative = text_of(program_, file_id);
        if (relative.empty()) return lines;
        const std::string path =
            common::path_join(project_dir_, relative);
        auto bytes = common::read_all(path);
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

void write_u32(std::vector<std::uint8_t>& bytes, std::size_t offset,
               std::uint32_t value) {
    bytes[offset] = static_cast<std::uint8_t>(value & 0xFFu);
    bytes[offset + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFFu);
    bytes[offset + 2] = static_cast<std::uint8_t>((value >> 16) & 0xFFu);
    bytes[offset + 3] = static_cast<std::uint8_t>((value >> 24) & 0xFFu);
}

void replace_with_text(ast::Program& program, ast::Stmt& stmt,
                       std::string_view text) {
    std::string payload;
    auto gbk = common::utf8_to_gbk(text);
    if (gbk.ok()) {
        payload = gbk.take();
    } else {
        payload.assign(text);
    }
    // 与 parse_txt.cpp:add_raw_stmt 同型：按最终大小 resize 后按偏移写入。
    // GCC 14 在 32 位 -O3 下对 `reserve(动态长度) + push_back` 的
    // `std::vector::_M_realloc_append` 异常清理死路径会误报
    // -Wfree-nonheap-object（所有权在本函数内，无手工释放）；这里不经过
    // push_back，容量/偏移显式对应，无重分配。
    std::vector<std::uint8_t> bytes(13 + payload.size() + 7);
    std::size_t at = 0;
    bytes[at++] = 0x6A;
    write_u32(bytes, at, 0);
    at += 4;
    bytes[at++] = 0xFF;
    bytes[at++] = 0xFF;
    bytes[at++] = 0x40;
    bytes[at++] = 0x00;
    write_u32(bytes, at, static_cast<std::uint32_t>(payload.size() + 1));
    at += 4;
    std::memcpy(bytes.data() + at, payload.data(), payload.size());
    at += payload.size();
    bytes[at++] = 0;
    write_u32(bytes, at, 0);
    at += 4;
    bytes[at++] = 0x36;
    bytes[at++] = 0x01;

    ast::AstBuilder builder(program.arena);
    // 与 parse_e / parse_txt 的同一线上形态保持一致：flags=0x40 文本代码行
    // 统一表示为 TextCode（原字节留在 kids blob 供 emit_e 逐字节回写）。
    // RawStmt 通路仍保留给 parse_e 的未知字节错误恢复。
    stmt.kind = ast::StmtKind::TextCode;
    stmt.u8a = 0;
    stmt.u16a = 0;
    stmt.u16b = 0;
    stmt.kids = builder.add_blob(
        std::span<const std::uint8_t>(bytes.data(), bytes.size()));
    stmt.kids2 = {};
    stmt.kids3 = {};
    stmt.blob = {};
    stmt.ref = 0;
    stmt.expr_a = 0;
    stmt.expr_b = 0;
    stmt.stmt_a = 0;
    stmt.stmt_b = 0;
    stmt.extra = 0;
    // TextCode 的文本（UTF-8）；emit_txt::render_text_code 依赖该字段。
    stmt.text = builder.intern(text);
}

// 裁剪式重写：语句子树只要含未绑定 Ref，就把该语句整体替换为源文本行，
// 不再下钻；否则继续递归子语句。子语句区间由共享 visitor 解释。
class UnboundRewriter : public ast::RecursiveVisitor {
public:
    UnboundRewriter(ast::Program& program, SourceLineCache& sources,
                    UnboundRewriteStats& stats)
        : ast::RecursiveVisitor(program),
          program_(program),
          sources_(sources),
          stats_(stats),
          scanner_(program) {}

    void run() {
        for (ast::Method& method : program_.methods) {
            ast::Stmt* body = ast::stmt_at(program_, method.body);
            if (body == nullptr || body->kind != ast::StmtKind::Block) continue;
            root_id_ = method.body;
            visit_stmt(method.body);
        }
    }

protected:
    void enter_stmt(ast::StmtId id, const ast::Stmt& stmt) override {
        if (id == root_id_) return;  // 方法根 Block 本身不参与替换
        scanner_.reset_scan();
        scanner_.visit_stmt(id);
        const UnboundScan& scan = scanner_.scan();
        if (scan.refs == 0) return;
        std::string text = sources_.line(stmt.loc);
        if (text.empty()) {
            text = scan.first_name.empty() ? "未解析"
                                           : "未解析: " + scan.first_name;
        }
        ast::Stmt& mutable_stmt = program_.arena.stmts[id - 1];
        replace_with_text(program_, mutable_stmt, text);
        ++stats_.statements;
        stats_.refs += scan.refs;
        skip_children();
    }

private:
    ast::Program& program_;
    SourceLineCache& sources_;
    UnboundRewriteStats& stats_;
    UnboundScanVisitor scanner_;
    ast::StmtId root_id_ = 0;
};

// 窗口程序集成员访问归一化（P1）。
//
// ECL OBJ 证据（docs/reference/latest-window-props-plan.md §4）：
// `窗口.窗口程序集变量` 直接访问该变量的进程级数据槽，不经过 krnln 的
// MRead/MWriteProperty。.e 的 AST 仍写成 Member(RefExpr 窗口对象, 成员 TAG)，
// 必须在 LinkPlan 裁剪前改写成 RefExpr Variable(成员 TAG)，否则 codegen
// 会把它当窗口属性并降级为“窗口没有属性”。
//
// 只按 §6.1 的确定性条件改写；任一条件不满足都保持原样（宁可不修，
// 不跨窗口错绑）。不按成员名跨窗口匹配。
void normalize_window_assembly_member_access(ast::Program& program,
                                             SymbolNameRebindStats& stats) {
    // 窗口程序集成员 TAG → 程序集下标。成员 TAG 一律来自 program.vars
    // 里该程序集的成员区间，避免把类型成员/控件 TAG 当成程序集变量。
    // `.e` 的窗口程序集在 0x19 空间；文本工程（parse_txt/assign_tags）的
    // 工程自身程序集一律在 0x09 空间，且 `window.asm_tag` 是 bind 前的
    // 预分配值，assign_tags 之后可能已重排。因此文本窗口程序集按“程序集名
    // 与窗口名关联”圈定（`窗口_主界面` ↔ `窗口程序集_窗口_主界面`）。
    const auto assembly_name_for_window =
        [&program](std::string_view window_name,
                   const ast::Assembly& assembly) {
            const std::string name = text_of(program, assembly.name);
            if (name == window_name) return true;
            return name.size() > window_name.size() + 1 &&
                   name[name.size() - window_name.size() - 1] == '_' &&
                   name.compare(name.size() - window_name.size(),
                                window_name.size(), window_name) == 0;
        };
    std::unordered_set<std::uint32_t> window_assembly_tags;
    window_assembly_tags.reserve(program.windows.size() * 2 + 1);
    for (const ast::Window& window : program.windows) {
        if (window.asm_tag != 0) window_assembly_tags.insert(window.asm_tag);
        const std::string window_name = text_of(program, window.name);
        if (window_name.empty()) continue;
        for (const ast::Assembly& assembly : program.assemblies) {
            if (assembly_name_for_window(window_name, assembly)) {
                window_assembly_tags.insert(assembly.tag);
            }
        }
    }
    std::unordered_map<std::uint32_t, std::size_t> assembly_by_member;
    assembly_by_member.reserve(program.vars.size() * 2 + 1);
    for (std::size_t i = 0; i < program.assemblies.size(); ++i) {
        const ast::Assembly& assembly = program.assemblies[i];
        if ((assembly.tag >> 24) != 0x19u &&
            window_assembly_tags.count(assembly.tag) == 0) {
            continue;
        }
        if (assembly.members.begin > program.vars.size() ||
            assembly.members.count >
                program.vars.size() - assembly.members.begin) {
            continue;
        }
        for (std::uint32_t m = 0; m < assembly.members.count; ++m) {
            const ast::VarDecl& member =
                program.vars[assembly.members.begin + m];
            if (member.tag != 0) {
                assembly_by_member.emplace(member.tag, i);
            }
        }
    }
    if (assembly_by_member.empty()) return;

    // 窗口自身 TAG（0x06xxxxxx）→ 窗口程序集：要求同一窗口的
    // self_tag/asm_tag 同时匹配，禁止只按名字或单边 TAG 推断。
    const auto window_owns_assembly = [&program](std::uint32_t self_tag,
                                                 std::uint32_t asm_tag) {
        if (self_tag == 0 || asm_tag == 0) return false;
        for (const ast::Window& window : program.windows) {
            if (window.self_tag == self_tag && window.asm_tag == asm_tag) {
                return true;
            }
        }
        return false;
    };

    for (ast::Expr& expr : program.arena.exprs) {
        if (expr.kind != ast::ExprKind::Member || expr.expr_a == 0) continue;
        const ast::Expr* base = ast::expr_at(program, expr.expr_a);
        if (base == nullptr || base->kind != ast::ExprKind::RefExpr ||
            base->ref == 0) {
            continue;
        }
        const ast::Ref* base_ref = ast::ref_at(program, base->ref);
        if (base_ref == nullptr) continue;
        if (base_ref->kind != ast::RefKind::Variable &&
            base_ref->kind != ast::RefKind::Window) {
            continue;
        }
        if (expr.ref == 0 || expr.ref > program.arena.refs.size()) continue;
        ast::Ref* member = &program.arena.refs[expr.ref - 1];
        if (member->kind != ast::RefKind::Member || member->tag == 0) {
            continue;
        }
        const auto found = assembly_by_member.find(member->tag);
        if (found == assembly_by_member.end()) continue;
        const ast::Assembly& assembly = program.assemblies[found->second];

        // 条件 4：程序集归属必须由接收者 TAG 唯一确定。
        const std::uint8_t base_space =
            static_cast<std::uint8_t>(base_ref->tag >> 24);
        bool matches = false;
        if (base_space == 0x52u && assembly.attr == base_ref->tag) {
            // 窗口对象 TAG（0x52）：0x19 程序集 attr 即该窗口对象 TAG。
            matches = true;
        } else if (base_space == 0x06u ||
                   base_ref->kind == ast::RefKind::Window) {
            // 窗口自身 TAG（0x06）或窗口变量引用：按窗口表精确匹配。
            matches = window_owns_assembly(base_ref->tag, assembly.tag);
            // 文本工程 `bind_txt_program` 早于 `assign_window_tags`：此时
            // Window 引用的 TAG 还是 bind 期临时值（不等于最终 self_tag），
            // `window_owns_assembly` 的 TAG 双匹配会失败。这里按窗口名与
            // 程序集名关联规则精确匹配（窗口名已由 resolve_window 唯一
            // 解析），避免漏改写 `窗口_主界面.集_流转_菜单来源` 这类窗口
            // 程序集成员访问（codegen 会把它当非变量点号链报
            // "address base is not a variable"）。
            if (!matches && base_ref->kind == ast::RefKind::Window) {
                const std::string base_name =
                    text_of(program, base_ref->name);
                if (!base_name.empty() &&
                    assembly_name_for_window(base_name, assembly)) {
                    matches = true;
                }
            }
        }
        if (!matches) continue;

        if (symbol_rebind_debug_enabled()) {
            std::fprintf(stderr,
                         "debug-symbol-rebind-window-asm: member=0x%08X "
                         "asm=0x%08X base=0x%08X name=\"%s\"\n",
                         member->tag, assembly.tag, base_ref->tag,
                         text_of(program, member->name).c_str());
        }
        // 保留 Ref.name 与 Expr.loc/offset；改写为直接变量引用。
        member->kind = ast::RefKind::Variable;
        member->bound = 1;
        member->symbol_named = 0;
        expr.kind = ast::ExprKind::RefExpr;
        expr.expr_a = 0;
        expr.u32a = 0;
        ++stats.window_assembly_member_refs;
    }
}

std::uint32_t read_u32_le(const std::uint8_t* bytes) {
    return static_cast<std::uint32_t>(bytes[0]) |
           (static_cast<std::uint32_t>(bytes[1]) << 8) |
           (static_cast<std::uint32_t>(bytes[2]) << 16) |
           (static_cast<std::uint32_t>(bytes[3]) << 24);
}

// 参考常量必须“类型已知 + 值长度自洽”，否则不恢复（宁缺勿伪造）。
bool reference_constant_consistent(const ReferenceConstant& constant,
                                   std::size_t& value_length) {
    if (constant.tag == 0 || constant.name.empty() || constant.unknown_kind) {
        return false;
    }
    if (constant.raw_block.size() < 4) return false;
    const std::uint32_t body = read_u32_le(constant.raw_block.data());
    if (body != constant.raw_block.size() - 4) return false;
    switch (constant.kind) {
        case ast::LitKind::Bool:
            value_length = 2;
            break;
        case ast::LitKind::Int:
        case ast::LitKind::Double:
        case ast::LitKind::Date:
            value_length = 8;
            break;
        case ast::LitKind::Text:
            value_length = constant.text.size();
            break;
        case ast::LitKind::ByteSet:
            value_length = constant.bytes.size();
            if (value_length > body) return false;
            break;
        case ast::LitKind::Empty:
            value_length = 0;
            break;
        default:
            return false;
    }
    return true;
}

}  // namespace bind_detail

using namespace bind_detail;

common::Result<UnboundRewriteStats> rewrite_unbound_as_text(
    ast::Program& program, std::string_view project_dir) {
    UnboundRewriteStats stats;
    SourceLineCache sources(program, project_dir);
    UnboundRewriter rewriter(program, sources, stats);
    rewriter.run();
    return stats;
}

ConstantRecoveryReport recover_missing_constants(
    ast::Program& program, std::span<const ReferenceConstantSource> sources) {
    ConstantRecoveryReport report;
    if (sources.empty()) return report;

    std::unordered_set<std::uint32_t> declared_tags;
    std::unordered_map<std::uint32_t, std::string> declared_names;
    std::unordered_set<std::string> declared_name_set;
    declared_tags.reserve(program.consts.size() * 2 + 1);
    declared_names.reserve(program.consts.size() * 2 + 1);
    declared_name_set.reserve(program.consts.size() * 2 + 1);
    for (const ast::ConstDecl& decl : program.consts) {
        if (decl.tag != 0) declared_tags.insert(decl.tag);
        if (decl.name == 0) continue;
        std::string name = text_of(program, decl.name);
        if (name.empty()) continue;
        declared_names.emplace(decl.tag, std::move(name));
        declared_name_set.insert(text_of(program, decl.name));
    }

    // 被 0x500 符号名引用、但当前常量表缺失的 TAG。同一 TAG 出现不同
    // 符号名说明 0x500 本身不一致，不能猜。
    std::unordered_map<std::uint32_t, std::string> missing;
    std::unordered_set<std::uint32_t> symbol_conflicts;
    missing.reserve(program.arena.refs.size() / 8 + 1);
    for (const ast::Ref& ref : program.arena.refs) {
        if (ref.kind != ast::RefKind::Constant || !ref.symbol_named ||
            ref.tag == 0 || ref.name == 0) {
            continue;
        }
        const std::string name = text_of(program, ref.name);
        if (name.empty()) continue;
        if (declared_tags.find(ref.tag) != declared_tags.end()) {
            // 已有常量绝不覆盖；TAG 命中但 0x500 名与声明名不一致时告警。
            const auto existing = declared_names.find(ref.tag);
            if (existing != declared_names.end() && !existing->second.empty() &&
                existing->second != name) {
                ++report.skipped;
                report.warnings.push_back(
                    "constant-recover: skip tag=" + hex_tag(ref.tag) +
                    " name=\"" + name + "\" reason=name-conflict existing=\"" +
                    existing->second + "\"");
            }
            continue;
        }
        const auto [it, inserted] = missing.emplace(ref.tag, name);
        if (!inserted && it->second != name) symbol_conflicts.insert(ref.tag);
    }
    if (missing.empty()) return report;

    std::unordered_map<std::string, std::vector<std::uint32_t>> missing_by_name;
    missing_by_name.reserve(missing.size() * 2 + 1);
    for (const auto& [tag, name] : missing) {
        missing_by_name[name].push_back(tag);
    }

    // 参考常量按 TAG 建索引：缺 TAG 数量与参考常量数量互不放大查找成本。
    struct ReferenceEntry {
        const ReferenceConstant* constant = nullptr;
        const std::string* source = nullptr;
    };
    std::unordered_map<std::uint32_t, std::vector<ReferenceEntry>>
        reference_by_tag;
    std::size_t reference_count = 0;
    for (const ReferenceConstantSource& source : sources) {
        reference_count += source.constants.size();
    }
    reference_by_tag.reserve(reference_count * 2 + 1);
    for (const ReferenceConstantSource& source : sources) {
        for (const ReferenceConstant& constant : source.constants) {
            if (constant.tag == 0 || constant.name.empty()) continue;
            reference_by_tag[constant.tag].push_back(
                ReferenceEntry{&constant, &source.path});
        }
    }

    ast::AstBuilder builder(program.arena);
    std::unordered_set<std::uint32_t> recovered_tags;
    for (const auto& [tag, name] : missing) {
        const std::string tag_text = hex_tag(tag);
        const std::string skip_prefix =
            "constant-recover: skip tag=" + tag_text + " name=\"" + name + "\"";
        if (symbol_conflicts.find(tag) != symbol_conflicts.end()) {
            ++report.skipped;
            report.warnings.push_back(skip_prefix +
                                      " reason=ambiguous-symbol-name");
            continue;
        }
        // 同名不同 TAG：按名回绑无法消歧，恢复任一都会制造新歧义。
        if (missing_by_name[name].size() > 1) {
            ++report.skipped;
            report.warnings.push_back(skip_prefix + " reason=ambiguous-name");
            continue;
        }
        // 当前工程已有同名常量（不同 TAG）：交给既有按名回绑，不重复声明。
        if (declared_name_set.find(name) != declared_name_set.end()) {
            ++report.skipped;
            report.warnings.push_back(skip_prefix + " reason=name-declared");
            continue;
        }

        const ReferenceConstant* match = nullptr;
        const std::string* match_source = nullptr;
        bool ambiguous = false;
        const auto candidates = reference_by_tag.find(tag);
        if (candidates != reference_by_tag.end()) {
            for (const ReferenceEntry& entry : candidates->second) {
                if (entry.constant->name != name) continue;
                if (match != nullptr) {
                    ambiguous = true;
                    break;
                }
                match = entry.constant;
                match_source = entry.source;
            }
        }
        if (ambiguous) {
            ++report.skipped;
            report.warnings.push_back(skip_prefix +
                                      " reason=ambiguous-reference");
            continue;
        }
        if (match == nullptr) {
            ++report.skipped;
            report.warnings.push_back(skip_prefix + " reason=not-found");
            continue;
        }
        std::size_t value_length = 0;
        if (!reference_constant_consistent(*match, value_length)) {
            ++report.skipped;
            report.warnings.push_back(skip_prefix +
                                      " reason=value-inconsistent");
            continue;
        }

        ast::ConstDecl decl;
        decl.tag = match->tag;
        decl.flags = match->flags;
        decl.kind = match->kind;
        decl.name = builder.intern(match->name);
        decl.remark = builder.intern(match->remark);
        decl.value = match->value;
        if (match->kind == ast::LitKind::Text) {
            decl.text = builder.intern(match->text);
        } else {
            decl.bytes = builder.add_blob(match->bytes);
        }
        decl.raw = builder.add_blob(match->raw_block);
        decl.loc.byte_offset = match->raw_offset;
        program.consts.push_back(decl);
        declared_tags.insert(tag);
        declared_name_set.insert(name);
        recovered_tags.insert(tag);
        ++report.recovered;
        report.log.push_back("constant-recover: tag=" + tag_text +
                             " name=\"" + name + "\" len=" +
                             std::to_string(value_length) + " from=\"" +
                             *match_source + "\"");
    }
    // 恢复后这些 TAG 已进入声明表，0x500 旧符号标记必须清掉（与按名回绑
    // 成功的语义一致）；未恢复的引用保持原状，绝不改已有常量引用。
    if (!recovered_tags.empty()) {
        for (ast::Ref& ref : program.arena.refs) {
            if (ref.kind == ast::RefKind::Constant && ref.symbol_named &&
                recovered_tags.find(ref.tag) != recovered_tags.end()) {
                ref.symbol_named = 0;
            }
        }
    }
    return report;
}
}  // namespace ecxx::bind
