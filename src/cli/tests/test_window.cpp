// ecxx — test_window.cpp 自测用例
#include "cli/tests/self_test_common.h"

#include "window/krnln/window_launch.h"
#include "text/form_render.h"
#include "libmeta/static_library.h"

namespace ecxx::cli {
namespace detail {

// W5d：属性块动态探测回归与 e2t/t2e `属性` 接入（定义见
// test_window_property.cpp；不再有静态类型字段表）。
Status test_wpp_probe_regression();
Status test_wpp_form_render_json();
Status test_wpp_form_json_roundtrip();
// 高级选择夹页边界（child_tags 的 u32 0 分隔符）e2t/t2e 回环。
Status test_wpp_advtab_page_indices();
Status test_wpp_advtab_page_order_mismatch();
Status test_wpp_advtab_page_no_zero();
Status test_wpp_form_edit_title();
Status test_wpp_form_font_roundtrip();
Status test_wpp_form_third_party();
Status test_wpp_form_old_version();
Status test_wpp_form_negative();
Status test_wpp_form_list_values();
Status test_wpp_form_default_marker();
Status test_wpp_form_check_event_diagnostics();
Status test_cli_p0_check_json_and_exe_form();
Status test_form_json_unknown_keys();
Status test_window_typeinfo_library_names();
// P0：窗口图片外置到 `资源/窗口资源/`（定义见 test_window_property.cpp）。
Status test_wimg_e2t_single_roundtrip();
Status test_wimg_dedup();
Status test_wimg_manual_edit();
Status test_wimg_missing_rc3();
Status test_wimg_legacy_hex();
Status test_wimg_reserved_dir_no_orphan();
// eGrid `表头` UD1024 GridHead 设计期列 codec/e2t/t2e（test_window_property.cpp）。
Status test_egrid_gridhead_codec();
Status test_egrid_gridhead_render();
Status test_egrid_gridhead_t2e();
// iext3 高级选择夹 `子夹管理` UD1024 codec/e2t（test_window_property.cpp）。
Status test_iext3_pages_codec();
Status test_iext3_pages_render();
// iext 超级列表框 `报表列` UD1024 codec/e2t/t2e（test_window_property.cpp）。
Status test_iext_listview_cols_codec();
Status test_iext_listview_cols_render();
Status test_iext_listview_cols_t2e();

W5bStats g_w5b_stats;
double g_w5b_client_ms = 0.0;
bool g_w5b_client_seen = false;

void append_u32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>(value));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
    out.push_back(static_cast<std::uint8_t>(value >> 16));
    out.push_back(static_cast<std::uint8_t>(value >> 24));
}

void append_bytes(std::vector<std::uint8_t>& out,
                  std::span<const std::uint8_t> bytes) {
    out.insert(out.end(), bytes.begin(), bytes.end());
}

void append_nul_string(std::vector<std::uint8_t>& out,
                       std::string_view text) {
    auto gbk = common::utf8_to_gbk(text);
    if (gbk.ok()) {
        const std::string& bytes = gbk.value();
        out.insert(out.end(), bytes.begin(), bytes.end());
    }
    out.push_back(0);
}

// 构造合法控件条目；tail 非空时追加“扩展+4B tail”，否则只有扩展。
std::vector<std::uint8_t> make_synth_control(
    std::uint32_t type_code, std::string_view name, std::int32_t x,
    std::int32_t y, std::int32_t w, std::int32_t h, std::uint32_t parent,
    std::span<const std::uint32_t> children, std::uint32_t state,
    std::string_view marker, std::span<const std::uint8_t> extension,
    std::optional<std::uint32_t> tail,
    std::span<const std::uint8_t> unknown28 = {}) {
    std::vector<std::uint8_t> out;
    append_u32(out, type_code);
    for (std::size_t i = 0; i < 20; ++i) {
        out.push_back(static_cast<std::uint8_t>(0x10 + i));  // 未解释头
    }
    append_nul_string(out, name);
    out.push_back(0);  // 名称 NUL 后的保留位
    append_u32(out, 0x12345678u);  // 地址（未知指针样式）
    append_u32(out, static_cast<std::uint32_t>(x));
    append_u32(out, static_cast<std::uint32_t>(y));
    append_u32(out, static_cast<std::uint32_t>(w));
    append_u32(out, static_cast<std::uint32_t>(h));
    append_u32(out, 0xABCDEF01u);  // 未知1
    append_u32(out, parent);
    append_u32(out, static_cast<std::uint32_t>(children.size()));
    for (const std::uint32_t child : children) append_u32(out, child);
    append_u32(out, 0xCAFEu);  // 常数
    out.push_back(0x89);
    out.push_back(0x7F);
    out.push_back(0);
    out.push_back(0);  // 光标原始 4B
    append_nul_string(out, marker);
    append_u32(out, 0x55555555u);  // 未知2
    append_u32(out, state);
    if (unknown28.size() == 28) {
        append_bytes(out, unknown28);
    } else {
        for (std::size_t i = 0; i < 28; ++i) {
            out.push_back(static_cast<std::uint8_t>(0x80 + i));  // 未知28
        }
    }
    append_bytes(out, extension);
    if (tail.has_value()) {
        append_u32(out, *tail);
    }
    return out;
}

std::vector<std::uint8_t> make_synth_menu(
    std::uint32_t type_code, std::string_view name, std::uint32_t hotkey,
    std::uint32_t level, std::uint32_t flags, std::string_view text) {
    std::vector<std::uint8_t> out;
    append_u32(out, type_code);
    for (std::size_t i = 0; i < 20; ++i) {
        out.push_back(static_cast<std::uint8_t>(0x30 + i));
    }
    append_nul_string(out, name);
    out.push_back(0);
    append_u32(out, hotkey);
    append_u32(out, level);
    append_u32(out, flags);
    append_nul_string(out, text);
    for (std::size_t i = 0; i < 20; ++i) out.push_back(0);  // 中段前 20B
    append_u32(out, 0x10203040u);  // 中段链接值
    return out;
}

Status append_synth_window(
    std::vector<std::uint8_t>& out, std::uint32_t asm_tag,
    std::uint32_t self_tag, std::string_view name, std::string_view remark,
    const std::vector<std::uint8_t>& self_entry,
    const std::vector<std::pair<std::uint32_t, std::vector<std::uint8_t>>>&
        entries) {
    auto name_gbk = common::utf8_to_gbk(name);
    if (!name_gbk.ok()) return name_gbk.status();
    auto remark_gbk = common::utf8_to_gbk(remark);
    if (!remark_gbk.ok()) return remark_gbk.status();

    const std::uint32_t n = static_cast<std::uint32_t>(entries.size() + 1);
    const std::size_t tail = n > 1 ? 4u : 0u;
    std::size_t entry_area = self_entry.size() + tail;
    for (const auto& entry : entries) entry_area += entry.second.size();
    if (entry_area > 0xFFFFFFFFu) return fail("w5b synthetic too large");
    const std::uint32_t total =
        static_cast<std::uint32_t>(8u * n + 4u + entry_area);

    append_u32(out, asm_tag);
    append_u32(out, static_cast<std::uint32_t>(name_gbk.value().size()));
    append_bytes(out, std::span<const std::uint8_t>(
                          reinterpret_cast<const std::uint8_t*>(
                              name_gbk.value().data()),
                          name_gbk.value().size()));
    append_u32(out,
               static_cast<std::uint32_t>(remark_gbk.value().size()));
    append_bytes(out, std::span<const std::uint8_t>(
                          reinterpret_cast<const std::uint8_t*>(
                              remark_gbk.value().data()),
                          remark_gbk.value().size()));
    append_u32(out, n);
    append_u32(out, total);
    append_u32(out, self_tag);
    for (const auto& entry : entries) append_u32(out, entry.first);
    append_u32(out, 0);  // 保留槽

    std::size_t offset = self_entry.size() + tail;
    for (const auto& entry : entries) {
        append_u32(out, static_cast<std::uint32_t>(offset));
        offset += entry.second.size();
    }
    append_u32(out, static_cast<std::uint32_t>(self_entry.size()));

    append_bytes(out, self_entry);
    if (tail != 0) append_u32(out, 0x55667788u);  // 首控件前 tail
    for (const auto& entry : entries) append_bytes(out, entry.second);
    return {};
}

Status build_w5b_synthetic_resource(std::vector<std::uint8_t>& out) {
    const std::uint32_t self_children[] = {0x16010002u};
    const std::vector<std::uint8_t> self_entry = make_synth_control(
        0, "窗口1", 10, 20, 300, 200, 0, self_children, 1, "", {}, std::nullopt);
    const std::uint8_t extension[] = {0xAA, 0xBB, 0xCC};
    const std::vector<std::uint8_t> control_entry = make_synth_control(
        0x1000Bu, "按钮1", 216, 96, 88, 40, 0, {}, 5, "标记", extension,
        0x11223344u);
    const std::vector<std::uint8_t> menu_entry =
        make_synth_menu(0x26000001u, "菜单1", 0x41, 2, 5, "打开");

    std::vector<std::uint8_t> self2 = make_synth_control(
        0, "窗口2", 0, 0, 100, 80, 0, {}, 1, "", {}, std::nullopt);

    common::ByteWriter writer;
    writer.write_u32(8u * 2u);
    writer.write_u32(0x52010001u);
    writer.write_u32(0x52010002u);
    for (std::uint32_t i = 0; i < 3; ++i) writer.write_u32(0);

    std::vector<std::uint8_t> window1;
    std::vector<std::pair<std::uint32_t, std::vector<std::uint8_t>>> entries1;
    entries1.push_back({0x16010002u, control_entry});
    entries1.push_back({0x26010003u, menu_entry});
    if (auto status = append_synth_window(window1, 0x19010001u, 0x06010001u,
                                          "窗口1", "备注1", self_entry,
                                          entries1);
        !status.ok()) {
        return status;
    }
    writer.write_bytes(window1.data(), window1.size());
    writer.write_u32(0xDEADBEEFu);  // 窗口间 4B 槽

    std::vector<std::uint8_t> window2;
    std::vector<std::pair<std::uint32_t, std::vector<std::uint8_t>>> entries2;
    if (auto status = append_synth_window(window2, 0x19010002u, 0x06010002u,
                                          "窗口2", "", self2, entries2);
        !status.ok()) {
        return status;
    }
    writer.write_bytes(window2.data(), window2.size());

    writer.write_u32(0);  // 常量表 n
    writer.write_u32(0);  // 常量表 body
    writer.write_u32(0);  // 段尾
    out = writer.take();
    return {};
}

Status test_w5b_synthetic() {
    std::vector<std::uint8_t> bytes;
    if (auto status = build_w5b_synthetic_resource(bytes); !status.ok()) {
        return status;
    }
    auto result = model::WindowSet::parse(bytes);
    if (!result.ok()) return result.status();
    const model::WindowSet& set = result.value();

    if (auto status = expect_u64(set.windows.size(), 2, "w5b window count");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(set.control_count(), 1, "w5b control count");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(set.menu_count(), 1, "w5b menu count");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(set.aligned_count(), 2, "w5b aligned count");
        !status.ok()) {
        return status;
    }

    const model::WindowModel& first = set.windows[0];
    if (auto status = expect_u64(first.asm_tag, 0x19010001u, "w5b asm tag");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(first.self_tag, 0x06010001u, "w5b self tag");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_str(first.name, "窗口1", "w5b window name");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_str(first.remark, "备注1", "w5b window remark");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(first.record_count, 3, "w5b record count");
        !status.ok()) {
        return status;
    }
    if (auto status =
            expect_u64(first.entry_offsets.size(), 3, "w5b offsets count");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(first.entry_offsets[2],
                                 first.self_entry.raw_span.size,
                                 "w5b self offset");
        !status.ok()) {
        return status;
    }
    if (!first.has_first_entry_tail ||
        first.first_entry_tail.size != 4 ||
        first.first_entry_tail_value != 0x55667788u) {
        return fail("w5b first entry tail mismatch");
    }
    if (!first.has_inter_window_slot ||
        first.inter_window_slot_value != 0xDEADBEEFu) {
        return fail("w5b inter-window slot mismatch");
    }
    if (auto status = expect_str(first.self_entry.name, "窗口1",
                                 "w5b self entry name");
        !status.ok()) {
        return status;
    }

    const model::Control& control = first.controls[0];
    if (auto status = expect_u64(control.tag, 0x16010002u, "w5b control tag");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(control.type_code, 0x1000Bu,
                                 "w5b control type");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_str(control.name, "按钮1", "w5b control name");
        !status.ok()) {
        return status;
    }
    if (control.x != 216 || control.y != 96 || control.w != 88 ||
        control.h != 40) {
        return fail("w5b control geometry mismatch");
    }
    if (auto status = expect_u64(control.parent_tag, 0, "w5b parent tag");
        !status.ok()) {
        return status;
    }
    if (!control.visible || control.disabled || !control.focusable) {
        return fail("w5b control state bits mismatch");
    }
    if (control.extension_raw != std::vector<std::uint8_t>({0xAA, 0xBB, 0xCC})) {
        return fail("w5b control extension mismatch");
    }
    if (control.tail_raw.size() != 4) {
        return fail("w5b control tail missing");
    }
    if (auto status = expect_u64(control.header_raw.size(), 20,
                                 "w5b control header raw size");
        !status.ok()) {
        return status;
    }

    const model::Menu& menu = first.menus[0];
    if (auto status = expect_u64(menu.tag, 0x26010003u, "w5b menu tag");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_str(menu.name, "菜单1", "w5b menu name");
        !status.ok()) {
        return status;
    }
    if (auto status = expect_str(menu.text, "打开", "w5b menu text");
        !status.ok()) {
        return status;
    }
    if (menu.hotkey != 0x41 || menu.level != 2 || menu.flags != 5) {
        return fail("w5b menu fields mismatch");
    }
    if (menu.visible || menu.disabled || !menu.selected) {
        return fail("w5b menu flags bits mismatch");
    }
    if (auto status = expect_u64(menu.mid_raw.size(), 24, "w5b menu mid size");
        !status.ok()) {
        return status;
    }

    const model::WindowModel& second = set.windows[1];
    if (second.record_count != 1 || second.entry_offsets.size() != 1 ||
        second.has_first_entry_tail || second.has_inter_window_slot) {
        return fail("w5b empty window layout mismatch");
    }

    g_w5b_stats.windows += set.windows.size();
    g_w5b_stats.controls += set.control_count();
    g_w5b_stats.menus += set.menu_count();
    g_w5b_stats.aligned += set.aligned_count();
    return {};
}

Status test_w5b_samples() {
    const std::string root = w9_desktop_root();
    if (root.empty()) return {};
    const std::string first_path =
        common::path_join(common::path_join(root, "test2"), "test5.e");
    if (!common::path_exists(first_path)) return {};  // 外部样本不可用：跳过

    auto load_windows = [](const std::string& path, model::WindowSet& out,
                           double& milliseconds) -> Status {
        container::Container parsed;
        if (auto status = parsed.parse_file(path); !status.ok()) return status;
        std::size_t resource_index = parsed.segment_count();
        for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
            if (parsed.segments()[i].type_tag ==
                model::kResourceSegmentTypeTag) {
                resource_index = i;
                break;
            }
        }
        if (resource_index == parsed.segment_count()) {
            return fail("w5b sample missing 0x400: " + path);
        }
        const std::span<const std::uint8_t> data = parsed.data(resource_index);
        auto resource = model::ResourceSegment::parse(data);
        if (!resource.ok()) return resource.status();
        const auto start = BenchClock::now();
        auto result = model::WindowSet::from_resource(resource.value(), data);
        milliseconds = elapsed_ms(start, BenchClock::now());
        if (!result.ok()) return result.status();
        out = result.take();
        return {};
    };

    auto check_sample = [&](std::string_view relative, std::size_t expected_windows,
                            std::size_t expected_controls,
                            std::size_t expected_menus,
                            bool measure) -> Status {
        const std::string path = common::path_join(root, relative);
        if (!common::path_exists(path)) return {};
        model::WindowSet set;
        double milliseconds = 0.0;
        if (auto status = load_windows(path, set, milliseconds); !status.ok()) {
            return fail("w5b sample " + std::string(relative) + ": " +
                        status.to_string());
        }
        if (auto status = expect_u64(set.windows.size(), expected_windows,
                                     "w5b sample window count");
            !status.ok()) {
            return fail("w5b " + std::string(relative) + ": " +
                        status.to_string());
        }
        if (auto status = expect_u64(set.control_count(), expected_controls,
                                     "w5b sample control count");
            !status.ok()) {
            return fail("w5b " + std::string(relative) + ": " +
                        status.to_string());
        }
        if (auto status = expect_u64(set.menu_count(), expected_menus,
                                     "w5b sample menu count");
            !status.ok()) {
            return fail("w5b " + std::string(relative) + ": " +
                        status.to_string());
        }
        if (auto status = expect_u64(set.aligned_count(), set.windows.size(),
                                     "w5b sample aligned");
            !status.ok()) {
            return fail("w5b " + std::string(relative) + ": " +
                        status.to_string());
        }
        if (measure) {
            g_w5b_client_ms = milliseconds;
            g_w5b_client_seen = true;
            if (milliseconds >= 100.0) {
                return fail("w5b client parse over budget: " +
                            std::to_string(milliseconds) + "ms");
            }
        }
        ++g_w5b_stats.samples;
        g_w5b_stats.windows += set.windows.size();
        g_w5b_stats.controls += set.control_count();
        g_w5b_stats.menus += set.menu_count();
        g_w5b_stats.aligned += set.aligned_count();
        return {};
    };

    if (auto status = check_sample("test2/test5.e", 1, 0, 0, false);
        !status.ok()) {
        return status;
    }

    // test1：1 窗口、1 按钮，名称/坐标抽查。
    {
        const std::string path =
            common::path_join(common::path_join(root, "test2"), "test1.e");
        model::WindowSet set;
        double milliseconds = 0.0;
        if (auto status = load_windows(path, set, milliseconds); !status.ok()) {
            return status;
        }
        if (auto status = expect_u64(set.windows.size(), 1, "w5b test1 windows");
            !status.ok()) {
            return status;
        }
        if (auto status =
                expect_u64(set.control_count(), 1, "w5b test1 controls");
            !status.ok()) {
            return status;
        }
        if (auto status = expect_u64(set.menu_count(), 0, "w5b test1 menus");
            !status.ok()) {
            return status;
        }
        if (set.aligned_count() != 1) return fail("w5b test1 not aligned");
        const model::Control& button = set.windows[0].controls[0];
        if (auto status = expect_str(button.name, "按钮1", "w5b test1 button");
            !status.ok()) {
            return status;
        }
        if (button.x != 216 || button.y != 96 || button.w != 88 ||
            button.h != 40 || button.parent_tag != 0) {
            return fail("w5b test1 button geometry mismatch");
        }
        ++g_w5b_stats.samples;
        g_w5b_stats.windows += set.windows.size();
        g_w5b_stats.controls += set.control_count();
        g_w5b_stats.menus += set.menu_count();
        g_w5b_stats.aligned += set.aligned_count();
    }

    // edge 额外抽查。
    if (auto status = check_sample("test/edge.e", 1, 1, 0, false);
        !status.ok()) {
        return status;
    }

    // client：16 窗口、763 控件、32 菜单，并计性能。
    if (auto status = check_sample(
            "test3/客户端自用版本 - 关检融合版_.e", 16, 763, 32, true);
        !status.ok()) {
        return status;
    }
    return {};
}

