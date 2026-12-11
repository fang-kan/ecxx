// ecxx — 模块导入：arena 克隆、字符串映射、事件表
#include "bind/module_import_internal.h"

namespace ecxx::bind {
namespace module_import_detail {


void shift_range(Range& range, std::size_t base) {
    if (range.count != 0) {
        range.begin += static_cast<std::uint32_t>(base);
    }
}


StringId map_string(const std::vector<StringId>& map, StringId id) {
    if (id == 0) return 0;
    return id < map.size() ? map[id] : 0;
}


void remap_loc(ast::SourceLoc& loc, const std::vector<StringId>& map) {
    if (loc.file_id != 0) loc.file_id = map_string(map, loc.file_id);
}


// 类型码低 31 位是类型 TAG；0x20000000 是数组标志（ECL 用 type|0x20000000
// 表示数组返回/数组成员）。查表时剥掉该位，命中后按原样恢复。
void remap_type_code(
    std::uint32_t& code,
    const std::unordered_map<std::uint32_t, std::uint32_t>& type_map) {
    if (code == 0) return;
    const bool array = (code & 0x20000000u) != 0;
    const std::uint32_t bare = code & ~0x20000000u;
    if (bare == 0) return;
    const auto found = type_map.find(bare);
    if (found == type_map.end()) return;
    code = (found->second & ~0x20000000u) |
           (array ? 0x20000000u : 0u);
}


void remap_type_library(std::uint32_t& code,
                        const std::vector<std::uint16_t>& lib_map,
                        const std::vector<std::uint16_t>& module_lib_map) {
    const bool array = (code & kTypeArrayFlag) != 0;
    const std::uint32_t bare = code & ~kTypeArrayFlag;
    if (bare == 0) return;
    const std::uint32_t high = (bare >> 16) & 0xFFFFu;
    // 0 = 无库；>= 0x4000 = 已是内部编码/系统标志，不重复映射。
    if (high == 0 || high >= kModuleLibTypeBase) return;
    const std::size_t index = static_cast<std::size_t>(high - 1);
    if (index >= lib_map.size()) return;
    std::uint32_t new_high = 0;
    if (lib_map[index] != 0xFFFFu) {
        new_high = static_cast<std::uint32_t>(lib_map[index]) + 1u;
    } else if (index < module_lib_map.size() &&
               module_lib_map[index] != ast::kNoModuleLibrary) {
        new_high = kModuleLibTypeBase +
                   static_cast<std::uint32_t>(module_lib_map[index]);
    }
    if (new_high == 0 || new_high == high) return;
    code = (array ? kTypeArrayFlag : 0u) | (new_high << 16) |
           (bare & 0xFFFFu);
}


// B126/C：把模块方法的真实签名（形参类型/flags/维数、返回类型）回填进
// 消费者声明桩。跳过填充的 UI/外库方法，消费者桩仍是 `.e` 里的 type=0
// 形参；ECL 用模块 `.ec` 签名检查调用，回填后 ecxx 才能按同一签名检查，
// 避免 10044/10042/10043 误报。不注入方法体。形参数不一致时不回填。
void backfill_stub_signature(
    ast::Program& consumer, const ast::Program& module, ast::Method& stub,
    const ast::Method& method,
    const std::unordered_map<std::uint32_t, std::uint32_t>& type_map) {
    if (stub.params.count != method.params.count) return;
    for (std::uint32_t p = 0; p < stub.params.count; ++p) {
        const std::size_t ci = stub.params.begin + p;
        const std::size_t mi = method.params.begin + p;
        if (ci >= consumer.vars.size() || mi >= module.vars.size()) break;
        ast::VarDecl& dst = consumer.vars[ci];
        const ast::VarDecl& src = module.vars[mi];
        dst.type = src.type;
        remap_type_code(dst.type, type_map);
        dst.flags = src.flags;
        dst.dims = src.dims;
        if (src.dim_lens.count != 0) {
            const std::uint32_t begin =
                static_cast<std::uint32_t>(consumer.arena.dim_lens.size());
            for (std::uint32_t d = 0; d < src.dim_lens.count; ++d) {
                const std::size_t di = src.dim_lens.begin + d;
                if (di < module.arena.dim_lens.size()) {
                    consumer.arena.dim_lens.push_back(
                        module.arena.dim_lens[di]);
                }
            }
            dst.dim_lens = {
                begin,
                static_cast<std::uint32_t>(consumer.arena.dim_lens.size()) -
                    begin};
        } else {
            dst.dim_lens = {0, 0};
        }
    }
    std::uint32_t ret = method.ret_type;
    remap_type_code(ret, type_map);
    // 无返回（0）时保留桩已有返回签名，避免抹掉表达式上下文类型。
    if (ret != 0) stub.ret_type = ret;
}


// 真实模块的窗口事件绑定常直接写在条目字节里（0x0A 段为空）：这些位置
// 不是 4 字节对齐（实测自身条目 +87/+95），只能按值扫描。只重定位调用方
// 提供的方法 TAG 映射，其余字节原样保留；命中后跳过 4 字节，避免把重叠
// 窗口重复改写。返回重定位个数。
std::size_t relocate_method_tags(
    std::vector<std::uint8_t>& bytes,
    const std::unordered_map<std::uint32_t, std::uint32_t>& method_map) {
    if (bytes.size() < 4 || method_map.empty()) return std::size_t{0};
    std::size_t relocated = 0;
    for (std::size_t i = 0; i + 4 <= bytes.size();) {
        const std::uint32_t value =
            static_cast<std::uint32_t>(bytes[i]) |
            (static_cast<std::uint32_t>(bytes[i + 1]) << 8) |
            (static_cast<std::uint32_t>(bytes[i + 2]) << 16) |
            (static_cast<std::uint32_t>(bytes[i + 3]) << 24);
        const auto found = method_map.find(value);
        if (found == method_map.end()) {
            ++i;
            continue;
        }
        for (int shift = 0; shift < 32; shift += 8) {
            bytes[i + static_cast<std::size_t>(shift / 8)] =
                static_cast<std::uint8_t>((found->second >> shift) & 0xFFu);
        }
        ++relocated;
        i += 4;
    }
    return relocated;
}


std::vector<EntryEventPair> parse_entry_event_table(
    const model::Control& entry,
    const std::unordered_set<std::uint32_t>& method_tags, bool& malformed) {
    std::vector<EntryEventPair> events;
    const std::vector<std::uint8_t>& head = entry.unknown28;
    const std::vector<std::uint8_t>& tail = entry.extension_raw;
    const std::size_t available = head.size() + tail.size();
    if (available < 12) return events;
    const auto read_u32 = [&head, &tail](std::size_t offset) {
        const auto byte = [&head, &tail](std::size_t index) {
            return index < head.size() ? head[index]
                                       : tail[index - head.size()];
        };
        return static_cast<std::uint32_t>(byte(offset)) |
               (static_cast<std::uint32_t>(byte(offset + 1)) << 8) |
               (static_cast<std::uint32_t>(byte(offset + 2)) << 16) |
               (static_cast<std::uint32_t>(byte(offset + 3)) << 24);
    };
    // 条目无事件时该区为 [0][0][0]（t2e/IDE 生成样本均为全零）。
    if (read_u32(0) != 0) return events;
    std::size_t count = read_u32(4);
    if (count == 0) return events;
    const std::size_t capacity = (available - 12) / 8;
    if (count > capacity) {
        malformed = true;
        count = capacity;
    }
    if (count > 4096) {
        malformed = true;
        count = 4096;
    }
    events.reserve(count);
    // 事件区是“事件号链”而非 (方法, 事件号) 对：
    //   [u32 0][u32 count][u32 首对的事件号]
    //   count × {u32 method_tag; u32 下一对的事件号}
    // 第 i 对的事件号 = 前一对的第二字段（第 0 对取头部第三字段），
    // 最后一对的第二字段是链尾哨兵 0。ECL 产物直接保留该顺序与链
    // （见 docs/reference/window-create-begin-event-chain.md）。
    // 事件号可以是负数（控件事件实测 0xFFFFFFFD）。
    std::uint32_t event_id = read_u32(8);
    for (std::size_t i = 0; i < count; ++i) {
        const std::uint32_t tag = read_u32(12 + 8 * i);
        const std::uint32_t next_id = read_u32(16 + 8 * i);
        // 注意：链头/链上的事件号可以是负数（0xFFFFFFF7 = “按下某键”等
        // 控件事件实测值），不能按“非事件数据”丢弃；只按方法 TAG 过滤。
        // 只接受本次导入实际合并的方法 TAG，避免把未知/悬空 TAG 带进
        // 运行期事件表（方法找不到时 ECL 会直接报错，ecxx 选择跳过）。
        if (tag == 0 || method_tags.find(tag) == method_tags.end()) {
            if (std::getenv("ECXX_DUMP_WIN_EVENTS") != nullptr) {
                std::fprintf(stderr,
                             "win-event-malformed: tag=0x%08X event=0x%08X\n",
                             tag, event_id);
            }
            malformed = true;
            event_id = next_id;
            continue;
        }
        events.push_back({tag, event_id});
        event_id = next_id;
    }
    return events;
}


std::vector<MenuEventTag> parse_menu_event_table(
    const model::Menu& menu,
    const std::unordered_set<std::uint32_t>& method_tags, bool& malformed) {
    std::vector<MenuEventTag> events;
    if (menu.mid_raw.size() < 4) return events;
    const std::uint32_t tag =
        static_cast<std::uint32_t>(menu.mid_raw[0]) |
        (static_cast<std::uint32_t>(menu.mid_raw[1]) << 8) |
        (static_cast<std::uint32_t>(menu.mid_raw[2]) << 16) |
        (static_cast<std::uint32_t>(menu.mid_raw[3]) << 24);
    if (tag == 0) return events;
    // 只接受本次导入实际合并的方法 TAG，避免把未导入/悬空 TAG 带进运行期
    // 事件表（与窗口/控件条目事件区的过滤规则一致）。
    if (method_tags.find(tag) == method_tags.end()) {
        malformed = true;
        return events;
    }
    events.push_back({tag});
    return events;
}


std::vector<StringId> build_string_map(ast::Program& consumer,
                                       const ast::Program& module) {
    std::vector<StringId> map(module.arena.strings.size() + 1, 0);
    for (std::size_t i = 1; i <= module.arena.strings.size(); ++i) {
        map[i] = consumer.arena.strings.intern(module.arena.strings.view(
            static_cast<StringId>(i)));
    }
    return map;
}


void clone_arena(ast::Program& consumer, const ast::Program& module,
                 const std::vector<StringId>& string_map,
                 const std::unordered_map<std::uint32_t, std::uint32_t>& tag_map,
                 const std::unordered_map<std::uint32_t, std::uint32_t>& type_map,
                 const std::vector<std::uint16_t>& lib_map,
                 const std::vector<std::uint16_t>& module_lib_map,
                 const ArenaBases& bases) {
    ast::AstArena& target = consumer.arena;
    const ast::AstArena& source = module.arena;

    // 目标向量按模块规模预留（append-only，容量不影响内容）：大模块一次
    // 克隆数万节点，逐次扩容/搬迁在 import 阶段可观测（旧方案 P2.2）。
    // 采用摊销式增长，避免每个模块按精确大小 reserve 触发整块重分配。
    reserve_arena_growth(target.stmt_children,
                         target.stmt_children.size() +
                             source.stmt_children.size());
    reserve_arena_growth(target.expr_children,
                         target.expr_children.size() +
                             source.expr_children.size());
    reserve_arena_growth(target.dim_lens,
                         target.dim_lens.size() + source.dim_lens.size());
    reserve_arena_growth(target.seg_offsets,
                         target.seg_offsets.size() + source.seg_offsets.size());
    reserve_arena_growth(target.seg1_records,
                         target.seg1_records.size() +
                             source.seg1_records.size());
    reserve_arena_growth(target.seg0_extra_offsets,
                         target.seg0_extra_offsets.size() +
                             source.seg0_extra_offsets.size());
    reserve_arena_growth(target.blobs,
                         target.blobs.size() + source.blobs.size());
    reserve_arena_growth(target.refs,
                         target.refs.size() + source.refs.size());
    reserve_arena_growth(target.ref_locs,
                         target.ref_locs.size() + source.refs.size());
    reserve_arena_growth(target.exprs,
                         target.exprs.size() + source.exprs.size());
    reserve_arena_growth(target.stmts,
                         target.stmts.size() + source.stmts.size());
    reserve_arena_growth(target.extras,
                         target.extras.size() + source.extras.size());
    reserve_arena_growth(target.cases,
                         target.cases.size() + source.cases.size());

    // children 表里存的是节点 ID，必须同步加数组基址；只平移 Range 不够。
    for (const ast::StmtId id : source.stmt_children) {
        target.stmt_children.push_back(
            id + static_cast<ast::StmtId>(bases.stmts));
    }
    for (const ast::ExprId id : source.expr_children) {
        target.expr_children.push_back(
            id + static_cast<ast::ExprId>(bases.exprs));
    }
    target.dim_lens.insert(target.dim_lens.end(), source.dim_lens.begin(),
                           source.dim_lens.end());
    target.seg_offsets.insert(target.seg_offsets.end(),
                              source.seg_offsets.begin(),
                              source.seg_offsets.end());
    target.seg1_records.insert(target.seg1_records.end(),
                               source.seg1_records.begin(),
                               source.seg1_records.end());
    target.seg0_extra_offsets.insert(target.seg0_extra_offsets.end(),
                                     source.seg0_extra_offsets.begin(),
                                     source.seg0_extra_offsets.end());
    target.blobs.insert(target.blobs.end(), source.blobs.begin(),
                        source.blobs.end());

    // Ref：先整块追加源 refs/ref_locs（一次 memmove），再在目标槽位上原地
    // 重映射（不再“逐节点复制到局部 + push_back”双份拷贝）。tag_map 的
    // 命中判断与重映射共用一次查找。
    const std::size_t ref_base = target.refs.size();
    const std::size_t ref_count = source.refs.size();
    const std::size_t loc_base = target.ref_locs.size();
    target.refs.insert(target.refs.end(), source.refs.begin(),
                       source.refs.end());
    const std::size_t loc_copy =
        source.ref_locs.size() < ref_count ? source.ref_locs.size() : ref_count;
    target.ref_locs.insert(target.ref_locs.end(), source.ref_locs.begin(),
                           source.ref_locs.begin() +
                               static_cast<std::ptrdiff_t>(loc_copy));
    // 源 ref_locs 可能比 refs 短：缺失项按原实现补 SourceLoc{}。
    target.ref_locs.resize(loc_base + ref_count);
    const bool has_tag_map = !tag_map.empty();
    for (std::size_t i = 0; i < ref_count; ++i) {
        ast::Ref& ref = target.refs[ref_base + i];
        ref.name = map_string(string_map, ref.name);
        // 模块 `.ec` 的引用优先按 tag_map 精确重映射，命中后清 0x500 符号
        // 名标记，避免后续按名回绑再次改写。未命中的 Module/Method 引用是
        // 模块内部残留的旧方法 TAG（典型：模块 `.ec` 内联了被导入子模块的
        // 声明桩方法，本次导入不会分配消费者 TAG，但模块体仍按旧 TAG 调用；
        // 只有模块自身 0x500 符号段/方法表保留名字）：统一降级为
        // RefKind::Module + symbol_named，交给消费者侧 ModuleSymbolRebinder
        // 按名 + 接收者类 + 形参消歧；仍不唯一/无实现体时不绑定并保留诊断
        // （不按名猜测）。
        const auto tag_entry =
            (has_tag_map && ref.tag != 0) ? tag_map.find(ref.tag)
                                          : tag_map.end();
        const bool tag_remapped = tag_entry != tag_map.end();
        if (!tag_remapped && ref.name != 0 &&
            (ref.kind == ast::RefKind::Module ||
             ref.kind == ast::RefKind::Method ||
             ref.kind == ast::RefKind::SubPtr)) {
            // SubPtr（`&方法`）保持 kind：codegen 依赖 LitKind::SubPtr 生成
            // 方法地址而非普通调用；只降级为按名回绑候选。
            if (ref.kind != ast::RefKind::SubPtr) {
                ref.kind = ast::RefKind::Module;
            }
            ref.symbol_named = 1;
        } else {
            ref.symbol_named = 0;
        }
        if (tag_remapped) ref.tag = tag_entry->second;
        // 模块的支持库下标是模块私有编号：按库短名映射到消费者库表。
        // 消费者未声明、但本机已安装的库登记在内部模块库表，由
        // Ref.module_lib 指向；ref.lib 保持 0xFFFF 哨兵。
        ref.module_lib = ast::kNoModuleLibrary;
        if (ref.lib < lib_map.size() && ref.lib != kLibUser) {
            const std::uint16_t mapped = lib_map[ref.lib];
            if (mapped == 0xFFFFu && ref.lib < module_lib_map.size()) {
                ref.module_lib = module_lib_map[ref.lib];
            }
            ref.lib = mapped;
        }
        remap_loc(target.ref_locs[loc_base + i], string_map);
    }

    // Expr：整块追加后在目标槽位原地重映射（见 Ref）。
    const std::size_t expr_base = target.exprs.size();
    const std::size_t expr_count = source.exprs.size();
    target.exprs.insert(target.exprs.end(), source.exprs.begin(),
                        source.exprs.end());
    const bool has_type_map = !type_map.empty();
    const bool has_lib_map = !lib_map.empty();
    for (std::size_t i = 0; i < expr_count; ++i) {
        ast::Expr& expr = target.exprs[expr_base + i];
        expr.text = map_string(string_map, expr.text);
        if (expr.ref != 0) expr.ref += static_cast<ast::RefId>(bases.refs);
        if (expr.expr_a != 0) expr.expr_a += static_cast<ast::ExprId>(bases.exprs);
        if (expr.expr_b != 0) expr.expr_b += static_cast<ast::ExprId>(bases.exprs);
        if (expr.extra != 0) expr.extra += static_cast<std::uint32_t>(bases.extras);
        ast::for_each_expr_child_list(
            expr, [&bases](ast::Range& range, ast::ChildList list) {
                switch (list) {
                    case ast::ChildList::Blob:
                        shift_range(range, bases.blobs);
                        break;
                    case ast::ChildList::Expr:
                        shift_range(range, bases.expr_children);
                        break;
                    case ast::ChildList::Stmt:
                    case ast::ChildList::Case:
                        break;
                }
            });
        // u32a==0 时两个重映射函数都立即返回；空映射表同样无效果，显式跳过
        // 省去热循环中的函数调用/hash 查找。
        if (expr.u32a != 0) {
            if (has_type_map) remap_type_code(expr.u32a, type_map);
            if (has_lib_map) {
                remap_type_library(expr.u32a, lib_map, module_lib_map);
            }
        }
        remap_loc(expr.loc, string_map);
    }

    // Stmt：整块追加后在目标槽位原地重映射（见 Ref）。
    const std::size_t stmt_base = target.stmts.size();
    const std::size_t stmt_count = source.stmts.size();
    target.stmts.insert(target.stmts.end(), source.stmts.begin(),
                        source.stmts.end());
    for (std::size_t i = 0; i < stmt_count; ++i) {
        ast::Stmt& stmt = target.stmts[stmt_base + i];
        stmt.text = map_string(string_map, stmt.text);
        if (stmt.ref != 0) stmt.ref += static_cast<ast::RefId>(bases.refs);
        if (stmt.expr_a != 0) stmt.expr_a += static_cast<ast::ExprId>(bases.exprs);
        if (stmt.expr_b != 0) stmt.expr_b += static_cast<ast::ExprId>(bases.exprs);
        if (stmt.stmt_a != 0) stmt.stmt_a += static_cast<ast::StmtId>(bases.stmts);
        if (stmt.stmt_b != 0) stmt.stmt_b += static_cast<ast::StmtId>(bases.stmts);
        if (stmt.extra != 0) stmt.extra += static_cast<std::uint32_t>(bases.extras);
        // Range 指向哪个 arena 数组由共享 visit.h 统一解释。
        ast::for_each_stmt_child_list(
            stmt, [&bases](ast::Range& range, ast::ChildList list) {
                switch (list) {
                    case ast::ChildList::Stmt:
                        shift_range(range, bases.stmt_children);
                        break;
                    case ast::ChildList::Expr:
                        shift_range(range, bases.expr_children);
                        break;
                    case ast::ChildList::Case:
                        shift_range(range, bases.cases);
                        break;
                    case ast::ChildList::Blob:
                        shift_range(range, bases.blobs);
                        break;
                }
            });
        shift_range(stmt.blob, bases.blobs);
        remap_loc(stmt.loc, string_map);
    }

    // NodeExtra：整块追加后原地平移。
    const std::size_t extra_base = target.extras.size();
    const std::size_t extra_count = source.extras.size();
    target.extras.insert(target.extras.end(), source.extras.begin(),
                         source.extras.end());
    for (std::size_t i = 0; i < extra_count; ++i) {
        ast::NodeExtra& extra = target.extras[extra_base + i];
        shift_range(extra.seg0_extra, bases.seg0_extra);
        shift_range(extra.header_raw, bases.blobs);
        shift_range(extra.note_raw, bases.blobs);
    }

    // Case：cond → expr_children，body → stmt_children。整块追加后原地平移。
    const std::size_t case_base = target.cases.size();
    const std::size_t case_count = source.cases.size();
    target.cases.insert(target.cases.end(), source.cases.begin(),
                        source.cases.end());
    for (std::size_t i = 0; i < case_count; ++i) {
        ast::Case& item = target.cases[case_base + i];
        shift_range(item.cond, bases.expr_children);
        shift_range(item.body, bases.stmt_children);
        shift_range(item.note_raw, bases.blobs);
        shift_range(item.zeros_raw, bases.blobs);
        item.text = map_string(string_map, item.text);
    }
}


void collect_external_calls(
    const ast::Program& program,
    const std::unordered_set<std::uint32_t>& dangling,
    std::unordered_map<std::uint32_t, ExternalCallShape>& shapes,
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>>&
        receiverless_owners) {
    std::uint32_t active_owner = 0;
    // parse_e 只把“裸变量”（RefExpr/0x38）写进 expr_a；点号调用
    // `取成员(...).到文本()` / `arr[i].到文本()` / `obj.成员.到文本()` 的
    // 接收者是复合表达式，留在 kids[0] 且 call_kind=Expr/Stmt。只认 expr_a
    // 会把这类调用误判成“无接收者”，进而把悬空 TAG 的 stub 固定到调用方
    // 的平坦程序集上，所有带接收者的调用点随后在 codegen 集体降级
    // （client 41 条 `receiver is given but user method is not a class
    // method`）。接收者判定与 parse_e 的形态保持一致：点号 + 首位实参是
    // CallExpr/Member/Index（非字面量/非普通参数）。
    const auto first_kid_is_receiver = [&program](std::uint32_t extra,
                                                  const Range& kids,
                                                  ast::CallKind kind) {
        const ast::NodeExtra* node = ast::extra_at(program, extra);
        if (node == nullptr) return false;
        if (static_cast<ast::MemberStyle>(node->member_style) !=
            ast::MemberStyle::Dot) {
            return false;
        }
        if (static_cast<ast::CallKind>(node->call_kind) != kind) return false;
        if (kids.count == 0) return false;
        if (kids.begin >= program.arena.expr_children.size()) return false;
        const ast::Expr* first = ast::expr_at(
            program, program.arena.expr_children[kids.begin]);
        if (first == nullptr) return false;
        return first->kind == ast::ExprKind::CallExpr ||
               first->kind == ast::ExprKind::Member ||
               first->kind == ast::ExprKind::Index;
    };
    const auto observe = [&](std::uint32_t tag, std::uint32_t args,
                             bool receiver, bool as_expression) {
        if (dangling.find(tag) == dangling.end()) return;
        ExternalCallShape& shape = shapes[tag];
        if (args > shape.max_args) shape.max_args = args;
        if (receiver) {
            shape.receiver = true;
        } else {
            // 记录无接收者调用点的所属程序集：类方法里的隐式 self 调用
            // 必须把 stub 挂回同一个类，否则 codegen 无法确定当前类。
            std::vector<std::uint32_t>& owners = receiverless_owners[tag];
            if (std::find(owners.begin(), owners.end(), active_owner) ==
                owners.end()) {
                owners.push_back(active_owner);
            }
        }
        if (as_expression) shape.as_expression = true;
    };
    std::function<void(std::uint32_t, int)> walk_expr;
    std::function<void(std::uint32_t, int)> walk_stmt;
    walk_expr = [&](std::uint32_t id, int depth) {
        if (id == 0 || depth > 512) return;
        const ast::Expr* expr = ast::expr_at(program, id);
        if (expr == nullptr) return;
        if (expr->kind == ast::ExprKind::CallExpr) {
            const ast::Ref* ref = ast::ref_at(program, expr->ref);
            if (ref != nullptr && ref->kind == ast::RefKind::Method) {
                const bool receiver =
                    expr->expr_a != 0 ||
                    first_kid_is_receiver(expr->extra, expr->kids,
                                          ast::CallKind::Expr);
                observe(ref->tag, expr->kids.count, receiver, true);
            }
        }
        if (expr->expr_a != 0) walk_expr(expr->expr_a, depth + 1);
        if (expr->expr_b != 0) walk_expr(expr->expr_b, depth + 1);
        ast::for_each_expr_child_list(
            *expr, [&](const ast::Range& range, ast::ChildList list) {
                if (list != ast::ChildList::Expr) return;
                for (std::uint32_t i = 0; i < range.count; ++i) {
                    const std::size_t index = range.begin + i;
                    if (index < program.arena.expr_children.size()) {
                        walk_expr(program.arena.expr_children[index],
                                  depth + 1);
                    }
                }
            });
    };
    walk_stmt = [&](std::uint32_t id, int depth) {
        if (id == 0 || depth > 512) return;
        const ast::Stmt* stmt = ast::stmt_at(program, id);
        if (stmt == nullptr) return;
        if (stmt->kind == ast::StmtKind::CallStmt) {
            const ast::Ref* ref = ast::ref_at(program, stmt->ref);
            if (ref != nullptr && ref->kind == ast::RefKind::Method) {
                const bool receiver =
                    stmt->expr_a != 0 ||
                    first_kid_is_receiver(stmt->extra, stmt->kids,
                                          ast::CallKind::Stmt);
                observe(ref->tag, stmt->kids.count, receiver, false);
            }
        }
        ast::for_each_stmt_expr_child(*stmt, [&](ast::ExprId child) {
            walk_expr(child, depth + 1);
        });
        ast::for_each_stmt_child_list(
            *stmt, [&](const ast::Range& range, ast::ChildList list) {
                if (list == ast::ChildList::Stmt) {
                    for (std::uint32_t i = 0; i < range.count; ++i) {
                        const std::size_t index = range.begin + i;
                        if (index < program.arena.stmt_children.size()) {
                            walk_stmt(program.arena.stmt_children[index],
                                      depth + 1);
                        }
                    }
                } else if (list == ast::ChildList::Expr) {
                    for (std::uint32_t i = 0; i < range.count; ++i) {
                        const std::size_t index = range.begin + i;
                        if (index < program.arena.expr_children.size()) {
                            walk_expr(program.arena.expr_children[index],
                                      depth + 1);
                        }
                    }
                } else if (list == ast::ChildList::Case) {
                    for (std::uint32_t i = 0; i < range.count; ++i) {
                        const std::size_t index = range.begin + i;
                        if (index >= program.arena.cases.size()) break;
                        const ast::Case& item = program.arena.cases[index];
                        for (std::uint32_t j = 0; j < item.cond.count; ++j) {
                            const std::size_t child = item.cond.begin + j;
                            if (child < program.arena.expr_children.size()) {
                                walk_expr(program.arena.expr_children[child],
                                          depth + 1);
                            }
                        }
                        for (std::uint32_t j = 0; j < item.body.count; ++j) {
                            const std::size_t child = item.body.begin + j;
                            if (child < program.arena.stmt_children.size()) {
                                walk_stmt(program.arena.stmt_children[child],
                                          depth + 1);
                            }
                        }
                    }
                }
            });
    };
    for (const ast::Method& method : program.methods) {
        active_owner = method.owner;
        walk_stmt(method.body, 0);
    }
}


// ---------- R15-5/M1：选择性克隆（只克隆活方法体子图） ----------
// 与 clone_arena 的整块平移不同，这里只从活方法的 body 根出发，按
// Stmt/Expr/Ref/NodeExtra/Case 各自的 old→new 映射递归克隆：
//   - 叶子数组（blobs/dim_lens/seg_offsets/seg1_records/seg0_extra）仍整块
//     复制并保持 bases 平移（MethodExtra/文本/备注/NodeExtra 的基础）；
//   - children 表按“每个 Range 一段连续区间”追加（先克隆子节点收集新 id，
//     再整段写入），保证 Range 的连续语义；
//   - 新节点直接追加到消费者 arena 末尾，Id/下标自然就是新值；Ref 仍走
//     tag_map/var_tag_map/type_map/lib_map/string_map 重映射。
// 死方法体不再进入消费者 arena，后续全 arena 扫描与峰值内存同步下降。
void clone_arena_live(
    ast::Program& consumer, const ast::Program& module,
    const std::vector<MergedMethod>& methods,
    const std::vector<StringId>& string_map,
    const std::unordered_map<std::uint32_t, std::uint32_t>& tag_map,
    const std::unordered_map<std::uint32_t, std::uint32_t>& type_map,
    const std::vector<std::uint16_t>& lib_map,
    const std::vector<std::uint16_t>& module_lib_map,
    const ArenaBases& bases,
    std::vector<ast::StmtId>& body_map) {
    ast::AstArena& target = consumer.arena;
    const ast::AstArena& source = module.arena;
    // 叶子数组整块保留（bases 平移仍成立）。
    target.dim_lens.insert(target.dim_lens.end(), source.dim_lens.begin(),
                           source.dim_lens.end());
    target.seg_offsets.insert(target.seg_offsets.end(),
                              source.seg_offsets.begin(),
                              source.seg_offsets.end());
    target.seg1_records.insert(target.seg1_records.end(),
                               source.seg1_records.begin(),
                               source.seg1_records.end());
    target.seg0_extra_offsets.insert(target.seg0_extra_offsets.end(),
                                     source.seg0_extra_offsets.begin(),
                                     source.seg0_extra_offsets.end());
    target.blobs.insert(target.blobs.end(), source.blobs.begin(),
                        source.blobs.end());

    // 模块 AST 的节点 Id/下标是稠密连续区间（1..N / 0..N-1），用定长
    // 数组做 old→new 映射：比 unordered_map 省 3–4 倍内存且查找 O(1)。
    std::vector<std::uint32_t> ref_map(source.refs.size() + 1, 0);
    std::vector<std::uint32_t> extra_map(source.extras.size() + 1, 0);
    std::vector<std::uint32_t> stmt_map(source.stmts.size() + 1, 0);
    std::vector<std::uint32_t> expr_map(source.exprs.size() + 1, 0);

    const auto clone_ref = [&](ast::RefId old_id) -> ast::RefId {
        if (old_id == 0) return 0;
        if (old_id > source.refs.size()) return 0;
        if (ref_map[old_id] != 0) return ref_map[old_id];
        ast::Ref ref = source.refs[old_id - 1];
        ref.name = map_string(string_map, ref.name);
        // 与 clone_arena 同口径：tag_map 精确命中才清 0x500 符号名标记；
        // 未命中的模块旧方法引用（含内联子模块的 19B 声明桩）降级为按名
        // 回绑候选，交给消费者侧按接收者类/形参消歧。
        // P1：命中判断与重映射共用一次查找（原实现 clone_ref/remap_ref_tag
        // 对同一 TAG 各查一次；模块 arena 约 9 万个 Ref）。
        const auto tag_entry =
            ref.tag != 0 ? tag_map.find(ref.tag) : tag_map.end();
        const bool tag_remapped = tag_entry != tag_map.end();
        if (!tag_remapped && ref.name != 0 &&
            (ref.kind == ast::RefKind::Module ||
             ref.kind == ast::RefKind::Method ||
             ref.kind == ast::RefKind::SubPtr)) {
            // SubPtr（`&方法`）保持 kind：codegen 依赖 LitKind::SubPtr 生成
            // 方法地址而非普通调用；只降级为按名回绑候选。
            if (ref.kind != ast::RefKind::SubPtr) {
                ref.kind = ast::RefKind::Module;
            }
            ref.symbol_named = 1;
        } else {
            ref.symbol_named = 0;
        }
        if (tag_remapped) ref.tag = tag_entry->second;
        ref.module_lib = ast::kNoModuleLibrary;
        if (ref.lib < lib_map.size() && ref.lib != kLibUser) {
            const std::uint16_t mapped = lib_map[ref.lib];
            if (mapped == 0xFFFFu && ref.lib < module_lib_map.size()) {
                ref.module_lib = module_lib_map[ref.lib];
            }
            ref.lib = mapped;
        }
        target.refs.push_back(ref);
        ast::SourceLoc loc;
        if (old_id - 1 < source.ref_locs.size()) {
            loc = source.ref_locs[old_id - 1];
        }
        remap_loc(loc, string_map);
        target.ref_locs.push_back(loc);
        const std::uint32_t new_id =
            static_cast<std::uint32_t>(target.refs.size());
        ref_map[old_id] = new_id;
        return new_id;
    };
    const auto clone_extra = [&](std::uint32_t old_id) -> std::uint32_t {
        if (old_id == 0) return 0;
        if (old_id > source.extras.size()) return 0;
        if (extra_map[old_id] != 0) return extra_map[old_id];
        ast::NodeExtra extra = source.extras[old_id - 1];
        shift_range(extra.seg0_extra, bases.seg0_extra);
        shift_range(extra.header_raw, bases.blobs);
        shift_range(extra.note_raw, bases.blobs);
        target.extras.push_back(extra);
        const std::uint32_t new_id =
            static_cast<std::uint32_t>(target.extras.size());
        extra_map[old_id] = new_id;
        return new_id;
    };

    std::function<ast::StmtId(ast::StmtId)> clone_stmt;
    std::function<ast::ExprId(ast::ExprId)> clone_expr;
    // 调用方（merge_one_module）已按模块规模 reserve 目标 arena；这里再
    // 声明一次本函数的不变量：克隆期间 exprs/stmts 不再扩容，节点槽位
    // 引用/下标在整个递归过程中稳定。已满足时 reserve 为空操作。
    target.exprs.reserve(target.exprs.size() + source.exprs.size());
    target.stmts.reserve(target.stmts.size() + source.stmts.size());
    // 批 49（P7）：其余追加目标同样按模块上界一次预留，避免克隆过程中的
    // 按倍数扩容（旧实现只预留 exprs/stmts；children/cases/ref_locs 在
    // 克隆热潮中扩容会额外制造数 MB 峰值）。
    target.refs.reserve(target.refs.size() + source.refs.size());
    target.ref_locs.reserve(target.ref_locs.size() + source.ref_locs.size());
    target.extras.reserve(target.extras.size() + source.extras.size());
    target.cases.reserve(target.cases.size() + source.cases.size());
    target.stmt_children.reserve(target.stmt_children.size() +
                                 source.stmt_children.size());
    target.expr_children.reserve(target.expr_children.size() +
                                 source.expr_children.size());
    // P1：Range 子节点先收集到复用的 scratch（不再每个 Range 新建
    // vector），克隆结束后整段写入目标 children 表，保持“一个 Range 一段
    // 连续区间”的语义。嵌套调用用 mark/restore 共用同一 scratch。
    std::vector<std::uint32_t> child_scratch;
    const auto append_expr_run = [&](Range old) -> Range {
        if (old.count == 0) return Range{};
        const std::size_t mark = child_scratch.size();
        for (std::uint32_t i = 0; i < old.count; ++i) {
            const std::size_t index = old.begin + i;
            if (index >= source.expr_children.size()) break;
            child_scratch.push_back(clone_expr(source.expr_children[index]));
        }
        const std::uint32_t begin =
            static_cast<std::uint32_t>(target.expr_children.size());
        target.expr_children.insert(target.expr_children.end(),
                                    child_scratch.begin() + mark,
                                    child_scratch.end());
        const std::uint32_t count =
            static_cast<std::uint32_t>(child_scratch.size() - mark);
        child_scratch.resize(mark);
        return Range{begin, count};
    };
    const auto append_stmt_run = [&](Range old) -> Range {
        if (old.count == 0) return Range{};
        const std::size_t mark = child_scratch.size();
        for (std::uint32_t i = 0; i < old.count; ++i) {
            const std::size_t index = old.begin + i;
            if (index >= source.stmt_children.size()) break;
            child_scratch.push_back(clone_stmt(source.stmt_children[index]));
        }
        const std::uint32_t begin =
            static_cast<std::uint32_t>(target.stmt_children.size());
        target.stmt_children.insert(target.stmt_children.end(),
                                    child_scratch.begin() + mark,
                                    child_scratch.end());
        const std::uint32_t count =
            static_cast<std::uint32_t>(child_scratch.size() - mark);
        child_scratch.resize(mark);
        return Range{begin, count};
    };
    // Case 的 cond/body 是 child 数组区间；先克隆子节点再整段追加，保证
    // 同一个 Judge 的所有 Case 在 cases 表中连续（Range 语义）。
    const auto build_case = [&](std::uint32_t old_index,
                                ast::Case& out) -> bool {
        if (old_index >= source.cases.size()) return false;
        out = source.cases[old_index];
        out.cond = append_expr_run(out.cond);
        out.body = append_stmt_run(out.body);
        shift_range(out.note_raw, bases.blobs);
        shift_range(out.zeros_raw, bases.blobs);
        out.text = map_string(string_map, out.text);
        return true;
    };
    clone_expr = [&](ast::ExprId old_id) -> ast::ExprId {
        if (old_id == 0) return 0;
        if (old_id > source.exprs.size()) return 0;
        if (expr_map[old_id] != 0) return expr_map[old_id];
        // P1：源节点一次性复制到目标槽位，随后在目标上原地改写；不再
        // “push_back(Expr{}) 占位 + 递归后整结构覆盖写”。上方 reserve
        // 保证递归期间 exprs 不重分配，引用稳定。
        target.exprs.push_back(source.exprs[old_id - 1]);
        const std::uint32_t new_id =
            static_cast<std::uint32_t>(target.exprs.size());
        expr_map[old_id] = new_id;
        ast::Expr& expr = target.exprs[new_id - 1];
        expr.ref = clone_ref(expr.ref);
        if (expr.expr_a != 0) expr.expr_a = clone_expr(expr.expr_a);
        if (expr.expr_b != 0) expr.expr_b = clone_expr(expr.expr_b);
        expr.extra = clone_extra(expr.extra);
        ast::for_each_expr_child_list(
            expr, [&](Range& range, ast::ChildList list) {
                switch (list) {
                    case ast::ChildList::Blob:
                        shift_range(range, bases.blobs);
                        break;
                    case ast::ChildList::Expr:
                        range = append_expr_run(range);
                        break;
                    default:
                        break;
                }
            });
        expr.text = map_string(string_map, expr.text);
        remap_type_code(expr.u32a, type_map);
        remap_type_library(expr.u32a, lib_map, module_lib_map);
        remap_loc(expr.loc, string_map);
        return new_id;
    };
    clone_stmt = [&](ast::StmtId old_id) -> ast::StmtId {
        if (old_id == 0) return 0;
        if (old_id > source.stmts.size()) return 0;
        if (stmt_map[old_id] != 0) return stmt_map[old_id];
        target.stmts.push_back(source.stmts[old_id - 1]);
        const std::uint32_t new_id =
            static_cast<std::uint32_t>(target.stmts.size());
        stmt_map[old_id] = new_id;
        ast::Stmt& stmt = target.stmts[new_id - 1];
        stmt.ref = clone_ref(stmt.ref);
        if (stmt.expr_a != 0) stmt.expr_a = clone_expr(stmt.expr_a);
        if (stmt.expr_b != 0) stmt.expr_b = clone_expr(stmt.expr_b);
        if (stmt.stmt_a != 0) stmt.stmt_a = clone_stmt(stmt.stmt_a);
        if (stmt.stmt_b != 0) stmt.stmt_b = clone_stmt(stmt.stmt_b);
        stmt.extra = clone_extra(stmt.extra);
        ast::for_each_stmt_child_list(
            stmt, [&](Range& range, ast::ChildList list) {
                switch (list) {
                    case ast::ChildList::Stmt:
                        range = append_stmt_run(range);
                        break;
                    case ast::ChildList::Expr:
                        range = append_expr_run(range);
                        break;
                    case ast::ChildList::Case: {
                        if (range.count == 0) break;
                        std::vector<ast::Case> items;
                        items.reserve(range.count);
                        for (std::uint32_t i = 0; i < range.count; ++i) {
                            ast::Case item;
                            if (build_case(range.begin + i, item)) {
                                items.push_back(item);
                            }
                        }
                        const std::uint32_t begin =
                            static_cast<std::uint32_t>(target.cases.size());
                        for (ast::Case& item : items) {
                            target.cases.push_back(item);
                        }
                        range = Range{
                            begin,
                            static_cast<std::uint32_t>(items.size())};
                        break;
                    }
                    case ast::ChildList::Blob:
                        shift_range(range, bases.blobs);
                        break;
                }
            });
        shift_range(stmt.blob, bases.blobs);
        stmt.text = map_string(string_map, stmt.text);
        remap_loc(stmt.loc, string_map);
        return new_id;
    };

    body_map.assign(source.stmts.size() + 1, 0);
    for (const MergedMethod& method : methods) {
        if (method.source == nullptr || method.source->body == 0) continue;
        if (method.source->body > source.stmts.size()) continue;
        if (body_map[method.source->body] != 0) continue;
        body_map[method.source->body] = clone_stmt(method.source->body);
    }
}

}  // namespace module_import_detail
}  // namespace ecxx::bind
