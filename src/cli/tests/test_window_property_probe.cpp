// ecxx — 支持库窗口单元属性动态读/写探测层自测（W5e）
//
// 依赖本机安装的支持库（krnln/iext/eGrid/...）；locate_library 失败时
// 用例按现有 libmeta 策略跳过并 PASS。批量性能用例仅 --full 且 tmp 样本
// 存在时运行。
#include "cli/tests/self_test_common.h"

#include "window/property_probe.h"

#include "common/file_io.h"

#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::cli {
namespace detail {
namespace {

using window::ProbedKind;
using window::ProbedProperty;
using window::PropertyUpdate;
using window::PropertyUpdateKind;

// krnln 类型码 = 0x00010000 | (类型序号 + 1)。
constexpr std::uint32_t kKrnlnButton = 0x0001000Bu;  // Button 序号 10
constexpr std::uint32_t kKrnlnLabel = 0x0001000Au;   // Label 序号 9
constexpr std::uint32_t kKrnlnWindow = 0x00010001u;  // 窗口自身序号 0
constexpr std::uint32_t kIextTransLabel = 0x00020005u;  // iext 序号 4
constexpr std::uint32_t kIext3PageControl = 0x00090002u;  // iext3 序号 1

bool winprop_available(std::string_view short_name) {
    return libmeta::locate_library(short_name).ok();
}

Status winprop_hex(std::string_view text, std::vector<std::uint8_t>& out) {
    out.clear();
    if (text.size() % 2 != 0) return fail("winprop: 十六进制长度为奇数");
    const auto nibble = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
        if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
        return -1;
    };
    out.reserve(text.size() / 2);
    for (std::size_t i = 0; i < text.size(); i += 2) {
        const int high = nibble(text[i]);
        const int low = nibble(text[i + 1]);
        if (high < 0 || low < 0) return fail("winprop: 非法十六进制字符");
        out.push_back(static_cast<std::uint8_t>((high << 4) | low));
    }
    return {};
}

const ProbedProperty* find_property(const std::vector<ProbedProperty>& props,
                                    std::uint32_t index) {
    for (const ProbedProperty& prop : props) {
        if (prop.property_index == index) return &prop;
    }
    return nullptr;
}

// 按钮 32B 样本（client 工程“按钮_重连”，window-property-stream.md §5.2）。
constexpr std::string_view kButtonBlock =
    "01000000000000000100000001000000000000000000000004000000D6D8C1AC";

// 标签 153B 样本（test3 窗口1“标签1”）。
constexpr std::string_view kLabelBlock =
    "0200000000000000080000000000000080808000FFFFFF0080808000FF000000"
    "000000FF010000000000000080808000FFFFFF00808080000000000001000000"
    "000000003C000000F0FFFFFF0000000000000000000000009001000000000086"
    "0000000000696D53756E00000000000000000000000000000000000000000000"
    "000000000000000005000000B4B0BFDA310000000000000000";

// iext 透明标签 40B 默认块（window-property-probe.md §3）。
constexpr std::string_view kTransLabelBlock =
    "0100000000000000000000000000000001000000000000000000000008000000CDB8C3F7"
    "B1EAC7A9";

// 窗口自身 169B 样本（window-self-property-stream.md §6.1）。
constexpr std::string_view kWindowBlock =
    "060000000600000000000000000000FF00000000010000000100000001000000"
    "0100000000000000000000000000000000000000000000000100000000000000"
    "0000000000000000000000000000000000000000000000000000000045000000"
    "B5A5D2BBB4B0BFDAC2BCB5A5CFB5CDB32D2DCBABBBF7BCC7C2BCBFC9D4D8C8EB"
    "D0DEB8C4CAFDBEDD2CC6E4CBFBB2D9D7F7C7EBD4DAC1D0B1EDB5E3BBF7CAF3B1"
    "EAD3D2BCFC00000000";

Status test_winprop_read_button() {
    if (!winprop_available("krnln")) return {};  // 无 D:\e\lib：跳过
    std::vector<std::uint8_t> block;
    if (auto status = winprop_hex(kButtonBlock, block); !status.ok()) {
        return status;
    }
    auto result = window::probe_read("krnln", kKrnlnButton, block);
    if (!result.ok()) {
        return fail("winprop button read: " + result.status().to_string());
    }
    if (auto status = expect_u64(result.value().size(), 6, "button 属性数");
        !status.ok()) {
        return status;
    }
    const ProbedProperty* pic = find_property(result.value(), 0);
    const ProbedProperty* style = find_property(result.value(), 1);
    const ProbedProperty* caption = find_property(result.value(), 2);
    const ProbedProperty* horz = find_property(result.value(), 3);
    const ProbedProperty* vert = find_property(result.value(), 4);
    const ProbedProperty* font = find_property(result.value(), 5);
    if (pic == nullptr || style == nullptr || caption == nullptr ||
        horz == nullptr || vert == nullptr || font == nullptr) {
        return fail("winprop button: 属性下标缺失");
    }
    if (pic->value.kind != ProbedKind::kBytes || !pic->value.bytes.empty() ||
        pic->value.ud != 1009) {
        return fail("winprop button: 图片属性应为空字节集(UD1009)");
    }
    if (style->value.kind != ProbedKind::kInt32 || style->value.i32 != 0) {
        return fail("winprop button: 类型/风格应为 int32 0");
    }
    if (caption->value.kind != ProbedKind::kText ||
        caption->value.text != "重连" || caption->value.ud != 1005) {
        return fail("winprop button: 标题应为文本 '重连'");
    }
    if (horz->value.i32 != 1 || vert->value.i32 != 1) {
        return fail("winprop button: 横向/纵向对齐应为 1");
    }
    if (font->value.kind != ProbedKind::kBytes || !font->value.bytes.empty() ||
        font->value.ud != 1013) {
        return fail("winprop button: 字体属性应为空字节集(UD1013)");
    }
    return {};
}

Status test_winprop_read_label() {
    if (!winprop_available("krnln")) return {};
    std::vector<std::uint8_t> block;
    if (auto status = winprop_hex(kLabelBlock, block); !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(block.size(), 153, "label 样本长度");
        !status.ok()) {
        return status;
    }
    auto result = window::probe_read("krnln", kKrnlnLabel, block);
    if (!result.ok()) {
        return fail("winprop label read: " + result.status().to_string());
    }
    if (auto status = expect_u64(result.value().size(), 21, "label 属性数");
        !status.ok()) {
        return status;
    }
    const ProbedProperty* caption = find_property(result.value(), 0);
    const ProbedProperty* effect = find_property(result.value(), 1);
    const ProbedProperty* font = find_property(result.value(), 7);
    if (caption == nullptr || effect == nullptr || font == nullptr) {
        return fail("winprop label: 属性下标缺失");
    }
    if (caption->value.kind != ProbedKind::kText ||
        caption->value.text != "窗口1") {
        return fail("winprop label: 标题应为 '窗口1'");
    }
    if (effect->value.i32 != 0) {
        return fail("winprop label: 效果应为 0");
    }
    // 字体 60B LOGFONTA（lfHeight=-16, lfWeight=400）。
    if (font->value.kind != ProbedKind::kBytes ||
        font->value.bytes.size() != 60) {
        return fail("winprop label: 字体应为 60B LOGFONTA");
    }
    std::int32_t height = 0;
    std::int32_t weight = 0;
    std::memcpy(&height, font->value.bytes.data(), 4);
    std::memcpy(&weight, font->value.bytes.data() + 16, 4);
    if (height != -16 || weight != 400) {
        return fail("winprop label: 字体 lfHeight/lfWeight 不符");
    }
    return {};
}

Status test_winprop_write_button() {
    if (!winprop_available("krnln")) return {};
    std::vector<std::uint8_t> expected;
    if (auto status = winprop_hex(kButtonBlock, expected); !status.ok()) {
        return status;
    }
    PropertyUpdate update;
    update.property_index = 2;
    update.kind = PropertyUpdateKind::kText;
    update.text = "重连";
    std::vector<PropertyUpdate> updates{update};
    // 空 base：CreateUnit 默认标题为“按钮”，再显式置为“重连”。
    auto written = window::probe_write("krnln", kKrnlnButton, {}, updates);
    if (!written.ok()) {
        return fail("winprop write button: " + written.status().to_string());
    }
    if (auto status = expect_bytes_equal(written.value(), expected,
                                         "winprop write 按钮字节回环");
        !status.ok()) {
        return status;
    }
    // 以该块为 base 再写一次（无更新）应仍是同一块。
    auto reserialized =
        window::probe_write("krnln", kKrnlnButton, written.value(), {});
    if (!reserialized.ok()) {
        return fail("winprop reserialize: " +
                    reserialized.status().to_string());
    }
    return expect_bytes_equal(reserialized.value(), expected,
                              "winprop 重序列化");
}

Status test_winprop_third_party() {
    if (!winprop_available("iext")) return {};
    std::vector<std::uint8_t> block;
    if (auto status = winprop_hex(kTransLabelBlock, block); !status.ok()) {
        return status;
    }
    auto result = window::probe_read("iext", kIextTransLabel, block);
    if (!result.ok()) {
        return fail("winprop TransLabel read: " +
                    result.status().to_string());
    }
    if (auto status = expect_u64(result.value().size(), 7, "TransLabel 属性数");
        !status.ok()) {
        return status;
    }
    const ProbedProperty* caption = find_property(result.value(), 0);
    const ProbedProperty* wrap = find_property(result.value(), 5);
    const ProbedProperty* vert = find_property(result.value(), 6);
    if (caption == nullptr || wrap == nullptr || vert == nullptr) {
        return fail("winprop TransLabel: 属性下标缺失");
    }
    if (caption->value.kind != ProbedKind::kText ||
        caption->value.text != "透明标签") {
        return fail("winprop TransLabel: 标题应为 '透明标签'");
    }
    if (wrap->value.kind != ProbedKind::kBool) {
        return fail("winprop TransLabel: 自动折行应为 bool");
    }
    if (vert->value.i32 != 1) {
        return fail("winprop TransLabel: 纵向对齐应为 1");
    }
    return {};
}

Status test_winprop_window_self() {
    if (!winprop_available("krnln")) return {};
    std::vector<std::uint8_t> block;
    if (auto status = winprop_hex(kWindowBlock, block); !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(block.size(), 169, "窗口样本长度");
        !status.ok()) {
        return status;
    }
    auto result = window::probe_read("krnln", kKrnlnWindow, block);
    if (!result.ok()) {
        // 某些环境可能无法在裸宿主进程创建窗口单元；明确报告而不是崩溃。
        return fail("winprop 窗口自身 read: " + result.status().to_string());
    }
    if (auto status = expect_u64(result.value().size(), 24, "窗口属性数");
        !status.ok()) {
        return status;
    }
    const ProbedProperty* caption = find_property(result.value(), 0);
    const ProbedProperty* border = find_property(result.value(), 1);
    if (caption == nullptr || border == nullptr) {
        return fail("winprop 窗口自身: 属性下标缺失");
    }
    if (caption->value.kind != ProbedKind::kText ||
        caption->value.text.find("单一窗口录单系统") == std::string::npos) {
        return fail("winprop 窗口自身: 标题不符");
    }
    if (border->value.i32 != 6) {
        return fail("winprop 窗口自身: 边框应为 6");
    }
    return {};
}

// iext3 PageControl 小样本（536B，3 页）。libmeta 类型专属 7/8/9 等是
// UD=0 占位属性：修复前 probe_read 在 index 7 返回“不支持的 UD 类型 0”，
// 整块失败。本用例断言占位项被跳过且其它属性仍正常返回。
// 证据：docs/reference/window-probe-timeout-ud0.md。
constexpr std::string_view kPageControlSmallBlock =
    "0700000000000000010000000000000000000000F2FFFFFF0000000000000000"
    "00000000BC020000000000860000000000696D53756E00000000000000000000"
    "000000000000000000000000000000003C010000030000000300000004000000"
    "C8ABB2BFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF000000000000000000000000"
    "FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF"
    "0000000001000000010000000000000000000000000000000000000000000000"
    "08000000D7D4B6AFC9EAB1A8FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF00000000"
    "0000000000000000FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF"
    "FFFFFFFFFFFFFFFF000000000100000001000000000000000000000000000000"
    "000000000000000008000000CAD6B6AFC9EAB1A8FFFFFFFFFFFFFFFFFFFFFFFF"
    "FFFFFFFF000000000000000000000000FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF"
    "FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF00000000010000000100000000000000"
    "0000000000000000000000000000000014000000010000000000000000000000"
    "0000000000000000000000000000000001000000000000FF000000FF000000FF"
    "0000000000000000FF0000000000FF0000000000000000FF91A7B400000000FF"
    "00000000010000000100000000000000000000000000000001000000ECECEC00"
    "ECECEC00ECECEC0000000000010000000000000000000000";

Status test_winprop_ud0_placeholder_skip() {
    if (!winprop_available("iext3")) return {};  // 无 D:\e\lib\iext3.fne：跳过
    std::vector<std::uint8_t> block;
    if (auto status = winprop_hex(kPageControlSmallBlock, block); !status.ok()) {
        return status;
    }
    if (auto status = expect_u64(block.size(), 536, "PageControl 小样本长度");
        !status.ok()) {
        return status;
    }
    auto result = window::probe_read("iext3", kIext3PageControl, block);
    if (!result.ok()) {
        return fail("winprop iext3 UD0: " + result.status().to_string());
    }
    // 类型专属 7/8/9（libmeta 15/16/17）是 UD0 占位项：必须被跳过。
    if (find_property(result.value(), 7) != nullptr ||
        find_property(result.value(), 8) != nullptr ||
        find_property(result.value(), 9) != nullptr) {
        return fail("winprop iext3 UD0: 占位属性未跳过");
    }
    // 其它属性仍返回，下标不位移：0=表头方向、2=字体、3=子夹管理、4=现行子夹。
    const ProbedProperty* direction = find_property(result.value(), 0);
    const ProbedProperty* font = find_property(result.value(), 2);
    const ProbedProperty* items = find_property(result.value(), 3);
    const ProbedProperty* page_index = find_property(result.value(), 4);
    if (direction == nullptr || font == nullptr || items == nullptr ||
        page_index == nullptr) {
        return fail("winprop iext3 UD0: 非占位属性缺失");
    }
    if (font->value.kind != ProbedKind::kBytes ||
        font->value.bytes.size() != 60) {
        return fail("winprop iext3 UD0: 字体应为 60B");
    }
    if (items->value.kind != ProbedKind::kBytes ||
        items->value.bytes.size() != 316 ||
        items->value.bytes[0] != 3 || items->value.bytes[4] != 3) {
        return fail("winprop iext3 UD0: 子夹管理应为 316B 版本3/3页");
    }
    if (page_index->value.kind != ProbedKind::kInt32 ||
        page_index->value.i32 != 0) {
        return fail("winprop iext3 UD0: 现行子夹应为 0");
    }
    return {};
}

Status test_winprop_negative() {
    if (!winprop_available("krnln")) return {};
    // 不存在的库。
    if (auto result = window::probe_read("no_such_lib_zzz", kKrnlnWindow, {});
        result.ok()) {
        return fail("winprop negative: 缺失库应失败");
    }
    // 低 16 位为 0。
    if (auto result = window::probe_read("krnln", 0x00010000u, {});
        result.ok()) {
        return fail("winprop negative: 类型码低 16 位为 0 应失败");
    }
    // 类型序号越界。
    if (auto result = window::probe_read("krnln", 0x0001FFFFu, {});
        result.ok()) {
        return fail("winprop negative: 越界类型序号应失败");
    }
    // 写：不存在的库。
    PropertyUpdate update;
    update.property_index = 2;
    update.kind = PropertyUpdateKind::kText;
    update.text = "x";
    std::vector<PropertyUpdate> updates{update};
    if (auto result = window::probe_write("no_such_lib_zzz", kKrnlnButton, {},
                                          updates);
        result.ok()) {
        return fail("winprop negative: 缺失库写入应失败");
    }
    // 合法写入（property_index=2 对 Button 合法）不应误报。
    if (auto result = window::probe_write("krnln", kKrnlnButton, {}, updates);
        !result.ok()) {
        return fail("winprop negative: 合法写入误报: " +
                    result.status().to_string());
    }
    // 越界属性下标。
    update.property_index = 999;
    std::vector<PropertyUpdate> out_of_range{update};
    if (auto result = window::probe_write("krnln", kKrnlnButton, {},
                                          out_of_range);
        result.ok()) {
        return fail("winprop negative: 越界属性下标写入应失败");
    }
    return {};
}

// ---------- 批量性能（仅 --full，依赖 tmp/e2t-client） ----------

void collect_controls(const common::json::Value& value,
                      std::vector<std::pair<std::string, std::string>>& out) {
    if (value.is_object()) {
        const auto* type = value.find("组件类型");
        const auto* ext = value.find("扩展数据");
        if (type != nullptr && type->is_string() && ext != nullptr &&
            ext->is_string()) {
            out.emplace_back(type->as_string(), ext->as_string());
        }
        for (const auto& member : value.members()) {
            collect_controls(member.second, out);
        }
    } else if (value.is_array()) {
        for (const auto& item : value.items()) collect_controls(item, out);
    }
}

Status test_winprop_client_batch() {
    // 默认自测跳过（PASS）；--full 或显式 ECXX_WINPROP_BENCH=1 时才执行。
    if (!g_selftest_full && std::getenv("ECXX_WINPROP_BENCH") == nullptr) {
        return {};
    }
    const std::string root = w13b_repo_root();
    const std::string dir =
        common::path_join(common::path_join(root, "tmp"),
                          common::path_join("e2t-client", "窗口"));
    if (!common::path_exists(dir)) return {};  // 样本缺失：跳过
    const std::string config_path = common::path_join(
        common::path_join(root, "tmp"),
        common::path_join("e2t-client", "配置.config.json"));
    auto config_bytes = common::read_all(config_path);
    if (!config_bytes.ok()) return {};
    const auto config = common::json::parse(
        std::string_view(reinterpret_cast<const char*>(config_bytes.value().data()),
                         config_bytes.value().size()));
    if (!config.ok() || !config.value().is_object()) return {};
    const auto* support = config.value().find("支持库");
    if (support == nullptr || !support->is_array()) return {};

    // 只对已实测可安全 CreateUnit 的库做批量探测；其余类型跳过并计数。
    const auto is_safe = [](std::string_view short_name) {
        return short_name == "krnln" || short_name == "iext" ||
               short_name == "eGrid" || short_name == "iext3" ||
               short_name == "iext5";
    };
    struct TypeRef {
        std::string short_name;
        std::uint32_t type_code = 0;
    };
    std::unordered_map<std::string, TypeRef> by_name;
    std::size_t lib_ordinal = 0;
    for (const common::json::Value& item : support->items()) {
        if (!item.is_string()) continue;
        const std::string short_name = item.as_string();
        const std::size_t ordinal = lib_ordinal++;
        if (!is_safe(short_name)) continue;
        auto loaded = libmeta::load_library(short_name);
        if (!loaded.ok()) continue;
        for (const auto& type : loaded.value()->types) {
            if ((type.state & 64u) == 0 || !type.has_interface) continue;
            if (by_name.count(type.name) != 0) continue;  // 先出现的库优先
            TypeRef ref;
            ref.short_name = short_name;
            ref.type_code = static_cast<std::uint32_t>(
                (ordinal + 1) << 16 | (type.index + 1));
            by_name.emplace(type.name, ref);
        }
    }
    if (by_name.empty()) return {};

    std::vector<std::string> files;
    WIN32_FIND_DATAW find_data{};
    auto wide = common::utf8_to_wide(common::path_join(dir, "*.form.json"));
    if (!wide.ok()) return {};
    HANDLE find = FindFirstFileW(wide.value().c_str(), &find_data);
    if (find == INVALID_HANDLE_VALUE) return {};
    do {
        auto name = common::wide_to_utf8(find_data.cFileName);
        if (name.ok()) files.push_back(common::path_join(dir, name.value()));
    } while (FindNextFileW(find, &find_data));
    FindClose(find);
    if (files.empty()) return {};

    std::size_t controls = 0;
    std::size_t resolved = 0;
    std::size_t skipped_type = 0;
    std::size_t read_ok = 0;
    std::size_t write_ok = 0;
    double read_ms = 0.0;
    double write_ms = 0.0;
    std::string first_read_error;
    std::string first_write_error;
    for (const std::string& file : files) {
        auto bytes = common::read_all(file);
        if (!bytes.ok()) continue;
        auto parsed = common::json::parse(
            std::string_view(reinterpret_cast<const char*>(bytes.value().data()),
                             bytes.value().size()));
        if (!parsed.ok()) continue;
        std::vector<std::pair<std::string, std::string>> items;
        collect_controls(parsed.value(), items);
        for (const auto& [type_name, ext_hex] : items) {
            ++controls;
            const auto found = by_name.find(type_name);
            if (found == by_name.end()) {
                ++skipped_type;
                continue;
            }
            ++resolved;
            std::vector<std::uint8_t> block;
            if (!winprop_hex(ext_hex, block).ok()) continue;
            const auto t0 = BenchClock::now();
            auto read = window::probe_read(found->second.short_name,
                                           found->second.type_code, block);
            read_ms += elapsed_ms(t0, BenchClock::now());
            if (!read.ok()) {
                if (first_read_error.empty()) {
                    first_read_error =
                        type_name + ": " + read.status().to_string();
                }
                continue;
            }
            ++read_ok;
            const auto t1 = BenchClock::now();
            auto write = window::probe_write(found->second.short_name,
                                             found->second.type_code, block, {});
            write_ms += elapsed_ms(t1, BenchClock::now());
            if (write.ok()) {
                ++write_ok;
            } else if (first_write_error.empty()) {
                first_write_error =
                    type_name + ": " + write.status().to_string();
            }
        }
    }
    const double per_read = resolved == 0 ? 0.0 : read_ms / double(resolved);
    const double per_write =
        resolved == 0 ? 0.0 : write_ms / double(resolved);
    std::printf(
        "WINPROP_BATCH controls=%zu resolved=%zu skipped_type=%zu "
        "read_ok=%zu read_ms=%.2f per_read_ms=%.3f "
        "write_ok=%zu write_ms=%.2f per_write_ms=%.3f\n",
        controls, resolved, skipped_type, read_ok, read_ms, per_read, write_ok,
        write_ms, per_write);
    if (!first_read_error.empty()) {
        std::printf("WINPROP_BATCH first_read_error=%s\n",
                    first_read_error.c_str());
    }
    if (!first_write_error.empty()) {
        std::printf("WINPROP_BATCH first_write_error=%s\n",
                    first_write_error.c_str());
    }
    std::fflush(stdout);
    if (resolved == 0) return {};
    if (read_ok == 0) return fail("winprop batch: 无任何控件读取成功");
    return {};
}

constexpr TestCase kW5eTests[] = {
    {"winprop_read_button", TestGroup::kModel, &test_winprop_read_button},
    {"winprop_read_label", TestGroup::kModel, &test_winprop_read_label},
    {"winprop_write_button", TestGroup::kModel, &test_winprop_write_button},
    {"winprop_third_party", TestGroup::kModel, &test_winprop_third_party},
    {"winprop_window_self", TestGroup::kModel, &test_winprop_window_self},
    {"winprop_ud0_placeholder_skip", TestGroup::kModel,
     &test_winprop_ud0_placeholder_skip},
    {"winprop_negative", TestGroup::kModel, &test_winprop_negative},
    // 依赖 tmp/e2t-client；默认自测内部跳过，见函数首行。
    {"winprop_client_batch", TestGroup::kModel, &test_winprop_client_batch},
};

}  // namespace

void RegisterWindowPropertyProbeTests(TestRegistry& registry) {
    registry.add("W5e", kW5eTests);
}

}  // namespace detail
}  // namespace ecxx::cli