Status test_w5b_parse_errors() {
    std::vector<std::uint8_t> bytes;
    if (auto status = build_w5b_synthetic_resource(bytes); !status.ok()) {
        return status;
    }

    // 破坏首控件偏移：解析必须报错并带偏移。
    std::vector<std::uint8_t> bad = bytes;
    // 找到第一条窗口的偏移表：8N(2 windows) + tags + slots + 记录头。
    const std::uint32_t window_count = 2;
    std::size_t position = 4 + 4 * window_count + 4 * (window_count + 1);
    const std::uint32_t name_length = static_cast<std::uint32_t>(
        bad[position + 4] | (bad[position + 5] << 8) |
        (bad[position + 6] << 16) | (bad[position + 7] << 24));
    std::size_t remark_pos = position + 8 + name_length;
    const std::uint32_t remark_length = static_cast<std::uint32_t>(
        bad[remark_pos] | (bad[remark_pos + 1] << 8) |
        (bad[remark_pos + 2] << 16) | (bad[remark_pos + 3] << 24));
    std::size_t count_pos = remark_pos + 4 + remark_length;
    const std::uint32_t n = static_cast<std::uint32_t>(
        bad[count_pos] | (bad[count_pos + 1] << 8) |
        (bad[count_pos + 2] << 16) | (bad[count_pos + 3] << 24));
    const std::size_t offsets_pos = count_pos + 8 + 4 + 4 * (n - 1) + 4;
    bad[offsets_pos] = 0;  // 首控件偏移改为 0，与自身/tail 不衔接
    bad[offsets_pos + 1] = 0;
    bad[offsets_pos + 2] = 0;
    bad[offsets_pos + 3] = 0;
    auto result = model::WindowSet::parse(bad);
    if (result.ok()) return fail("w5b bad offset unexpectedly parsed");
    ++g_w5b_stats.errors_checked;
    if (!result.status().offset().has_value()) {
        return fail("w5b bad offset error has no offset");
    }
    return {};
}

Status test_w5b_cli() {
    std::vector<std::uint8_t> resource_bytes;
    if (auto status = build_w5b_synthetic_resource(resource_bytes);
        !status.ok()) {
        return status;
    }
    std::vector<SynthSegment> segments;
    segments.push_back({model::kResourceSegmentTypeTag, "资源", 1, 0,
                        std::move(resource_bytes)});
    std::vector<std::uint8_t> file_bytes;
    if (auto status = build_synthetic_container(segments, file_bytes);
        !status.ok()) {
        return status;
    }

    TempFileGuard input(unique_temp_file("ecxx_w5b_cli_"));
    if (auto status = common::write_all(input.path(), file_bytes); !status.ok()) {
        return status;
    }

    auto result = run_cli({"windows", input.path()});
    if (result.code != 0) {
        return fail("w5b windows cli exit code " +
                    std::to_string(result.code) + ": " + result.err);
    }
    if (result.out.find("window\t0\t0x19010001\t窗口1\t0x06010001"
                        "\tcontrols=1\tmenus=1") == std::string::npos) {
        return fail("w5b windows cli summary mismatch: " + result.out);
    }
    if (result.out.find("windows: windows=2 controls=1 menus=1 aligned=2") ==
        std::string::npos) {
        return fail("w5b windows cli totals mismatch: " + result.out);
    }

    auto verbose = run_cli({"windows", "--verbose", input.path()});
    if (verbose.code != 0) {
        return fail("w5b windows --verbose exit code is not 0");
    }
    if (verbose.out.find(
            "control\t0\t0\t0x16010002\t0x0001000B\t按钮1\tx=216\ty=96"
            "\tw=88\th=40\tparent=0x00000000") == std::string::npos) {
        return fail("w5b windows verbose control mismatch: " + verbose.out);
    }
    if (verbose.out.find("menu\t0\t0\t0x26010003") == std::string::npos ||
        verbose.out.find("\ttext=打开\tlevel=2\tflags=0x00000005") ==
            std::string::npos) {
        return fail("w5b windows verbose menu mismatch: " + verbose.out);
    }

    auto missing_args = run_cli({"windows"});
    if (missing_args.code != 2) {
        return fail("w5b windows missing args exit code is not 2");
    }
    auto missing_file = run_cli({"windows", input.path() + ".missing"});
    if (missing_file.code != 3) {
        return fail("w5b windows missing file exit code is not 3");
    }
    return {};
}

// ---------- W5c 全局窗口对象表 / 程序集绑定 / 0x0A 事件映射 ----------

W5cStats g_w5c_stats;
double g_w5c_client_build_ms = 0.0;
bool g_w5c_client_seen = false;

Status load_w5c_objects(const std::string& path, model::WindowObjectSet& out,
                        double& build_ms) {
    container::Container parsed;
    if (auto status = parsed.parse_file(path); !status.ok()) return status;

    std::size_t program_index = parsed.segment_count();
    std::size_t resource_index = parsed.segment_count();
    for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
        if (parsed.segments()[i].type_tag == model::kProgramSegmentTypeTag) {
            program_index = i;
        } else if (parsed.segments()[i].type_tag ==
                   model::kResourceSegmentTypeTag) {
            resource_index = i;
        }
    }
    if (program_index == parsed.segment_count()) {
        return fail("w5c missing 0x300: " + path);
    }
    if (resource_index == parsed.segment_count()) {
        return fail("w5c missing 0x400: " + path);
    }

    auto program = model::ProgramSegment::parse(parsed.data(program_index));
    if (!program.ok()) return program.status();
    auto resource = model::ResourceSegment::parse(parsed.data(resource_index));
    if (!resource.ok()) return resource.status();
    auto windows = model::WindowSet::from_resource(
        resource.value(), parsed.data(resource_index));
    if (!windows.ok()) return windows.status();

    const model::ModuleInfo modules = model::parse_module_info(parsed);
    const auto start = BenchClock::now();
    auto built = model::build_window_objects(
        windows.value(), program.value(), modules);
    build_ms = elapsed_ms(start, BenchClock::now());
    if (!built.ok()) return built.status();
    out = built.take();
    return {};
}

Status test_w5c_samples() {
    const std::string root = w9_desktop_root();
    if (root.empty()) return {};
    const std::string test1_path =
        common::path_join(common::path_join(root, "test2"), "test1.e");
    if (!common::path_exists(test1_path)) return {};  // 外部样本不可用：跳过

    // test1：1 窗口绑定到 0x1901000E；3 条事件的目标/方法名逐一核对。
    {
        model::WindowObjectSet set;
        double build_ms = 0.0;
        if (auto status = load_w5c_objects(test1_path, set, build_ms);
            !status.ok()) {
            return status;
        }
        if (auto status =
                expect_u64(set.objects.size(), 1, "w5c test1 objects");
            !status.ok()) {
            return status;
        }
        if (auto status = expect_u64(set.bound_objects, 1, "w5c test1 bound");
            !status.ok()) {
            return status;
        }
        if (auto status = expect_u64(set.events.size(), 3, "w5c test1 events");
            !status.ok()) {
            return status;
        }
        if (auto status =
                expect_u64(set.missing_events, 0, "w5c test1 missing");
            !status.ok()) {
            return status;
        }
        const model::WindowObject& object = set.objects[0];
        if (auto status = expect_u64(object.tag, 0x5201000Au, "w5c test1 tag");
            !status.ok()) {
            return status;
        }
        if (auto status =
                expect_str(object.name, "窗口1", "w5c test1 window name");
            !status.ok()) {
            return status;
        }
        if (auto status = expect_u64(object.asm_tag, 0x1901000Eu,
                                     "w5c test1 asm tag");
            !status.ok()) {
            return status;
        }
        if (auto status = expect_str(object.asm_name, "窗口程序集_窗口1",
                                     "w5c test1 asm name");
            !status.ok()) {
            return status;
        }
        if (auto status =
                expect_u64(object.events.size(), 3, "w5c test1 grouped");
            !status.ok()) {
            return status;
        }
        if (auto status = expect_u64(object.events[0].event_id, 0,
                                     "w5c test1 event0 id");
            !status.ok()) {
            return status;
        }
        if (auto status = expect_str(object.events[0].method_name,
                                     "_窗口1_创建完毕",
                                     "w5c test1 event0 method");
            !status.ok()) {
            return status;
        }
        if (auto status = expect_str(object.events[1].method_name,
                                     "_窗口1_可否被关闭",
                                     "w5c test1 event1 method");
            !status.ok()) {
            return status;
        }
        if (auto status = expect_str(object.events[2].method_name,
                                     "_按钮1_被单击",
                                     "w5c test1 event2 method");
            !status.ok()) {
            return status;
        }
        if (!object.events[2].target_is_control ||
            object.events[2].target_tag != 0x16010021u) {
            return fail("w5c test1 button event target mismatch");
        }
        ++g_w5c_stats.samples;
        g_w5c_stats.objects += set.objects.size();
        g_w5c_stats.bound += set.bound_objects;
        g_w5c_stats.events += set.events.size();
        g_w5c_stats.missing += set.missing_events;
    }

    // test5：1 窗口、1 事件（0 事件也允许）。
    {
        const std::string path =
            common::path_join(common::path_join(root, "test2"), "test5.e");
        if (common::path_exists(path)) {
            model::WindowObjectSet set;
            double build_ms = 0.0;
            if (auto status = load_w5c_objects(path, set, build_ms);
                !status.ok()) {
                return status;
            }
            if (auto status =
                    expect_u64(set.objects.size(), 1, "w5c test5 objects");
                !status.ok()) {
                return status;
            }
            if (auto status =
                    expect_u64(set.bound_objects, 1, "w5c test5 bound");
                !status.ok()) {
                return status;
            }
            if (set.events.size() != 1) {
                return fail("w5c test5 event count mismatch");
            }
            if (auto status = expect_str(set.events[0].method_name,
                                         "_窗口1_创建完毕",
                                         "w5c test5 method");
                !status.ok()) {
                return status;
            }
            if (set.missing_events != 0) {
                return fail("w5c test5 has unresolved events");
            }
            ++g_w5c_stats.samples;
            g_w5c_stats.objects += set.objects.size();
            g_w5c_stats.bound += set.bound_objects;
            g_w5c_stats.events += set.events.size();
            g_w5c_stats.missing += set.missing_events;
        }
    }

    // client 3.86MB：16 窗口全部绑定；676 条 0x0A 事件，构建 <50ms。
    {
        const std::string path = common::path_join(
            root, "test3/客户端自用版本 - 关检融合版_.e");
        if (common::path_exists(path)) {
            model::WindowObjectSet set;
            double build_ms = 0.0;
            if (auto status = load_w5c_objects(path, set, build_ms);
                !status.ok()) {
                return status;
            }
            if (auto status =
                    expect_u64(set.objects.size(), 16, "w5c client objects");
                !status.ok()) {
                return status;
            }
            if (auto status =
                    expect_u64(set.bound_objects, 16, "w5c client bound");
                !status.ok()) {
                return status;
            }
            if (auto status =
                    expect_u64(set.events.size(), 676, "w5c client events");
                !status.ok()) {
                return status;
            }
            // 未解析只允许是已知模块符号事件；当前样本应为 0。
            if (auto status =
                    expect_u64(set.missing_events, 0, "w5c client missing");
                !status.ok()) {
                return status;
            }
            if (set.unknown_targets != 0) {
                return fail("w5c client has unknown event targets: " +
                            std::to_string(set.unknown_targets));
            }
            if (build_ms >= 50.0) {
                return fail("w5c client object build over budget: " +
                            std::to_string(build_ms) + "ms");
            }
            g_w5c_client_build_ms = build_ms;
            g_w5c_client_seen = true;
            ++g_w5c_stats.samples;
            g_w5c_stats.objects += set.objects.size();
            g_w5c_stats.bound += set.bound_objects;
            g_w5c_stats.events += set.events.size();
            g_w5c_stats.missing += set.missing_events;
        }
    }
    return {};
}

Status test_w5c_negative() {
    model::WindowSet windows;
    model::WindowModel first;
    first.object_tag = 0x52000001u;
    first.self_tag = 0x06000001u;
    first.asm_tag = 0x19000001u;
    first.name = "启动窗口";
    model::WindowModel second;
    second.object_tag = 0x52000002u;
    second.self_tag = 0x06000002u;
    second.asm_tag = 0x19000002u;  // 不存在
    second.name = "启动窗口";       // 与第一个窗口重名
    windows.windows.push_back(first);
    windows.windows.push_back(second);

    model::ProgramSegment program;
    model::Assembly assembly;
    assembly.tag = 0x19000001u;
    assembly.name = "窗口程序集_启动窗口";
    program.assemblies.push_back(assembly);
    model::Method method;
    method.tag = 0x04000001u;
    method.owner = 0x19000001u;
    method.name = "_启动窗口_创建完毕";
    program.methods.push_back(method);

    model::ModuleInfo modules;
    model::EventRecord good;
    good.window_tag = 0x52000001u;
    good.target_tag = 0x06000001u;
    good.event_id = 0;
    good.method_tag = 0x04000001u;
    modules.events.push_back(good);
    model::EventRecord bad;
    bad.window_tag = 0x52000002u;
    bad.target_tag = 0x06000002u;
    bad.event_id = 0;
    bad.method_tag = 0x04000009u;  // 程序集不存在，方法也无法解析
    modules.events.push_back(bad);

    auto built = model::build_window_objects(windows, program, modules);
    if (!built.ok()) return built.status();
    const model::WindowObjectSet& set = built.value();
    if (auto status = expect_u64(set.objects.size(), 2, "w5c negative objects");
        !status.ok()) {
        return status;
    }
    if (set.bound_objects != 1) return fail("w5c negative bound mismatch");
    if (set.assembly_missing != 1) {
        return fail("w5c negative assembly missing mismatch");
    }
    if (set.name_conflicts != 1) {
        return fail("w5c negative name conflict mismatch");
    }
    if (set.missing_events != 1) {
        return fail("w5c negative missing event mismatch");
    }
    const auto has_code = [&set](std::string_view code) {
        for (const model::WindowDiagnostic& diagnostic : set.diagnostics) {
            if (diagnostic.code == code) return true;
        }
        return false;
    };
    if (!has_code(model::window_diagnostic_code_assembly_missing())) {
        return fail("w5c negative missing WINDOW_ASSEMBLY_MISSING");
    }
    if (!has_code(model::window_diagnostic_code_name_duplicate())) {
        return fail("w5c negative missing WINDOW_OBJECT_NAME_DUPLICATE");
    }
    if (!has_code(model::window_diagnostic_code_event_target_missing())) {
        return fail("w5c negative missing WINDOW_EVENT_TARGET_MISSING");
    }
    if (set.ok()) return fail("w5c negative unexpectedly ok");
    ++g_w5c_stats.negative_checked;
    return {};
}

// IDE `.e` 中窗口头「自身 TAG」字段可能与 `窗口对象 TAG - 1` 不相等（关检
// 大样本 16 个窗口有 15 个如此）。ECL 0x0A 事件表的窗口自身事件用
// `0x06 空间 | (对象 TAG - 1)`，ecxx 必须同时认这两个值，且仍然只对这种
// 精确窗口自身 TAG 放行——真正不属于窗口的 0x06 TAG 仍报。
Status test_w5c_event_target_object_self() {
    model::WindowSet windows;
    model::WindowModel a;
    a.object_tag = 0x52000009u;
    a.self_tag = 0x06000001u;  // 与对象 TAG-1（0x06000008）不等
    a.asm_tag = 0x19000001u;
    a.name = "窗口A";
    model::Control control;
    control.tag = 0x16000001u;
    a.controls.push_back(control);
    model::WindowModel b;
    b.object_tag = 0x52000002u;
    b.self_tag = 0x06000008u;  // 与对象 TAG-1（0x06000001）不等
    b.asm_tag = 0x19000002u;
    b.name = "窗口B";
    windows.windows.push_back(a);
    windows.windows.push_back(b);

    model::ProgramSegment program;
    model::Assembly asm_a;
    asm_a.tag = 0x19000001u;
    asm_a.name = "程序集A";
    program.assemblies.push_back(asm_a);
    model::Assembly asm_b;
    asm_b.tag = 0x19000002u;
    asm_b.name = "程序集B";
    program.assemblies.push_back(asm_b);
    model::Method method_a;
    method_a.tag = 0x04000001u;
    method_a.owner = 0x19000001u;
    method_a.name = "_窗口A_创建完毕";
    program.methods.push_back(method_a);
    model::Method method_b;
    method_b.tag = 0x04000002u;
    method_b.owner = 0x19000002u;
    method_b.name = "_窗口B_创建完毕";
    program.methods.push_back(method_b);

    model::ModuleInfo modules;
    const auto add_event = [&modules](std::uint32_t window, std::uint32_t target,
                                      std::uint32_t method) {
        model::EventRecord record;
        record.window_tag = window;
        record.target_tag = target;
        record.event_id = 0;
        record.method_tag = method;
        modules.events.push_back(record);
    };
    add_event(0x52000009u, 0x06000008u, 0x04000001u);  // A 的对象 TAG-1
    add_event(0x52000002u, 0x06000001u, 0x04000002u);  // B 的对象 TAG-1
    add_event(0x52000009u, 0x16000001u, 0x04000001u);  // A 的控件
    add_event(0x52000009u, 0x0600ABCDu, 0x04000001u);  // 不属于任何窗口

    auto built = model::build_window_objects(windows, program, modules);
    if (!built.ok()) return built.status();
    const model::WindowObjectSet& set = built.value();
    if (auto status = expect_u64(set.objects.size(), 2, "w5c object-self objects");
        !status.ok()) {
        return status;
    }
    if (set.unknown_targets != 1) {
        return fail("w5c object-self unknown_targets != 1 (got " +
                    std::to_string(set.unknown_targets) + ")");
    }
    std::size_t unknown_diags = 0;
    for (const model::WindowDiagnostic& diagnostic : set.diagnostics) {
        if (diagnostic.code ==
            model::window_diagnostic_code_event_target_unknown()) {
            ++unknown_diags;
            if (diagnostic.tag != 0x0600ABCDu) {
                return fail("w5c object-self reported unexpected tag");
            }
        }
    }
    if (unknown_diags != 1) {
        return fail("w5c object-self unknown diagnostic count != 1");
    }
    ++g_w5c_stats.negative_checked;
    return {};
}

// ---------- W9：AST 核心 + parse_e ----------

W26B1Stats g_w26b1_stats;

Status test_w26b1_forms() {
    const std::string root = w9_desktop_root();
    if (root.empty()) return {};

    struct Sample {
        const char* label;
        const char* relative;
        std::size_t windows;
        std::size_t controls;
        std::size_t menus;
        bool deep_tail;
        bool measure;
    };
    const Sample samples[] = {
        {"test1", "test2/test1.e", 1, 1, 0, true, false},
        {"test5", "test2/test5.e", 1, 0, 0, true, false},
        {"client", "test3/客户端自用版本 - 关检融合版_.e", 16, 763, 32, false,
         true},
    };

    for (const Sample& sample : samples) {
        const std::string path = common::path_join(root, sample.relative);
        if (!common::path_exists(path)) continue;
        const std::string label = sample.label;

        container::Container container_file;
        if (auto status = container_file.parse_file(path); !status.ok()) {
            return fail("w26b1 " + label + ": " + status.to_string());
        }
        std::size_t resource_index = container_file.segment_count();
        std::size_t program_index = container_file.segment_count();
        for (std::size_t i = 0; i < container_file.segment_count(); ++i) {
            const std::uint32_t tag = container_file.segments()[i].type_tag;
            if (tag == model::kResourceSegmentTypeTag) resource_index = i;
            if (tag == model::kProgramSegmentTypeTag) program_index = i;
        }
        if (resource_index == container_file.segment_count() ||
            program_index == container_file.segment_count()) {
            return fail("w26b1 " + label + ": 缺少 0x400/0x300 段");
        }
        const auto resource_data =
            container_file.data(resource_index);
        auto resource = model::ResourceSegment::parse(resource_data);
        if (!resource.ok()) {
            return fail("w26b1 " + label + ": " + resource.status().to_string());
        }
        auto original =
            model::WindowSet::from_resource(resource.value(), resource_data);
        if (!original.ok()) {
            return fail("w26b1 " + label + ": " + original.status().to_string());
        }
        auto program_model =
            model::ProgramSegment::parse(container_file.data(program_index));
        if (!program_model.ok()) {
            return fail("w26b1 " + label + ": " +
                        program_model.status().to_string());
        }
        const model::WindowSet& before = original.value();
        if (auto status = expect_u64(before.windows.size(), sample.windows,
                                     "w26b1 w5b windows");
            !status.ok()) {
            return fail("w26b1 " + label + ": " + status.to_string());
        }
        if (auto status = expect_u64(before.control_count(), sample.controls,
                                     "w26b1 w5b controls");
            !status.ok()) {
            return fail("w26b1 " + label + ": " + status.to_string());
        }
        if (auto status = expect_u64(before.menu_count(), sample.menus,
                                     "w26b1 w5b menus");
            !status.ok()) {
            return fail("w26b1 " + label + ": " + status.to_string());
        }

        auto file_bytes = common::read_all(path);
        if (!file_bytes.ok()) return file_bytes.status();
        ast::Program empty_program;
        text::EmitTxtOptions emit_options;
        emit_options.windows = &before;
        emit_options.source_size = file_bytes.value().size();
        // 本用例校验逐字节无损（原始标识/结构保留/未知28/扩展/尾），
        // 只有严格回环通路保留全部字段；非严格是最小语义集。
        emit_options.strict = true;
        auto generated = text::emit_txt(empty_program, program_model.value(),
                                        resource.value(), emit_options);
        if (!generated.ok()) {
            return fail("w26b1 " + label + ": e2t " +
                        generated.status().to_string());
        }

        std::vector<text::FormJsonInput> inputs;
        for (const text::TextFile& file : generated.value().files) {
            if (file.path.rfind("窗口/", 0) != 0) continue;
            if (file.path.size() < 10 ||
                file.path.substr(file.path.size() - 10) != ".form.json") {
                continue;
            }
            text::FormJsonInput input;
            input.file = file.path;
            input.json.assign(
                reinterpret_cast<const char*>(file.bytes.data()),
                file.bytes.size());
            inputs.push_back(std::move(input));
        }
        if (auto status = expect_u64(inputs.size(), before.windows.size(),
                                     "w26b1 form files");
            !status.ok()) {
            return fail("w26b1 " + label + ": " + status.to_string());
        }

        text::FormJsonOptions form_options;
        for (const model::SupportLib& library :
             program_model.value().support_libs) {
            form_options.support_libs.push_back(library.short_name);
        }
        const auto start = BenchClock::now();
        text::FormJsonResult after =
            text::parse_form_jsons(inputs, form_options);
        const double elapsed = elapsed_ms(start, BenchClock::now());
        if (!after.diagnostics.empty()) {
            const text::FormJsonDiagnostic& first = after.diagnostics.front();
            return fail("w26b1 " + label + ": form 诊断 " + first.file + " " +
                        first.path + ": " + first.message);
        }
        if (auto status = expect_u64(after.windows.windows.size(),
                                     before.windows.size(),
                                     "w26b1 parsed windows");
            !status.ok()) {
            return fail("w26b1 " + label + ": " + status.to_string());
        }
        if (auto status = expect_u64(after.windows.control_count(),
                                     before.control_count(),
                                     "w26b1 parsed controls");
            !status.ok()) {
            return fail("w26b1 " + label + ": " + status.to_string());
        }
        if (auto status =
                expect_u64(after.windows.menu_count(), before.menu_count(),
                           "w26b1 parsed menus");
            !status.ok()) {
            return fail("w26b1 " + label + ": " + status.to_string());
        }

        for (std::size_t wi = 0; wi < before.windows.size(); ++wi) {
            const model::WindowModel& old_window = before.windows[wi];
            const model::WindowModel& new_window = after.windows.windows[wi];
            if (old_window.name != new_window.name) {
                return fail("w26b1 " + label + ": 窗口名不一致 " +
                            old_window.name + " != " + new_window.name);
            }
            if (old_window.self_entry.x != new_window.self_entry.x ||
                old_window.self_entry.y != new_window.self_entry.y ||
                old_window.self_entry.w != new_window.self_entry.w ||
                old_window.self_entry.h != new_window.self_entry.h) {
                return fail("w26b1 " + label + ": 窗口坐标不一致 " +
                            old_window.name);
            }
            if (old_window.self_entry.extension_raw !=
                new_window.self_entry.extension_raw) {
                return fail("w26b1 " + label + ": 窗口扩展数据不一致 " +
                            old_window.name);
            }
            if (old_window.controls.size() != new_window.controls.size() ||
                old_window.menus.size() != new_window.menus.size()) {
                return fail("w26b1 " + label + ": 窗口条目数不一致 " +
                            old_window.name);
            }

            std::unordered_map<std::uint32_t, std::string> old_tag_names;
            std::unordered_map<std::uint32_t, std::string> new_tag_names;
            std::unordered_map<std::string, const model::Control*> new_by_name;
            for (const model::Control& control : old_window.controls) {
                old_tag_names.emplace(control.tag, control.name);
            }
            for (const model::Control& control : new_window.controls) {
                new_tag_names.emplace(control.tag, control.name);
                new_by_name.emplace(control.name, &control);
            }
            const auto parent_name =
                [](std::uint32_t parent_tag,
                   const std::unordered_map<std::uint32_t, std::string>& names) {
                    if (parent_tag == 0) return std::string();
                    const auto found = names.find(parent_tag);
                    return found == names.end() ? std::string("<未找到>")
                                                : found->second;
                };

            for (const model::Control& old_control : old_window.controls) {
                const auto found = new_by_name.find(old_control.name);
                if (found == new_by_name.end()) {
                    return fail("w26b1 " + label + ": 缺少控件 " +
                                old_control.name + " @ " + old_window.name);
                }
                const model::Control& new_control = *found->second;
                if (old_control.type_code != new_control.type_code) {
                    return fail("w26b1 " + label + ": 类型码不一致 " +
                                old_control.name);
                }
                if (old_control.x != new_control.x ||
                    old_control.y != new_control.y ||
                    old_control.w != new_control.w ||
                    old_control.h != new_control.h) {
                    return fail("w26b1 " + label + ": 控件坐标不一致 " +
                                old_control.name);
                }
                if (old_control.visible != new_control.visible ||
                    old_control.disabled != new_control.disabled ||
                    old_control.focusable != new_control.focusable) {
                    return fail("w26b1 " + label + ": 控件状态不一致 " +
                                old_control.name);
                }
                if (old_control.unknown28 != new_control.unknown28) {
                    return fail("w26b1 " + label + ": 未知28 不一致 " +
                                old_control.name);
                }
                if (old_control.extension_raw != new_control.extension_raw) {
                    return fail("w26b1 " + label + ": 扩展数据不一致 " +
                                old_window.name + "/" + old_control.name);
                }
                if (sample.deep_tail &&
                    old_control.tail_raw != new_control.tail_raw) {
                    return fail("w26b1 " + label + ": 条目尾不一致 " +
                                old_control.name);
                }
                if (parent_name(old_control.parent_tag, old_tag_names) !=
                    parent_name(new_control.parent_tag, new_tag_names)) {
                    return fail("w26b1 " + label + ": 父控件不一致 " +
                                old_control.name);
                }
            }

            for (std::size_t mi = 0; mi < old_window.menus.size(); ++mi) {
                const model::Menu& old_menu = old_window.menus[mi];
                const model::Menu& new_menu = new_window.menus[mi];
                if (old_menu.text != new_menu.text ||
                    old_menu.hotkey != new_menu.hotkey ||
                    old_menu.level != new_menu.level ||
                    old_menu.flags != new_menu.flags ||
                    old_menu.visible != new_menu.visible ||
                    old_menu.disabled != new_menu.disabled ||
                    old_menu.selected != new_menu.selected) {
                    return fail("w26b1 " + label + ": 菜单字段不一致 " +
                                old_window.name + " #" +
                                std::to_string(mi));
                }
            }
            ++g_w26b1_stats.roundtrip;
        }

        g_w26b1_stats.windows += before.windows.size();
        g_w26b1_stats.controls += before.control_count();
        g_w26b1_stats.menus += before.menu_count();
        g_w26b1_stats.files += inputs.size();
        if (sample.measure) {
            g_w26b1_stats.client_seen = true;
            g_w26b1_stats.client_ms = elapsed;
            if (elapsed >= 100.0) {
                return fail("w26b1 client form 解析超时: " +
                            std::to_string(elapsed) + "ms");
            }
        }
    }
    return {};
}

// ---------- W26b2：窗口工程 FromTxt 0x400（test1/test5 三用例） ----------

W26B2Stats g_w26b2_stats;

Status test_w26b2_windows_t2e() {
    const std::string root = w13b_repo_root();
    struct Case {
        const char* directory;
        std::size_t controls;
        bool measure;
    };
    const Case cases[] = {
        {"tests/fixtures/w26b2/test1", 1, true},
        {"tests/fixtures/w26b2/test5", 0, false},
    };
    const std::string eclipse = "D:\\e\\ecl\\ecl.exe";
    const std::string epath = "D:\\e\\e59pj.exe";
    const bool can_ecl = common::path_exists(eclipse) &&
                         common::path_exists(epath);
    const std::string etecmd = w13b_etecmd_path();

    for (const Case& item : cases) {
        const std::string project = common::path_join(root, item.directory);
        if (!common::path_exists(project)) {
            return fail(std::string("w26b2: 缺少工程 ") + item.directory);
        }
        const std::string directory = w13b_make_directory();
        if (directory.empty()) return fail("w26b2: 无法创建临时目录");
        const std::string label =
            std::filesystem::path(item.directory).filename().string();
        const std::string output =
            common::path_join(directory, label + ".e");

        const auto start = BenchClock::now();
        auto run = run_cli({"t2e", w13b_absolute(project),
                            w13b_absolute(output)});
        const double elapsed = elapsed_ms(start, BenchClock::now());
        if (run.code != 0) {
            return fail("w26b2 t2e " + label + ": code=" +
                        std::to_string(run.code) + " " + run.err);
        }
        if (!common::path_exists(output)) {
            return fail("w26b2 t2e " + label + ": 未生成 .e");
        }
        if (item.measure) {
            g_w26b2_stats.test1_seen = true;
            g_w26b2_stats.test1_ms = elapsed;
            if (elapsed >= 100.0) {
                return fail("w26b2 test1 t2e 超时: " +
                            std::to_string(elapsed) + "ms");
            }
        }

        container::Container container;
        if (auto status = container.parse_file(output); !status.ok()) {
            return fail("w26b2 " + label + ": " + status.to_string());
        }
        std::size_t resource_index = container.segment_count();
        for (std::size_t i = 0; i < container.segment_count(); ++i) {
            if (container.segments()[i].type_tag ==
                model::kResourceSegmentTypeTag) {
                resource_index = i;
            }
        }
        if (resource_index == container.segment_count()) {
            return fail("w26b2 " + label + ": 缺少 0x400");
        }
        const auto resource_data = container.data(resource_index);
        auto resource = model::ResourceSegment::parse(resource_data);
        if (!resource.ok()) {
            return fail("w26b2 " + label + ": " +
                        resource.status().to_string());
        }
        auto windows = model::WindowSet::from_resource(resource.value(),
                                                        resource_data);
        if (!windows.ok()) {
            return fail("w26b2 " + label + ": " +
                        windows.status().to_string());
        }
        if (auto status = expect_u64(windows.value().windows.size(), 1,
                                     "w26b2 windows");
            !status.ok()) {
            return fail("w26b2 " + label + ": " + status.to_string());
        }
        if (auto status =
                expect_u64(windows.value().control_count(), item.controls,
                           "w26b2 controls");
            !status.ok()) {
            return fail("w26b2 " + label + ": " + status.to_string());
        }
        ++g_w26b2_stats.t2e;
        g_w26b2_stats.children += windows.value().control_count();

        if (!etecmd.empty() && common::path_exists(etecmd)) {
            const std::string et_output =
                common::path_join(directory, label + "_et.e");
            int code = 0;
            if (auto status = w13b_run_process(
                    etecmd, {"t2e", w13b_absolute(project),
                             w13b_absolute(et_output)}, code);
                !status.ok()) {
                return fail("w26b2 et t2e " + label + ": " +
                            status.to_string());
            }
            if (code != 0) {
                return fail("w26b2 et t2e " + label + ": code=" +
                            std::to_string(code));
            }
            auto ours = common::read_all(output);
            auto theirs = common::read_all(et_output);
            if (!ours.ok()) return ours.status();
            if (!theirs.ok()) return theirs.status();
            ++g_w26b2_stats.sha_total;
            if (ours.value() == theirs.value()) ++g_w26b2_stats.sha_matches;
        }

        if (can_ecl) {
            const std::string exe_path =
                common::path_join(directory, label + ".exe");
            int code = 0;
            if (auto status = w13b_run_process(
                    eclipse,
                    {"make", w13b_absolute(output), w13b_absolute(exe_path),
                     "-epath", epath, "-s", "-nologo", "-q"},
                    code);
                !status.ok()) {
                return fail("w26b2 ecl " + label + ": " +
                            status.to_string());
            }
            if (code != 1 || !common::path_exists(exe_path)) {
                return fail("w26b2 ecl " + label + ": code=" +
                            std::to_string(code));
            }
            ++g_w26b2_stats.ecl;
        }
    }
    return {};
}

// W39：表单 `扩展数据` 必须逐字节追加到 eform 自身/控件条目尾部，并计入
// unit_length/entry.offset/total（ECL 实测：104B 窗口扩展使 form 261B）。
Status test_w39_eform_extension() {
    const std::vector<std::uint8_t> self_extension = {0x11, 0x22, 0x33,
                                                      0x44, 0x55};
    const std::vector<std::uint8_t> control_extension = {
        0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF, 0x66};
    const std::vector<std::uint8_t> self_entry = make_synth_control(
        0, "窗口1", 10, 20, 300, 200, 0, {}, 1, "", self_extension,
        std::nullopt);
    const std::vector<std::uint8_t> control_entry = make_synth_control(
        0x1000Bu, "按钮1", 216, 96, 88, 40, 0, {}, 5, "标记",
        control_extension, 0x11223344u);

    std::vector<std::uint8_t> bytes;
    common::ByteWriter writer;
    writer.write_u32(8u);           // 8N, N=1
    writer.write_u32(0x52010001u);  // 窗口对象 TAG
    writer.write_u32(0);            // 地址槽 ×2
    writer.write_u32(0);
    std::vector<std::uint8_t> window;
    if (auto status = append_synth_window(
            window, 0x19010001u, 0x06010001u, "窗口1", "", self_entry,
            {{0x16010002u, control_entry}});
        !status.ok()) {
        return status;
    }
    writer.write_bytes(window.data(), window.size());
    writer.write_u32(0);  // 常量表 n
    writer.write_u32(0);  // 常量表 body
    writer.write_u32(0);  // 段尾
    bytes = writer.take();

    auto parsed = model::WindowSet::parse(bytes);
    if (!parsed.ok()) return parsed.status();
    model::WindowSet set = parsed.value();
    if (set.windows.size() != 1 || set.windows[0].controls.size() != 1) {
        return fail("w39_eform_extension: 合成窗口结构不符");
    }
    // eform 只追加 txt `扩展数据` 这类属性扩展；.e decode 出来的扩展区
    // 可能是事件表等运行期数据（W39 回归），因此这里显式标记来源为属性。
    set.windows[0].self_entry.extension_is_property = true;
    set.windows[0].controls[0].extension_is_property = true;
    set.windows[0].controls[0].extension_tail_is_property = true;
    const model::Control& self = set.windows[0].self_entry;
    const model::Control& control = set.windows[0].controls[0];
    if (self.extension_raw != self_extension ||
        control.extension_raw != control_extension) {
        return fail("w39_eform_extension: 扩展数据解析不符");
    }

    // 无事件：自身条目 = raw.size（前缀 + 28B 尾 + 扩展）；
    // 控件条目 = raw.size（前缀 + 28B 尾 + 扩展 + 4B tail）。
    const std::size_t self_length = self.raw_span.size;
    const std::size_t control_unit = control.raw_span.size;
    const std::vector<std::uint8_t> control_tail_extension = {0x44, 0x33,
                                                              0x22, 0x11};
    // 表头 = 16B 前缀 + asm/名长/备注长/n/total/selfTAG + TAG表 + 保留
    //        + 偏移表 + self_length = 56B。
    constexpr std::size_t kHeader = 56;
    const std::size_t expected_size =
        kHeader + self_length + 4 + control_unit;
    const auto read_u32 = [](const std::vector<std::uint8_t>& data,
                             std::size_t offset) -> std::uint32_t {
        return static_cast<std::uint32_t>(data[offset]) |
               (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
               (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
               (static_cast<std::uint32_t>(data[offset + 3]) << 24);
    };

    auto image = window::krnln::build_window_launch(set, 0, {}, nullptr,
                                                    nullptr);
    if (!image.ok()) {
        return fail("w39_eform_extension: " +
                    image.status().to_string());
    }
    const window::WindowImage& no_events = image.value();
    if (no_events.eform_no_events.size() != expected_size ||
        no_events.eform.size() != expected_size) {
        return fail("w39_eform_extension: eform 长度不符 actual=" +
                    std::to_string(no_events.eform.size()) + " expected=" +
                    std::to_string(expected_size));
    }
    if (read_u32(no_events.eform_no_events, 52) != self_length ||
        read_u32(no_events.eform_no_events, 48) != self_length + 4) {
        return fail("w39_eform_extension: self_length/entry.offset 未计入扩展");
    }
    if (read_u32(no_events.eform_no_events, 32) !=
        8u * 2u + 4u + self_length + 4u + control_unit) {
        return fail("w39_eform_extension: total 未计入扩展");
    }
    const auto eform = std::span<const std::uint8_t>(no_events.eform_no_events);
    if (!std::equal(self_extension.begin(), self_extension.end(),
                    eform.begin() +
                        static_cast<std::ptrdiff_t>(kHeader + self_length -
                                                    self_extension.size()))) {
        return fail("w39_eform_extension: 自身条目缺少扩展数据");
    }
    if (!std::equal(control_extension.begin(), control_extension.end(),
                    eform.end() -
                        static_cast<std::ptrdiff_t>(
                            control_extension.size() +
                            control_tail_extension.size())) ||
        !std::equal(control_tail_extension.begin(),
                    control_tail_extension.end(),
                    eform.end() -
                        static_cast<std::ptrdiff_t>(
                            control_tail_extension.size()))) {
        return fail("w39_eform_extension: 控件条目缺少扩展数据/tail");
    }

    // 有事件：控件条目多 8B 事件对，扩展仍在条目末尾。
    const std::vector<window::WindowEventInput> events = {
        {0x16010002u, 0u, 0x04010002u}};
    auto with_events = window::krnln::build_window_launch(set, 0, events,
                                                          nullptr, nullptr);
    if (!with_events.ok()) {
        return fail("w39_eform_extension: " +
                    with_events.status().to_string());
    }
    const window::WindowImage& image_events = with_events.value();
    if (image_events.eform.size() != expected_size + 8 ||
        image_events.event_patches.size() != 1) {
        return fail("w39_eform_extension: 事件变体长度/补丁不符");
    }
    if (!std::equal(control_extension.begin(), control_extension.end(),
                    image_events.eform.end() -
                        static_cast<std::ptrdiff_t>(
                            control_extension.size() +
                            control_tail_extension.size())) ||
        !std::equal(control_tail_extension.begin(),
                    control_tail_extension.end(),
                    image_events.eform.end() -
                        static_cast<std::ptrdiff_t>(
                            control_tail_extension.size()))) {
        return fail("w39_eform_extension: 事件变体扩展未在条目末尾");
    }
    return {};
}

// ---------- 扩展区来源分类（.e 设计期属性块 vs 模块事件表） ----------

Status make_window_file(
    const std::vector<std::uint8_t>& self_entry,
    const std::vector<std::pair<std::uint32_t, std::vector<std::uint8_t>>>&
        entries,
    std::vector<std::uint8_t>& bytes) {
    common::ByteWriter writer;
    writer.write_u32(8u);           // 8N, N=1
    writer.write_u32(0x52010001u);  // 窗口对象 TAG
    writer.write_u32(0);            // 地址槽 ×2
    writer.write_u32(0);
    std::vector<std::uint8_t> window;
    if (auto status = append_synth_window(window, 0x19010001u, 0x06010001u,
                                          "窗口1", "", self_entry, entries);
        !status.ok()) {
        return status;
    }
    writer.write_bytes(window.data(), window.size());
    writer.write_u32(0);  // 常量表 n
    writer.write_u32(0);  // 常量表 body
    writer.write_u32(0);  // 段尾
    bytes = writer.take();
    return {};
}

// 真实 ECL 窗口属性块：92B 固定头 + u32 GBK 长度 + 标题 + u32 0。
std::vector<std::uint8_t> make_window_property_extension(
    std::string_view title) {
    std::vector<std::uint8_t> out;
    const std::uint32_t fields[] = {
        6, 2, 1, 0xFF000000u, 0, 1, 1, 1, 1, 0, 0, 1, 0, 0, 1, 0,
        0, 0, 0, 0, 0, 0, 0};
    for (const std::uint32_t value : fields) append_u32(out, value);
    auto gbk = common::utf8_to_gbk(title);
    const std::size_t length = gbk.ok() ? gbk.value().size() : 0;
    append_u32(out, static_cast<std::uint32_t>(length));
    if (gbk.ok()) {
        append_bytes(out, std::span<const std::uint8_t>(
                              reinterpret_cast<const std::uint8_t*>(
                                  gbk.value().data()),
                              gbk.value().size()));
    }
    append_u32(out, 0);
    return out;
}

// 控件属性块：8×4B 属性项 + u32 文本长度 + 文本（include_text 控制
// 文本是否在 extension_raw 内；最后一条条目会把末尾 4B 拆到 tail_raw）。
std::vector<std::uint8_t> make_control_property_extension(
    std::string_view text, bool include_text) {
    std::vector<std::uint8_t> out;
    const std::uint32_t fields[] = {1, 0, 0, 0, 1, 1, 0, 0};
    for (const std::uint32_t value : fields) append_u32(out, value);
    auto gbk = common::utf8_to_gbk(text);
    const std::size_t length = gbk.ok() ? gbk.value().size() : 0;
    append_u32(out, static_cast<std::uint32_t>(length));
    if (include_text && gbk.ok()) {
        append_bytes(out, std::span<const std::uint8_t>(
                              reinterpret_cast<const std::uint8_t*>(
                                  gbk.value().data()),
                              gbk.value().size()));
    }
    return out;
}

std::uint32_t le_u32(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < 4) return 0;
    return static_cast<std::uint32_t>(bytes[0]) |
           (static_cast<std::uint32_t>(bytes[1]) << 8) |
           (static_cast<std::uint32_t>(bytes[2]) << 16) |
           (static_cast<std::uint32_t>(bytes[3]) << 24);
}

// `.e` 窗口自身条目的属性块（设计期标题）必须被识别并追加到 eform。
Status test_e_property_extension() {
    const std::vector<std::uint8_t> property =
        make_window_property_extension("登录");
    const std::vector<std::uint8_t> none;
    const std::vector<std::uint8_t> self_plain = make_synth_control(
        0, "窗口1", 10, 20, 300, 200, 0, {}, 1, "", none, std::nullopt);
    const std::vector<std::uint8_t> self_prop = make_synth_control(
        0, "窗口1", 10, 20, 300, 200, 0, {}, 1, "", property, std::nullopt);

    std::vector<std::uint8_t> bytes_plain;
    std::vector<std::uint8_t> bytes_prop;
    if (auto status = make_window_file(self_plain, {}, bytes_plain);
        !status.ok()) {
        return status;
    }
    if (auto status = make_window_file(self_prop, {}, bytes_prop);
        !status.ok()) {
        return status;
    }
    auto plain = model::WindowSet::parse(bytes_plain);
    if (!plain.ok()) return plain.status();
    auto prop = model::WindowSet::parse(bytes_prop);
    if (!prop.ok()) return prop.status();
    const model::Control& self = prop.value().windows[0].self_entry;
    if (!self.extension_is_property) {
        return fail("e_property_extension: .e 窗口属性块未识别");
    }
    if (self.extension_raw != property) {
        return fail("e_property_extension: 属性块字节不符");
    }
    if (!plain.value().windows[0].self_entry.extension_raw.empty()) {
        return fail("e_property_extension: 对照窗口扩展非空");
    }

    auto image_plain = window::krnln::build_window_launch(
        plain.value(), 0, {}, nullptr, nullptr);
    if (!image_plain.ok()) return image_plain.status();
    auto image_prop = window::krnln::build_window_launch(
        prop.value(), 0, {}, nullptr, nullptr);
    if (!image_prop.ok()) return image_prop.status();
    const window::WindowImage& no_ext = image_plain.value();
    const window::WindowImage& with_ext = image_prop.value();
    if (with_ext.eform.size() != no_ext.eform.size() + property.size() ||
        with_ext.eform_no_events.size() !=
            no_ext.eform_no_events.size() + property.size()) {
        return fail("e_property_extension: eform 长度未计入属性块 actual=" +
                    std::to_string(with_ext.eform.size()) + " base=" +
                    std::to_string(no_ext.eform.size()));
    }
    if (!std::equal(property.begin(), property.end(),
                    with_ext.eform.end() -
                        static_cast<std::ptrdiff_t>(property.size()))) {
        return fail("e_property_extension: eform 末尾缺少属性块");
    }
    const auto gbk_title = common::utf8_to_gbk("登录");
    if (!gbk_title.ok()) return gbk_title.status();
    const std::span<const std::uint8_t> title_bytes(
        reinterpret_cast<const std::uint8_t*>(gbk_title.value().data()),
        gbk_title.value().size());
    if (std::search(with_ext.eform.begin(), with_ext.eform.end(),
                    title_bytes.begin(), title_bytes.end()) ==
        with_ext.eform.end()) {
        return fail("e_property_extension: eform 缺少设计期标题");
    }
    return {};
}

// 控件属性块：最后一条条目的末尾 4B 属于属性块；带菜单时末尾 4B 是
// 条目间链接，eform 不得追加。
Status test_e_control_property_extension() {
    const auto text_gbk = common::utf8_to_gbk("确定");
    if (!text_gbk.ok()) return text_gbk.status();
    const std::span<const std::uint8_t> text_bytes(
        reinterpret_cast<const std::uint8_t*>(text_gbk.value().data()),
        text_gbk.value().size());
    if (text_bytes.size() != 4) {
        return fail("e_control_property_extension: 文本长度应为 4");
    }
    const std::vector<std::uint8_t> none;
    const std::vector<std::uint8_t> self = make_synth_control(
        0, "窗口1", 10, 20, 300, 200, 0, {}, 1, "", none, std::nullopt);

    // 单控件 = 最后一条物理条目：extension 只含属性项 + 长度，末尾 4B
    // tail 是标题文本。
    const std::vector<std::uint8_t> ext_last =
        make_control_property_extension("确定", false);
    const std::uint32_t title_tail = le_u32(text_bytes);
    const std::vector<std::uint8_t> control_last = make_synth_control(
        0x1000Bu, "按钮1", 216, 96, 88, 40, 0, {}, 5, "", ext_last,
        title_tail);

    std::vector<std::uint8_t> bytes_last;
    if (auto status = make_window_file(
            self, {{0x16010002u, control_last}}, bytes_last);
        !status.ok()) {
        return status;
    }
    auto last = model::WindowSet::parse(bytes_last);
    if (!last.ok()) return last.status();
    const model::Control& control = last.value().windows[0].controls[0];
    if (!control.extension_is_property ||
        !control.extension_tail_is_property) {
        return fail("e_control_property_extension: 最后条目属性块未识别");
    }
    if (control.tail_raw.size() != 4) {
        return fail("e_control_property_extension: 末尾 4B 未拆出");
    }
    auto image_last = window::krnln::build_window_launch(
        last.value(), 0, {}, nullptr, nullptr);
    if (!image_last.ok()) return image_last.status();
    std::vector<std::uint8_t> full_property = ext_last;
    append_bytes(full_property, text_bytes);
    if (image_last.value().eform.size() < full_property.size() ||
        !std::equal(full_property.begin(), full_property.end(),
                    image_last.value().eform.end() -
                        static_cast<std::ptrdiff_t>(
                            full_property.size()))) {
        return fail("e_control_property_extension: eform 末尾属性块+tail 不符");
    }

    // 控件后还有菜单：extension 内已含文本（40B），末尾链接不属于属性块。
    const std::vector<std::uint8_t> ext_full =
        make_control_property_extension("确定", true);
    const std::vector<std::uint8_t> control_linked = make_synth_control(
        0x1000Bu, "按钮1", 216, 96, 88, 40, 0, {}, 5, "", ext_full,
        0x11223344u);
    const std::vector<std::uint8_t> control_plain = make_synth_control(
        0x1000Bu, "按钮1", 216, 96, 88, 40, 0, {}, 5, "", none, 0x11223344u);
    const std::vector<std::uint8_t> menu =
        make_synth_menu(0x00010003u, "菜单_文件", 0, 0, 0, "文件");
    std::vector<std::uint8_t> bytes_linked;
    std::vector<std::uint8_t> bytes_plain;
    if (auto status = make_window_file(
            self,
            {{0x16010002u, control_linked}, {0x26000001u, menu}},
            bytes_linked);
        !status.ok()) {
        return status;
    }
    if (auto status = make_window_file(
            self,
            {{0x16010002u, control_plain}, {0x26000001u, menu}},
            bytes_plain);
        !status.ok()) {
        return status;
    }
    auto linked = model::WindowSet::parse(bytes_linked);
    if (!linked.ok()) return linked.status();
    auto base = model::WindowSet::parse(bytes_plain);
    if (!base.ok()) return base.status();
    const model::Control& linked_control =
        linked.value().windows[0].controls[0];
    if (!linked_control.extension_is_property ||
        linked_control.extension_tail_is_property) {
        return fail("e_control_property_extension: 非最后条目链接被误判");
    }
    auto image_linked = window::krnln::build_window_launch(
        linked.value(), 0, {}, nullptr, nullptr);
    if (!image_linked.ok()) return image_linked.status();
    auto image_base = window::krnln::build_window_launch(
        base.value(), 0, {}, nullptr, nullptr);
    if (!image_base.ok()) return image_base.status();
    if (image_linked.value().eform.size() !=
        image_base.value().eform.size() + ext_full.size()) {
        return fail("e_control_property_extension: 链接被计入 eform");
    }
    if (std::search(image_linked.value().eform.begin(),
                    image_linked.value().eform.end(), ext_full.begin(),
                    ext_full.end()) == image_linked.value().eform.end()) {
        return fail("e_control_property_extension: eform 缺少控件属性块");
    }
    return {};
}

// 真实 ECL 样本回归：透明标签属性块前缀含字体 lfHeight=-32 与字体名
// 原始 GBK 字节（远大于旧 `property_prefix_like` 的小值上限），仍须
// 识别为设计期属性并追加到 eform，否则运行期显示控件默认标题。
Status test_e_control_property_large_prefix() {
    // 取自 client `窗口_登录/透明标签_公司名称` 的真实 102B 扩展区；
    // 末尾 u32=10 + GBK “载入中....” 恰好耗尽。
    const std::vector<std::uint8_t> property = {
        0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x60, 0xC0, 0x00,
        0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x3C, 0x00, 0x00, 0x00, 0xE0, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xBC, 0x02, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x86, 0x03, 0x02, 0x01, 0x22, 0xCE, 0xA2, 0xC8, 0xED,
        0xD1, 0xC5, 0xBA, 0xDA, 0x00, 0x00, 0x00, 0x00, 0x46, 0x3A, 0x20, 0x00,
        0x01, 0x00, 0x01, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x20, 0x00, 0x00, 0x00, 0x0A, 0x00, 0x00, 0x00, 0xD4, 0xD8, 0xC8, 0xEB,
        0xD6, 0xD0, 0x2E, 0x2E, 0x2E, 0x2E};
    if (property.size() != 102 ||
        le_u32(std::span<const std::uint8_t>(property).subspan(88)) != 10) {
        return fail("e_control_property_large_prefix: 样本构造不符");
    }
    const std::vector<std::uint8_t> none;
    const std::vector<std::uint8_t> self = make_synth_control(
        0, "窗口1", 10, 20, 300, 200, 0, {}, 1, "", none, std::nullopt);
    // 属性控件后还有一条普通控件，使它成为非最后条目（末尾 4B 是链接）。
    const std::vector<std::uint8_t> prop_control = make_synth_control(
        0x00030005u, "透明标签_公司名称", 28, 16, 239, 48, 0, {}, 1, "",
        property, 0x11223344u);
    const std::vector<std::uint8_t> plain_control = make_synth_control(
        0x0001000Au, "标签1", 232, 24, 32, 16, 0, {}, 0, "", none, 0u);
    std::vector<std::uint8_t> bytes;
    if (auto status = make_window_file(
            self,
            {{0x00030005u, prop_control}, {0x0001000Au, plain_control}},
            bytes);
        !status.ok()) {
        return status;
    }
    auto parsed = model::WindowSet::parse(bytes);
    if (!parsed.ok()) return parsed.status();
    const model::Control& control = parsed.value().windows[0].controls[0];
    if (!control.extension_is_property ||
        control.extension_tail_is_property) {
        return fail("e_control_property_large_prefix: 大前缀属性块未识别");
    }
    if (control.extension_raw != property) {
        return fail("e_control_property_large_prefix: 扩展字节不符");
    }
    auto image = window::krnln::build_window_launch(
        parsed.value(), 0, {}, nullptr, nullptr);
    if (!image.ok()) return image.status();
    const std::vector<std::uint8_t>& eform = image.value().eform;
    if (std::search(eform.begin(), eform.end(), property.begin(),
                    property.end()) == eform.end()) {
        return fail("e_control_property_large_prefix: eform 缺少属性块");
    }
    const auto title = common::utf8_to_gbk("载入中....");
    if (!title.ok()) return title.status();
    const std::span<const std::uint8_t> title_bytes(
        reinterpret_cast<const std::uint8_t*>(title.value().data()),
        title.value().size());
    if (std::search(eform.begin(), eform.end(), title_bytes.begin(),
                    title_bytes.end()) == eform.end()) {
        return fail("e_control_property_large_prefix: eform 缺少设计期标题");
    }
    return {};
}

// 无尾随文本的属性块（外形框：仅边框/背景色，32B）同样必须识别并追加。
// 旧“u32 长度 + 文本恰好耗尽”判据会漏掉这类块（client 实际样本）。
Status test_e_control_property_no_text() {
    const std::vector<std::uint8_t> property = {
        0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0xC0, 0xC0, 0xC0, 0x00, 0x00, 0x00, 0x00, 0xFF};
    if (property.size() != 32) {
        return fail("e_control_property_no_text: 样本构造不符");
    }
    const std::vector<std::uint8_t> none;
    const std::vector<std::uint8_t> self = make_synth_control(
        0, "窗口1", 10, 20, 300, 200, 0, {}, 1, "", none, std::nullopt);
    const std::vector<std::uint8_t> shape = make_synth_control(
        0x00010007u, "外形框1", 64, 152, 176, 48, 0, {}, 1, "", property,
        0x11223344u);
    const std::vector<std::uint8_t> plain = make_synth_control(
        0x0001000Au, "标签1", 0, 0, 10, 10, 0, {}, 0, "", none, 0u);
    std::vector<std::uint8_t> bytes;
    if (auto status = make_window_file(
            self, {{0x00010007u, shape}, {0x0001000Au, plain}}, bytes);
        !status.ok()) {
        return status;
    }
    auto parsed = model::WindowSet::parse(bytes);
    if (!parsed.ok()) return parsed.status();
    const model::Control& control = parsed.value().windows[0].controls[0];
    if (!control.extension_is_property || control.extension_tail_is_property ||
        control.extension_raw != property) {
        return fail("e_control_property_no_text: 无文本属性块未识别");
    }
    auto image = window::krnln::build_window_launch(
        parsed.value(), 0, {}, nullptr, nullptr);
    if (!image.ok()) return image.status();
    if (std::search(image.value().eform.begin(), image.value().eform.end(),
                    property.begin(), property.end()) ==
        image.value().eform.end()) {
        return fail("e_control_property_no_text: eform 缺少属性块");
    }
    return {};
}

// 模块条目 unknown28 起是事件表；此时即使扩展区尾部含属性块也不能追加。
Status test_e_event_extension_not_property() {
    std::vector<std::uint8_t> unknown28;
    append_u32(unknown28, 0);           // 事件表首字段恒 0
    append_u32(unknown28, 3);           // count=3
    append_u32(unknown28, 0);           // 未知
    append_u32(unknown28, 0x04010010u); // 事件 0
    append_u32(unknown28, 0);
    append_u32(unknown28, 0x04010011u); // 事件 1
    append_u32(unknown28, 1);
    const std::vector<std::uint8_t> property =
        make_window_property_extension("登录");
    std::vector<std::uint8_t> extension;
    append_u32(extension, 0x04010012u);  // 事件 2 写在扩展区开头
    append_u32(extension, 2);
    append_bytes(extension, property);
    const std::vector<std::uint8_t> none;
    const std::vector<std::uint8_t> self_event = make_synth_control(
        0, "窗口1", 10, 20, 300, 200, 0, {}, 1, "", extension, std::nullopt,
        unknown28);
    const std::vector<std::uint8_t> self_plain = make_synth_control(
        0, "窗口1", 10, 20, 300, 200, 0, {}, 1, "", none, std::nullopt,
        unknown28);

    std::vector<std::uint8_t> bytes_event;
    std::vector<std::uint8_t> bytes_plain;
    if (auto status = make_window_file(self_event, {}, bytes_event);
        !status.ok()) {
        return status;
    }
    if (auto status = make_window_file(self_plain, {}, bytes_plain);
        !status.ok()) {
        return status;
    }
    auto event = model::WindowSet::parse(bytes_event);
    if (!event.ok()) return event.status();
    auto plain = model::WindowSet::parse(bytes_plain);
    if (!plain.ok()) return plain.status();
    if (event.value().windows[0].self_entry.extension_is_property) {
        return fail("e_event_extension_not_property: 事件表扩展被误判为属性");
    }
    auto image_event = window::krnln::build_window_launch(
        event.value(), 0, {}, nullptr, nullptr);
    if (!image_event.ok()) return image_event.status();
    auto image_plain = window::krnln::build_window_launch(
        plain.value(), 0, {}, nullptr, nullptr);
    if (!image_plain.ok()) return image_plain.status();
    // ECL 实测（jd-ecl.exe 模块窗口）：事件链（unknown28 + 扩展数据前部）
    // 之后的属性块仍会写进 eform 条目尾（链本身由 builder 重建，属性块
    // 单独保留）。因此这里期望 property 出现在 eform 末尾，且比无扩展
    // 变体正好多出 property 的字节数。
    if (image_event.value().eform.size() !=
            image_plain.value().eform.size() + property.size() ||
        std::search(image_event.value().eform.begin(),
                    image_event.value().eform.end(), property.begin(),
                    property.end()) == image_event.value().eform.end()) {
        return fail("e_event_extension_not_property: 事件链后的属性块未写入 "
                    "eform");
    }

    // 模块控件 4B 链接扩展（cons.e 按钮 0x48000000）同样不应误判。
    const std::vector<std::uint8_t> link_extension = {0x48, 0, 0, 0};
    const std::vector<std::uint8_t> control = make_synth_control(
        0x1000Bu, "按钮1", 216, 96, 88, 40, 0, {}, 5, "", link_extension,
        0x48u);
    std::vector<std::uint8_t> bytes_control;
    if (auto status = make_window_file(
            self_plain, {{0x16010002u, control}}, bytes_control);
        !status.ok()) {
        return status;
    }
    auto parsed_control = model::WindowSet::parse(bytes_control);
    if (!parsed_control.ok()) return parsed_control.status();
    if (parsed_control.value()
            .windows[0]
            .controls[0]
            .extension_is_property) {
        return fail("e_event_extension_not_property: 4B 链接扩展被误判");
    }
    return {};
}

// ---------- W40：窗口/form.json 无损（未知28/备注/菜单中段/地址槽） ----------
struct LosslessFormNames final : text::FormRenderNames {
    std::string type_name(std::uint32_t) const override { return "按钮"; }
    std::string assembly_name(std::uint32_t) const override {
        return "窗口程序集_窗口1";
    }
};

text::FormJsonOptions lossless_form_options() {
    text::FormJsonOptions options;
    options.support_libs.push_back("krnln");
    return options;
}

Status parse_lossless_form(const common::json::Value& form,
                           text::FormJsonResult& result) {
    const std::string json = common::json::serialize(form, 4);
    result = text::parse_form_json(json, "窗口/窗口1.form.json",
                                   lossless_form_options());
    if (!result.diagnostics.empty()) {
        return fail("w40 form 诊断: " + result.diagnostics.front().path +
                    ": " + result.diagnostics.front().message);
    }
    if (result.windows.windows.size() != 1) {
        return fail("w40 form 窗口数不符");
    }
    return {};
}

Status test_w40_form_json_window_structure() {
    model::WindowSet set;
    set.window_address_slots = {0x025F4E90u, 0x025E1830u};
    model::WindowModel window;
    window.name = "窗口1";
    window.remark = "在程序启动后自动调入本窗口";
    window.object_tag = 0x5201000Au;
    window.asm_tag = 0x1901000Eu;
    window.self_tag = 0x06010009u;
    window.record_count = 1;
    model::Control& self = window.self_entry;
    self.tag = window.self_tag;
    self.unknown28.resize(28);
    for (std::size_t i = 0; i < self.unknown28.size(); ++i) {
        self.unknown28[i] = static_cast<std::uint8_t>(0x40 + i);
    }
    self.extension_raw = {0x06, 0, 0, 0};
    self.address = 0x06A41B10u;
    self.unknown1 = 7;
    self.constant_value = 4;
    self.unknown2 = 9;
    self.state = 0x80000005u;
    self.visible = true;
    self.focusable = true;
    window.has_first_entry_tail = true;
    window.first_entry_tail.bytes = {0x94, 0, 0, 0};
    window.first_entry_tail.size = 4;
    window.has_inter_window_slot = true;
    window.inter_window_slot.bytes = {0x6C, 0x08, 0x0F, 0x01};
    window.inter_window_slot.size = 4;
    set.windows.push_back(window);

    model::ProgramSegment program;
    model::SupportLib library;
    library.short_name = "krnln";
    program.support_libs.push_back(library);
    model::Method method;
    method.tag = 0x0401000Fu;
    method.name = "窗口1_创建完毕";
    program.methods.push_back(method);
    std::vector<model::EventRecord> events = {
        {0x5201000Au, 0x06010009u, 3u, 0x0401000Fu}};

    LosslessFormNames names;
    const common::json::Value form = text::render_window_form(
        set.windows[0], set, 0, program, names, 0x10000, &events);
    const common::json::Value* keep = form.find("结构保留");
    if (keep == nullptr ||
        keep->find("未知28") == nullptr ||
        keep->find("地址槽") == nullptr ||
        keep->find("首控件前尾") == nullptr ||
        keep->find("窗口间槽") == nullptr ||
        form.find("原始标识") == nullptr || form.find("事件") == nullptr) {
        return fail("w40 window_structure: 缺少新增键");
    }

    text::FormJsonResult parsed;
    if (auto status = parse_lossless_form(form, parsed); !status.ok()) {
        return status;
    }
    const model::WindowModel& after = parsed.windows.windows[0];
    if (after.remark != window.remark) {
        return fail("w40 window_structure: 备注丢失");
    }
    if (after.self_entry.unknown28 != self.unknown28) {
        return fail("w40 window_structure: 窗口自身未知28丢失");
    }
    if (after.self_entry.address != self.address ||
        after.self_entry.unknown1 != self.unknown1 ||
        after.self_entry.constant_value != self.constant_value ||
        after.self_entry.unknown2 != self.unknown2 ||
        after.self_entry.state != self.state) {
        return fail("w40 window_structure: 自身原始标识丢失");
    }
    if (!after.has_first_entry_tail ||
        after.first_entry_tail.bytes != window.first_entry_tail.bytes) {
        return fail("w40 window_structure: 首控件前尾丢失");
    }
    if (!after.has_inter_window_slot ||
        after.inter_window_slot.bytes != window.inter_window_slot.bytes) {
        return fail("w40 window_structure: 窗口间槽丢失");
    }
    if (parsed.windows.window_address_slots != set.window_address_slots) {
        return fail("w40 window_structure: 地址槽丢失");
    }
    if (after.events.size() != 1 || after.events[0].event_id != 3 ||
        after.events[0].method_name != "窗口1_创建完毕" ||
        after.events[0].method_tag != 0x0401000Fu) {
        return fail("w40 window_structure: 窗口事件丢失");
    }
    return {};
}

Status test_w40_form_json_menu_lossless() {
    model::WindowSet set;
    model::WindowModel window;
    window.name = "窗口1";
    window.object_tag = 0x5201000Au;
    window.asm_tag = 0x1901000Eu;
    window.self_tag = 0x06010009u;
    window.record_count = 3;
    window.self_entry.tag = window.self_tag;
    window.self_entry.unknown28.assign(28, 0);

    model::Menu first;
    first.tag = 0x26020001u;
    first.level = 0;
    first.text = "打开";
    first.mid_raw.assign(20, 0);
    first.mid_raw.insert(first.mid_raw.end(), {0x41, 0, 0, 0});
    model::Menu last;
    last.tag = 0x26020002u;
    last.level = 1;
    last.text = "退出";
    last.mid_raw = {0x46, 0, 0, 0, 4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    window.menus = {first, last};
    window.control_tags = {first.tag, last.tag};
    window.entry_offsets = {0, 0, 0};
    set.windows.push_back(window);

    model::ProgramSegment program;
    model::SupportLib library;
    library.short_name = "krnln";
    program.support_libs.push_back(library);
    model::Method method;
    method.tag = 0x04010022u;
    method.name = "菜单_打开_被选择";
    program.methods.push_back(method);
    std::vector<model::EventRecord> events = {
        {0x5201000Au, first.tag, 0u, 0x04010022u}};

    LosslessFormNames names;
    const common::json::Value form = text::render_window_form(
        set.windows[0], set, 0, program, names, 0x10000, &events);
    const common::json::Value* menus = form.find("菜单");
    if (menus == nullptr || menus->items().size() != 2) {
        return fail("w40 menu_lossless: 菜单缺失");
    }
    const common::json::Value& item = menus->items()[0];
    const common::json::Value* item_keep = item.find("结构保留");
    if (item.find("原始名称") == nullptr ||
        item.find("条目序号") == nullptr || item_keep == nullptr ||
        item_keep->find("中段") == nullptr ||
        item_keep->find("链接槽") == nullptr) {
        return fail("w40 menu_lossless: 缺少菜单新键");
    }

    text::FormJsonResult parsed;
    if (auto status = parse_lossless_form(form, parsed); !status.ok()) {
        return status;
    }
    const model::WindowModel& after = parsed.windows.windows[0];
    if (after.menus.size() != 2) {
        return fail("w40 menu_lossless: 菜单数不符");
    }
    if (!after.menus[0].name.empty() || !after.menus[1].name.empty()) {
        return fail("w40 menu_lossless: 空名被改写");
    }
    if (after.menus[0].mid_raw != first.mid_raw ||
        !after.menus[0].mid_has_link) {
        return fail("w40 menu_lossless: 非末菜单中段/链接槽丢失");
    }
    if (after.menus[1].mid_raw != last.mid_raw ||
        after.menus[1].mid_has_link) {
        return fail("w40 menu_lossless: 末菜单中段长度变化");
    }
    if (after.menus[0].events.size() != 1 ||
        after.menus[0].events[0].method_name != "菜单_打开_被选择") {
        return fail("w40 menu_lossless: 菜单事件丢失");
    }
    return {};
}

Status test_w40_form_json_control_ids() {
    model::WindowSet set;
    model::WindowModel window;
    window.name = "窗口1";
    window.object_tag = 0x5201000Au;
    window.asm_tag = 0x1901000Eu;
    window.self_tag = 0x06010009u;
    window.record_count = 2;
    window.self_entry.tag = window.self_tag;
    window.self_entry.unknown28.assign(28, 0);

    model::Control control;
    control.tag = 0x16010002u;
    control.type_code = 0x0001000Bu;
    control.name = "按钮1";
    control.address = 0x06A41B10u;
    control.unknown1 = 0x1234u;
    control.constant_value = 0xCAFEu;
    control.unknown2 = 0x5555u;
    control.state = 0x80000005u;
    control.visible = true;
    control.focusable = true;
    control.header_raw.assign(20, 0x5A);
    control.unknown28.assign(28, 0);
    control.unknown28[0] = 0x7F;
    control.extension_raw = {0x01, 0x02, 0x03, 0x04};
    window.controls.push_back(control);
    window.control_tags = {control.tag};
    window.entry_offsets = {0, 0};
    set.windows.push_back(window);

    model::ProgramSegment program;
    model::SupportLib library;
    library.short_name = "krnln";
    program.support_libs.push_back(library);
    model::Method method;
    method.tag = 0x04010023u;
    method.name = "按钮1_被单击";
    program.methods.push_back(method);
    std::vector<model::EventRecord> events = {
        {0x5201000Au, control.tag, 0u, 0x04010023u}};

    LosslessFormNames names;
    const common::json::Value form = text::render_window_form(
        set.windows[0], set, 0, program, names, 0x10000, &events);
    text::FormJsonResult parsed;
    if (auto status = parse_lossless_form(form, parsed); !status.ok()) {
        return status;
    }
    const model::Control& after = parsed.windows.windows[0].controls[0];
    // 最后一条物理条目的扩展末尾 4B 由解析器拆到 tail_raw；按字节拼接比较。
    std::vector<std::uint8_t> after_extension = after.extension_raw;
    after_extension.insert(after_extension.end(), after.tail_raw.begin(),
                           after.tail_raw.end());
    std::vector<std::uint8_t> expected_extension = control.extension_raw;
    expected_extension.insert(expected_extension.end(),
                              control.tail_raw.begin(),
                              control.tail_raw.end());
    if (after.tag != control.tag || after.address != control.address ||
        after.unknown1 != control.unknown1 ||
        after.constant_value != control.constant_value ||
        after.unknown2 != control.unknown2 || after.state != control.state ||
        after.header_raw != control.header_raw ||
        after.unknown28 != control.unknown28 ||
        after_extension != expected_extension) {
        return fail("w40 control_ids: 原始标识/头部/扩展丢失");
    }
    if (after.events.size() != 1 ||
        after.events[0].method_name != "按钮1_被单击") {
        return fail("w40 control_ids: 控件事件丢失");
    }
    return {};
}

// 非严格最小格式：省略原始标识/结构保留/默认值，事件写成映射
// `{ "事件名": "方法" }`；无事件名时键回退 `#<事件号>`。解析端必须能从
// 最小字段重建窗口/控件/事件。
struct MinimalFormNames final : text::FormRenderNames {
    std::string type_name(std::uint32_t code) const override {
        return code == 0x00010001u ? "窗口" : "按钮";
    }
    std::string assembly_name(std::uint32_t) const override {
        return "窗口程序集_窗口1";
    }
    // 故意不提供事件名：走 `#<事件号>` 回退，覆盖无元数据场景。
};

Status test_w40_form_json_minimal() {
    model::WindowSet set;
    model::WindowModel window;
    window.name = "窗口1";
    window.self_tag = 0x06010009u;
    window.object_tag = 0x5201000Au;
    window.asm_tag = 0x1901000Eu;
    window.record_count = 2;
    model::Control& self = window.self_entry;
    self.tag = window.self_tag;
    self.type_code = 0x00010001u;
    self.x = 50;
    self.y = 50;
    self.w = 380;
    self.h = 250;
    self.visible = true;
    self.extension_raw = {0x10, 0x20};

    model::Control button;
    button.tag = 0x16010002u;
    button.type_code = 0x0001000Bu;
    button.name = "按钮1";
    button.x = 216;
    button.y = 96;
    button.w = 88;
    button.h = 40;
    button.visible = true;
    button.focusable = true;
    button.extension_raw = {0xAA, 0xBB, 0xCC, 0xDD};
    window.controls.push_back(button);
    window.control_tags = {button.tag};
    window.entry_offsets = {0, 0};
    set.windows.push_back(window);

    model::ProgramSegment program;
    model::SupportLib library;
    library.short_name = "krnln";
    program.support_libs.push_back(library);
    model::Method window_method;
    window_method.tag = 0x0401000Fu;
    window_method.name = "窗口1_创建完毕";
    program.methods.push_back(window_method);
    model::Method button_method;
    button_method.tag = 0x04010022u;
    button_method.name = "按钮1_被单击";
    program.methods.push_back(button_method);
    std::vector<model::EventRecord> events = {
        {0x5201000Au, self.tag, 0u, 0x0401000Fu},
        {0x5201000Au, button.tag, 0u, 0x04010022u}};

    MinimalFormNames names;
    const common::json::Value form = text::render_window_form(
        set.windows[0], set, 0, program, names, 0x10000, &events, true);
    if (form.find("原始标识") != nullptr || form.find("结构保留") != nullptr ||
        form.find("备注") != nullptr || form.find("标记") != nullptr ||
        form.find("鼠标指针") != nullptr || form.find("属性") != nullptr) {
        return fail("w40 minimal: 仍写出原始/空字段");
    }
    if (form.find("扩展数据") == nullptr) {
        return fail("w40 minimal: 非空属性块被丢弃");
    }
    const common::json::Value* binding = form.find("绑定程序集");
    if (binding == nullptr || !binding->is_string() ||
        binding->as_string() != "窗口程序集_窗口1" ||
        form.find("类名") != nullptr) {
        return fail("w40 minimal: 绑定程序集键缺失或仍是类名");
    }
    const common::json::Value* root_events = form.find("事件");
    if (root_events == nullptr || !root_events->is_object() ||
        root_events->find("#0") == nullptr) {
        return fail("w40 minimal: 窗口事件映射缺失/键不是 #事件号");
    }
    const common::json::Value* children = form.find("子控件");
    if (children == nullptr || children->items().size() != 1) {
        return fail("w40 minimal: 子控件缺失");
    }
    const common::json::Value& child = children->items()[0];
    if (child.find("原始标识") != nullptr ||
        child.find("条目序号") != nullptr ||
        child.find("子控件") != nullptr || child.find("禁止") != nullptr ||
        child.find("可视") != nullptr) {
        return fail("w40 minimal: 控件仍写出原始/默认字段");
    }
    if (child.find("扩展数据") == nullptr) {
        return fail("w40 minimal: 控件非空属性块被丢弃");
    }
    const common::json::Value* focusable = child.find("可获焦点");
    if (focusable == nullptr || !focusable->is_bool() ||
        !focusable->as_bool()) {
        return fail("w40 minimal: 非默认 可获焦点 丢失");
    }

    text::FormJsonResult parsed;
    if (auto status = parse_lossless_form(form, parsed); !status.ok()) {
        return status;
    }
    const model::WindowModel& after = parsed.windows.windows[0];
    if (after.self_entry.x != 50 || after.self_entry.y != 50 ||
        after.self_entry.w != 380 || after.self_entry.h != 250 ||
        !after.self_entry.visible) {
        return fail("w40 minimal: 窗口几何/可视丢失");
    }
    if (after.events.size() != 1 || after.events[0].event_id != 0 ||
        after.events[0].method_name != "窗口1_创建完毕") {
        return fail("w40 minimal: 窗口事件丢失");
    }
    if (after.controls.size() != 1) {
        return fail("w40 minimal: 控件丢失");
    }
    const model::Control& after_button = after.controls[0];
    if (after_button.name != "按钮1" || after_button.x != 216 ||
        after_button.y != 96 || after_button.w != 88 ||
        after_button.h != 40 || !after_button.visible ||
        !after_button.focusable) {
        return fail("w40 minimal: 控件字段丢失");
    }
    if (after_button.events.size() != 1 ||
        after_button.events[0].event_id != 0 ||
        after_button.events[0].method_name != "按钮1_被单击") {
        return fail("w40 minimal: 控件事件丢失");
    }
    if (after.self_entry.extension_raw != self.extension_raw) {
        return fail("w40 minimal: 窗口属性块丢失");
    }
    // 最后一条控件的扩展末尾 4B 由解析器拆到 tail_raw；按字节拼接比较。
    std::vector<std::uint8_t> after_extension = after_button.extension_raw;
    after_extension.insert(after_extension.end(),
                           after_button.tail_raw.begin(),
                           after_button.tail_raw.end());
    if (after_extension != button.extension_raw) {
        return fail("w40 minimal: 控件属性块丢失");
    }
    return {};
}

// 非严格 minimal：代码中以 `[TAG:xxxxxxxx]` 引用的对象（名字在工程内
// 不唯一）必须保留 `原始标识.TAG`，其余对象仍保持干净输出。
struct ExplicitTagFormNames final : text::FormRenderNames {
    std::string type_name(std::uint32_t code) const override {
        return code == 0x00010001u ? "窗口" : "按钮";
    }
    std::string assembly_name(std::uint32_t) const override {
        return "窗口程序集_窗口1";
    }
    bool needs_explicit_tag(std::uint32_t tag) const override {
        return tag == 0x16010002u || tag == 0x26010005u || tag == 0x06010009u;
    }
};

Status test_emit_explicit_tag_metadata() {
    model::WindowSet set;
    model::WindowModel window;
    window.name = "窗口1";
    window.self_tag = 0x06010009u;
    window.object_tag = 0x5201000Au;
    window.asm_tag = 0x1901000Eu;
    window.record_count = 3;
    window.self_entry.tag = window.self_tag;
    window.self_entry.type_code = 0x00010001u;

    model::Control button1;
    button1.tag = 0x16010002u;
    button1.type_code = 0x0001000Bu;
    button1.name = "按钮1";
    window.controls.push_back(button1);
    model::Control button2;
    button2.tag = 0x16010003u;
    button2.type_code = 0x0001000Bu;
    button2.name = "按钮2";
    window.controls.push_back(button2);
    model::Menu menu;
    menu.tag = 0x26010005u;
    menu.type_code = 0x0001000Du;
    menu.text = "打开";
    window.menus.push_back(menu);
    window.control_tags = {button1.tag, button2.tag, menu.tag};
    set.windows.push_back(window);

    model::ProgramSegment program;
    model::SupportLib library;
    library.short_name = "krnln";
    program.support_libs.push_back(library);

    ExplicitTagFormNames names;
    const common::json::Value form = text::render_window_form(
        set.windows[0], set, 0, program, names, 0x10000, nullptr, true);

    // 窗口根：只有自身 TAG 命中，只写 自身TAG。
    const common::json::Value* root_ids = form.find("原始标识");
    if (root_ids == nullptr || !root_ids->is_object()) {
        return fail("explicit_tag_metadata: 窗口 原始标识 缺失");
    }
    const common::json::Value* self_id = root_ids->find("自身TAG");
    if (self_id == nullptr || !self_id->is_string() ||
        self_id->as_string() != "0x06010009") {
        return fail("explicit_tag_metadata: 自身TAG 不符");
    }
    if (root_ids->find("对象TAG") != nullptr ||
        root_ids->find("程序集TAG") != nullptr) {
        return fail("explicit_tag_metadata: 未命中的窗口 TAG 被写出");
    }

    // 控件：按钮1 命中、按钮2 未命中。
    const common::json::Value* children = form.find("子控件");
    if (children == nullptr || children->items().size() != 2) {
        return fail("explicit_tag_metadata: 子控件数不符");
    }
    if (const common::json::Value* ids =
            children->items()[0].find("原始标识");
        ids == nullptr || ids->find("TAG") == nullptr ||
        ids->find("TAG")->as_string() != "0x16010002") {
        return fail("explicit_tag_metadata: 命中控件缺少 TAG");
    }
    if (children->items()[1].find("原始标识") != nullptr) {
        return fail("explicit_tag_metadata: 未命中控件被写入 TAG");
    }

    // 菜单命中。
    const common::json::Value* menus = form.find("菜单");
    if (menus == nullptr || menus->items().size() != 1) {
        return fail("explicit_tag_metadata: 菜单缺失");
    }
    if (const common::json::Value* ids = menus->items()[0].find("原始标识");
        ids == nullptr || ids->find("TAG") == nullptr ||
        ids->find("TAG")->as_string() != "0x26010005") {
        return fail("explicit_tag_metadata: 命中菜单缺少 TAG");
    }

    // 解析端必须保留 TAG（t2e 接收者绑定依赖它）。
    text::FormJsonResult parsed;
    if (auto status = parse_lossless_form(form, parsed); !status.ok()) {
        return status;
    }
    const model::WindowModel& after = parsed.windows.windows[0];
    if (after.self_tag != 0x06010009u) {
        return fail("explicit_tag_metadata: 解析后窗口自身TAG丢失");
    }
    if (after.controls.size() != 2 ||
        after.controls[0].tag != 0x16010002u ||
        after.controls[1].tag == 0x16010002u) {
        return fail("explicit_tag_metadata: 解析后控件TAG丢失");
    }
    if (after.menus.size() != 1 || after.menus[0].tag != 0x26010005u) {
        return fail("explicit_tag_metadata: 解析后菜单TAG丢失");
    }

    // 严格回环不变：完整 原始标识 字段仍存在（不受新钩子影响）。
    const common::json::Value strict = text::render_window_form(
        set.windows[0], set, 0, program, names, 0x10000, nullptr, false);
    const common::json::Value* strict_root = strict.find("原始标识");
    if (strict_root == nullptr || strict_root->find("对象TAG") == nullptr ||
        strict_root->find("程序集TAG") == nullptr ||
        strict_root->find("自身TAG") == nullptr) {
        return fail("explicit_tag_metadata: strict 窗口原始标识被改变");
    }
    const common::json::Value* strict_children = strict.find("子控件");
    if (strict_children == nullptr ||
        strict_children->items()[0].find("原始标识") == nullptr ||
        strict_children->items()[0].find("原始标识")->find("父TAG") ==
            nullptr) {
        return fail("explicit_tag_metadata: strict 控件原始标识被改变");
    }
    return {};
}

Status test_w40_form_json_second_pass_stable() {
    model::WindowSet set;
    model::WindowModel window;
    window.name = "窗口1";
    window.remark = "备注";
    window.object_tag = 0x5201000Au;
    window.asm_tag = 0x1901000Eu;
    window.self_tag = 0x06010009u;
    window.record_count = 3;
    window.self_entry.tag = window.self_tag;
    window.self_entry.unknown28.assign(28, 0);
    window.self_entry.unknown28[0] = 0x11;
    window.has_first_entry_tail = true;
    window.first_entry_tail.bytes = {0x94, 0, 0, 0};
    window.first_entry_tail.size = 4;

    model::Control control;
    control.tag = 0x16010002u;
    control.type_code = 0x0001000Bu;
    control.name = "按钮1";
    control.unknown28.assign(28, 0);
    control.extension_raw = {0xAA, 0xBB};
    window.controls.push_back(control);
    model::Menu menu;
    menu.tag = 0x26010003u;
    menu.text = "打开";
    menu.mid_raw.assign(20, 0);
    menu.mid_raw.insert(menu.mid_raw.end(), {0x41, 0, 0, 0});
    window.menus.push_back(menu);
    window.control_tags = {control.tag, menu.tag};
    window.entry_offsets = {0, 0, 0};
    set.windows.push_back(window);

    model::ProgramSegment program;
    model::SupportLib library;
    library.short_name = "krnln";
    program.support_libs.push_back(library);

    LosslessFormNames names;
    const common::json::Value first_form = text::render_window_form(
        set.windows[0], set, 0, program, names, 0x10000, nullptr);
    text::FormJsonResult parsed;
    if (auto status = parse_lossless_form(first_form, parsed); !status.ok()) {
        return status;
    }
    model::WindowSet second_set = parsed.windows;
    std::vector<model::EventRecord> events;
    const model::WindowModel& parsed_window = second_set.windows[0];
    for (const model::EntryEvent& event : parsed_window.events) {
        events.push_back({parsed_window.object_tag, parsed_window.self_tag,
                          event.event_id, event.method_tag});
    }
    for (const model::Control& item : parsed_window.controls) {
        for (const model::EntryEvent& event : item.events) {
            events.push_back({parsed_window.object_tag, item.tag,
                              event.event_id, event.method_tag});
        }
    }
    const common::json::Value second_form = text::render_window_form(
        second_set.windows[0], second_set, 0, program, names, 0x10000,
        &events);
    if (common::json::serialize(first_form, 4) !=
        common::json::serialize(second_form, 4)) {
        return fail("w40 second_pass: 二次转换 JSON 不稳定");
    }
    return {};
}

// ---------- W41：顺序/子顺序、方法 TAG 重定位、元数据事件、二次稳定 ----------

bool contains_u32_le(std::span<const std::uint8_t> bytes,
                     std::uint32_t value) {
    for (std::size_t i = 0; i + 4 <= bytes.size(); ++i) {
        const std::uint32_t candidate =
            static_cast<std::uint32_t>(bytes[i]) |
            (static_cast<std::uint32_t>(bytes[i + 1]) << 8) |
            (static_cast<std::uint32_t>(bytes[i + 2]) << 16) |
            (static_cast<std::uint32_t>(bytes[i + 3]) << 24);
        if (candidate == value) return true;
    }
    return false;
}

std::string hex_bytes_upper(std::span<const std::uint8_t> bytes) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string text;
    text.reserve(bytes.size() * 2);
    for (const std::uint8_t byte : bytes) {
        text.push_back(kHex[byte >> 4]);
        text.push_back(kHex[byte & 0x0F]);
    }
    return text;
}

Status test_w41_entry_and_child_order() {
    model::WindowSet set;
    set.window_address_slots = {0, 0};
    model::WindowModel window;
    window.name = "窗口1";
    window.object_tag = 0x5201000Au;
    window.asm_tag = 0x1901000Eu;
    window.self_tag = 0x06010009u;
    window.record_count = 5;
    window.self_entry.tag = window.self_tag;
    window.self_entry.unknown28.assign(28, 0);

    model::Control a;
    a.tag = 0x16010001u;
    a.type_code = 0x0001000Bu;
    a.name = "A";
    a.unknown28.assign(28, 0);
    model::Control b;
    b.tag = 0x16010002u;
    b.type_code = 0x0001000Bu;
    b.name = "B";
    b.parent_tag = a.tag;
    b.unknown28.assign(28, 0);
    model::Control c;
    c.tag = 0x16010003u;
    c.type_code = 0x0001000Bu;
    c.name = "C";
    c.parent_tag = a.tag;
    c.unknown28.assign(28, 0);
    a.child_tags = {c.tag, b.tag};
    a.physical_index = 0;
    a.has_physical_index = true;
    b.physical_index = 1;
    b.has_physical_index = true;
    c.physical_index = 2;
    c.has_physical_index = true;
    // controls 向量按 parse 的先序（A,B,C）；child_tags 要求 C 在 B 前。
    window.controls = {a, b, c};
    model::Menu menu;
    menu.tag = 0x26010001u;
    menu.type_code = 0x00010003u;
    menu.name = "菜单1";
    menu.text = "打开";
    menu.mid_raw.assign(20, 0);
    menu.physical_index = 3;
    menu.has_physical_index = true;
    window.menus = {menu};
    window.control_tags = {a.tag, b.tag, c.tag, menu.tag};
    window.entry_offsets.assign(5, 0);
    set.windows.push_back(window);

    model::ProgramSegment program;
    model::SupportLib library;
    library.short_name = "krnln";
    program.support_libs.push_back(library);

    LosslessFormNames names;
    const common::json::Value form = text::render_window_form(
        set.windows[0], set, 0, program, names, 0x10000, nullptr);

    // 条目序号：物理顺序 A(0) B(1) C(2) 菜单(3)。
    const common::json::Value* sub = form.find("子控件");
    const common::json::Value* menus = form.find("菜单");
    if (sub == nullptr || sub->items().size() != 1 || menus == nullptr ||
        menus->items().size() != 1) {
        return fail("w41_order: 根结构不符");
    }
    const common::json::Value& root = sub->items()[0];
    const common::json::Value* order = root.find("条目序号");
    const common::json::Value* children = root.find("子控件");
    if (order == nullptr || order->as_int64(-1) != 0 || children == nullptr ||
        children->items().size() != 2) {
        return fail("w41_order: 根控件序号/子控件缺失");
    }
    // 子控件数组按 child_tags：C 在 B 前（不是全局先序 B,C）。
    if (children->items()[0].find("名称")->as_string() != "C" ||
        children->items()[1].find("名称")->as_string() != "B") {
        return fail("w41_order: 子控件未按 child_tags 排序");
    }
    const common::json::Value* menu_order = menus->items()[0].find("条目序号");
    if (menu_order == nullptr || menu_order->as_int64(-1) != 3) {
        return fail("w41_order: 菜单条目序号不符");
    }

    text::FormJsonResult parsed;
    if (auto status = parse_lossless_form(form, parsed); !status.ok()) {
        return status;
    }
    const model::WindowModel& after = parsed.windows.windows[0];
    if (after.control_tags.size() != 4 ||
        after.control_tags[0] != a.tag ||
        after.control_tags[1] != b.tag ||
        after.control_tags[2] != c.tag ||
        after.control_tags[3] != menu.tag) {
        return fail("w41_order: 解析后物理顺序不符");
    }
    const model::Control* after_a = nullptr;
    for (const model::Control& control : after.controls) {
        if (control.name == "A") after_a = &control;
    }
    if (after_a == nullptr || after_a->child_tags != a.child_tags) {
        return fail("w41_order: 子TAG 顺序丢失");
    }

    // writer 按条目序号写 0x400：TAG 表/条目顺序均 A,B,C,菜单。
    auto rendered = writer::render_txt_resource_windows(parsed.windows);
    if (!rendered.ok()) return rendered.status();
    auto resource = model::ResourceSegment::parse(rendered.value());
    if (!resource.ok()) return resource.status();
    auto reparsed = model::WindowSet::from_resource(resource.value(),
                                                    rendered.value());
    if (!reparsed.ok()) return reparsed.status();
    const model::WindowModel& written = reparsed.value().windows[0];
    if (written.control_tags.size() != 4 ||
        written.control_tags[0] != a.tag ||
        written.control_tags[1] != b.tag ||
        written.control_tags[2] != c.tag ||
        written.control_tags[3] != menu.tag) {
        return fail("w41_order: 0x400 物理顺序不符");
    }
    return {};
}

Status test_w41_second_pass_order_stable() {
    model::WindowSet set;
    set.window_address_slots = {0, 0};
    model::WindowModel window;
    window.name = "窗口1";
    window.object_tag = 0x5201000Au;
    window.asm_tag = 0x1901000Eu;
    window.self_tag = 0x06010009u;
    window.record_count = 4;
    window.self_entry.tag = window.self_tag;
    window.self_entry.unknown28.assign(28, 0);
    window.self_entry.unknown28[0] = 0x3D;

    model::Control control;
    control.tag = 0x16010002u;
    control.type_code = 0x0001000Bu;
    control.name = "按钮1";
    control.physical_index = 0;
    control.has_physical_index = true;
    control.unknown28.assign(28, 0);
    control.unknown28[0] = 0x47;
    control.extension_raw = {0xAA, 0xBB};
    model::Menu menu;
    menu.tag = 0x26010003u;
    menu.type_code = 0x00010003u;
    menu.name = "菜单1";
    menu.text = "打开";
    menu.mid_raw.assign(20, 0);
    menu.mid_raw[0] = 0x42;
    menu.physical_index = 2;
    menu.has_physical_index = true;
    window.controls = {control};
    window.menus = {menu};
    window.control_tags = {control.tag, menu.tag};
    window.entry_offsets.assign(3, 0);
    set.windows.push_back(window);

    model::ProgramSegment program;
    model::SupportLib library;
    library.short_name = "krnln";
    program.support_libs.push_back(library);
    std::vector<model::EventRecord> events;
    for (std::uint32_t i = 0; i < 10; ++i) {
        model::Method method;
        method.tag = 0x04010010u + i;
        method.name = "事件方法" + std::to_string(i);
        program.methods.push_back(method);
        model::EventRecord record;
        record.method_tag = method.tag;
        if (i < 5) {
            record.window_tag = window.object_tag;
            record.target_tag = window.self_tag;
        } else if (i < 8) {
            record.window_tag = window.object_tag;
            record.target_tag = control.tag;
        } else {
            record.window_tag = window.object_tag;
            record.target_tag = menu.tag;
        }
        record.event_id = i < 5 ? i : i - (i < 8 ? 5u : 8u);
        events.push_back(record);
    }

    LosslessFormNames names;
    const common::json::Value first = text::render_window_form(
        set.windows[0], set, 0, program, names, 0x10000, &events);
    text::FormJsonResult parsed;
    if (auto status = parse_lossless_form(first, parsed); !status.ok()) {
        return status;
    }
    const model::WindowModel& parsed_window = parsed.windows.windows[0];
    std::vector<model::EventRecord> rebuilt;
    for (const model::EntryEvent& event : parsed_window.events) {
        rebuilt.push_back({parsed_window.object_tag, parsed_window.self_tag,
                           event.event_id, event.method_tag});
    }
    for (const model::Control& item : parsed_window.controls) {
        for (const model::EntryEvent& event : item.events) {
            rebuilt.push_back({parsed_window.object_tag, item.tag,
                               event.event_id, event.method_tag});
        }
    }
    for (const model::Menu& item : parsed_window.menus) {
        for (const model::EntryEvent& event : item.events) {
            rebuilt.push_back({parsed_window.object_tag, item.tag,
                               event.event_id, event.method_tag});
        }
    }
    if (rebuilt.size() != 10) {
        return fail("w41_second_pass: 事件数 " +
                    std::to_string(rebuilt.size()) + " != 10");
    }
    const common::json::Value second = text::render_window_form(
        parsed.windows.windows[0], parsed.windows, 0, program, names, 0x10000,
        &rebuilt);
    if (common::json::serialize(first, 4) !=
        common::json::serialize(second, 4)) {
        return fail("w41_second_pass: 二次转换 JSON 不稳定");
    }
    return {};
}

Status test_w41_method_tag_relocation() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("w41_tag: 无法创建临时目录");
    const std::vector<std::uint8_t> self_unknown28 = {
        0x3D, 0, 0xE0, 0x04};  // 0x04E0003D + 24B 0
    std::vector<std::uint8_t> self_raw = self_unknown28;
    self_raw.resize(28, 0);
    std::vector<std::uint8_t> control_raw = {0x47, 0, 0xE0, 0x04};
    control_raw.resize(28, 0);
    std::vector<std::uint8_t> menu_mid = {0x42, 0, 0xE0, 0x04};
    menu_mid.resize(20, 0);
    const std::string form =
        "{\n"
        "  \"备注\": \"\", \"鼠标指针\": \"00000000\", \"组件类型\": \"窗口\",\n"
        "  \"禁止\": false, \"属性\": {}, \"高度\": 250, \"宽度\": 380,\n"
        "  \"左边\": 50, \"名称\": \"窗口1\", \"标记\": \"\", \"顶边\": 50,\n"
        "  \"可视\": true, \"可获焦点\": false, \"类名\": \"窗口程序集_窗口1\",\n"
        "  \"结构保留\": {\"未知28\": \"" +
        hex_bytes_upper(self_raw) +
        "\"},\n"
        "  \"事件\": [{\"事件号\": 0, \"方法\": \"_窗口1_创建完毕\", "
        "\"方法TAG\": \"0x04E0003D\"}],\n"
        "  \"菜单\": [{\n"
        "    \"组件类型\": \"菜单\", \"禁止\": false, \"热键\": 0,\n"
        "    \"级别\": 0, \"名称\": \"菜单1\", \"原始名称\": \"菜单1\",\n"
        "    \"选中\": false, \"文本\": \"打开\", \"可视\": true,\n"
        "    \"条目序号\": 1,\n"
        "    \"结构保留\": {\"中段\": \"" +
        hex_bytes_upper(menu_mid) +
        "\"},\n"
        "    \"原始标识\": {\"TAG\": \"0x26010001\"},\n"
        "    \"事件\": [{\"事件号\": 0, \"方法\": \"_菜单1_被选择\", "
        "\"方法TAG\": \"0x04E00042\"}]\n"
        "  }],\n"
        "  \"子控件\": [{\n"
        "    \"备注\": \"\", \"鼠标指针\": \"00000000\", \"组件类型\": \"按钮\",\n"
        "    \"禁止\": false, \"属性\": {}, \"高度\": 40, \"宽度\": 88,\n"
        "    \"左边\": 100, \"名称\": \"按钮1\", \"标记\": \"\", \"顶边\": 100,\n"
        "    \"可视\": true, \"可获焦点\": true, \"条目序号\": 0,\n"
        "    \"结构保留\": {\"未知28\": \"" +
        hex_bytes_upper(control_raw) +
        "\"},\n"
        "    \"原始标识\": {\"TAG\": \"0x16010002\"},\n"
        "    \"事件\": [{\"事件号\": 0, \"方法\": \"_按钮1_被单击\", "
        "\"方法TAG\": \"0x04E00047\"}],\n"
        "    \"子控件\": []\n"
        "  }]\n"
        "}\n";
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json",
         "{\"程序类型\":0,\"名称\":\"w41\","
         "\"版本\":{\"主版本\":0,\"次版本\":1},"
         "\"支持库\":[\"krnln\"],\"模块\":[]}\n"},
        {"常量.e.txt", ".版本 2\n"},
        {"全局变量.e.txt", ".版本 2\n"},
        {"自定义类型.e.txt", ".版本 2\n"},
        {"DLL.e.txt", ""},
        {"窗口/窗口1.form.json", form},
        {"代码/窗口程序集_窗口1.form.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 窗口程序集_窗口1\n"
         ".子程序 _窗口1_创建完毕\n    返回 ()\n"
         ".子程序 _按钮1_被单击\n    返回 ()\n"
         ".子程序 _菜单1_被选择\n    返回 ()\n"},
        {"代码/启动.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 启动\n"
         ".子程序 _启动子程序, 整数型\n    返回 (0)\n"},
    };
    if (auto status = w13b_write_project(directory, files); !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const std::string output = common::path_join(directory, "back.e");
    const CliResult run = run_cli(
        {"t2e", w13b_absolute(directory), w13b_absolute(output)});
    if (run.code != 0) {
        remove_directory_tree(directory);
        return fail("w41_tag: t2e code=" + std::to_string(run.code) +
                    " err=" + run.err);
    }
    container::Container container;
    if (auto status = container.parse_file(output); !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    std::size_t program_index = container.segment_count();
    std::size_t resource_index = container.segment_count();
    for (std::size_t i = 0; i < container.segment_count(); ++i) {
        if (container.segments()[i].type_tag == model::kProgramSegmentTypeTag) {
            program_index = i;
        }
        if (container.segments()[i].type_tag == model::kResourceSegmentTypeTag) {
            resource_index = i;
        }
    }
    if (program_index == container.segment_count() ||
        resource_index == container.segment_count()) {
        remove_directory_tree(directory);
        return fail("w41_tag: 缺少 0x300/0x400");
    }
    auto program = model::ProgramSegment::parse(
        container.data(program_index));
    if (!program.ok()) {
        remove_directory_tree(directory);
        return program.status();
    }
    std::uint32_t self_tag = 0;
    std::uint32_t control_tag = 0;
    std::uint32_t menu_tag = 0;
    for (const model::Method& method : program.value().methods) {
        if (method.name == "_窗口1_创建完毕") self_tag = method.tag;
        if (method.name == "_按钮1_被单击") control_tag = method.tag;
        if (method.name == "_菜单1_被选择") menu_tag = method.tag;
    }
    if (self_tag == 0 || control_tag == 0 || menu_tag == 0 ||
        self_tag == 0x04E0003Du || control_tag == 0x04E00047u ||
        menu_tag == 0x04E00042u) {
        remove_directory_tree(directory);
        return fail("w41_tag: 方法 TAG 未重新分配");
    }
    auto resource = model::ResourceSegment::parse(
        container.data(resource_index));
    if (!resource.ok()) {
        remove_directory_tree(directory);
        return resource.status();
    }
    auto windows = model::WindowSet::from_resource(
        resource.value(), container.data(resource_index));
    if (!windows.ok()) {
        remove_directory_tree(directory);
        return windows.status();
    }
    remove_directory_tree(directory);
    if (windows.value().windows.size() != 1) {
        return fail("w41_tag: 窗口数不符");
    }
    const model::WindowModel& written = windows.value().windows[0];
    if (!contains_u32_le(written.self_entry.unknown28, self_tag) ||
        contains_u32_le(written.self_entry.unknown28, 0x04E0003Du)) {
        return fail("w41_tag: 窗口自身未知28未重定位");
    }
    if (written.controls.size() != 1 ||
        !contains_u32_le(written.controls[0].unknown28, control_tag) ||
        contains_u32_le(written.controls[0].unknown28, 0x04E00047u)) {
        return fail("w41_tag: 控件未知28未重定位");
    }
    if (written.menus.size() != 1 ||
        !contains_u32_le(written.menus[0].mid_raw, menu_tag) ||
        contains_u32_le(written.menus[0].mid_raw, 0x04E00042u)) {
        return fail("w41_tag: 菜单中段未重定位");
    }
    return {};
}

Status test_w41_metadata_events() {
    const std::string directory = w13b_make_directory();
    if (directory.empty()) return fail("w41_meta: 无法创建临时目录");
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json",
         "{\"程序类型\":0,\"名称\":\"w41meta\","
         "\"版本\":{\"主版本\":0,\"次版本\":1},"
         "\"支持库\":[\"krnln\"],\"模块\":[]}\n"},
        {"常量.e.txt", ".版本 2\n"},
        {"全局变量.e.txt", ".版本 2\n"},
        {"自定义类型.e.txt", ".版本 2\n"},
        {"DLL.e.txt", ""},
        {"窗口/窗口1.form.json",
         "{\n"
         "  \"组件类型\": \"窗口\", \"名称\": \"窗口1\",\n"
         "  \"类名\": \"窗口程序集_窗口1\", \"菜单\": [],\n"
         "  \"子控件\": [{\n"
         "    \"组件类型\": \"选择框\", \"名称\": \"选择框1\",\n"
         "    \"左边\": 10, \"顶边\": 10, \"宽度\": 80, \"高度\": 20,\n"
         "    \"可视\": true, \"可获焦点\": true, \"子控件\": []\n"
         "  }]\n"
         "}\n"},
        {"代码/窗口程序集_窗口1.form.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 窗口程序集_窗口1\n"
         ".子程序 _窗口1_空闲\n    返回 ()\n"
         ".子程序 _选择框1_被单击\n    返回 ()\n"},
        {"代码/启动.static.e.txt",
         ".版本 2\n.支持库 krnln\n.程序集 启动\n"
         ".子程序 _启动子程序, 整数型\n    返回 (0)\n"},
    };
    if (auto status = w13b_write_project(directory, files); !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const std::string output = common::path_join(directory, "back.e");
    const CliResult run = run_cli(
        {"t2e", w13b_absolute(directory), w13b_absolute(output)});
    if (run.code != 0) {
        remove_directory_tree(directory);
        return fail("w41_meta: t2e code=" + std::to_string(run.code) +
                    " err=" + run.err);
    }
    const CliResult objects =
        run_cli({"windows", "--objects", "--verbose", w13b_absolute(output)});
    remove_directory_tree(directory);
    if (objects.code != 0) {
        return fail("w41_meta: windows code=" +
                    std::to_string(objects.code));
    }
    if (objects.out.find("events=2") == std::string::npos ||
        objects.out.find("_窗口1_空闲") == std::string::npos ||
        objects.out.find("_选择框1_被单击") == std::string::npos ||
        objects.out.find("event=7") == std::string::npos) {
        return fail("w41_meta: 未按元数据事件表重建事件: " + objects.out);
    }
    return {};
}

// ---------- C10-4a：e2txt form 自引用 Children / `代码/**/form.json` 发现 ----------
//
// source-rebuild-followup.md §2.5：e2txt 1.2 对 `外形框`/`分组框` 会把容器
// 自己写进自己的 Children（child == i）。翻译时必须跳过自引用，否则容器
// 永远不可达、整棵子树被丢弃。这里用 e2txt schema（Controls/Children 索引）
// 构造一个自引用分组框 + 一个子编辑框。

constexpr const char* kC104ConfigJson =
    "{\"程序类型\":0,\"名称\":\"c104\","
    "\"版本\":{\"主版本\":0,\"次版本\":1},"
    "\"支持库\":[\"krnln\"],\"模块\":[]}\n";

constexpr const char* kC104WindowCode =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 窗口程序集_启动窗口\n"
    ".子程序 _启动窗口_创建完毕\n"
    "    编辑框1.内容 ＝ “X”\n"
    "    分组框1.标题 ＝ “Y”\n"
    "    返回 ()\n";

std::string c104_form_json(bool self_reference) {
    const auto entry = [](const char* name, const char* type,
                          const std::string& children, int left, int top,
                          int width, int height) {
        std::string out = "{\"Children\": ";
        out += children;
        out += ", \"Comment\": \"\", \"Cursor\": \"00000000\", \"DataType\": \"";
        out += type;
        out += "\", \"Disable\": false, \"ExtensionData\": \"\", \"Height\": ";
        out += std::to_string(height);
        out += ", \"Left\": ";
        out += std::to_string(left);
        out += ", \"Name\": \"";
        out += name;
        out += "\", \"Tag\": \"\", \"Top\": ";
        out += std::to_string(top);
        out += ", \"Visible\": true, \"Width\": ";
        out += std::to_string(width);
        out += "}";
        return out;
    };
    // 自引用：分组框的 Children 含自身下标 1 与子编辑框下标 2。
    const std::string group_children = self_reference ? "[1, 2]" : "[2]";
    std::string json =
        "{\n  \"Class\": \"窗口程序集_启动窗口\", \"Comment\": \"\",";
    json += " \"Id\": 1, \"Menus\": [], \"Name\": \"_启动窗口\",\n  \"Controls\": [\n    ";
    json += entry("_启动窗口", "窗口", "[]", 100, 100, 400, 300);
    json += ",\n    ";
    json += entry("分组框1", "分组框", group_children, 10, 10, 300, 200);
    json += ",\n    ";
    json += entry("编辑框1", "编辑框", "[]", 20, 20, 100, 24);
    json += "\n  ]\n}\n";
    return json;
}

Status c104_write_form_project(std::string& directory, bool under_code,
                               bool self_reference) {
    directory = w13b_make_directory();
    if (directory.empty()) return fail("c104_form: 无法创建临时目录");
    const std::string form_path =
        under_code ? "代码/窗口1.form.json" : "窗口/窗口1.form.json";
    const std::vector<std::pair<std::string, std::string>> files = {
        {"配置.config.json", kC104ConfigJson},
        {"常量.e.txt", ".版本 2\n"},
        {"全局变量.e.txt", ".版本 2\n"},
        {"自定义类型.e.txt", ".版本 2\n"},
        {"DLL.e.txt", ""},
        {form_path, c104_form_json(self_reference)},
        {"代码/窗口程序集_窗口1.form.e.txt", kC104WindowCode},
    };
    if (auto status = w13b_write_project(directory, files); !status.ok()) {
        remove_directory_tree(directory);
        directory.clear();
        return status;
    }
    return {};
}

Status c104_check_form_project(const std::string& directory,
                               std::string_view label) {
    const CliResult stats = run_cli({"parse-txt", directory, "--stats"});
    if (stats.code != 0) {
        return fail(std::string(label) + ": parse-txt rc=" +
                    std::to_string(stats.code) + " " + stats.err);
    }
    if (stats.out.find("windows=1") == std::string::npos ||
        stats.out.find("controls=2") == std::string::npos) {
        return fail(std::string(label) + ": 控件未全部恢复: " + stats.out);
    }
    const CliResult check = run_cli({"check", directory});
    if (check.code != 0 ||
        check.out.find("errors=0") == std::string::npos) {
        return fail(std::string(label) + ": check 未通过: " + check.out +
                    check.err);
    }
    if (check.out.find("BIND_") != std::string::npos) {
        return fail(std::string(label) + ": 控件未绑定: " + check.out);
    }
    return {};
}

Status test_c10_4a_form_self_children() {
    std::string directory;
    if (auto status = c104_write_form_project(directory, false, true);
        !status.ok()) {
        return status;
    }
    const Status result = c104_check_form_project(directory, "c10_4a_selfref");
    remove_directory_tree(directory);
    return result;
}

Status test_c10_4a_form_json_under_code() {
    std::string directory;
    if (auto status = c104_write_form_project(directory, true, false);
        !status.ok()) {
        return status;
    }
    const Status result =
        c104_check_form_project(directory, "c10_4a_code_form");
    remove_directory_tree(directory);
    return result;
}

// ---------- W6a：模块/符号/分组段解析与 0x500 名字回填 ----------
constexpr TestCase kW5bTests[] = {
    {"synthetic", TestGroup::kModel, &test_w5b_synthetic},
    {"samples", TestGroup::kModel, &test_w5b_samples},
    {"parse_errors", TestGroup::kModel, &test_w5b_parse_errors},
    {"cli_windows", TestGroup::kModel, &test_w5b_cli},
    // W5d：属性块动态探测回归（IPC 读 + 写回逐字节相同）。
    {"wpp_probe_regression", TestGroup::kModel, &test_wpp_probe_regression},
    // 属性块接入 form.json（e2t 写 `属性`，t2e 动态写回属性块）。
    {"wpp_form_render_json", TestGroup::kEmit, &test_wpp_form_render_json},
    {"wpp_form_roundtrip", TestGroup::kEmit, &test_wpp_form_json_roundtrip},
    // 高级选择夹 PageControl：child_tags 的 u32 0 页分隔符
    // （minimal 写 子夹数/子夹索引；不一致回退 原始标识.子TAG）。
    {"wpp_advtab_page_indices", TestGroup::kEmit,
     &test_wpp_advtab_page_indices},
    {"wpp_advtab_page_order_mismatch", TestGroup::kEmit,
     &test_wpp_advtab_page_order_mismatch},
    {"wpp_advtab_page_no_zero", TestGroup::kEmit,
     &test_wpp_advtab_page_no_zero},
    {"wpp_form_edit_title", TestGroup::kEmit, &test_wpp_form_edit_title},
    {"wpp_form_font", TestGroup::kEmit, &test_wpp_form_font_roundtrip},
    {"wpp_form_third_party", TestGroup::kEmit, &test_wpp_form_third_party},
    {"wpp_form_old_version", TestGroup::kEmit, &test_wpp_form_old_version},
    {"wpp_form_negative", TestGroup::kEmit, &test_wpp_form_negative},
    {"wpp_form_list_values", TestGroup::kEmit, &test_wpp_form_list_values},
    // 全默认属性块：e2t `属性默认: true`，t2e 空 base 写回默认块。
    {"wpp_form_default_marker", TestGroup::kEmit,
     &test_wpp_form_default_marker},
    // A/B：check 并入 form.json 属性/事件诊断；t2e 事件方法未解析拒绝产出。
    {"wpp_check_event_diagnostics", TestGroup::kEmit,
     &test_wpp_form_check_event_diagnostics},
    // P0：check --json 早期失败输出合法 ecxx-check/1；exe 拒绝 form 致命错误。
    {"cli_p0_check_json_exe_form", TestGroup::kEmit,
     &test_cli_p0_check_json_and_exe_form},
    // form.json 未知键 warning（含 `属性` 引导）与基本属性顶层键文案。
    {"form_unknown_keys", TestGroup::kEmit, &test_form_json_unknown_keys},
    // P0：窗口图片外置 `资源/窗口资源/`（内容哈希 id/去重/缺文件 rc=3/旧 hex/
    // 保留目录不报孤立）。
    {"wimg_e2t_single_roundtrip", TestGroup::kEmit,
     &test_wimg_e2t_single_roundtrip},
    {"wimg_dedup", TestGroup::kEmit, &test_wimg_dedup},
    {"wimg_manual_edit", TestGroup::kEmit, &test_wimg_manual_edit},
    {"wimg_missing_rc3", TestGroup::kEmit, &test_wimg_missing_rc3},
    {"wimg_legacy_hex", TestGroup::kEmit, &test_wimg_legacy_hex},
    {"wimg_reserved_dir_no_orphan", TestGroup::kEmit,
     &test_wimg_reserved_dir_no_orphan},
    // eGrid `表头`（UD1024）：GridHead codec / e2t `属性.表头` /
    // t2e splice（列数不一致 warning）。缺 eGrid.fne 的 t2e 用例跳过。
    {"egrid_gridhead_codec", TestGroup::kEmit, &test_egrid_gridhead_codec},
    {"egrid_gridhead_render", TestGroup::kEmit, &test_egrid_gridhead_render},
    {"egrid_gridhead_t2e", TestGroup::kEmit, &test_egrid_gridhead_t2e},
    // iext3 高级选择夹 `子夹管理`（UD1024）页标题/图标结构化。
    {"iext3_pages_codec", TestGroup::kEmit, &test_iext3_pages_codec},
    {"iext3_pages_render", TestGroup::kEmit, &test_iext3_pages_render},
    // iext 超级列表框 `报表列`（UD1024）列对象数组 codec/e2t/t2e。
    {"iext_listview_cols_codec", TestGroup::kEmit,
     &test_iext_listview_cols_codec},
    {"iext_listview_cols_render", TestGroup::kEmit,
     &test_iext_listview_cols_render},
    {"iext_listview_cols_t2e", TestGroup::kEmit,
     &test_iext_listview_cols_t2e},
};

constexpr TestCase kW5cTests[] = {
    {"samples", TestGroup::kModel, &test_w5c_samples},
    {"negative", TestGroup::kModel, &test_w5c_negative},
    // IDE `.e` 窗口自身事件目标 = 对象 TAG-1（与窗口头自身 TAG 字段可能不等）。
    {"event_target_object_self", TestGroup::kModel,
     &test_w5c_event_target_object_self},
    // W39：eform 追加窗口/控件 `扩展数据` 并计入长度/偏移/total。
    {"w39_eform_extension", TestGroup::kModel, &test_w39_eform_extension},
    // 控件类型码按窗口所属库表短名解析（模块/完整工程库表）。
    {"window_typeinfo_library_names", TestGroup::kModel,
     &test_window_typeinfo_library_names},
    // W40：.e/模块 0x400 扩展区来源分类（属性块 vs 事件表/链接）。
    {"e_property_extension", TestGroup::kModel, &test_e_property_extension},
    {"e_control_property_extension", TestGroup::kModel,
     &test_e_control_property_extension},
    {"e_control_property_large_prefix", TestGroup::kModel,
     &test_e_control_property_large_prefix},
    {"e_control_property_no_text", TestGroup::kModel,
     &test_e_control_property_no_text},
    {"e_event_extension_not_property", TestGroup::kModel,
     &test_e_event_extension_not_property},
};


// 2026-12-02：控件类型码按“窗口所属库表”的短名解析（模块窗口用模块库表；
// 工程窗口用完整 program_library_names），不能因动态库不写 typeinfos 被
// 过滤后按下标错位。回归：模块 iext/HtmlView 等控件曾报“未在支持库元数据
// 中找到，跳过 typeinfos”。
namespace {
common::Result<model::WindowSet> make_typeinfo_probe_set(
    std::uint32_t control_type_code) {
    const std::vector<std::uint8_t> self_entry = make_synth_control(
        0x00010001u, "窗口1", 10, 20, 300, 200, 0, {}, 1, "", {},
        std::nullopt);
    const std::vector<std::uint8_t> control_entry = make_synth_control(
        control_type_code, "透明标签1", 16, 16, 64, 20, 0, {}, 5, "", {},
        std::nullopt);
    std::vector<std::uint8_t> window;
    if (auto status = append_synth_window(
            window, 0x19010001u, 0x06010001u, "窗口1", "", self_entry,
            {{0x16010002u, control_entry}});
        !status.ok()) {
        return status;
    }
    common::ByteWriter writer;
    writer.write_u32(8u);
    writer.write_u32(0x52010001u);
    writer.write_u32(0);
    writer.write_u32(0);
    writer.write_bytes(window.data(), window.size());
    writer.write_u32(0);
    writer.write_u32(0);
    writer.write_u32(0);
    return model::WindowSet::parse(writer.take());
}

libmeta::StaticLibraryInfo make_typeinfo_lib(std::string name,
                                             std::uint32_t type_count) {
    libmeta::StaticLibraryInfo lib;
    lib.short_name = std::move(name);
    lib.type_count = type_count;
    lib.types.assign(type_count, libmeta::StaticTypeInfo{});
    for (std::uint32_t i = 0; i < type_count; ++i) {
        lib.types[i].name = "t" + std::to_string(i);
        lib.types[i].eg_name = "eg" + std::to_string(i);
    }
    return lib;
}
}  // namespace

Status test_window_typeinfo_library_names() {
    std::vector<libmeta::StaticLibraryInfo> libs;
    libs.push_back(make_typeinfo_lib("krnln", 51));
    libs.push_back(make_typeinfo_lib("iext", 5));
    libs.push_back(make_typeinfo_lib("HtmlView", 5));
    // 完整库表含被过滤的动态库 rocket_support；控件类型码高字第 4 项为
    // HtmlView（0x00040005）。
    const std::vector<std::string> full_names = {"krnln", "rocket_support",
                                                 "iext", "HtmlView"};
    auto consumer = make_typeinfo_probe_set(0x00040005u);
    if (!consumer.ok()) return consumer.status();
    auto consumer_image = window::krnln::build_window_launch(
        consumer.value(), 0, {}, nullptr, &libs, &full_names);
    if (!consumer_image.ok()) return consumer_image.status();
    if (!consumer_image.value().warnings.empty()) {
        return fail("typeinfo_library_names(工程窗口): " +
                    consumer_image.value().warnings[0]);
    }

    auto module_set = make_typeinfo_probe_set(0x00040005u);
    if (!module_set.ok()) return module_set.status();
    model::WindowSet set = module_set.take();
    set.windows[0].source_library_names = {"krnln", "spec", "eDB",
                                           "HtmlView"};
    auto module_image = window::krnln::build_window_launch(
        set, 0, {}, nullptr, &libs, &full_names);
    if (!module_image.ok()) return module_image.status();
    if (!module_image.value().warnings.empty()) {
        return fail("typeinfo_library_names(模块窗口): " +
                    module_image.value().warnings[0]);
    }
    return {};
}

constexpr TestCase kW26B1Tests[] = {
    {"forms", TestGroup::kEmit, &test_w26b1_forms},
    // W40：form.json 无损新增键（只增不改，兼容旧 JSON）。
    {"w40_window_structure", TestGroup::kEmit,
     &test_w40_form_json_window_structure},
    {"w40_menu_lossless", TestGroup::kEmit, &test_w40_form_json_menu_lossless},
    {"w40_control_ids", TestGroup::kEmit, &test_w40_form_json_control_ids},
    {"w40_form_minimal", TestGroup::kEmit, &test_w40_form_json_minimal},
    // 非严格 minimal 只给代码中以 `[TAG:]` 引用的对象保留 原始标识.TAG。
    {"explicit_tag_metadata", TestGroup::kEmit,
     &test_emit_explicit_tag_metadata},
    {"w40_second_pass", TestGroup::kEmit,
     &test_w40_form_json_second_pass_stable},
    // W41：物理顺序/子顺序、方法 TAG 重定位、元数据事件、二次稳定。
    {"w41_entry_order", TestGroup::kEmit, &test_w41_entry_and_child_order},
    {"w41_second_pass", TestGroup::kEmit,
     &test_w41_second_pass_order_stable},
    {"w41_tag_relocation", TestGroup::kEmit,
     &test_w41_method_tag_relocation},
    {"w41_metadata_events", TestGroup::kEmit, &test_w41_metadata_events},
    // C10-4a：e2txt 表单自引用 Children 与 `代码/**/form.json` 发现。
    {"c10_4a_form_self_children", TestGroup::kEmit,
     &test_c10_4a_form_self_children},
    {"c10_4a_form_json_under_code", TestGroup::kEmit,
     &test_c10_4a_form_json_under_code},
};

constexpr TestCase kW26B2Tests[] = {
    {"windows_t2e", TestGroup::kEmit, &test_w26b2_windows_t2e, true},
};
void RegisterWindowTests(TestRegistry& registry) {
    registry.add("W5b", kW5bTests);
    registry.add("W5c", kW5cTests);
}
void RegisterWindowFormTests(TestRegistry& registry) {
    registry.add("W26B1", kW26B1Tests);
    registry.add("W26B2", kW26B2Tests);
}

}  // namespace detail
}  // namespace ecxx::cli
