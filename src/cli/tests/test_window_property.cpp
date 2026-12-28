// ecxx — 窗口属性动态探测回归 + form.json 属性接入自测
//
// 本文件不再使用写死的类型字段表。真实样本 hex 只作为动态探测回归向量：
//   - 经 `__winprop` IPC 读（text::WindowPropertyProbe），断言关键属性；
//   - 以原块为 base、无更新写回，断言字节相同。
// 以及 e2t（`属性` 输出）与 t2e（`属性` 动态写回属性块）的接入用例。
#include "cli/tests/self_test_common.h"
#include "cli/tests/test_internal.h"

#include "common/hex.h"
#include "text/egrid_gridhead.h"
#include "text/form_font.h"
#include "text/form_list_values.h"
#include "text/form_render.h"
#include "text/iext3_pages.h"
#include "text/iext_listview_cols.h"
#include "text/resource_manifest.h"
#include "text/window_property_probe_client.h"
#include "window/property_probe.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ecxx::cli {
namespace detail {
namespace {

using text::ProbeBlock;
using text::ProbeItem;
using text::ProbeProperty;
using text::ProbeValueKind;
using text::ProbeWriteBlock;
using text::ProbeWriteItem;
using text::WindowPropertyProbe;

constexpr std::uint32_t kKrnlnWindow = model::kWindowTypeCode;

// ---------- 样本十六进制 ----------

// Button 32B（文档 §5.2 示例 1）；标题“重连”。
constexpr std::string_view kButtonHex =
    "01000000000000000100000001000000000000000000000004000000D6D8C1AC";

// Label 153B（文档 §5.2 示例 2）；字体名以前导 NUL 开头，后跟 "imSun"。
constexpr std::string_view kLabelHex =
    "0200000000000000080000000000000080808000FFFFFF0080808000FF000000"
    "000000FF010000000000000080808000FFFFFF00808080000000000001000000"
    "000000003C000000F0FFFFFF0000000000000000000000009001000000000086"
    "0000000000696D53756E00000000000000000000000000000000000000000000"
    "000000000000000005000000B4B0BFDA310000000000000000";

// Edit 142B（文档 §5.2 示例 3）。
constexpr std::string_view kEditHex =
    "02000000010000000000FF00FFFFFF0001000000000000000000000000000000"
    "00000000000000002A0000000000000000000000000064000000000000000000"
    "00003C000000F4FFFFFF00000000000000000000000090010000000000860000"
    "0000CEA2C8EDD1C5BADA00000000000000000000000000000000000000000000"
    "0000000000000000000000000000";

// CheckBox 76B（文档 §5.2 示例 4）；标题“录入申报要素(识别用)”。
constexpr std::string_view kCheckBoxHex =
    "02000000000000000000000000000000000000000100000000000000000000FF"
    "00000000000000000000000014000000C2BCC8EBC9EAB1A8D2AACBD828CAB6B1"
    "F0D3C3290000000000000000";

// ComboBox 118B（文档 §5.2 示例 5）；列表项目 3 项。
constexpr std::string_view kComboBoxHex =
    "0300000002000000000000000000000000000000000000000100000000000000"
    "C0C0C000FFFFFFFF000000000C00000003000000020000000300000000000000"
    "030008000000CAD5B7A2BBF5C8CB0C000000C9FAB2FACFFACADBB5A5CEBB0800"
    "0000C9EAB1A8B5A5CEBB000000000000000000000000";

// ShapeBox 32B（client 工程真实控件）。
constexpr std::string_view kShapeBoxHex =
    "01000000000000FF0000000000000000010000000100000000000000000000FF";

// GroupBox 34B（client 工程）；标题“管理员选项”。
constexpr std::string_view kGroupBoxHex =
    "010000000000000000000000000000FF000000000A000000B9DCC0EDD4B1D1A1"
    "CFEE";

// ChkListBox 98B（client 工程）。
constexpr std::string_view kChkListBoxHex =
    "010000000100000000000000010000000500000000000000FFFFFFFF3C000000"
    "F4FFFFFF000000000000000000000000BC0200000000008603020122CEA2C8ED"
    "D1C5BADA000EC000000000002000000050021700010001026AD6530000000000"
    "0000";

// ProcessBar 28B（client 工程）。
constexpr std::string_view kProcessBarHex =
    "01000000050000000000000000000000000000006400000000000000";

// PicBox 1995B（client 工程）；图片为 1963B GIF89a。
constexpr std::string_view kPicBoxHex =
    "0200000000000000000000FF0100000001000000AB0700004749463839615E00"
    "0E00F20000FF4400FFE600095EFF8CD300FF990000000000000000000021FF0B"
    "4E45545343415045322E30030100000021FF0B584D502044617461584D503C3F"
    "787061636B657420626567696E3D22EFBBBF222069643D2257354D304D704365"
    "6869487A7265537A4E54637A6B633964223F3E203C783A786D706D6574612078"
    "6D6C6E733A783D2261646F62653A6E733A6D6574612F2220783A786D70746B3D"
    "2241646F626520584D5020436F726520352E352D633032312037392E31353537"
    "37322C20323031342F30312F31332D31393A34343A3030202020202020202022"
    "3E203C7264663A52444620786D6C6E733A7264663D22687474703A2F2F777777"
    "2E77332E6F72672F313939392F30322F32322D7264662D73796E7461782D6E73"
    "23223E203C7264663A4465736372697074696F6E207264663A61626F75743D22"
    "2220786D6C6E733A786D704D4D3D22687474703A2F2F6E732E61646F62652E63"
    "6F6D2F7861702F312E302F6D6D2F2220786D6C6E733A73745265663D22687474"
    "703A2F2F6E732E61646F62652E636F6D2F7861702F312E302F73547970652F52"
    "65736F75726365526566232220786D6C6E733A786D703D22687474703A2F2F6E"
    "732E61646F62652E636F6D2F7861702F312E302F2220786D704D4D3A4F726967"
    "696E616C446F63756D656E7449443D22786D702E6469643A6635393661303737"
    "2D656466632D333234332D613864632D3163393235643235343731342220786D"
    "704D4D3A446F63756D656E7449443D22786D702E6469643A3832373234304645"
    "3745464431314536394134334145393630383444333231372220786D704D4D3A"
    "496E7374616E636549443D22786D702E6969643A383237323430464437454644"
    "31314536394134334145393630383444333231372220786D703A43726561746F"
    "72546F6F6C3D2241646F62652050686F746F73686F7020434320323031342028"
    "57696E646F777329223E203C786D704D4D3A4465726976656446726F6D207374"
    "5265663A696E7374616E636549443D22786D702E6969643A6662383464333537"
    "2D346162332D346634302D613731322D63303231303538383939343622207374"
    "5265663A646F63756D656E7449443D22786D702E6469643A6635393661303737"
    "2D656466632D333234332D613864632D316339323564323534373134222F3E20"
    "3C2F7264663A4465736372697074696F6E3E203C2F7264663A5244463E203C2F"
    "783A786D706D6574613E203C3F787061636B657420656E643D2272223F3E01FF"
    "FEFDFCFBFAF9F8F7F6F5F4F3F2F1F0EFEEEDECEBEAE9E8E7E6E5E4E3E2E1E0DF"
    "DEDDDCDBDAD9D8D7D6D5D4D3D2D1D0CFCECDCCCBCAC9C8C7C6C5C4C3C2C1C0BF"
    "BEBDBCBBBAB9B8B7B6B5B4B3B2B1B0AFAEADACABAAA9A8A7A6A5A4A3A2A1A09F"
    "9E9D9C9B9A999897969594939291908F8E8D8C8B8A898887868584838281807F"
    "7E7D7C7B7A797877767574737271706F6E6D6C6B6A696867666564636261605F"
    "5E5D5C5B5A595857565554535251504F4E4D4C4B4A494847464544434241403F"
    "3E3D3C3B3A393837363534333231302F2E2D2C2B2A292827262524232221201F"
    "1E1D1C1B1A191817161514131211100F0E0D0C0B0A0908070605040302010000"
    "21F90405060005002C000000005E000E0040038F58BADCFE30CA496B1B386B19"
    "BAFF12218EA4049C682A096CEB325A3C705F1D92B899EEABEB5BC0A07038946D"
    "22355B04978BEC7811DF6F61CCD0929D1B53A47B9E7A5216AC3A4362B3CB2DD7"
    "E9FD46C362A27C4E0792CB90331AA25E43DA6E1070710A7757585A5B5D5E6061"
    "63558749894C8B4F8D528F46914A7C7D9550828399329B20696A9F2A6F7075AD"
    "AEAD090021F90405060005002C010001000C000C0040020A9C8FA9CBED0FA39C"
    "94150021F90409060005002C000000000E000E0040020C9C8FA9CBED0FA39CB4"
    "DAAB0A0021F90405060005002C000000005E000E0040035158BADCFE30CA496B"
    "1B38EB1864B760286AE4C07962AAAE50E0BEB0CBCE6BB9B528AD837676FEBBA0"
    "A487013E3EC2E42EC6442A9F05A209678426A5D586D32AC452BFDC2E31CBD886"
    "75DE63EECC6EBB1F090021F90409060005002C140000000E000E0040020C8C8F"
    "A9CBED0FA39CB4DAAB0A0021F90405060005002C000000005E000E0040035158"
    "BADCFE30CA49AB9D21EB1D89F457285A5B1974DFA8AE2C43BC70FCB6F4687210"
    "98D73C7967A8606F08F9017742A2B2256BEA964BE30949852AA549C7D33AC456"
    "B5DCA831DBD8866BDE87D9756EBB87090021F90409060005002C280000000E00"
    "0E0040030D48BADCFE30CA49ABBD38EBED120021F90405060005002C00000000"
    "5E000E0040035158BADCFE30CA49ABBD98E8CD23901F268E1367121E48AE6C0B"
    "BC70FCB6F478765098D7BC756FA9606F08F969840F1D71E9923999508511B543"
    "4687536B4379ED65ABE0AED7A86570C5B46F52856EBB17090021F90409060005"
    "002C3C0000000E000E0040020C848FA9CBED0FA39CB4DAAB0A0021F904050600"
    "05002C000000005E000E0040035258BADCFE30CA49ABBD382FC0BB8F82146A64"
    "D97828008A66EB62422CCFF16B5BE9078DFBED4BB9CE6AF82B32821CE283676C"
    "6A6850A6D38754F594D35B15DB90665FDBABF86B0B2F59642D92CBF0A6DF9604"
    "0021F90405060005002C500000000E000E0040020C948FA9CBED0FA39CB4DAAB"
    "0A003B0000000000000000";

// 窗口自身 169B（client 工程 `窗口_主界面`，文档 §6.1）。
constexpr std::string_view kMainWindowHex =
    "060000000600000000000000000000FF00000000010000000100000001000000"
    "0100000000000000000000000000000000000000000000000100000000000000"
    "0000000000000000000000000000000000000000000000000000000045000000"
    "B5A5D2BBB4B0BFDAC2BCB5A5CFB5CDB32D2DCBABBBF7BCC7C2BCBFC9D4D8C8EB"
    "D0DEB8C4CAFDBEDD2CC6E4CBFBB2D9D7F7C7EBD4DAC1D0B1EDB5E3BBF7CAF3B1"
    "EAD3D2BCFC00000000";

// 窗口自身 104B（client 工程 `窗口_登录`）：版本 6，标题“登录”。
constexpr std::string_view kLoginWindowHex =
    "060000000200000000000000000000FF00000000010000000100000001000000"
    "0100000000000000000000000100000000000000000000000100000000000000"
    "0000000000000000000000000000000000000000000000000000000004000000"
    "B5C7C2BC00000000";

constexpr std::uint32_t kButtonCode = 0x0001000Bu;
constexpr std::uint32_t kLabelCode = 0x0001000Au;
constexpr std::uint32_t kEditCode = 0x00010005u;
constexpr std::uint32_t kCheckBoxCode = 0x0001000Cu;
constexpr std::uint32_t kComboBoxCode = 0x0001000Eu;
constexpr std::uint32_t kShapeBoxCode = 0x00010007u;
constexpr std::uint32_t kGroupBoxCode = 0x00010009u;
constexpr std::uint32_t kChkListBoxCode = 0x00010010u;
constexpr std::uint32_t kProcessBarCode = 0x00010013u;
constexpr std::uint32_t kPicBoxCode = 0x00010006u;
bool krnln_available() {
    return libmeta::locate_library("krnln").ok();
}

std::vector<std::uint8_t> wpp_hex(std::string_view text) {
    std::vector<std::uint8_t> out;
    out.reserve(text.size() / 2);
    const auto nibble = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
        if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
        return -1;
    };
    for (std::size_t i = 0; i + 1 < text.size(); i += 2) {
        const int high = nibble(text[i]);
        const int low = nibble(text[i + 1]);
        if (high < 0 || low < 0) return {};
        out.push_back(static_cast<std::uint8_t>((high << 4) | low));
    }
    return out;
}

const ProbeProperty* property_at(const ProbeBlock* block, std::uint32_t index) {
    if (block == nullptr || !block->ok) return nullptr;
    for (const ProbeProperty& property : block->properties) {
        if (property.index == index) return &property;
    }
    return nullptr;
}

bool has_diagnostic(const text::FormJsonResult& result,
                    std::string_view needle) {
    for (const text::FormJsonDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.message.find(needle) != std::string::npos) return true;
    }
    return false;
}

const common::json::Value* child_at(const common::json::Value& form,
                                    std::size_t index) {
    const common::json::Value* children = form.find("子控件");
    if (children == nullptr || index >= children->items().size()) {
        return nullptr;
    }
    return &children->items()[index];
}

// 最后一条物理条目的末尾 4B 由解析器拆到 tail_raw；按字节拼接比较。
std::vector<std::uint8_t> combined_extension(const model::Control& control) {
    std::vector<std::uint8_t> bytes = control.extension_raw;
    bytes.insert(bytes.end(), control.tail_raw.begin(), control.tail_raw.end());
    return bytes;
}

// 标签字体是前导 NUL 的 "\0imSun"；默认 e2t 不写 `名称原始`，t2e 按空
// 名称重建后 lfFaceName 32B 归零，其余 60B 字段不变。返回期望的扩展字节。
std::vector<std::uint8_t> label_extension_after_default_font() {
    std::vector<std::uint8_t> bytes = wpp_hex(kLabelHex);
    constexpr std::string_view kNeedle = "imSun";
    const auto found = std::search(bytes.begin(), bytes.end(),
                                   kNeedle.begin(), kNeedle.end());
    if (found != bytes.end() && found != bytes.begin()) {
        const std::size_t face_at =
            static_cast<std::size_t>(found - bytes.begin()) - 1;
        if (face_at + 32 <= bytes.size()) {
            std::fill(bytes.begin() + face_at, bytes.begin() + face_at + 32,
                      0);
        }
    }
    return bytes;
}

// ---------- e2t 渲染用名称/探测源 ----------

struct PropertyFormNames final : text::FormRenderNames {
    libmeta::LibMetadataSet libs;
    std::unique_ptr<WindowPropertyProbe> probe;
    bool ready = false;

    PropertyFormNames() {
        (void)libs.load("krnln");
        ready = libs.find("krnln") != nullptr;
    }

    void run_probe(const model::WindowModel& window,
                   const model::ProgramSegment& program) {
        probe.reset();
        std::vector<ProbeItem> items;
        const auto lib_for = [&](std::uint32_t code) -> std::string {
            const std::uint32_t lib = (code >> 16) & 0xFFFFu;
            const std::uint32_t type = code & 0xFFFFu;
            if (lib == 0 || type == 0 ||
                lib > program.support_libs.size()) {
                return {};
            }
            return program.support_libs[lib - 1].short_name;
        };
        const auto add = [&](std::uint32_t raw_code,
                             std::span<const std::uint8_t> block,
                             bool is_window_self) {
            if (block.empty()) return;
            std::uint32_t code = raw_code & ~0x20000000u;
            if (code == 0) {
                if (!is_window_self) return;
                code = model::kWindowTypeCode;
            }
            std::string lib = lib_for(code);
            if (lib.empty()) return;
            ProbeItem item;
            item.lib = std::move(lib);
            item.type_code = code;
            item.block.assign(block.begin(), block.end());
            items.push_back(std::move(item));
        };
        const model::Control& self = window.self_entry;
        add(self.type_code, self.extension_raw, true);
        for (const model::Control& control : window.controls) {
            const std::vector<std::uint8_t> extension =
                text::form_entry_extension(window, control);
            add(control.type_code, extension, false);
        }
        if (items.empty()) return;
        probe = std::make_unique<WindowPropertyProbe>();
        std::string warning;
        if (!probe->probe(items, warning)) probe.reset();
    }

    const ProbeBlock* probe_block(
        std::uint32_t code,
        std::span<const std::uint8_t> block) const override {
        if (probe == nullptr) return nullptr;
        return probe->find(code & ~0x20000000u, block);
    }

    const ProbeBlock* probe_default(std::uint32_t code) const override {
        if (probe == nullptr) return nullptr;
        return probe->find_default(code & ~0x20000000u);
    }

    bool block_equals_default(
        std::uint32_t code,
        std::span<const std::uint8_t> block) const override {
        if (probe == nullptr) return false;
        const std::vector<std::uint8_t>* defaults =
            probe->default_block(code & ~0x20000000u);
        if (defaults == nullptr || defaults->size() != block.size()) {
            return false;
        }
        return std::equal(defaults->begin(), defaults->end(), block.begin());
    }

    const libmeta::LibMetadata* metadata_for(std::uint32_t code) const {
        const std::uint32_t masked = code & ~0x20000000u;
        if (((masked >> 16) & 0xFFFFu) != 1u) return nullptr;
        return libs.find("krnln");
    }

    std::string type_name(std::uint32_t code) const override {
        const std::uint32_t masked = code & ~0x20000000u;
        const std::uint32_t type = masked & 0xFFFFu;
        const libmeta::LibMetadata* metadata = metadata_for(code);
        if (metadata != nullptr && type > 0) {
            if (const std::string* name = metadata->type_name(type - 1)) {
                return *name;
            }
        }
        return "<TAG>";
    }

    std::string property_name(std::uint32_t code,
                              std::uint32_t index) const override {
        const std::uint32_t masked = code & ~0x20000000u;
        const std::uint32_t type = masked & 0xFFFFu;
        const libmeta::LibMetadata* metadata = metadata_for(code);
        if (metadata != nullptr && type > 0) {
            if (const std::string* name =
                    metadata->type_property_name(type - 1, index)) {
                return *name;
            }
        }
        return {};
    }

    std::string assembly_name(std::uint32_t) const override {
        return "窗口程序集_窗口1";
    }
};

struct PropertyControlSpec {
    std::uint32_t type_code = 0;
    std::string_view name;
    std::string_view hex;
};

model::WindowModel make_property_window(
    const std::vector<PropertyControlSpec>& specs,
    std::vector<std::uint8_t> self_extension) {
    model::WindowModel window;
    window.name = "窗口1";
    window.object_tag = 0x5201000Au;
    window.asm_tag = 0x1901000Eu;
    window.self_tag = 0x06010009u;
    model::Control& self = window.self_entry;
    self.tag = window.self_tag;
    self.type_code = model::kWindowTypeCode;
    self.visible = true;
    self.unknown28.assign(28, 0);
    self.extension_raw = std::move(self_extension);
    std::uint32_t tag = 0x16000001u;
    for (const PropertyControlSpec& spec : specs) {
        model::Control control;
        control.tag = tag++;
        control.type_code = spec.type_code;
        control.name = std::string(spec.name);
        control.visible = true;
        control.unknown28.assign(28, 0);
        control.extension_raw = wpp_hex(spec.hex);
        window.control_tags.push_back(control.tag);
        window.controls.push_back(std::move(control));
    }
    window.record_count =
        static_cast<std::uint32_t>(1 + window.controls.size());
    return window;
}

model::ProgramSegment make_property_program(bool with_third) {
    model::ProgramSegment program;
    model::SupportLib krnln;
    krnln.short_name = "krnln";
    program.support_libs.push_back(krnln);
    if (with_third) {
        model::SupportLib third;
        third.short_name = "third";
        program.support_libs.push_back(third);
    }
    return program;
}

common::json::Value render_property_form(const model::WindowModel& window,
                                         const model::ProgramSegment& program,
                                         PropertyFormNames& names) {
    names.run_probe(window, program);
    model::WindowSet set;
    set.windows.push_back(window);
    return text::render_window_form(set.windows[0], set, 0, program, names,
                                    0x10000, nullptr, true);
}

text::FormJsonResult parse_property_form(const common::json::Value& form,
                                         bool with_third) {
    text::FormJsonOptions options;
    options.support_libs.push_back("krnln");
    if (with_third) options.support_libs.push_back("third");
    return text::parse_form_json(common::json::serialize(form, 4),
                                 "窗口/窗口1.form.json", options);
}

// 把样本块首个 u32（版本号）改成指定值，用于旧版本回退用例。
std::vector<std::uint8_t> with_version(std::string_view hex,
                                       std::uint32_t version) {
    std::vector<std::uint8_t> bytes = wpp_hex(hex);
    if (bytes.size() < 4) return bytes;
    bytes[0] = static_cast<std::uint8_t>(version);
    bytes[1] = static_cast<std::uint8_t>(version >> 8);
    bytes[2] = static_cast<std::uint8_t>(version >> 16);
    bytes[3] = static_cast<std::uint8_t>(version >> 24);
    return bytes;
}

// ---------- 高级选择夹页边界（child_tags 的 u32 0 分隔符） ----------

constexpr std::uint32_t kPageContainerTag = 0x16000001u;

// 容器（tag 0x16000001）+ `child_count` 个直接子控件（tag 从 0x16000002），
// 容器的 `child_tags` 由调用方给出（可含 0 页分隔符）。
model::WindowModel make_page_window(
    const std::vector<std::uint32_t>& child_tags, std::size_t child_count) {
    model::WindowModel window;
    window.name = "窗口1";
    window.object_tag = 0x5201000Au;
    window.asm_tag = 0x1901000Eu;
    window.self_tag = 0x06010009u;
    model::Control& self = window.self_entry;
    self.tag = window.self_tag;
    self.type_code = model::kWindowTypeCode;
    self.visible = true;
    self.unknown28.assign(28, 0);

    model::Control parent;
    parent.tag = kPageContainerTag;
    parent.type_code = kButtonCode;
    parent.name = "容器";
    parent.visible = true;
    parent.unknown28.assign(28, 0);
    parent.child_tags = child_tags;
    window.control_tags.push_back(parent.tag);
    window.controls.push_back(std::move(parent));

    for (std::size_t i = 0; i < child_count; ++i) {
        model::Control child;
        child.tag = 0x16000002u + static_cast<std::uint32_t>(i);
        child.parent_tag = kPageContainerTag;
        child.type_code = kButtonCode;
        child.name = "子" + std::to_string(i);
        child.visible = true;
        child.unknown28.assign(28, 0);
        window.control_tags.push_back(child.tag);
        window.controls.push_back(std::move(child));
    }
    window.record_count =
        static_cast<std::uint32_t>(1 + window.controls.size());
    return window;
}

const model::Control* find_control_by_tag(const model::WindowModel& window,
                                          std::uint32_t tag) {
    for (const model::Control& control : window.controls) {
        if (control.tag == tag) return &control;
    }
    return nullptr;
}

}  // namespace

// ---------- 1. 动态探测回归向量（IPC 读 + 写回） ----------

Status test_wpp_probe_regression() {
    if (!krnln_available()) return {};

    struct Sample {
        std::uint32_t code;
        std::string_view hex;
        const char* name;
    };
    const Sample samples[] = {
        {kButtonCode, kButtonHex, "button"},
        {kLabelCode, kLabelHex, "label"},
        {kEditCode, kEditHex, "edit"},
        {kCheckBoxCode, kCheckBoxHex, "checkbox"},
        {kComboBoxCode, kComboBoxHex, "combobox"},
        {kShapeBoxCode, kShapeBoxHex, "shapebox"},
        {kGroupBoxCode, kGroupBoxHex, "groupbox"},
        {kChkListBoxCode, kChkListBoxHex, "chklistbox"},
        {kProcessBarCode, kProcessBarHex, "processbar"},
        {kPicBoxCode, kPicBoxHex, "picbox"},
        {kKrnlnWindow, kMainWindowHex, "window-main"},
        {kKrnlnWindow, kLoginWindowHex, "window-login"},
    };

    WindowPropertyProbe probe;
    std::string warning;
    std::vector<ProbeItem> items;
    items.reserve(std::size(samples));
    for (const Sample& sample : samples) {
        ProbeItem item;
        item.lib = "krnln";
        item.type_code = sample.code;
        item.block = wpp_hex(sample.hex);
        items.push_back(std::move(item));
    }
    if (!probe.probe(items, warning)) {
        return fail("wpp probe: 批量探测失败: " + warning);
    }

    const auto block_of = [&](const Sample& sample) {
        return probe.find(sample.code, wpp_hex(sample.hex));
    };
    for (const Sample& sample : samples) {
        const ProbeBlock* block = block_of(sample);
        if (block == nullptr || !block->ok) {
            return fail(std::string("wpp probe: ") + sample.name +
                        " 缺少结果");
        }
        if (block->properties.empty()) {
            return fail(std::string("wpp probe: ") + sample.name +
                        " 属性为空");
        }
    }

    // 关键属性断言（下标为类型专属 0 基下标）。
    {
        const ProbeProperty* caption = property_at(block_of(samples[0]), 2);
        if (caption == nullptr || caption->kind != ProbeValueKind::kText ||
            caption->text != "重连") {
            return fail("wpp probe: button 标题应为 重连");
        }
    }
    {
        const ProbeProperty* title = property_at(block_of(samples[1]), 0);
        const ProbeProperty* font = property_at(block_of(samples[1]), 7);
        if (title == nullptr || title->text != "窗口1") {
            return fail("wpp probe: label 标题应为 窗口1");
        }
        if (font == nullptr || font->kind != ProbeValueKind::kBytes ||
            font->bytes.size() != 60) {
            return fail("wpp probe: label 字体应为 60B LOGFONTA");
        }
    }
    {
        const ProbeBlock* main_window = block_of(samples[10]);
        const ProbeProperty* title = property_at(main_window, 0);
        const ProbeProperty* border = property_at(main_window, 1);
        if (title == nullptr ||
            title->text.find("单一窗口录单系统") == std::string::npos) {
            return fail("wpp probe: 窗口标题不符");
        }
        if (border == nullptr || border->i32 != 6) {
            return fail("wpp probe: 窗口边框应为 6");
        }
    }
    {
        const ProbeProperty* title = property_at(block_of(samples[11]), 0);
        if (title == nullptr || title->text != "登录") {
            return fail("wpp probe: 登录窗口标题应为 登录");
        }
    }

    // 写回环：以原块为 base、无更新 → 字节必须相同。
    std::vector<ProbeWriteItem> writes;
    writes.reserve(std::size(samples));
    for (const Sample& sample : samples) {
        ProbeWriteItem item;
        item.lib = "krnln";
        item.type_code = sample.code;
        item.base_block = wpp_hex(sample.hex);
        writes.push_back(std::move(item));
    }
    std::vector<ProbeWriteBlock> results;
    std::string write_warning;
    if (!probe.write(writes, results, write_warning)) {
        return fail("wpp probe: 批量写回失败: " + write_warning);
    }
    for (std::size_t i = 0; i < std::size(samples); ++i) {
        if (!results[i].ok) {
            return fail(std::string("wpp probe: ") + samples[i].name +
                        " 写回失败: " + results[i].error);
        }
        if (results[i].block != wpp_hex(samples[i].hex)) {
            return fail(std::string("wpp probe: ") + samples[i].name +
                        " 写回字节不一致");
        }
    }
    return {};
}

// ---------- 2. e2t：成功探测时只写 `属性`，不再冗余 `扩展数据` ----------

Status test_wpp_form_render_json() {
    PropertyFormNames names;
    if (!names.ready || !krnln_available()) return {};
    const model::WindowModel window = make_property_window(
        {{kButtonCode, "按钮1", kButtonHex},
         {kLabelCode, "标签1", kLabelHex},
         {kEditCode, "编辑框1", kEditHex},
         {kComboBoxCode, "组合框1", kComboBoxHex},
         {kPicBoxCode, "图片框1", kPicBoxHex}},
        {});
    const model::ProgramSegment program = make_property_program(false);
    const common::json::Value form = render_property_form(window, program, names);
    const common::json::Value* children = form.find("子控件");
    if (children == nullptr || children->items().size() != 5) {
        return fail("wpp form: 子控件数量不符");
    }
    for (const common::json::Value& child : children->items()) {
        if (child.find("属性") == nullptr) {
            return fail("wpp form: 成功探测的控件缺少属性");
        }
        if (child.find("扩展数据") != nullptr) {
            return fail("wpp form: 属性成功时不应再输出扩展数据");
        }
    }
    {
        const common::json::Value& button = children->items()[0];
        const common::json::Value* props = button.find("属性");
        if (props->find("类型") != nullptr ||
            props->find("横向对齐方式") != nullptr ||
            props->find("纵向对齐方式") != nullptr) {
            return fail("wpp form: 按钮默认值未省略");
        }
        const common::json::Value* title = props->find("标题");
        if (title == nullptr || title->as_string() != "重连") {
            return fail("wpp form: 按钮标题不符");
        }
    }
    {
        const common::json::Value* props = children->items()[1].find("属性");
        const common::json::Value* title = props->find("标题");
        if (title == nullptr || title->as_string() != "窗口1") {
            return fail("wpp form: 标签标题不符");
        }
        const common::json::Value* font = props->find("字体");
        if (font == nullptr || font->find("名称") == nullptr ||
            font->find("名称")->as_string() != "" ||
            font->find("名称原始") != nullptr) {
            return fail("wpp form: 标签字体不应输出名称原始");
        }
    }
    {
        const common::json::Value* props = children->items()[2].find("属性");
        const common::json::Value* font = props->find("字体");
        if (props->find("文本颜色") == nullptr ||
            props->find("文本颜色")->as_int64(-1) != 16711680) {
            return fail("wpp form: 编辑框文本颜色不符");
        }
        if (font == nullptr || font->find("名称") == nullptr ||
            font->find("名称")->as_string() != "微软雅黑" ||
            font->find("高度")->as_int64(0) != -12 ||
            font->find("粗细")->as_int64(0) != 400 ||
            font->find("名称原始") != nullptr) {
            return fail("wpp form: 编辑框字体结构化不符");
        }
    }
    {
        const common::json::Value* props = children->items()[3].find("属性");
        const common::json::Value* type = props->find("类型");
        const common::json::Value* values = props->find("项目数值");
        const common::json::Value* list = props->find("列表项目");
        if (type == nullptr || type->as_int64(-1) != 2) {
            return fail("wpp form: 组合框类型不符");
        }
        if (values == nullptr || !values->is_array() ||
            values->items().size() != 3 ||
            values->items()[0].as_int64(-1) != 3 ||
            values->items()[1].as_int64(-1) != 2 ||
            values->items()[2].as_int64(-1) != 3) {
            return fail("wpp form: 组合框项目数值数组不符");
        }
        if (list == nullptr || !list->is_array() ||
            list->items().size() != 3 ||
            list->items()[0].as_string() != "收发货人" ||
            list->items()[1].as_string() != "生产销售单位" ||
            list->items()[2].as_string() != "申报单位") {
            return fail("wpp form: 组合框列表项目数组不符");
        }
        if (props->find("现行选中项") != nullptr) {
            return fail("wpp form: 组合框默认选中项未省略");
        }
    }
    {
        const common::json::Value* props = children->items()[4].find("属性");
        const common::json::Value* mode = props->find("显示方式");
        const common::json::Value* image = props->find("图片");
        if (mode == nullptr || mode->as_int64(-1) != 1) {
            return fail("wpp form: 图片框显示方式不符");
        }
        if (image == nullptr ||
            image->as_string().substr(0, 12) != "474946383961") {
            return fail("wpp form: 图片框图片 hex 不符");
        }
    }
    return {};
}

// ---------- 3. t2e：由 `属性` 动态写回属性块并逐字节回环 ----------

Status test_wpp_form_json_roundtrip() {
    PropertyFormNames names;
    if (!names.ready || !krnln_available()) return {};
    const std::vector<PropertyControlSpec> specs = {
        {kButtonCode, "按钮1", kButtonHex},
        {kLabelCode, "标签1", kLabelHex},
        {kEditCode, "编辑框1", kEditHex},
        {kComboBoxCode, "组合框1", kComboBoxHex},
        {kPicBoxCode, "图片框1", kPicBoxHex}};
    const model::WindowModel window =
        make_property_window(specs, wpp_hex(kMainWindowHex));
    const model::ProgramSegment program = make_property_program(false);
    const common::json::Value form = render_property_form(window, program, names);
    // 属性成功时不应再携带扩展数据。
    if (form.find("扩展数据") != nullptr) {
        return fail("wpp roundtrip: 窗口属性成功时仍输出扩展数据");
    }
    text::FormJsonResult parsed = parse_property_form(form, false);
    if (!parsed.diagnostics.empty()) {
        return fail("wpp roundtrip 诊断: " + parsed.diagnostics.front().path +
                    ": " + parsed.diagnostics.front().message);
    }
    const model::WindowModel& after = parsed.windows.windows[0];
    if (after.self_entry.extension_raw != wpp_hex(kMainWindowHex)) {
        return fail("wpp roundtrip: 窗口自身 169B 扩展不一致");
    }
    if (after.controls.size() != specs.size()) {
        return fail("wpp roundtrip: 控件数量不符");
    }
    for (std::size_t i = 0; i < specs.size(); ++i) {
        const std::vector<std::uint8_t> expected =
            specs[i].type_code == kLabelCode
                ? label_extension_after_default_font()
                : wpp_hex(specs[i].hex);
        if (combined_extension(after.controls[i]) != expected) {
            return fail("wpp roundtrip: " + std::string(specs[i].name) +
                        " 扩展字节不一致");
        }
    }
    return {};
}

// ---------- 4. 改 `属性` 标题 → t2e → 其余属性不变 ----------

// ---------- 高级选择夹 PageControl 页边界（child_tags 0 分隔符） ----------

// e2t minimal 为含 0 的容器写 `子夹数` 与每个直接子控件的 `子夹索引`；
// t2e 据此重建含 0 的 child_tags（连续 0/空页/尾随空页均无损）。
Status test_wpp_advtab_page_indices() {
    PropertyFormNames names;
    if (!names.ready || !krnln_available()) return {};
    constexpr std::uint32_t kChild0 = 0x16000002u;
    constexpr std::uint32_t kChild1 = 0x16000003u;
    constexpr std::uint32_t kChild2 = 0x16000004u;
    const std::vector<std::uint32_t> original = {kChild0, 0, kChild1, kChild2,
                                                 0,       0};
    const model::WindowModel window = make_page_window(original, 3);
    const model::ProgramSegment program = make_property_program(false);
    const common::json::Value form =
        render_property_form(window, program, names);

    const common::json::Value* roots = form.find("子控件");
    if (roots == nullptr || roots->items().empty()) {
        return fail("advtab pages: 缺少根控件");
    }
    const common::json::Value& parent = roots->items()[0];
    const common::json::Value* count = parent.find("子夹数");
    if (count == nullptr || count->as_int64(-1) != 4) {
        return fail("advtab pages: 子夹数应为 4");
    }
    const common::json::Value* kids = parent.find("子控件");
    if (kids == nullptr || kids->items().size() != 3) {
        return fail("advtab pages: 直接子控件数量不符");
    }
    const std::int64_t expected[] = {0, 1, 1};
    for (std::size_t i = 0; i < 3; ++i) {
        const common::json::Value* index = kids->items()[i].find("子夹索引");
        if (index == nullptr || index->as_int64(-1) != expected[i]) {
            return fail("advtab pages: 子夹索引不符（子 " +
                        std::to_string(i) + "）");
        }
    }

    const text::FormJsonResult parsed = parse_property_form(form, false);
    if (!parsed.diagnostics.empty()) {
        return fail("advtab pages 诊断: " + parsed.diagnostics.front().path +
                    ": " + parsed.diagnostics.front().message);
    }
    const model::Control* after =
        find_control_by_tag(parsed.windows.windows[0], kPageContainerTag);
    if (after == nullptr) return fail("advtab pages: 回环缺少容器控件");
    if (after->child_tags != original) {
        return fail("advtab pages: child_tags 未含 0 无损回环");
    }
    return {};
}

// 非零 TAG 顺序/集合与 `子控件` 不一致：minimal 改写 `原始标识.子TAG`
// （含 0）作字节兜底，t2e 直接采用，child_tags 逐项一致。
Status test_wpp_advtab_page_order_mismatch() {
    PropertyFormNames names;
    if (!names.ready || !krnln_available()) return {};
    constexpr std::uint32_t kChild0 = 0x16000002u;
    // 容器实际有 2 个直接子控件（0x16000002/0x16000003），但 child_tags
    // 只列出第一个，非零 TAG 集合与 `子控件` 不一致。
    const std::vector<std::uint32_t> original = {kChild0, 0};
    const model::WindowModel window = make_page_window(original, 2);
    const model::ProgramSegment program = make_property_program(false);
    const common::json::Value form =
        render_property_form(window, program, names);

    const common::json::Value* roots = form.find("子控件");
    if (roots == nullptr || roots->items().empty()) {
        return fail("advtab mismatch: 缺少根控件");
    }
    const common::json::Value& parent = roots->items()[0];
    if (parent.find("子夹数") != nullptr) {
        return fail("advtab mismatch: 不一致时不应写 子夹数");
    }
    const common::json::Value* ids = parent.find("原始标识");
    if (ids == nullptr) {
        return fail("advtab mismatch: 缺少 原始标识 兜底");
    }
    const common::json::Value* tags = ids->find("子TAG");
    if (tags == nullptr || tags->items().size() != 2 ||
        tags->items()[0].as_string() != "0x16000002" ||
        tags->items()[1].as_string() != "0x00000000") {
        return fail("advtab mismatch: 原始标识.子TAG 不符");
    }
    // 未能归属的子控件不应带 `子夹索引`。
    const common::json::Value* kids = parent.find("子控件");
    if (kids == nullptr || kids->items().size() != 2) {
        return fail("advtab mismatch: 直接子控件数量不符");
    }
    for (const common::json::Value& kid : kids->items()) {
        if (kid.find("子夹索引") != nullptr) {
            return fail("advtab mismatch: 不一致时不应写 子夹索引");
        }
    }

    const text::FormJsonResult parsed = parse_property_form(form, false);
    if (!parsed.diagnostics.empty()) {
        return fail("advtab mismatch 诊断: " +
                    parsed.diagnostics.front().path + ": " +
                    parsed.diagnostics.front().message);
    }
    const model::Control* after =
        find_control_by_tag(parsed.windows.windows[0], kPageContainerTag);
    if (after == nullptr) return fail("advtab mismatch: 回环缺少容器控件");
    if (after->child_tags != original) {
        return fail("advtab mismatch: 原始标识.子TAG 未无损回环");
    }
    return {};
}

// child_tags 不含 0：不写任何页边界键，行为与既有输出一致。
Status test_wpp_advtab_page_no_zero() {
    PropertyFormNames names;
    if (!names.ready || !krnln_available()) return {};
    constexpr std::uint32_t kChild0 = 0x16000002u;
    constexpr std::uint32_t kChild1 = 0x16000003u;
    constexpr std::uint32_t kChild2 = 0x16000004u;
    const std::vector<std::uint32_t> original = {kChild0, kChild1, kChild2};
    const model::WindowModel window = make_page_window(original, 3);
    const model::ProgramSegment program = make_property_program(false);
    const common::json::Value form =
        render_property_form(window, program, names);

    const common::json::Value* roots = form.find("子控件");
    if (roots == nullptr || roots->items().empty()) {
        return fail("advtab no-zero: 缺少根控件");
    }
    const common::json::Value& parent = roots->items()[0];
    if (parent.find("子夹数") != nullptr) {
        return fail("advtab no-zero: 不应写 子夹数");
    }
    if (parent.find("原始标识") != nullptr) {
        return fail("advtab no-zero: 不应写 原始标识");
    }
    const common::json::Value* kids = parent.find("子控件");
    if (kids == nullptr || kids->items().size() != 3) {
        return fail("advtab no-zero: 直接子控件数量不符");
    }
    for (const common::json::Value& kid : kids->items()) {
        if (kid.find("子夹索引") != nullptr) {
            return fail("advtab no-zero: 不应写 子夹索引");
        }
    }

    const text::FormJsonResult parsed = parse_property_form(form, false);
    if (!parsed.diagnostics.empty()) {
        return fail("advtab no-zero 诊断: " +
                    parsed.diagnostics.front().path + ": " +
                    parsed.diagnostics.front().message);
    }
    const model::Control* after =
        find_control_by_tag(parsed.windows.windows[0], kPageContainerTag);
    if (after == nullptr) return fail("advtab no-zero: 回环缺少容器控件");
    if (after->child_tags != original) {
        return fail("advtab no-zero: child_tags 回环不符");
    }
    return {};
}

Status test_wpp_form_edit_title() {
    PropertyFormNames names;
    if (!names.ready || !krnln_available()) return {};
    const model::WindowModel window = make_property_window(
        {{kButtonCode, "按钮1", kButtonHex}}, {});
    const model::ProgramSegment program = make_property_program(false);
    common::json::Value form = render_property_form(window, program, names);
    common::json::Value* children = form.find("子控件");
    if (children == nullptr || children->items().empty()) {
        return fail("wpp edit: 子控件缺失");
    }
    common::json::Value* props = children->items()[0].find("属性");
    if (props == nullptr) return fail("wpp edit: 属性缺失");
    props->set("标题", common::json::Value::string("新标题"));
    text::FormJsonResult parsed = parse_property_form(form, false);
    if (!parsed.diagnostics.empty()) {
        return fail("wpp edit 诊断: " + parsed.diagnostics.front().message);
    }
    const std::vector<std::uint8_t> bytes =
        combined_extension(parsed.windows.windows[0].controls[0]);
    auto edited = window::probe_read("krnln", kButtonCode, bytes);
    if (!edited.ok()) {
        return fail("wpp edit: 探测写回结果失败: " +
                    edited.status().to_string());
    }
    auto original = window::probe_read("krnln", kButtonCode,
                                       wpp_hex(kButtonHex));
    if (!original.ok()) {
        return fail("wpp edit: 探测原块失败: " +
                    original.status().to_string());
    }
    const auto find = [](const std::vector<window::ProbedProperty>& list,
                         std::uint32_t index) -> const window::ProbedProperty* {
        for (const window::ProbedProperty& property : list) {
            if (property.property_index == index) return &property;
        }
        return nullptr;
    };
    const window::ProbedProperty* caption = find(edited.value(), 2);
    if (caption == nullptr || caption->value.kind != window::ProbedKind::kText ||
        caption->value.text != "新标题") {
        return fail("wpp edit: 标题未更新");
    }
    // 除标题(2)外其余属性值不变。
    for (const window::ProbedProperty& before : original.value()) {
        if (before.property_index == 2) continue;
        const window::ProbedProperty* after =
            find(edited.value(), before.property_index);
        if (after == nullptr || after->value.kind != before.value.kind ||
            after->value.i32 != before.value.i32 ||
            after->value.u32 != before.value.u32 ||
            after->value.boolean != before.value.boolean ||
            after->value.raw8 != before.value.raw8 ||
            after->value.text != before.value.text ||
            after->value.bytes != before.value.bytes) {
            return fail("wpp edit: 非标题属性被改动（下标 " +
                        std::to_string(before.property_index) + "）");
        }
    }
    return {};
}

// ---------- 5. 字体：默认不写 名称原始；t2e 按名称重建；旧 json 兼容 ----------

Status test_wpp_form_font_roundtrip() {
    PropertyFormNames names;
    if (!names.ready || !krnln_available()) return {};
    // 返回样例中 lfFaceName 32B 的起点（前导 NUL 的 "imSun" 前一个字节）。
    const auto face_name_at = [](const std::vector<std::uint8_t>& bytes,
                                 std::size_t& face_at) {
        constexpr std::string_view kNeedle = "imSun";
        const auto found =
            std::search(bytes.begin(), bytes.end(), kNeedle.begin(),
                        kNeedle.end());
        if (found == bytes.end() || found == bytes.begin()) return false;
        face_at = static_cast<std::size_t>(found - bytes.begin()) - 1;
        return face_at + 32 <= bytes.size();
    };
    const auto render_default_and_strict =
        [&](const model::WindowModel& window,
            const model::ProgramSegment& program,
            common::json::Value& form, common::json::Value& strict) {
            names.run_probe(window, program);
            model::WindowSet set;
            set.windows.push_back(window);
            form = text::render_window_form(set.windows[0], set, 0, program,
                                            names, 0x10000, nullptr, true);
            strict = text::render_window_form(set.windows[0], set, 0, program,
                                              names, 0x10000, nullptr, false);
        };
    const auto font_object = [](const common::json::Value& form) {
        const common::json::Value* child = child_at(form, 0);
        const common::json::Value* props =
            child == nullptr ? nullptr : child->find("属性");
        return props == nullptr ? nullptr : props->find("字体");
    };
    // (1) 标签样本：前导 NUL 字体名（名称解码为空）。
    {
        const model::WindowModel window = make_property_window(
            {{kLabelCode, "标签1", kLabelHex}}, {});
        const model::ProgramSegment program = make_property_program(false);
        common::json::Value form;
        common::json::Value strict;
        render_default_and_strict(window, program, form, strict);
        const common::json::Value* font = font_object(form);
        if (font == nullptr || font->find("名称") == nullptr ||
            font->find("名称")->as_string() != "" ||
            font->find("名称原始") != nullptr) {
            return fail("wpp font: 前导 NUL 字体不应写名称原始");
        }
        // 严格路径：不渲染 `属性/字体`，整块 `扩展数据` 逐字节不变。
        const common::json::Value* strict_child = child_at(strict, 0);
        const common::json::Value* strict_hex =
            strict_child == nullptr ? nullptr : strict_child->find("扩展数据");
        const std::vector<std::uint8_t> original = wpp_hex(kLabelHex);
        if (strict_hex == nullptr || strict_child->find("属性") != nullptr ||
            strict_hex->as_string() !=
                common::format_hex_bytes(original, original.size())) {
            return fail("wpp font: 严格路径扩展数据字节改变");
        }
        // 默认路径 t2e：名称空 → lfFaceName 32B 全 0，其余 60B 字段不变。
        std::vector<std::uint8_t> expected = original;
        std::size_t face_at = 0;
        if (!face_name_at(expected, face_at)) {
            return fail("wpp font: 样本缺少 imSun 字体名");
        }
        std::fill(expected.begin() + face_at, expected.begin() + face_at + 32,
                  0);
        text::FormJsonResult parsed = parse_property_form(form, false);
        if (!parsed.diagnostics.empty()) {
            return fail("wpp font 诊断: " +
                        parsed.diagnostics.front().message);
        }
        if (combined_extension(parsed.windows.windows[0].controls[0]) !=
            expected) {
            return fail("wpp font: 默认路径字体字节不符");
        }
        // 旧 json 兼容：手工写回 `名称原始` 仍精确回写原始 32B。
        common::json::Value* mutable_font = form.find("子控件")
                                                ->items()[0]
                                                .find("属性")
                                                ->find("字体");
        mutable_font->set(
            "名称原始",
            common::json::Value::string(common::format_hex_bytes(
                std::span<const std::uint8_t>(original.data() + face_at, 32),
                32)));
        text::FormJsonResult compat = parse_property_form(form, false);
        if (!compat.diagnostics.empty()) {
            return fail("wpp font 兼容诊断: " +
                        compat.diagnostics.front().message);
        }
        if (combined_extension(compat.windows.windows[0].controls[0]) !=
            original) {
            return fail("wpp font: 旧 json 名称原始未精确回写");
        }
    }
    // (2) NUL 后残留字节：默认路径重建时丢弃残留，严格路径逐字节保留。
    {
        std::vector<std::uint8_t> patched = wpp_hex(kLabelHex);
        std::size_t face_at = 0;
        if (!face_name_at(patched, face_at)) {
            return fail("wpp font: 样本缺少 imSun 字体名");
        }
        patched[face_at + 31] = 0x5A;  // NUL 之后的残留字节
        const model::WindowModel window =
            make_property_window({{kLabelCode, "标签1", ""}}, {});
        model::WindowModel synthetic = window;
        synthetic.controls[0].extension_raw = patched;
        const model::ProgramSegment program = make_property_program(false);
        common::json::Value form;
        common::json::Value strict;
        render_default_and_strict(synthetic, program, form, strict);
        const common::json::Value* font = font_object(form);
        if (font == nullptr || font->find("名称原始") != nullptr) {
            return fail("wpp font: 残留字节字体不应写名称原始");
        }
        const common::json::Value* strict_child = child_at(strict, 0);
        const common::json::Value* strict_hex =
            strict_child == nullptr ? nullptr : strict_child->find("扩展数据");
        if (strict_hex == nullptr ||
            strict_hex->as_string() !=
                common::format_hex_bytes(patched, patched.size())) {
            return fail("wpp font: 严格路径残留字节未保留");
        }
        std::vector<std::uint8_t> expected = patched;
        std::fill(expected.begin() + face_at, expected.begin() + face_at + 32,
                  0);
        text::FormJsonResult parsed = parse_property_form(form, false);
        if (!parsed.diagnostics.empty()) {
            return fail("wpp font 残留诊断: " +
                        parsed.diagnostics.front().message);
        }
        if (combined_extension(parsed.windows.windows[0].controls[0]) !=
            expected) {
            return fail("wpp font: 残留字节字体重建字节不符");
        }
    }
    return {};
}

// ---------- 6. 第三方库缺失：回退 `扩展数据` ----------

Status test_wpp_form_third_party() {
    PropertyFormNames names;
    if (!names.ready || !krnln_available()) return {};
    const std::uint32_t third_code = 0x00020005u;
    const model::WindowModel window =
        make_property_window({{third_code, "透明标签1", kButtonHex}}, {});
    const model::ProgramSegment program = make_property_program(true);
    const common::json::Value form = render_property_form(window, program, names);
    const common::json::Value* child = child_at(form, 0);
    if (child == nullptr) return fail("wpp third: 控件缺失");
    if (child->find("属性") != nullptr) {
        return fail("wpp third: 第三方控件不应输出属性");
    }
    const common::json::Value* hex = child->find("扩展数据");
    if (hex == nullptr || !hex->is_string()) {
        return fail("wpp third: 第三方控件应回退扩展数据");
    }
    const common::json::Value* type = child->find("组件类型");
    if (type == nullptr || type->as_string() != "third:4") {
        return fail("wpp third: 组件类型回退不符");
    }
    text::FormJsonResult parsed = parse_property_form(form, true);
    if (!parsed.diagnostics.empty()) {
        return fail("wpp third 诊断: " +
                    parsed.diagnostics.front().message);
    }
    const model::Control& after = parsed.windows.windows[0].controls[0];
    if (after.type_code != third_code ||
        combined_extension(after) != wpp_hex(kButtonHex)) {
        return fail("wpp third: 第三方控件字节回环失败");
    }
    return {};
}

// ---------- 7. 旧版本块：回退 `扩展数据` 并逐字节回环 ----------

Status test_wpp_form_old_version() {
    PropertyFormNames names;
    if (!names.ready || !krnln_available()) return {};
    const std::vector<std::uint8_t> window_bytes =
        with_version(kMainWindowHex, 1);
    const std::vector<std::uint8_t> label_bytes = with_version(kLabelHex, 1);
    model::WindowModel window =
        make_property_window({{kLabelCode, "标签1", ""}}, window_bytes);
    window.controls[0].extension_raw = label_bytes;
    const model::ProgramSegment program = make_property_program(false);
    const common::json::Value form = render_property_form(window, program, names);
    // 动态探测发现真实块版本与当前默认块不同 → 整条回退 `扩展数据`。
    if (form.find("属性") != nullptr) {
        return fail("wpp old: 旧版本窗口块未回退");
    }
    if (form.find("扩展数据") == nullptr) {
        return fail("wpp old: 窗口扩展数据缺失");
    }
    const common::json::Value* child = child_at(form, 0);
    if (child == nullptr || child->find("属性") != nullptr ||
        child->find("扩展数据") == nullptr) {
        return fail("wpp old: 旧版本控件块未回退扩展数据");
    }
    text::FormJsonResult parsed = parse_property_form(form, false);
    if (!parsed.diagnostics.empty()) {
        return fail("wpp old 诊断: " + parsed.diagnostics.front().message);
    }
    const model::WindowModel& after = parsed.windows.windows[0];
    if (after.self_entry.extension_raw != window_bytes) {
        return fail("wpp old: v1 窗口字节回环失败");
    }
    if (combined_extension(after.controls[0]) != label_bytes) {
        return fail("wpp old: v1 控件字节回环失败");
    }

    // 全默认块：属性全部等于库默认值且块逐字节相同，e2t 写
    // `"属性默认": true`（不写 属性/扩展数据）。
    WindowPropertyProbe default_probe;
    std::vector<ProbeWriteItem> default_items(1);
    default_items[0].lib = "krnln";
    default_items[0].type_code = kButtonCode;
    std::vector<ProbeWriteBlock> default_results;
    std::string default_warning;
    if (!default_probe.write(default_items, default_results,
                             default_warning) ||
        !default_results[0].ok) {
        return fail("wpp old: 默认块获取失败: " + default_warning);
    }
    const model::WindowModel default_window =
        make_property_window({{kButtonCode, "按钮1", ""}}, {});
    model::WindowModel default_model = default_window;
    default_model.controls[0].extension_raw = default_results[0].block;
    const common::json::Value default_form =
        render_property_form(default_model, program, names);
    const common::json::Value* default_child = child_at(default_form, 0);
    const common::json::Value* marker =
        default_child != nullptr ? default_child->find("属性默认") : nullptr;
    if (default_child == nullptr || marker == nullptr ||
        !marker->is_bool() || !marker->as_bool() ||
        default_child->find("属性") != nullptr ||
        default_child->find("扩展数据") != nullptr) {
        return fail("wpp old: 全默认块未写 属性默认");
    }
    return {};
}

// ---------- 8. 容错：未知属性/类型不符/属性版本/非法 hex/字体缺字段 ----------

Status test_wpp_form_negative() {
    if (!krnln_available()) return {};
    const auto parse_button = [](std::string_view property_json) {
        const std::string json =
            std::string(R"({"名称":"窗口1","组件类型":"窗口","子控件":[)") +
            R"({"名称":"按钮1","组件类型":"按钮","属性":)" +
            std::string(property_json) + "}]}";
        text::FormJsonOptions options;
        options.support_libs.push_back("krnln");
        return text::parse_form_json(json, "窗口/窗口1.form.json", options);
    };
    const auto parse_window = [](std::string_view json) {
        text::FormJsonOptions options;
        options.support_libs.push_back("krnln");
        return text::parse_form_json(json, "窗口/窗口1.form.json", options);
    };
    if (!has_diagnostic(parse_button(R"({"不存在的属性":1})"), "未知属性")) {
        return fail("wpp neg: 未知属性未产生诊断");
    }
    if (!has_diagnostic(parse_button(R"({"标题":123})"), "应为文本")) {
        return fail("wpp neg: 文本类型不符未产生诊断");
    }
    if (!has_diagnostic(
            parse_window(
                R"({"名称":"窗口1","组件类型":"窗口","属性":{"边框":6},"属性版本":"abc"})"),
            "属性版本")) {
        return fail("wpp neg: 非法属性版本未产生诊断");
    }
    if (!has_diagnostic(
            parse_window(
                R"({"名称":"窗口1","组件类型":"窗口","属性":{"边框":6},"属性版本":7})"),
            "属性版本")) {
        return fail("wpp neg: 版本不一致未产生诊断");
    }
    if (!has_diagnostic(parse_button(R"({"图片":"ZZ"})"), "非法 hex")) {
        return fail("wpp neg: 非法 hex 未产生诊断");
    }
    if (!has_diagnostic(parse_button(R"({"字体":{"高度":0}})"),
                        "字体对象缺少字段")) {
        return fail("wpp neg: 字体缺字段未产生诊断");
    }
    return {};
}

// ---------- 9. 组合框 列表项目/项目数值：数组结构化、回退与诊断 ----------

Status test_wpp_form_list_values() {
    // 白名单只认 krnln + 属性名 + UD1024。
    if (text::classify_form_list_property("krnln", "列表项目", 1024) !=
            text::FormListProperty::kListItems ||
        text::classify_form_list_property("krnln", "项目数值", 1024) !=
            text::FormListProperty::kItemValues ||
        text::classify_form_list_property("eGrid", "列表项目", 1024) !=
            text::FormListProperty::kNone ||
        text::classify_form_list_property("krnln", "表头", 1024) !=
            text::FormListProperty::kNone ||
        text::classify_form_list_property("krnln", "列表项目", 1009) !=
            text::FormListProperty::kNone) {
        return fail("wpp list: 白名单判定不符");
    }
    constexpr std::string_view kListItemsHex =
        "030008000000CAD5B7A2BBF5C8CB0C000000C9FAB2FACFFACADBB5A5CEBB"
        "08000000C9EAB1A8B5A5CEBB";
    constexpr std::string_view kItemValuesHex = "030000000200000003000000";
    const std::vector<std::uint8_t> list_bytes = wpp_hex(kListItemsHex);
    const std::vector<std::uint8_t> value_bytes = wpp_hex(kItemValuesHex);
    std::string error;
    // 字节 → 数组。
    common::json::Value list_json;
    if (!text::list_items_bytes_to_json(list_bytes, list_json, error) ||
        !list_json.is_array() || list_json.items().size() != 3 ||
        list_json.items()[0].as_string() != "收发货人" ||
        list_json.items()[1].as_string() != "生产销售单位" ||
        list_json.items()[2].as_string() != "申报单位") {
        return fail("wpp list: 列表项目解码不符: " + error);
    }
    common::json::Value value_json;
    if (!text::item_values_bytes_to_json(value_bytes, value_json, error) ||
        !value_json.is_array() || value_json.items().size() != 3 ||
        value_json.items()[0].as_int64(-1) != 3 ||
        value_json.items()[1].as_int64(-1) != 2 ||
        value_json.items()[2].as_int64(-1) != 3) {
        return fail("wpp list: 项目数值解码不符: " + error);
    }
    // 数组 → 字节（逐字节回环）。
    std::vector<std::uint8_t> encoded;
    if (!text::list_items_json_to_bytes(list_json, encoded, error) ||
        encoded != list_bytes) {
        return fail("wpp list: 列表项目重编码不符: " + error);
    }
    if (!text::item_values_json_to_bytes(value_json, encoded, error) ||
        encoded != value_bytes) {
        return fail("wpp list: 项目数值重编码不符: " + error);
    }
    // 解码失败 → 调用方回退 hex。
    const auto list_bytes_bad = [](std::string_view hex) {
        std::string reason;
        common::json::Value json;
        return !text::list_items_bytes_to_json(wpp_hex(hex), json, reason);
    };
    if (!list_bytes_bad("FFFF") ||              // 0xFFFF 逃逸
        !list_bytes_bad("010000000000") ||      // 空项
        !list_bytes_bad("0100020000004100") ||  // 内嵌 NUL
        !list_bytes_bad("010001000000FF") ||    // 非法 GBK
        !list_bytes_bad("0000FF")) {            // 尾部未消费
        return fail("wpp list: 列表项目异常字节未回退");
    }
    {
        std::string reason;
        common::json::Value json;
        if (text::item_values_bytes_to_json(wpp_hex("010203"), json, reason)) {
            return fail("wpp list: 项目数值非 4 倍数未回退");
        }
    }
    // 编码拒绝：类型错误/空项/内嵌 NUL/数值越界或非整数。
    const auto reject_list = [&](const common::json::Value& value) {
        std::string reason;
        std::vector<std::uint8_t> bytes;
        return !text::list_items_json_to_bytes(value, bytes, reason);
    };
    {
        // 空数组合法：编码为 u16 项数 0。
        std::vector<std::uint8_t> empty_bytes;
        if (!text::list_items_json_to_bytes(common::json::Value::array(),
                                            empty_bytes, error) ||
            empty_bytes != wpp_hex("0000")) {
            return fail("wpp list: 空列表编码不符");
        }
        common::json::Value with_nul = common::json::Value::array();
        with_nul.push(common::json::Value::string(std::string("A\0B", 3)));
        common::json::Value mixed = common::json::Value::array();
        mixed.push(common::json::Value::string("A"));
        mixed.push(common::json::Value::integer(1));
        common::json::Value empty_item = common::json::Value::array();
        empty_item.push(common::json::Value::string(""));
        if (!reject_list(common::json::Value::integer(1)) ||
            !reject_list(empty_item) || !reject_list(with_nul) ||
            !reject_list(mixed)) {
            return fail("wpp list: 列表项目非法数组未拒绝");
        }
    }
    {
        common::json::Value too_large = common::json::Value::array();
        too_large.push(common::json::Value::integer(4294967296LL));
        common::json::Value negative = common::json::Value::array();
        negative.push(common::json::Value::integer(-1));
        common::json::Value text_item = common::json::Value::array();
        text_item.push(common::json::Value::string("3"));
        const auto reject_values = [](const common::json::Value& value) {
            std::string reason;
            std::vector<std::uint8_t> bytes;
            return !text::item_values_json_to_bytes(value, bytes, reason);
        };
        if (!reject_values(common::json::Value::integer(1)) ||
            !reject_values(too_large) || !reject_values(negative) ||
            !reject_values(text_item)) {
            return fail("wpp list: 项目数值非法数组未拒绝");
        }
    }
    if (!krnln_available()) return {};

    // e2t：非法 GBK 项只让该属性回退 hex，其余属性仍结构化。
    {
        std::vector<std::uint8_t> patched = wpp_hex(kComboBoxHex);
        const std::vector<std::uint8_t> needle = wpp_hex("CAD5B7A2BBF5C8CB");
        const auto found = std::search(patched.begin(), patched.end(),
                                       needle.begin(), needle.end());
        if (found == patched.end()) {
            return fail("wpp list: 组合框样本缺少列表首项");
        }
        *found = 0xFF;  // 非法 GBK 首字节
        const model::WindowModel window =
            make_property_window({{kComboBoxCode, "组合框1", ""}}, {});
        model::WindowModel synthetic = window;
        synthetic.controls[0].extension_raw = patched;
        const model::ProgramSegment program = make_property_program(false);
        PropertyFormNames names;
        if (!names.ready) return fail("wpp list: krnln 元数据不可用");
        const common::json::Value form =
            render_property_form(synthetic, program, names);
        const common::json::Value* child = child_at(form, 0);
        const common::json::Value* props =
            child == nullptr ? nullptr : child->find("属性");
        if (props == nullptr) {
            return fail("wpp list: 单项回退不应拖累整条属性块");
        }
        const common::json::Value* list = props->find("列表项目");
        if (list == nullptr || !list->is_string() ||
            list->as_string().rfind("0300", 0) != 0) {
            return fail("wpp list: 非法 GBK 列表项目未回退 hex");
        }
        const common::json::Value* values = props->find("项目数值");
        if (values == nullptr || !values->is_array()) {
            return fail("wpp list: 非法列表项影响了项目数值结构化");
        }
    }

    // 数组 → t2e → 字节回环；非法数组诊断但不写坏块。
    {
        const model::WindowModel window =
            make_property_window({{kComboBoxCode, "组合框1", kComboBoxHex}},
                                 {});
        const model::ProgramSegment program = make_property_program(false);
        PropertyFormNames names;
        if (!names.ready) return fail("wpp list: krnln 元数据不可用");
        const common::json::Value form =
            render_property_form(window, program, names);
        text::FormJsonResult parsed = parse_property_form(form, false);
        if (!parsed.diagnostics.empty()) {
            return fail("wpp list 回环诊断: " +
                        parsed.diagnostics.front().message);
        }
        if (combined_extension(parsed.windows.windows[0].controls[0]) !=
            wpp_hex(kComboBoxHex)) {
            return fail("wpp list: 数组回环字节不一致");
        }
        const auto props_of = [](common::json::Value& value) {
            return value.find("子控件")->items()[0].find("属性");
        };
        // 非法列表项：诊断并忽略，结果等同默认空列表。
        common::json::Value bad = form;
        common::json::Value bad_list = common::json::Value::array();
        bad_list.push(common::json::Value::string(""));
        bad_list.push(common::json::Value::integer(5));
        props_of(bad)->set("列表项目", std::move(bad_list));
        text::FormJsonResult bad_result = parse_property_form(bad, false);
        if (!has_diagnostic(bad_result, "列表项目")) {
            return fail("wpp list: 非法数组未产生诊断");
        }
        common::json::Value base = form;
        props_of(base)->set("列表项目",
                            common::json::Value::string("0000"));
        text::FormJsonResult base_result = parse_property_form(base, false);
        if (!base_result.diagnostics.empty() ||
            combined_extension(bad_result.windows.windows[0].controls[0]) !=
                combined_extension(base_result.windows.windows[0]
                                       .controls[0])) {
            return fail("wpp list: 非法列表数组写坏了属性块");
        }
        // 项目数值越界：同样诊断并忽略（等同默认空字节集）。
        common::json::Value bad_values = form;
        common::json::Value negative = common::json::Value::array();
        negative.push(common::json::Value::integer(-1));
        props_of(bad_values)->set("项目数值", std::move(negative));
        text::FormJsonResult bad_values_result =
            parse_property_form(bad_values, false);
        if (!has_diagnostic(bad_values_result, "项目数值")) {
            return fail("wpp list: 项目数值越界未产生诊断");
        }
        common::json::Value values_base = form;
        props_of(values_base)->set("项目数值",
                                   common::json::Value::string(""));
        text::FormJsonResult values_base_result =
            parse_property_form(values_base, false);
        if (!values_base_result.diagnostics.empty() ||
            combined_extension(bad_values_result.windows.windows[0]
                                   .controls[0]) !=
                combined_extension(values_base_result.windows.windows[0]
                                       .controls[0])) {
            return fail("wpp list: 非法项目数值写坏了属性块");
        }
    }
    return {};
}

// ---------- 全默认属性块：e2t 写 `属性默认`，t2e 空 base 写回 ----------

// 分组框全部属性等于库默认值时，e2t 写 `"属性默认": true`（不写
// `属性`/`扩展数据`）；t2e 以空 base、无更新重建默认块，逐字节回环。
// 非默认组合框不得被标记。
Status test_wpp_form_default_marker() {
    PropertyFormNames names;
    if (!names.ready || !krnln_available()) return {};
    // 与 t2e `属性默认` 同一路径：空 base、无更新 → 默认块。
    auto default_bytes = window::probe_write("krnln", kGroupBoxCode, {}, {});
    if (!default_bytes.ok()) return {};  // 环境不支持时跳过
    if (default_bytes.value().empty()) {
        return fail("wpp default: 分组框默认块为空");
    }
    const std::string default_hex = common::format_hex_bytes(
        default_bytes.value(), default_bytes.value().size());
    const model::WindowModel window = make_property_window(
        {{kGroupBoxCode, "分组框1", default_hex},
         {kComboBoxCode, "组合框1", kComboBoxHex}},
        {});
    const model::ProgramSegment program = make_property_program(false);
    const common::json::Value form =
        render_property_form(window, program, names);
    const common::json::Value* children = form.find("子控件");
    if (children == nullptr || children->items().size() != 2) {
        return fail("wpp default: 子控件数量不符");
    }
    const common::json::Value& group = children->items()[0];
    const common::json::Value* marker = group.find("属性默认");
    if (marker == nullptr || !marker->is_bool() || !marker->as_bool()) {
        return fail("wpp default: 全默认分组框缺少 属性默认=true");
    }
    if (group.find("属性") != nullptr || group.find("扩展数据") != nullptr) {
        return fail("wpp default: 属性默认 同时输出了 属性/扩展数据");
    }
    const common::json::Value& combo = children->items()[1];
    if (combo.find("属性默认") != nullptr) {
        return fail("wpp default: 非默认组合框被错误标记 属性默认");
    }
    if (combo.find("属性") == nullptr) {
        return fail("wpp default: 非默认组合框缺少 属性");
    }
    text::FormJsonResult parsed = parse_property_form(form, false);
    if (!parsed.diagnostics.empty()) {
        return fail("wpp default 诊断: " + parsed.diagnostics.front().path +
                    ": " + parsed.diagnostics.front().message);
    }
    const model::WindowModel& after = parsed.windows.windows[0];
    if (after.controls.size() != 2) {
        return fail("wpp default: 回环控件数量不符");
    }
    if (combined_extension(after.controls[0]) != default_bytes.value()) {
        return fail("wpp default: 属性默认 回环字节与默认块不一致");
    }
    return {};
}

// ---------- check 诊断 + t2e 事件绑定错误 ----------
//
// A：check <txt dir> 把 form.json 属性/事件诊断并入 errors/warnings，
//    未知属性/类型不符是 warning，事件方法不存在是 error。
// B：t2e 遇到无法解析的事件方法必须失败，且不写出 method_tag=0 的坏 .e
//   （已有目标文件保持原状）。属性错误仍按容错 warning 继续产出。
Status test_wpp_form_check_event_diagnostics() {
    if (!krnln_available()) return {};
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("form_check: cannot create temp dir");
    }
    const auto project_dir = [&](std::string_view name) {
        return common::path_join(directory, std::string(name));
    };
    const std::string base_form = R"JSON({
    "组件类型": "窗口",
    "高度": 300,
    "宽度": 400,
    "左边": 100,
    "顶边": 100,
    "名称": "窗口1",
    "类名": "窗口程序集_窗口1",
    "事件": {},
    "子控件": [
        {
            "组件类型": "按钮",
            "高度": 30,
            "宽度": 80,
            "左边": 20,
            "顶边": 20,
            "名称": "按钮1",
            "事件": {},
            "属性": %PROPERTIES%,
            "子控件": []
        }
    ]
})JSON";
    const std::string window_code =
        ".子程序 _窗口1_创建完毕\n"
        "    返回 ()\n";
    const std::string startup_code = "    载入 (窗口1, , 假)\n";

    // 1) 属性错误：check 报 warning 但 ok=true；t2e 容错产出。
    const std::string property_json =
        R"({"标题x": "点我", "横向对齐方式": "文本"})";
    std::string property_form = base_form;
    property_form.replace(property_form.find("%PROPERTIES%"),
                          std::strlen("%PROPERTIES%"), property_json);
    const std::string property_project = project_dir("property");
    if (auto status = w24_write_project(property_project, property_form,
                                        window_code, startup_code);
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const CliResult check_text =
        run_cli({"check", property_project});
    if (check_text.code != 0) {
        remove_directory_tree(directory);
        return fail("form_check: 属性错误 check rc=" +
                    std::to_string(check_text.code) + " err=" + check_text.err);
    }
    if (check_text.out.find("errors=0") == std::string::npos ||
        check_text.out.find("warnings=2") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("form_check: 属性错误 check 计数不对: " + check_text.out);
    }
    if (check_text.out.find("未知属性 “标题x”") == std::string::npos ||
        check_text.out.find("应为整数，实际为文本，已忽略") ==
            std::string::npos ||
        check_text.out.find("子控件[0].属性.标题x") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("form_check: 属性错误 check 文案/路径不对: " +
                    check_text.out);
    }
    const CliResult check_text_json =
        run_cli({"check", property_project, "--json"});
    if (check_text_json.code != 0) {
        remove_directory_tree(directory);
        return fail("form_check: 属性错误 check --json rc=" +
                    std::to_string(check_text_json.code) + " err=" +
                    check_text_json.err);
    }
    auto parsed = common::json::parse(check_text_json.out);
    if (!parsed.ok()) {
        remove_directory_tree(directory);
        return fail("form_check: check --json 不是 JSON: " +
                    check_text_json.out);
    }
    {
        const common::json::Value& root = parsed.value();
        const auto* ok = root.find("ok");
        const auto* errors = root.find("errors");
        const auto* warnings = root.find("warnings");
        const auto* diagnostics = root.find("diagnostics");
        if (ok == nullptr || !ok->as_bool() || errors == nullptr ||
            errors->as_int64(-1) != 0 || warnings == nullptr ||
            warnings->as_int64(-1) != 2 || diagnostics == nullptr ||
            !diagnostics->is_array() || diagnostics->items().size() != 2) {
            remove_directory_tree(directory);
            return fail("form_check: check --json 属性诊断字段不对");
        }
        bool saw_unknown = false;
        bool saw_type = false;
        for (const common::json::Value& item : diagnostics->items()) {
            const auto* code = item.find("code");
            const auto* severity = item.find("severity");
            const auto* file = item.find("file");
            const auto* path = item.find("path");
            const auto* message = item.find("message");
            if (code == nullptr || severity == nullptr || file == nullptr ||
                path == nullptr || message == nullptr) {
                remove_directory_tree(directory);
                return fail("form_check: --json 诊断缺 file/path/severity");
            }
            if (severity->as_string() != "warning" ||
                file->as_string() != "窗口/窗口1.form.json") {
                remove_directory_tree(directory);
                return fail("form_check: --json 属性诊断严重度/文件不对");
            }
            if (path->as_string() == "子控件[0].属性.标题x" &&
                message->as_string().find("未知属性") != std::string::npos) {
                saw_unknown = true;
            }
            if (path->as_string() == "子控件[0].属性.横向对齐方式" &&
                message->as_string().find("实际为文本") !=
                    std::string::npos) {
                saw_type = true;
            }
        }
        if (!saw_unknown || !saw_type) {
            remove_directory_tree(directory);
            return fail("form_check: --json 缺少未知属性/类型不符诊断");
        }
    }
    const std::string property_e = common::path_join(directory, "property.e");
    const CliResult property_t2e =
        run_cli({"t2e", property_project, property_e});
    if (property_t2e.code != 0 || !common::path_exists(property_e) ||
        property_t2e.err.find("未知属性") == std::string::npos ||
        property_t2e.err.find("已忽略") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("form_check: 属性错误 t2e 应容错产出并 warning: rc=" +
                    std::to_string(property_t2e.code) + " err=" +
                    property_t2e.err);
    }

    // 2) 事件方法不存在：check 报 error；t2e 失败且不写/不覆盖目标 .e。
    std::string event_form = base_form;
    event_form.replace(event_form.find("%PROPERTIES%"),
                       std::strlen("%PROPERTIES%"), "{}");
    // 按钮条目（不是窗口根）的事件占位：`"事件": {},` 紧跟 `"属性"`。
    const std::string event_placeholder =
        "\"事件\": {},\n            \"属性\": {}";
    const std::string event_marker =
        "\"事件\": {\"被单击\": \"_不存在的_方法\"},\n            \"属性\": {}";
    const std::size_t event_at = event_form.find(event_placeholder);
    if (event_at == std::string::npos) {
        remove_directory_tree(directory);
        return fail("form_check: 测试表单缺少事件占位");
    }
    event_form.replace(event_at, event_placeholder.size(), event_marker);
    const std::string event_project = project_dir("event");
    if (auto status = w24_write_project(event_project, event_form, window_code,
                                        startup_code);
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const CliResult event_check = run_cli({"check", event_project});
    if (event_check.code != 1 || event_check.out.find("errors=1") ==
                                     std::string::npos ||
        event_check.out.find("warnings=0") == std::string::npos ||
        event_check.out.find("事件方法 “_不存在的_方法” 不存在") ==
            std::string::npos ||
        event_check.out.find("窗口程序集 “窗口程序集_窗口1”") ==
            std::string::npos ||
        event_check.out.find("子控件[0].事件.被单击") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("form_check: 事件错误 check 不符合预期: rc=" +
                    std::to_string(event_check.code) + " out=" +
                    event_check.out + " err=" + event_check.err);
    }
    const CliResult event_check_json =
        run_cli({"check", event_project, "--json"});
    if (event_check_json.code != 1) {
        remove_directory_tree(directory);
        return fail("form_check: 事件错误 check --json rc=" +
                    std::to_string(event_check_json.code));
    }
    auto event_parsed = common::json::parse(event_check_json.out);
    if (!event_parsed.ok()) {
        remove_directory_tree(directory);
        return fail("form_check: 事件 check --json 不是 JSON");
    }
    {
        const common::json::Value& root = event_parsed.value();
        const auto* ok = root.find("ok");
        const auto* errors = root.find("errors");
        const auto* warnings = root.find("warnings");
        const auto* diagnostics = root.find("diagnostics");
        if (ok == nullptr || ok->as_bool() || errors == nullptr ||
            errors->as_int64(-1) != 1 || warnings == nullptr ||
            warnings->as_int64(-1) != 0 || diagnostics == nullptr ||
            diagnostics->items().empty()) {
            remove_directory_tree(directory);
            return fail("form_check: 事件 --json ok/errors/warnings 不对");
        }
        bool saw_event = false;
        for (const common::json::Value& item : diagnostics->items()) {
            const auto* code = item.find("code");
            const auto* severity = item.find("severity");
            const auto* path = item.find("path");
            const auto* message = item.find("message");
            if (code == nullptr || severity == nullptr || path == nullptr ||
                message == nullptr) {
                remove_directory_tree(directory);
                return fail("form_check: 事件 --json 诊断字段不完整");
            }
            if (code->as_string() == "FORM_EVENT_METHOD" &&
                severity->as_string() == "error" &&
                path->as_string() == "子控件[0].事件.被单击" &&
                message->as_string().find("不存在") != std::string::npos) {
                saw_event = true;
            }
        }
        if (!saw_event) {
            remove_directory_tree(directory);
            return fail("form_check: 事件 --json 缺少 FORM_EVENT_METHOD error");
        }
    }
    const std::string event_e = common::path_join(directory, "event.e");
    const std::vector<std::uint8_t> sentinel = {'K', 'E', 'E', 'P'};
    if (auto status = common::write_all(event_e, sentinel); !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const CliResult event_t2e = run_cli({"t2e", event_project, event_e});
    if (event_t2e.code != 3) {
        remove_directory_tree(directory);
        return fail("form_check: 事件错误 t2e rc=" +
                    std::to_string(event_t2e.code) + " err=" + event_t2e.err);
    }
    if (event_t2e.err.find("事件方法 “_不存在的_方法” 不存在") ==
            std::string::npos ||
        event_t2e.err.find("子控件[0].事件.被单击") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("form_check: 事件错误 t2e 文案/路径不对: " +
                    event_t2e.err);
    }
    auto untouched = common::read_all(event_e);
    if (!untouched.ok() || untouched.value() != sentinel) {
        remove_directory_tree(directory);
        return fail("form_check: t2e 失败后覆盖了已有目标 .e");
    }
    const std::string absent_e = common::path_join(directory, "absent.e");
    const CliResult absent_t2e = run_cli({"t2e", event_project, absent_e});
    if (absent_t2e.code != 3 || common::path_exists(absent_e)) {
        remove_directory_tree(directory);
        return fail("form_check: 事件错误 t2e 仍产出了目标 .e");
    }

    remove_directory_tree(directory);
    return {};
}

// ---------- P0：check --json 早期失败合法 JSON；exe 不降级 form 致命错误 ----------
//
// 1) 输入不存在：check --json 仍输出 ecxx-check/1（ok=false，
//    diagnostics[].code=INPUT_NOT_FOUND），stdout 可解析、rc=3。
// 2) 图片引用缺文件：code=RESOURCE_IMAGE_MISSING，rc=3。
// 3) 未知组件类型 / 基本属性类型不符：check rc=1（FORM_JSON error）、
//    t2e/exe rc=3 且不产出；正常工程 exe 仍 rc=0。
Status test_cli_p0_check_json_and_exe_form() {
    if (!krnln_available()) return {};
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("p0_json: cannot create temp dir");
    const auto has_code = [](const common::json::Value& root,
                             std::string_view code) {
        const common::json::Value* diagnostics = root.find("diagnostics");
        if (diagnostics == nullptr || !diagnostics->is_array()) return false;
        for (const common::json::Value& item : diagnostics->items()) {
            const common::json::Value* value = item.find("code");
            if (value != nullptr && value->as_string() == code) return true;
        }
        return false;
    };
    const auto parse_envelope = [&](const CliResult& result,
                                    const char* label,
                                    common::json::Value& root) -> Status {
        if (result.out.empty()) {
            return fail(std::string("p0_json ") + label +
                        ": stdout 为空, rc=" + std::to_string(result.code) +
                        " err=" + result.err);
        }
        auto parsed = common::json::parse(result.out);
        if (!parsed.ok()) {
            return fail(std::string("p0_json ") + label +
                        ": stdout 不是单个 JSON 对象: " + result.out);
        }
        root = parsed.take();
        const common::json::Value* schema = root.find("schema");
        const common::json::Value* ok = root.find("ok");
        if (schema == nullptr || schema->as_string() != "ecxx-check/1") {
            return fail(std::string("p0_json ") + label + ": schema 不符");
        }
        if (ok == nullptr || ok->as_bool()) {
            return fail(std::string("p0_json ") + label + ": ok 应为 false");
        }
        return {};
    };

    // 1) 输入不存在。
    const std::string missing = common::path_join(directory, "p0_missing");
    {
        const CliResult result = run_cli({"check", missing, "--json"});
        if (result.code != 3) {
            remove_directory_tree(directory);
            return fail("p0_json missing: rc=" + std::to_string(result.code) +
                        " err=" + result.err);
        }
        common::json::Value root;
        if (auto status = parse_envelope(result, "missing", root);
            !status.ok()) {
            remove_directory_tree(directory);
            return status;
        }
        if (!has_code(root, "INPUT_NOT_FOUND")) {
            remove_directory_tree(directory);
            return fail("p0_json missing: 缺少 INPUT_NOT_FOUND: " + result.out);
        }
    }

    // 2) 图片引用缺文件。
    const std::string image_form = R"JSON({
    "组件类型": "窗口",
    "高度": 300,
    "宽度": 400,
    "左边": 100,
    "顶边": 100,
    "名称": "窗口1",
    "类名": "窗口程序集_窗口1",
    "事件": {},
    "子控件": [
        {
            "组件类型": "图片框",
            "高度": 40,
            "宽度": 40,
            "左边": 20,
            "顶边": 20,
            "名称": "图片框1",
            "事件": {},
            "属性": {"图片": "@img_deadbeefdeadbeef"},
            "子控件": []
        }
    ]
})JSON";
    const std::string window_code =
        ".子程序 _窗口1_创建完毕\n"
        "    返回 ()\n";
    const std::string startup_code = "    载入 (窗口1, , 假)\n";
    const std::string image_project = common::path_join(directory, "image");
    if (auto status = w24_write_project(image_project, image_form,
                                        window_code, startup_code);
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    {
        const CliResult result =
            run_cli({"check", image_project, "--json"});
        if (result.code != 3) {
            remove_directory_tree(directory);
            return fail("p0_json image: rc=" + std::to_string(result.code) +
                        " err=" + result.err);
        }
        common::json::Value root;
        if (auto status = parse_envelope(result, "image", root);
            !status.ok()) {
            remove_directory_tree(directory);
            return status;
        }
        if (!has_code(root, "RESOURCE_IMAGE_MISSING")) {
            remove_directory_tree(directory);
            return fail("p0_json image: 缺少 RESOURCE_IMAGE_MISSING: " +
                        result.out);
        }
    }

    // 3) 未知组件类型 + 基本属性类型不符：check rc=1；t2e/exe 拒绝产出。
    const std::string bad_form = R"JSON({
    "组件类型": "窗口",
    "高度": 300,
    "宽度": 400,
    "左边": 100,
    "顶边": 100,
    "名称": "窗口1",
    "类名": "窗口程序集_窗口1",
    "事件": {},
    "子控件": [
        {
            "组件类型": "不存在的控件",
            "高度": 30,
            "宽度": 80,
            "左边": 20,
            "顶边": 20,
            "名称": "坏控件1",
            "事件": {},
            "子控件": []
        },
        {
            "组件类型": "按钮",
            "高度": 30,
            "宽度": 80,
            "左边": "不是数字",
            "顶边": 60,
            "名称": "按钮1",
            "事件": {},
            "属性": {},
            "子控件": []
        }
    ]
})JSON";
    const std::string bad_project = common::path_join(directory, "bad");
    if (auto status = w24_write_project(bad_project, bad_form, window_code,
                                        startup_code);
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    {
        const CliResult result = run_cli({"check", bad_project, "--json"});
        if (result.code != 1) {
            remove_directory_tree(directory);
            return fail("p0_json bad check: rc=" +
                        std::to_string(result.code) + " err=" + result.err);
        }
        common::json::Value root;
        if (!result.out.empty()) {
            auto parsed = common::json::parse(result.out);
            if (!parsed.ok()) {
                remove_directory_tree(directory);
                return fail("p0_json bad check: stdout 不是 JSON: " +
                            result.out);
            }
            root = parsed.take();
        }
        if (!has_code(root, "FORM_JSON")) {
            remove_directory_tree(directory);
            return fail("p0_json bad check: 缺少 FORM_JSON error: " +
                        result.out);
        }
    }
    {
        const std::string bad_e = common::path_join(directory, "bad.e");
        const CliResult result = run_cli({"t2e", bad_project, bad_e});
        if (result.code != 3 || common::path_exists(bad_e)) {
            remove_directory_tree(directory);
            return fail("p0_json bad t2e: rc=" + std::to_string(result.code) +
                        " exists=" + (common::path_exists(bad_e) ? "yes" :
                                                                   "no") +
                        " err=" + result.err);
        }
    }
    {
        const std::string bad_exe = common::path_join(directory, "bad.exe");
        const CliResult result =
            run_cli({"exe", "--dynamic", bad_project, bad_exe});
        if (result.code != 3 || common::path_exists(bad_exe)) {
            remove_directory_tree(directory);
            return fail("p0_json bad exe: rc=" +
                        std::to_string(result.code) + " exists=" +
                        (common::path_exists(bad_exe) ? "yes" : "no") +
                        " err=" + result.err);
        }
        if (result.err.find("form 错误") == std::string::npos ||
            result.err.find("未知组件类型") == std::string::npos) {
            remove_directory_tree(directory);
            return fail("p0_json bad exe: 诊断文案缺失: " + result.err);
        }
    }

    // 4) 正常工程 exe 仍 rc=0。
    const std::string ok_form = R"JSON({
    "组件类型": "窗口",
    "高度": 300,
    "宽度": 400,
    "左边": 100,
    "顶边": 100,
    "名称": "窗口1",
    "类名": "窗口程序集_窗口1",
    "事件": {},
    "子控件": [
        {
            "组件类型": "按钮",
            "高度": 30,
            "宽度": 80,
            "左边": 20,
            "顶边": 20,
            "名称": "按钮1",
            "事件": {},
            "属性": {},
            "子控件": []
        }
    ]
})JSON";
    const std::string ok_project = common::path_join(directory, "ok");
    if (auto status = w24_write_project(ok_project, ok_form, window_code,
                                        startup_code);
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    {
        const std::string ok_exe = common::path_join(directory, "ok.exe");
        const CliResult result =
            run_cli({"exe", "--dynamic", ok_project, ok_exe});
        if (result.code != 0 || !common::path_exists(ok_exe)) {
            remove_directory_tree(directory);
            return fail("p0_json ok exe: rc=" +
                        std::to_string(result.code) + " exists=" +
                        (common::path_exists(ok_exe) ? "yes" : "no") +
                        " err=" + result.err);
        }
    }

    remove_directory_tree(directory);
    return {};
}

// ---------- form.json 未知键诊断 + 基本属性提示 ----------
//
// 1) 顶层写专属属性（标题）→ warning 且引导放入 `属性`；
// 2) `属性` 里写基本属性（左边/可视）→ warning 且给出中文顶层键；
// 3) 未知键只 warning，不阻塞 check（rc=0）。
Status test_form_json_unknown_keys() {
    if (!krnln_available()) return {};
    const std::string json = R"JSON({
    "组件类型": "窗口",
    "名称": "窗口1",
    "类名": "窗口程序集_窗口1",
    "标题": "我的窗口",
    "无意义字段": 1,
    "事件": {},
    "子控件": [
        {
            "组件类型": "按钮",
            "名称": "按钮1",
            "标题": "点我",
            "属性": {"左边": 10, "可视": true},
            "事件": {},
            "子控件": []
        }
    ]
})JSON";
    text::FormJsonOptions options;
    options.support_libs.push_back("krnln");
    const text::FormJsonResult result =
        text::parse_form_json(json, "窗口/窗口1.form.json", options);
    if (result.failed_files != 0) {
        return fail("form_unknown: 文件不应解析失败");
    }
    const auto has = [&result](std::string_view path, std::string_view needle) {
        for (const text::FormJsonDiagnostic& diagnostic :
             result.diagnostics) {
            if (diagnostic.path == path &&
                diagnostic.message.find(needle) != std::string::npos) {
                return true;
            }
        }
        return false;
    };
    const auto all_warnings = std::all_of(
        result.diagnostics.begin(), result.diagnostics.end(),
        [](const text::FormJsonDiagnostic& diagnostic) {
            return !diagnostic.fatal;
        });
    if (!all_warnings) {
        return fail("form_unknown: 未知键诊断不应为 fatal");
    }
    if (!has("标题", "是窗口属性，请放入 `属性` 对象")) {
        return fail("form_unknown: 窗口根 标题 缺少 `属性` 引导");
    }
    if (!has("子控件[0].标题", "是控件属性，请放入 `属性` 对象")) {
        return fail("form_unknown: 控件 标题 缺少 `属性` 引导");
    }
    if (!has("无意义字段", "未知字段")) {
        return fail("form_unknown: 未知字段未产生 warning");
    }
    if (!has("子控件[0].属性.左边",
             "属性 “左边” 是基本属性，请改用顶层键 “左边” 设置")) {
        return fail("form_unknown: 基本属性 左边 文案不对");
    }
    if (!has("子控件[0].属性.可视",
             "属性 “可视” 是基本属性，请改用顶层键 “可视” 设置")) {
        return fail("form_unknown: 基本属性 可视 文案不对");
    }

    // check 容错：未知键/基本属性误放都只 warning，rc=0。
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("form_unknown: 无法创建临时目录");
    const std::string project = common::path_join(directory, "unknown");
    const std::string window_code =
        ".子程序 _窗口1_创建完毕\n"
        "    返回 ()\n";
    const std::string startup_code = "    载入 (窗口1, , 假)\n";
    if (auto status =
            w24_write_project(project, json, window_code, startup_code);
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const CliResult check = run_cli({"check", project});
    if (check.code != 0 || check.out.find("errors=0") == std::string::npos ||
        check.out.find("warnings=5") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("form_unknown: check rc/计数不对 rc=" +
                    std::to_string(check.code) + " out=" + check.out);
    }
    for (const std::string_view needle :
         {"[标题]", "是窗口属性，请放入 `属性` 对象",
          "[子控件[0].标题]", "是控件属性，请放入 `属性` 对象",
          "[子控件[0].属性.左边]", "请改用顶层键 “左边” 设置"}) {
        if (check.out.find(needle) == std::string::npos) {
            remove_directory_tree(directory);
            return fail("form_unknown: check 输出缺少 " +
                        std::string(needle) + ": " + check.out);
        }
    }
    remove_directory_tree(directory);
    return {};
}

// ---------- P0：窗口图片外置到 `资源/窗口资源/` ----------
//
// docs/reference/form-image-externalization.md §7.2 的关键 6 用例：
//   wimg_e2t_single_roundtrip / wimg_dedup / wimg_manual_edit /
//   wimg_missing_rc3 / wimg_legacy_hex / wimg_reserved_dir_no_orphan

constexpr std::string_view kWindowImagePrefix = "资源/窗口资源/";

const text::TextFile* wimg_find_file(const text::TextProject& project,
                                     std::string_view path) {
    for (const text::TextFile& file : project.files) {
        if (file.path == path) return &file;
    }
    return nullptr;
}

std::string wimg_basename(std::string_view path) {
    const std::size_t slash = path.find_last_of('/');
    return std::string(slash == std::string_view::npos
                           ? path
                           : path.substr(slash + 1));
}

std::string wimg_stem(std::string_view name) {
    const std::size_t dot = name.find_last_of('.');
    return std::string(dot == std::string_view::npos ? name
                                                     : name.substr(0, dot));
}

Status wimg_write_files(const std::string& directory,
                        const text::TextProject& project) {
    for (const text::TextFile& file : project.files) {
        const std::string path = common::path_join(directory, file.path);
        auto wide = common::utf8_to_wide(common::parent_path(path));
        if (!wide.ok()) return fail("wimg: 路径非法: " + path);
        std::error_code error;
        std::filesystem::create_directories(
            std::filesystem::path(wide.value()), error);
        if (error) return fail("wimg: 创建目录失败: " + path);
        if (auto status = common::write_all(path, file.bytes); !status.ok()) {
            return fail("wimg: 写文件失败: " + path + ": " +
                        status.to_string());
        }
    }
    return {};
}

Status wimg_emit_project(const model::WindowSet& set,
                         text::TextProject& out) {
    ast::Program program;
    model::ProgramSegment program_model = make_property_program(false);
    model::ResourceSegment resources;
    text::EmitTxtOptions options;
    options.windows = &set;
    options.source_size = 0x10000;
    auto emitted = text::emit_txt(program, program_model, resources, options);
    if (!emitted.ok()) {
        return fail("wimg: emit_txt 失败: " + emitted.status().to_string());
    }
    out = emitted.take();
    return {};
}

// 从 e2t 产物中取唯一图片文件（path/id/扩展名/字节）。
struct WimgImage {
    const text::TextFile* file = nullptr;
    std::string id;
    std::string extension;
};

Status wimg_collect_images(const text::TextProject& project,
                           std::vector<WimgImage>& out) {
    for (const text::TextFile& file : project.files) {
        if (file.path.rfind(kWindowImagePrefix, 0) != 0) continue;
        const std::string basename = wimg_basename(file.path);
        const std::size_t dot = basename.find_last_of('.');
        if (dot == std::string::npos) {
            return fail("wimg: 图片文件名缺少扩展名: " + file.path);
        }
        WimgImage image;
        image.file = &file;
        image.id = basename.substr(0, dot);
        image.extension = basename.substr(dot);
        out.push_back(std::move(image));
    }
    return {};
}

text::FormJsonResult wimg_parse_form_file(const std::string& directory,
                                          const text::TextFile& form_file) {
    text::FormJsonInput input;
    input.file = form_file.path;
    input.json.assign(reinterpret_cast<const char*>(form_file.bytes.data()),
                      form_file.bytes.size());
    text::FormJsonOptions options;
    options.project_dir = directory;
    options.support_libs.push_back("krnln");
    const std::span<const text::FormJsonInput> inputs(&input, 1);
    return text::parse_form_jsons(inputs, options);
}

Status test_wimg_e2t_single_roundtrip() {
    if (!krnln_available()) return {};
    const model::WindowSet set =
        [] {
            model::WindowSet value;
            value.windows.push_back(make_property_window(
                {{kPicBoxCode, "图片框1", kPicBoxHex}}, {}));
            return value;
        }();
    text::TextProject project;
    if (auto status = wimg_emit_project(set, project); !status.ok()) {
        return status;
    }
    std::vector<WimgImage> images;
    if (auto status = wimg_collect_images(project, images); !status.ok()) {
        return status;
    }
    if (images.size() != 1) {
        return fail("wimg_e2t: 图片文件数量应为 1，实际 " +
                    std::to_string(images.size()));
    }
    const std::string expected_id = "img_" + text::lowercase_hex(
        common::sha256_upper_hex(images[0].file->bytes)).substr(0, 16);
    if (images[0].id != expected_id) {
        return fail("wimg_e2t: id 不是内容哈希: " + images[0].id + " != " +
                    expected_id);
    }
    if (images[0].extension != ".gif") {
        return fail("wimg_e2t: GIF 扩展名应为 .gif，实际 " +
                    images[0].extension);
    }
    // UD1023 图片组整体不透明 bin：即使魔数像图片也强制 `.bin`。
    {
        text::FormImageExternalizer externalizer;
        std::string reference;
        if (!externalizer.externalize(images[0].file->bytes, 1023,
                                      reference)) {
            return fail("wimg_e2t: UD1023 外置失败");
        }
        if (reference != images[0].id ||
            externalizer.images().front().extension != ".bin") {
            return fail("wimg_e2t: UD1023 应强制 .bin");
        }
    }
    // form.json 必须写 `@<id>`，且不再包含原 hex。
    const text::TextFile* form = wimg_find_file(
        project, "窗口/窗口1.form.json");
    if (form == nullptr) return fail("wimg_e2t: 缺少 form.json");
    const std::string form_text(
        reinterpret_cast<const char*>(form->bytes.data()), form->bytes.size());
    if (form_text.find("\"@" + images[0].id + "\"") == std::string::npos) {
        return fail("wimg_e2t: form.json 缺少 @id 引用");
    }
    if (form_text.find("474946383961") != std::string::npos) {
        return fail("wimg_e2t: form.json 仍含图片 hex");
    }
    // desc.json 不写图片条目。
    const text::TextFile* desc = wimg_find_file(
        project, "资源/资源.desc.json");
    if (desc != nullptr) {
        const std::string desc_text(reinterpret_cast<const char*>(
                                        desc->bytes.data()),
                                    desc->bytes.size());
        if (desc_text.find(images[0].id) != std::string::npos) {
            return fail("wimg_e2t: 资源.desc.json 不应包含图片条目");
        }
    }

    // t2e 还原：属性块逐字节相同。
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("wimg_e2t: 无法创建临时目录");
    if (auto status = wimg_write_files(directory, project); !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const text::FormJsonResult parsed =
        wimg_parse_form_file(directory, *form);
    remove_directory_tree(directory);
    if (!parsed.diagnostics.empty()) {
        return fail("wimg_e2t t2e 诊断: " + parsed.diagnostics.front().path +
                    ": " + parsed.diagnostics.front().message);
    }
    if (parsed.windows.windows.empty() ||
        parsed.windows.windows[0].controls.empty()) {
        return fail("wimg_e2t: t2e 未解析出图片框");
    }
    if (combined_extension(parsed.windows.windows[0].controls[0]) !=
        wpp_hex(kPicBoxHex)) {
        return fail("wimg_e2t: t2e 属性块未逐字节还原");
    }
    return {};
}

Status test_wimg_dedup() {
    if (!krnln_available()) return {};
    model::WindowSet set;
    set.windows.push_back(make_property_window(
        {{kPicBoxCode, "图片框1", kPicBoxHex},
         {kPicBoxCode, "图片框2", kPicBoxHex}},
        {}));
    text::TextProject project;
    if (auto status = wimg_emit_project(set, project); !status.ok()) {
        return status;
    }
    std::vector<WimgImage> images;
    if (auto status = wimg_collect_images(project, images); !status.ok()) {
        return status;
    }
    if (images.size() != 1) {
        return fail("wimg_dedup: 同内容图片应只写一份，实际 " +
                    std::to_string(images.size()));
    }
    const text::TextFile* form = wimg_find_file(
        project, "窗口/窗口1.form.json");
    if (form == nullptr) return fail("wimg_dedup: 缺少 form.json");
    const std::string form_text(
        reinterpret_cast<const char*>(form->bytes.data()), form->bytes.size());
    const std::string reference = "\"@" + images[0].id + "\"";
    std::size_t occurrences = 0;
    for (std::size_t at = form_text.find(reference); at != std::string::npos;
         at = form_text.find(reference, at + reference.size())) {
        ++occurrences;
    }
    if (occurrences != 2) {
        return fail("wimg_dedup: 两个控件应引用同一 id，实际引用 " +
                    std::to_string(occurrences) + " 次");
    }
    return {};
}

Status test_wimg_manual_edit() {
    if (!krnln_available()) return {};
    model::WindowSet set;
    set.windows.push_back(make_property_window(
        {{kPicBoxCode, "图片框1", kPicBoxHex}}, {}));
    text::TextProject project;
    if (auto status = wimg_emit_project(set, project); !status.ok()) {
        return status;
    }
    std::vector<WimgImage> images;
    if (auto status = wimg_collect_images(project, images); !status.ok()) {
        return status;
    }
    if (images.empty()) return fail("wimg_manual: 未生成图片文件");
    const text::TextFile* form = wimg_find_file(
        project, "窗口/窗口1.form.json");
    if (form == nullptr) return fail("wimg_manual: 缺少 form.json");

    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("wimg_manual: 无法创建临时目录");
    if (auto status = wimg_write_files(directory, project); !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const std::string image_path =
        common::path_join(directory, images[0].file->path);
    auto original = common::read_all(image_path);
    if (!original.ok()) {
        remove_directory_tree(directory);
        return fail("wimg_manual: 读取图片失败");
    }
    std::vector<std::uint8_t> edited = original.value();
    if (edited.empty()) {
        remove_directory_tree(directory);
        return fail("wimg_manual: 图片为空");
    }
    edited.back() ^= 0xFFu;
    if (auto status = common::write_all(image_path, edited); !status.ok()) {
        remove_directory_tree(directory);
        return fail("wimg_manual: 写回修改图片失败");
    }

    const text::FormJsonResult parsed =
        wimg_parse_form_file(directory, *form);
    remove_directory_tree(directory);
    if (!parsed.diagnostics.empty()) {
        return fail("wimg_manual t2e 诊断: " +
                    parsed.diagnostics.front().message);
    }
    if (parsed.windows.windows.empty() ||
        parsed.windows.windows[0].controls.empty()) {
        return fail("wimg_manual: t2e 未解析出图片框");
    }
    const std::vector<std::uint8_t> after =
        combined_extension(parsed.windows.windows[0].controls[0]);
    if (after == wpp_hex(kPicBoxHex)) {
        return fail("wimg_manual: 修改文件后 t2e 仍用旧字节");
    }
    if (after.size() != wpp_hex(kPicBoxHex).size()) {
        return fail("wimg_manual: 修改字节数不应改变属性块长度");
    }

    // 内容变化 → 下次 e2t 生成新 id（内容哈希）。
    text::FormImageExternalizer externalizer;
    std::string first;
    std::string second;
    std::string again;
    if (!externalizer.externalize(original.value(), 1009, first) ||
        !externalizer.externalize(edited, 1009, second) ||
        !externalizer.externalize(original.value(), 1009, again)) {
        return fail("wimg_manual: 图片外置登记失败: " +
                    externalizer.error());
    }
    if (first == second) {
        return fail("wimg_manual: 内容变化后 id 未变化");
    }
    if (first != again || externalizer.images().size() != 2) {
        return fail("wimg_manual: 同内容应去重为同一 id");
    }
    return {};
}

Status test_wimg_missing_rc3() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("wimg_missing: 无法创建临时目录");
    const std::string form_json =
        "{\"组件类型\":\"窗口\",\"名称\":\"窗口1\","
        "\"绑定程序集\":\"窗口程序集_窗口1\",\"子控件\":[{"
        "\"组件类型\":\"图片框\",\"名称\":\"图片框1\",\"左边\":0,"
        "\"顶边\":0,\"宽度\":100,\"高度\":100,"
        "\"属性\":{\"图片\":\"@img_missing\"}}]}";
    if (auto status = w24_write_project(
            directory, form_json, ".子程序 _窗口1_创建完毕\n    返回 ()\n",
            "");
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    // 旧 `资源/图片/` 不再是保留目录，也不参与 id 查找：文件放在那里
    // 仍应报缺文件（诊断只提 `资源/窗口资源/`）。
    if (auto status = w19_write_file(
            common::path_join(directory, "资源/图片/img_missing.png"),
            "old");
        !status.ok()) {
        remove_directory_tree(directory);
        return fail("wimg_missing: 写旧目录文件失败");
    }
    text::ParseTxtOptions options;
    auto missing = text::parse_txt(directory, options);
    if (missing.ok()) {
        remove_directory_tree(directory);
        return fail("wimg_missing: 缺图片文件应 rc=3");
    }
    const std::string message = missing.status().to_string();
    if (message.find("img_missing") == std::string::npos ||
        message.find("资源/窗口资源") == std::string::npos ||
        message.find("资源/图片") != std::string::npos ||
        message.find("窗口/窗口1.form.json") == std::string::npos ||
        message.find("子控件[0].属性.图片") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("wimg_missing: 诊断缺少 id/目录/文件/路径: " + message);
    }
    // check/t2e 与 parse_txt 同口径：缺 id 文件一律 rc=3。
    const CliResult missing_check = run_cli({"check", directory});
    const CliResult missing_t2e = run_cli(
        {"t2e", directory, common::path_join(directory, "missing_out.e")});
    if (missing_check.code != 3 || missing_t2e.code != 3 ||
        missing_t2e.err.find("资源/窗口资源") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("wimg_missing: check/t2e rc 或诊断不符: check=" +
                    std::to_string(missing_check.code) + " t2e=" +
                    std::to_string(missing_t2e.code) + " err=" +
                    missing_t2e.err);
    }

    // 非法 id（`@` 开头但语法不合法）同样硬错误，且不回退 hex。
    const std::string bad_form =
        "{\"组件类型\":\"窗口\",\"名称\":\"窗口1\","
        "\"绑定程序集\":\"窗口程序集_窗口1\",\"子控件\":[{"
        "\"组件类型\":\"图片框\",\"名称\":\"图片框1\",\"左边\":0,"
        "\"顶边\":0,\"宽度\":100,\"高度\":100,"
        "\"属性\":{\"图片\":\"@foo/bar\"}}]}";
    if (auto status = w24_write_project(
            directory, bad_form, ".子程序 _窗口1_创建完毕\n    返回 ()\n",
            "");
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    auto bad = text::parse_txt(directory, options);
    if (bad.ok()) {
        remove_directory_tree(directory);
        return fail("wimg_missing: 非法 id 应 rc=3");
    }
    if (bad.status().to_string().find("foo/bar") == std::string::npos) {
        remove_directory_tree(directory);
        return fail("wimg_missing: 非法 id 诊断缺少 id");
    }

    // 同一 id 在 `资源/窗口资源/` 多个扩展名 → 歧义 rc=3，列出冲突文件。
    const std::string dup_form =
        "{\"组件类型\":\"窗口\",\"名称\":\"窗口1\","
        "\"绑定程序集\":\"窗口程序集_窗口1\",\"子控件\":[{"
        "\"组件类型\":\"图片框\",\"名称\":\"图片框1\",\"左边\":0,"
        "\"顶边\":0,\"宽度\":100,\"高度\":100,"
        "\"属性\":{\"图片\":\"@img_dup\"}}]}";
    if (auto status = w19_write_file(
            common::path_join(directory, "窗口/窗口1.form.json"), dup_form);
        !status.ok()) {
        remove_directory_tree(directory);
        return fail("wimg_missing: 写歧义 form 失败");
    }
    if (auto status = w19_write_file(
            common::path_join(directory, "资源/窗口资源/img_dup.png"), "png");
        !status.ok()) {
        remove_directory_tree(directory);
        return fail("wimg_missing: 写歧义图片失败");
    }
    if (auto status = w19_write_file(
            common::path_join(directory, "资源/窗口资源/img_dup.bin"), "bin");
        !status.ok()) {
        remove_directory_tree(directory);
        return fail("wimg_missing: 写歧义图片失败");
    }
    auto dup = text::parse_txt(directory, options);
    remove_directory_tree(directory);
    if (dup.ok()) return fail("wimg_missing: 同 id 多扩展名应 rc=3");
    const std::string dup_message = dup.status().to_string();
    if (dup_message.find("歧义") == std::string::npos ||
        dup_message.find("img_dup.png") == std::string::npos ||
        dup_message.find("img_dup.bin") == std::string::npos) {
        return fail("wimg_missing: 歧义诊断缺少冲突文件: " + dup_message);
    }
    return {};
}

Status test_wimg_legacy_hex() {
    if (!krnln_available()) return {};
    PropertyFormNames names;
    if (!names.ready) return {};
    const model::WindowModel window = make_property_window(
        {{kPicBoxCode, "图片框1", kPicBoxHex}}, {});
    const model::ProgramSegment program = make_property_program(false);
    const common::json::Value form =
        render_property_form(window, program, names);
    const common::json::Value* children = form.find("子控件");
    if (children == nullptr || children->items().empty()) {
        return fail("wimg_legacy: 缺少子控件");
    }
    const common::json::Value* props = children->items()[0].find("属性");
    if (props == nullptr) return fail("wimg_legacy: 缺少属性");
    const common::json::Value* image = props->find("图片");
    if (image == nullptr || !image->is_string() ||
        image->as_string().empty() || image->as_string().front() == '@' ||
        image->as_string().substr(0, 12) != "474946383961") {
        return fail("wimg_legacy: 无 sink 时应保持 hex");
    }
    std::string reference;
    std::vector<std::uint8_t> bytes = wpp_hex(kPicBoxHex);
    if (names.externalize_property_image(bytes, 1009, reference)) {
        return fail("wimg_legacy: 默认 sink 应返回 false");
    }
    // 旧 hex 工程仍可解析且字节不变（不依赖 资源/窗口资源/）。
    text::FormJsonResult parsed = parse_property_form(form, false);
    if (!parsed.diagnostics.empty()) {
        return fail("wimg_legacy t2e 诊断: " +
                    parsed.diagnostics.front().message);
    }
    if (parsed.windows.windows.empty() ||
        parsed.windows.windows[0].controls.empty() ||
        combined_extension(parsed.windows.windows[0].controls[0]) !=
            wpp_hex(kPicBoxHex)) {
        return fail("wimg_legacy: 旧 hex 回环字节不一致");
    }
    return {};
}

Status test_wimg_reserved_dir_no_orphan() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("wimg_reserved: 无法创建临时目录");
    const std::string form_json =
        "{\"组件类型\":\"窗口\",\"名称\":\"窗口1\","
        "\"绑定程序集\":\"窗口程序集_窗口1\"}";
    if (auto status = w24_write_project(
            directory, form_json, ".子程序 _窗口1_创建完毕\n    返回 ()\n",
            "");
        !status.ok()) {
        remove_directory_tree(directory);
        return status;
    }
    const auto write = [&directory](std::string_view relative,
                                    std::span<const std::uint8_t> bytes) {
        const std::string path = common::path_join(directory,
                                                   std::string(relative));
        auto wide = common::utf8_to_wide(common::parent_path(path));
        if (!wide.ok()) return Status::failure("bad path");
        std::error_code error;
        std::filesystem::create_directories(
            std::filesystem::path(wide.value()), error);
        return common::write_all(path, bytes);
    };
    // `资源/窗口资源/` 递归保留：图片组/UD1023 外置的 .bin 与普通图片扩展名
    // 都不进入资源常量；`资源/default.ico` 是工程图标回退，同样跳过。
    const std::pair<const char*, std::vector<std::uint8_t>> reserved[] = {
        {"资源/窗口资源/img_png.png", {1, 2, 3, 4}},
        {"资源/窗口资源/img_gif.gif", {1, 2, 3}},
        {"资源/窗口资源/img_jpg.jpg", {1, 2, 3}},
        {"资源/窗口资源/img_bmp.bmp", {1, 2, 3}},
        {"资源/窗口资源/img_ico.ico", {1, 2, 3}},
        {"资源/窗口资源/img_list.bin", {5, 6, 7}},
        {"资源/窗口资源/sub/img_nested.dat", {8}},
        {"资源/default.ico", {0, 0, 1, 0}},
    };
    for (const auto& [relative, bytes] : reserved) {
        if (auto status = write(relative, bytes); !status.ok()) {
            remove_directory_tree(directory);
            return fail("wimg_reserved: 写保留文件失败");
        }
    }
    text::ParseTxtOptions options;
    auto parsed = text::parse_txt(directory, options);
    if (!parsed.ok()) {
        remove_directory_tree(directory);
        return fail("wimg_reserved: parse_txt 失败: " +
                    parsed.status().to_string());
    }
    if (!parsed.value().program.consts.empty()) {
        remove_directory_tree(directory);
        return fail("wimg_reserved: 图片/图标文件不应合成 .常量");
    }
    for (const text::ParseTxtWarning& warning : parsed.value().warnings) {
        if (warning.message.find("未被任何 .常量 引用") !=
                std::string::npos ||
            warning.message.find("未在清单中登记") != std::string::npos) {
            remove_directory_tree(directory);
            return fail("wimg_reserved: 保留目录不应报孤立: " +
                        warning.message);
        }
    }

    // 无清单：根目录普通文件自动合成二进制常量。
    const std::uint8_t orphan_bytes[] = {9};
    if (auto status = write("资源/orphan.bin", orphan_bytes);
        !status.ok()) {
        remove_directory_tree(directory);
        return fail("wimg_reserved: 写孤立文件失败");
    }
    auto with_orphan = text::parse_txt(directory, options);
    if (!with_orphan.ok()) {
        remove_directory_tree(directory);
        return fail("wimg_reserved: 根目录资源文件不应失败");
    }
    const ast::Program& program = with_orphan.value().program;
    bool orphan_constant = false;
    for (const ast::ConstDecl& constant : program.consts) {
        const std::string name(ast::string_at(program, constant.name));
        if (name == "img_png" || name == "img_list" || name == "default" ||
            name == "img_nested") {
            remove_directory_tree(directory);
            return fail("wimg_reserved: 保留文件被错误合成常量: " + name);
        }
        if (name != "orphan") continue;
        orphan_constant = true;
        if (constant.kind != ast::LitKind::Const ||
            constant.bytes.count != 1 ||
            program.arena.blobs[constant.bytes.begin] != 9) {
            remove_directory_tree(directory);
            return fail("wimg_reserved: orphan 常量不是二进制字节");
        }
    }
    if (!orphan_constant || program.consts.size() != 1) {
        remove_directory_tree(directory);
        return fail("wimg_reserved: 无清单应只合成 orphan 二进制常量");
    }
    for (const text::ParseTxtWarning& warning : with_orphan.value().warnings) {
        if (warning.message.find("未被任何 .常量 引用") !=
                std::string::npos ||
            warning.message.find("未在清单中登记") != std::string::npos) {
            remove_directory_tree(directory);
            return fail("wimg_reserved: 无清单不应报孤立: " +
                        warning.message);
        }
    }

    // 有清单：清单即白名单，未登记的 orphan.bin 忽略并汇总 warning。
    if (auto status = w19_write_file(
            common::path_join(directory, "资源/资源.desc.json"),
            "{\"schema\":\"ecxx-resources/1\",\"resources\":{}}");
        !status.ok()) {
        remove_directory_tree(directory);
        return fail("wimg_reserved: 写清单失败");
    }
    auto with_manifest = text::parse_txt(directory, options);
    remove_directory_tree(directory);
    if (!with_manifest.ok()) {
        return fail("wimg_reserved: 空清单不应失败: " +
                    with_manifest.status().to_string());
    }
    if (!with_manifest.value().program.consts.empty()) {
        return fail("wimg_reserved: 清单未登记时不应合成常量");
    }
    bool orphan_warning = false;
    for (const text::ParseTxtWarning& warning :
         with_manifest.value().warnings) {
        if (warning.message.find("未在清单中登记（已忽略）") ==
            std::string::npos) {
            continue;
        }
        orphan_warning = true;
        if (warning.message.find("orphan.bin") == std::string::npos ||
            warning.message.find("img_png.png") != std::string::npos ||
            warning.message.find("default.ico") != std::string::npos) {
            return fail("wimg_reserved: 清单未登记告警名单不符: " +
                        warning.message);
        }
    }
    if (!orphan_warning) {
        return fail("wimg_reserved: 清单未登记文件应汇总 warning");
    }
    return {};
}

// ---------- eGrid `表头`（UD1024 GridHead）设计期列 ----------

// 两列：中文 + ASCII，含 width=0xFFFFFFFF(-1)、type=9、marker=2。
text::EGridGridHead make_egrid_head() {
    text::EGridGridHead head;
    head.version = 1;
    text::EGridColumn name;
    name.type = 0;
    name.align = 1;
    name.width = 60;
    name.marker = 2;
    name.title = "序号";
    text::EGridColumn id;
    id.type = 9;
    id.align = 2;
    id.width = 0xFFFFFFFFu;
    id.marker = 2;
    id.title = "ID";
    head.columns.push_back(std::move(name));
    head.columns.push_back(std::move(id));
    return head;
}

std::uint32_t egrid_u32(const std::vector<std::uint8_t>& bytes,
                        std::size_t offset) {
    return static_cast<std::uint32_t>(bytes[offset]) |
           (static_cast<std::uint32_t>(bytes[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(bytes[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(bytes[offset + 3]) << 24);
}

Status test_egrid_gridhead_codec() {
    const text::EGridGridHead head = make_egrid_head();
    std::vector<std::uint8_t> bytes;
    std::string error;
    if (!text::encode_gridhead(head, bytes, error)) {
        return fail("egrid codec: encode 失败: " + error);
    }
    if (bytes.size() < 8 || egrid_u32(bytes, 0) != 1 ||
        egrid_u32(bytes, 4) != 2) {
        return fail("egrid codec: 载荷头不符（version=1/count=2）");
    }
    text::EGridGridHead decoded;
    if (!text::decode_gridhead(bytes, decoded, error)) {
        return fail("egrid codec: decode 失败: " + error);
    }
    if (decoded.version != 1 || decoded.columns.size() != 2 ||
        decoded.columns[0].title != "序号" ||
        decoded.columns[0].width != 60 || decoded.columns[0].type != 0 ||
        decoded.columns[0].align != 1 || decoded.columns[0].marker != 2 ||
        decoded.columns[1].title != "ID" ||
        decoded.columns[1].width != 0xFFFFFFFFu ||
        decoded.columns[1].type != 9 || decoded.columns[1].align != 2) {
        return fail("egrid codec: 字段回读不符");
    }
    std::vector<std::uint8_t> reencoded;
    if (!text::encode_gridhead(decoded, reencoded, error) ||
        reencoded != bytes) {
        return fail("egrid codec: decode→encode 不逐字节相同");
    }
    if (!text::is_egrid_gridhead(bytes, decoded, error)) {
        return fail("egrid codec: is_egrid_gridhead 应为真");
    }
    // 尾随字节必须失败。
    std::vector<std::uint8_t> trailing = bytes;
    trailing.push_back(0);
    if (text::decode_gridhead(trailing, decoded, error)) {
        return fail("egrid codec: 尾随字节应失败");
    }
    // 版本 2 不能编码。
    text::EGridGridHead bad_version = head;
    bad_version.version = 2;
    if (text::encode_gridhead(bad_version, reencoded, error)) {
        return fail("egrid codec: 版本 2 应失败");
    }
    // 奇数标题字节数必须失败。
    std::vector<std::uint8_t> odd = bytes;
    // 头 8B + 前 4 个 u32；第 1 条记录的 title_bytes 在偏移 24。
    odd[24] = 3;
    odd[25] = 0;
    odd[26] = 0;
    odd[27] = 0;
    if (text::decode_gridhead(odd, decoded, error)) {
        return fail("egrid codec: 奇数标题字节应失败");
    }
    // JSON 互转：宽度按有符号输出（-1），标记保留。
    common::json::Value json;
    if (!text::gridhead_bytes_to_json(bytes, json, error)) {
        return fail("egrid codec: bytes→json 失败: " + error);
    }
    const common::json::Value* columns = json.find("列");
    if (json.find("版本") == nullptr ||
        json.find("版本")->as_int64(0) != 1 || columns == nullptr ||
        !columns->is_array() || columns->items().size() != 2 ||
        columns->items()[0].find("标题")->as_string() != "序号" ||
        columns->items()[0].find("宽度")->as_int64(0) != 60 ||
        columns->items()[1].find("宽度")->as_int64(0) != -1 ||
        columns->items()[1].find("类型")->as_int64(0) != 9 ||
        columns->items()[1].find("标记")->as_int64(0) != 2) {
        return fail("egrid codec: JSON 结构不符");
    }
    std::vector<std::uint8_t> from_json;
    if (!text::gridhead_json_to_bytes(json, from_json, error) ||
        from_json != bytes) {
        return fail("egrid codec: json→bytes 与原始载荷不同");
    }
    // `标记` 缺省 = 2；未知字段只 warning。
    common::json::Value object = common::json::Value::object();
    object.set("版本", common::json::Value::integer(1));
    object.set("未知", common::json::Value::integer(7));
    common::json::Value list = common::json::Value::array();
    common::json::Value item = common::json::Value::object();
    item.set("标题", common::json::Value::string("A"));
    item.set("宽度", common::json::Value::integer(-1));
    item.set("类型", common::json::Value::integer(9));
    item.set("对齐", common::json::Value::integer(2));
    list.push(std::move(item));
    object.set("列", std::move(list));
    std::vector<std::string> warnings;
    if (!text::gridhead_json_to_bytes(object, from_json, error, &warnings) ||
        warnings.size() != 1) {
        return fail("egrid codec: 缺省标记/未知字段处理不符");
    }
    if (!text::decode_gridhead(from_json, decoded, error) ||
        decoded.columns.size() != 1 ||
        decoded.columns[0].marker != 2 ||
        decoded.columns[0].width != 0xFFFFFFFFu) {
        return fail("egrid codec: 标记缺省 2/宽度 -1 不符");
    }
    return {};
}

// e2t：假探测源（不依赖 eGrid.fne/子进程），验证 144B+GH 合成块输出
// `属性.表头` 对象；默认 GH 仍按默认值省略。
Status test_egrid_gridhead_render() {
    const text::EGridGridHead head = make_egrid_head();
    std::vector<std::uint8_t> payload;
    std::string error;
    if (!text::encode_gridhead(head, payload, error)) {
        return fail("egrid render: 编码失败: " + error);
    }
    std::vector<std::uint8_t> default_payload;
    if (!text::encode_gridhead(text::EGridGridHead{}, default_payload, error)) {
        return fail("egrid render: 默认 GH 编码失败: " + error);
    }
    struct GridNames final : text::FormRenderNames {
        text::ProbeBlock block;
        text::ProbeBlock defaults;
        std::string type_name(std::uint32_t) const override {
            return "高级表格";
        }
        std::string assembly_name(std::uint32_t) const override {
            return "窗口程序集_窗口1";
        }
        std::string property_name(std::uint32_t,
                                  std::uint32_t index) const override {
            if (index == 39) return "表头";
            if (index == 18) return "列数";
            return {};
        }
        const text::ProbeBlock* probe_block(
            std::uint32_t,
            std::span<const std::uint8_t>) const override {
            return &block;
        }
        const text::ProbeBlock* probe_default(
            std::uint32_t) const override {
            return &defaults;
        }
    };
    const auto render = [&](std::span<const std::uint8_t> gh,
                            std::int32_t col_count) {
        GridNames names;
        names.block.ok = true;
        names.defaults.ok = true;
        text::ProbeProperty table;
        table.index = 31;
        table.ud = 1024;
        table.kind = ProbeValueKind::kBytes;
        table.bytes.assign(gh.begin(), gh.end());
        names.block.properties.push_back(table);
        text::ProbeProperty count;
        count.index = 10;
        count.ud = 1001;
        count.kind = ProbeValueKind::kInt32;
        count.i32 = col_count;
        names.block.properties.push_back(count);
        text::ProbeProperty default_table;
        default_table.index = 31;
        default_table.ud = 1024;
        default_table.kind = ProbeValueKind::kBytes;
        default_table.bytes.assign(default_payload.begin(),
                                   default_payload.end());
        names.defaults.properties.push_back(default_table);
        text::ProbeProperty default_count;
        default_count.index = 10;
        default_count.ud = 1001;
        default_count.kind = ProbeValueKind::kInt32;
        default_count.i32 = 5;
        names.defaults.properties.push_back(default_count);

        model::WindowModel window;
        window.name = "窗口1";
        window.object_tag = 0x5201000Au;
        window.asm_tag = 0x1901000Eu;
        window.self_tag = 0x06010009u;
        window.self_entry.tag = window.self_tag;
        window.self_entry.visible = true;
        window.self_entry.unknown28.assign(28, 0);
        model::Control control;
        control.tag = 0x16000001u;
        control.type_code = 0x00010001u;  // 库序号 1 = eGrid
        control.name = "表格1";
        control.visible = true;
        control.unknown28.assign(28, 0);
        control.extension_raw.assign(144, 0);
        window.control_tags.push_back(control.tag);
        window.controls.push_back(std::move(control));
        window.record_count = 2;
        model::WindowSet set;
        set.windows.push_back(std::move(window));
        model::ProgramSegment program;
        model::SupportLib lib;
        lib.short_name = "eGrid";
        program.support_libs.push_back(lib);
        return text::render_window_form(set.windows[0], set, 0, program,
                                        names, 0x10000, nullptr, true);
    };
    const common::json::Value form = render(payload, 2);
    const common::json::Value* children = form.find("子控件");
    if (children == nullptr || children->items().size() != 1) {
        return fail("egrid render: 缺少子控件");
    }
    const common::json::Value& control = children->items()[0];
    if (control.find("扩展数据") != nullptr) {
        return fail("egrid render: GH 可解码时不应输出扩展数据");
    }
    const common::json::Value* props = control.find("属性");
    if (props == nullptr) return fail("egrid render: 缺少属性");
    const common::json::Value* table = props->find("表头");
    if (table == nullptr || !table->is_object()) {
        return fail("egrid render: 表头应为对象");
    }
    const common::json::Value* columns = table->find("列");
    if (columns == nullptr || !columns->is_array() ||
        columns->items().size() != 2 ||
        columns->items()[0].find("标题")->as_string() != "序号" ||
        columns->items()[1].find("宽度")->as_int64(0) != -1 ||
        props->find("列数") == nullptr ||
        props->find("列数")->as_int64(0) != 2) {
        return fail("egrid render: 表头列/标量不符");
    }
    // 默认 GH（版本 1、count 0）必须按默认值省略。
    const common::json::Value default_form = render(default_payload, 7);
    const common::json::Value* def_children = default_form.find("子控件");
    const common::json::Value* def_props =
        def_children->items()[0].find("属性");
    if (def_props == nullptr || def_props->find("表头") != nullptr ||
        def_props->find("列数") == nullptr ||
        def_props->find("列数")->as_int64(0) != 7) {
        return fail("egrid render: 默认 GH 应省略表头");
    }
    return {};
}

// t2e：`属性.表头` 对象 splice 回 144B 块；旧 hex 也走 splice；
// `列数` 与 `列` 数不一致给非致命 warning。
Status test_egrid_gridhead_t2e() {
    if (!libmeta::locate_library("eGrid").ok()) return {};
    const text::EGridGridHead head = make_egrid_head();
    std::vector<std::uint8_t> payload;
    std::string error;
    if (!text::encode_gridhead(head, payload, error)) {
        return fail("egrid t2e: 编码失败: " + error);
    }
    common::json::Value gh_json;
    if (!text::gridhead_bytes_to_json(payload, gh_json, error)) {
        return fail("egrid t2e: bytes→json 失败: " + error);
    }
    const auto build_form = [&](std::int64_t col_count,
                                const common::json::Value& table) {
        common::json::Value form = common::json::Value::object();
        form.set("组件类型", common::json::Value::string("窗口"));
        form.set("名称", common::json::Value::string("窗口1"));
        common::json::Value properties = common::json::Value::object();
        properties.set("列数", common::json::Value::integer(col_count));
        properties.set("表头", table);
        common::json::Value control = common::json::Value::object();
        control.set("组件类型", common::json::Value::string("eGrid:0"));
        control.set("名称", common::json::Value::string("表格1"));
        control.set("属性", std::move(properties));
        common::json::Value children = common::json::Value::array();
        children.push(std::move(control));
        form.set("子控件", std::move(children));
        return form;
    };
    text::FormJsonOptions options;
    options.support_libs.push_back("krnln");
    options.support_libs.push_back("eGrid");
    const auto parse = [&](const common::json::Value& form) {
        return text::parse_form_json(common::json::serialize(form, 4),
                                     "窗口/窗口1.form.json", options);
    };
    const auto has_message = [](const text::FormJsonResult& result,
                                std::string_view needle) {
        for (const text::FormJsonDiagnostic& diagnostic :
             result.diagnostics) {
            if (diagnostic.message.find(needle) != std::string::npos) {
                return true;
            }
        }
        return false;
    };
    // 对象路径：列数一致 → 无 warning，块 = 144 + GH 载荷。
    text::FormJsonResult parsed = parse(build_form(2, gh_json));
    if (has_message(parsed, "不一致")) {
        return fail("egrid t2e: 列数一致时不应 warning");
    }
    if (parsed.windows.windows.empty() ||
        parsed.windows.windows[0].controls.empty()) {
        return fail("egrid t2e: 缺少控件");
    }
    // 最后一条物理条目的末 4B 由解析器拆到 tail_raw；按字节拼接比较。
    const std::vector<std::uint8_t> block =
        combined_extension(parsed.windows.windows[0].controls[0]);
    if (block.size() != 136 + payload.size()) {
        return fail("egrid t2e: 块长应为 136+GH(" +
                    std::to_string(136 + payload.size()) + ")，实际 " +
                    std::to_string(block.size()));
    }
    if (egrid_u32(block, 116) != 3) {
        return fail("egrid t2e: @116 应为 3");
    }
    if (egrid_u32(block, 132) != payload.size()) {
        return fail("egrid t2e: GH 长度槽不符");
    }
    if (!std::equal(payload.begin(), payload.end(), block.begin() + 136)) {
        return fail("egrid t2e: GH 载荷与 codec 编码不同");
    }
    // 旧 hex 路径：字符串载荷同样 splice，不丢列。
    text::FormJsonResult hex_parsed = parse(build_form(
        2, common::json::Value::string(
               common::format_hex_bytes(payload, payload.size()))));
    if (hex_parsed.windows.windows.empty() ||
        hex_parsed.windows.windows[0].controls.empty()) {
        return fail("egrid t2e: hex 路径缺少控件");
    }
    const std::vector<std::uint8_t> hex_block =
        combined_extension(hex_parsed.windows.windows[0].controls[0]);
    if (hex_block.size() != 136 + payload.size() ||
        !std::equal(payload.begin(), payload.end(), hex_block.begin() + 136)) {
        return fail("egrid t2e: 旧 hex 路径 splice 不符");
    }
    // 列数不一致 → 非致命 warning，仍写 GH。
    text::FormJsonResult mismatch = parse(build_form(9, gh_json));
    if (!has_message(mismatch, "不一致")) {
        return fail("egrid t2e: 列数不一致应 warning");
    }
    const std::vector<std::uint8_t> mismatch_block =
        combined_extension(mismatch.windows.windows[0].controls[0]);
    if (mismatch_block.size() != 136 + payload.size() ||
        egrid_u32(mismatch_block, 132) != payload.size()) {
        return fail("egrid t2e: 列数不一致仍应写 GH");
    }
    return {};
}

// iext3 `子夹管理`（UD1024 Items）codec：3 页小样本、decode→encode 逐字节、
// JSON 互转、版本/尾随字节/逐页模板不同回退。真实 26 页样本见
// docs/reference/advtab-pages-codec.md §4 的端到端验证。
Status test_iext3_pages_codec() {
    text::IExt3Pages pages;
    pages.version = 3;
    pages.pages.push_back({"全部", -1});
    pages.pages.push_back({"自动申报", -1});
    pages.pages.push_back({"手动申报", -1});
    std::vector<std::uint8_t> bytes;
    std::string error;
    if (!text::encode_iext3_pages(pages, bytes, error)) {
        return fail("iext3 codec: encode 失败: " + error);
    }
    if (bytes.size() < 8 || egrid_u32(bytes, 0) != 3 ||
        egrid_u32(bytes, 4) != 3) {
        return fail("iext3 codec: 载荷头不符（version=3/count=3）");
    }
    text::IExt3Pages decoded;
    if (!text::decode_iext3_pages(bytes, decoded, error)) {
        return fail("iext3 codec: decode 失败: " + error);
    }
    if (decoded.version != 3 || decoded.pages.size() != 3 ||
        decoded.pages[0].title != "全部" ||
        decoded.pages[1].title != "自动申报" ||
        decoded.pages[2].title != "手动申报" ||
        decoded.pages[0].icon != -1 ||
        decoded.record_template.size() != text::kIext3PageTemplateSize) {
        return fail("iext3 codec: 字段/模板回读不符");
    }
    if (!std::equal(decoded.record_template.begin(),
                    decoded.record_template.end(),
                    text::iext3_default_page_template().begin())) {
        return fail("iext3 codec: 默认模板不符");
    }
    std::vector<std::uint8_t> reencoded;
    if (!text::encode_iext3_pages(decoded, reencoded, error) ||
        reencoded != bytes) {
        return fail("iext3 codec: decode→encode 不逐字节相同");
    }
    if (!text::is_iext3_pages(bytes, decoded, error)) {
        return fail("iext3 codec: is_iext3_pages 应为真");
    }
    // JSON 互转：版本/标题/图标；默认模板不写 `模板`。
    common::json::Value json;
    if (!text::iext3_pages_bytes_to_json(bytes, json, error)) {
        return fail("iext3 codec: bytes→json 失败: " + error);
    }
    const common::json::Value* list = json.find("子夹");
    if (json.find("版本") == nullptr ||
        json.find("版本")->as_int64(0) != 3 || list == nullptr ||
        !list->is_array() || list->items().size() != 3 ||
        list->items()[0].find("标题")->as_string() != "全部" ||
        list->items()[0].find("图标")->as_int64(0) != -1 ||
        json.find("模板") != nullptr) {
        return fail("iext3 codec: JSON 结构不符");
    }
    std::vector<std::uint8_t> from_json;
    if (!text::iext3_pages_json_to_bytes(json, from_json, error) ||
        from_json != bytes) {
        return fail("iext3 codec: json→bytes 与原始载荷不同");
    }
    // 非默认但所有页一致的模板：JSON 写 `模板` 且可回环。
    text::IExt3Pages custom = decoded;
    custom.record_template.assign(
        text::iext3_default_page_template().begin(),
        text::iext3_default_page_template().end());
    custom.record_template[0] = 0x7F;
    std::vector<std::uint8_t> custom_bytes;
    if (!text::encode_iext3_pages(custom, custom_bytes, error)) {
        return fail("iext3 codec: 自定义模板编码失败: " + error);
    }
    common::json::Value custom_json;
    if (!text::iext3_pages_bytes_to_json(custom_bytes, custom_json, error) ||
        custom_json.find("模板") == nullptr ||
        custom_json.find("模板")->as_string().size() != 176) {
        return fail("iext3 codec: 非默认模板应输出 176 hex");
    }
    std::vector<std::uint8_t> custom_round;
    if (!text::iext3_pages_json_to_bytes(custom_json, custom_round, error) ||
        custom_round != custom_bytes) {
        return fail("iext3 codec: 模板 JSON 回环不符");
    }
    // 版本 4 必须失败。
    std::vector<std::uint8_t> bad_version = bytes;
    bad_version[0] = 4;
    if (text::decode_iext3_pages(bad_version, decoded, error)) {
        return fail("iext3 codec: 版本 4 应失败");
    }
    // 尾随字节必须失败。
    std::vector<std::uint8_t> trailing = bytes;
    trailing.push_back(0);
    if (text::decode_iext3_pages(trailing, decoded, error)) {
        return fail("iext3 codec: 尾随字节应失败");
    }
    // 逐页模板不同必须失败（否则会静默丢模板）。
    std::vector<std::uint8_t> mixed = bytes;
    std::size_t pos = 8;
    std::size_t second_template = 0;
    for (std::size_t i = 0; i < 3; ++i) {
        const std::uint32_t title_len = egrid_u32(mixed, pos);
        pos += 4 + title_len + 4;  // 标题长度 + 标题 + 图标
        if (i == 1) second_template = pos;
        pos += text::kIext3PageTemplateSize;
    }
    mixed[second_template] ^= 0xFF;
    if (text::decode_iext3_pages(mixed, decoded, error) ||
        error.find("模板") == std::string::npos) {
        return fail("iext3 codec: 逐页模板不同应失败");
    }
    return {};
}

// e2t：假探测源（不依赖 iext3.fne/子进程），验证 UD1024 `子夹管理`
// 输出对象；decode 失败时只该属性回退 hex。
Status test_iext3_pages_render() {
    text::IExt3Pages pages;
    pages.pages.push_back({"智能体(一体化)", -1});
    pages.pages.push_back({"数据总览", 10});
    std::vector<std::uint8_t> payload;
    std::string error;
    if (!text::encode_iext3_pages(pages, payload, error)) {
        return fail("iext3 render: 编码失败: " + error);
    }
    struct PagesNames final : text::FormRenderNames {
        text::ProbeBlock block;
        std::string type_name(std::uint32_t) const override {
            return "高级选择夹";
        }
        std::string assembly_name(std::uint32_t) const override {
            return "窗口程序集_窗口1";
        }
        std::string property_name(std::uint32_t,
                                  std::uint32_t index) const override {
            if (index == 11) return "子夹管理";
            return {};
        }
        const text::ProbeBlock* probe_block(
            std::uint32_t,
            std::span<const std::uint8_t>) const override {
            return &block;
        }
        const text::ProbeBlock* probe_default(
            std::uint32_t) const override {
            return nullptr;
        }
    };
    const auto render = [&](std::span<const std::uint8_t> bytes) {
        PagesNames names;
        names.block.ok = true;
        text::ProbeProperty items;
        items.index = 3;  // libmeta 全表 11 - 8
        items.ud = 1024;
        items.kind = ProbeValueKind::kBytes;
        items.bytes.assign(bytes.begin(), bytes.end());
        names.block.properties.push_back(items);
        model::WindowModel window;
        window.name = "窗口1";
        window.object_tag = 0x5201000Au;
        window.asm_tag = 0x1901000Eu;
        window.self_tag = 0x06010009u;
        window.self_entry.tag = window.self_tag;
        window.self_entry.visible = true;
        window.self_entry.unknown28.assign(28, 0);
        model::Control control;
        control.tag = 0x16000001u;
        control.type_code = 0x00010002u;  // 库序号 1 = iext3，类型 1 PageControl
        control.name = "高级选择夹1";
        control.visible = true;
        control.unknown28.assign(28, 0);
        control.extension_raw.assign(bytes.begin(), bytes.end());
        window.control_tags.push_back(control.tag);
        window.controls.push_back(std::move(control));
        window.record_count = 2;
        model::WindowSet set;
        set.windows.push_back(std::move(window));
        model::ProgramSegment program;
        model::SupportLib lib;
        lib.short_name = "iext3";
        program.support_libs.push_back(lib);
        return text::render_window_form(set.windows[0], set, 0, program,
                                        names, 0x10000, nullptr, true);
    };
    const common::json::Value form = render(payload);
    const common::json::Value* children = form.find("子控件");
    if (children == nullptr || children->items().size() != 1) {
        return fail("iext3 render: 缺少子控件");
    }
    const common::json::Value& control = children->items()[0];
    if (control.find("扩展数据") != nullptr) {
        return fail("iext3 render: 可解码时不应输出扩展数据");
    }
    const common::json::Value* props = control.find("属性");
    const common::json::Value* items =
        props != nullptr ? props->find("子夹管理") : nullptr;
    if (items == nullptr || !items->is_object()) {
        return fail("iext3 render: 子夹管理应为对象");
    }
    const common::json::Value* list = items->find("子夹");
    if (items->find("版本") == nullptr ||
        items->find("版本")->as_int64(0) != 3 || list == nullptr ||
        !list->is_array() || list->items().size() != 2 ||
        list->items()[0].find("标题")->as_string() != "智能体(一体化)" ||
        list->items()[0].find("图标")->as_int64(0) != -1 ||
        list->items()[1].find("标题")->as_string() != "数据总览" ||
        list->items()[1].find("图标")->as_int64(0) != 10) {
        return fail("iext3 render: 页/图标不符");
    }
    // 非法载荷（模板逐页不同）→ 该属性回退 hex，不丢字节。
    std::vector<std::uint8_t> mixed = payload;
    std::size_t pos = 8;
    for (std::size_t i = 0; i < 2; ++i) {
        const std::uint32_t title_len = egrid_u32(mixed, pos);
        pos += 4 + title_len + 4;
        if (i == 1) mixed[pos] ^= 0xFF;
        pos += text::kIext3PageTemplateSize;
    }
    const common::json::Value bad_form = render(mixed);
    const common::json::Value* bad_children = bad_form.find("子控件");
    const common::json::Value* bad_props =
        bad_children != nullptr && !bad_children->items().empty()
            ? bad_children->items()[0].find("属性")
            : nullptr;
    const common::json::Value* bad_items =
        bad_props != nullptr ? bad_props->find("子夹管理") : nullptr;
    if (bad_items == nullptr || !bad_items->is_string()) {
        return fail("iext3 render: 解码失败应回退 hex");
    }
    return {};
}

// ---------- iext 超级列表框 `报表列`（UD1024）设计期列 ----------

namespace {

// V1：接单系统真实 223B / 10 列。
constexpr std::string_view kIextLvV1Hex =
    "00FFFFFFFF0000000032000000D0F2BAC50000FFFFFFFF00000000D2000000"
    "B9ABCBBEC3FBB3C60000FFFFFFFF000000006E000000D5CBBAC50000FFFFFFFF"
    "0000000000000000C3DCC2EB0000FFFFFFFF0000000000000000D7D4B6AFC2EB"
    "B7C55FB4FAC2EB0000FFFFFFFF0000000000000000C3ABD6D8B2EED6B55FB4FA"
    "C2EB0000FFFFFFFF000000008C000000D7D4B6AFC2EBB7C50000FFFFFFFF0000"
    "000046000000C3ABD6D8B2EED6B50000FFFFFFFF0000000046000000D1D3CAB1"
    "B5C8B4FD0000FFFFFFFF0000000000000000D1D3CAB1B5C8B4FD5FB4FAC2EB00";

// V2：其他杂项模块真实 180B / 9 列（最后两列对齐=1）。
constexpr std::string_view kIextLvV2Hex =
    "00FFFFFFFF0000000096000000D4C6B1E0BAC50000FFFFFFFF00000000C800"
    "0000D6F7CCE20000FFFFFFFF0000000078000000BFCDBBA7B9ABCBBE0000FFFF"
    "FFFF000000003C000000B2D9D7F7D4B10000FFFFFFFF0000000082000000B7A2"
    "BCFECAB1BCE40000FFFFFFFF000000008C000000CCE1B5A5BAC50000FFFFFFFF"
    "0000000091000000CAD5B7A2BBF5C8CB0000FFFFFFFF0100000032000000BCFE"
    "CAFD0000FFFFFFFF0100000032000000C3ABD6D800";

// V3：动态探针全字段 78B / 5 列（含空标题、对齐=3、图片索引 5/7/0）。
constexpr std::string_view kIextLvV3Hex =
    "00FFFFFFFF000000006F000000414100010500000001000000DE000000424200"
    "0007000000020000004D01000043430001FFFFFFFF03000000BC010000444400"
    "0000000000010000003700000000";

// V6：ListView 默认块 124B。
constexpr std::string_view kIextLvDefaultBlockHex =
    "010000000100000000000000FFFFFF00FFFFFF00000000000000000001000000"
    "0100000000000000010000000000000000000000000000000000000001000000"
    "01000000010000000000000000000000000000000000000001000000FFFFFFFF"
    "00000000000000000000000000000000000000000000000000000000";

// V6：接单系统真实 ListView 属性块 347B（含 V1 223B）。
constexpr std::string_view kIextLvRealBlockHex =
    "010000000100000000000000FFFFFF00FFFFFF00030000000000000001000000"
    "0100000000000000000000000100000001000000000000000000000001000000"
    "01000000010000000000000000000000000000000000000001000000FFFFFFFF"
    "00000000000000000000000000000000DF00000000FFFFFFFF00000000320000"
    "00D0F2BAC50000FFFFFFFF00000000D2000000B9ABCBBEC3FBB3C60000FFFFFF"
    "FF000000006E000000D5CBBAC50000FFFFFFFF0000000000000000C3DCC2EB00"
    "00FFFFFFFF0000000000000000D7D4B6AFC2EBB7C55FB4FAC2EB0000FFFFFFFF"
    "0000000000000000C3ABD6D8B2EED6B55FB4FAC2EB0000FFFFFFFF000000008C"
    "000000D7D4B6AFC2EBB7C50000FFFFFFFF0000000046000000C3ABD6D8B2EED6"
    "B50000FFFFFFFF0000000046000000D1D3CAB1B5C8B4FD0000FFFFFFFF000000"
    "0000000000D1D3CAB1B5C8B4FD5FB4FAC2EB000000000000000000";

}  // namespace

Status test_iext_listview_cols_codec() {
    if (!text::is_iext_lib_name("iext") ||
        !text::is_iext_lib_name("IEXT") ||
        !text::is_iext_lib_name("iExT") ||
        text::is_iext_lib_name("iext3") ||
        text::is_iext_lib_name("egrid") || text::is_iext_lib_name("")) {
        return fail("iext lv codec: lib 名判定不符");
    }
    std::string error;
    // ---- V1：223B / 10 列 ----
    const std::vector<std::uint8_t> v1 = wpp_hex(kIextLvV1Hex);
    if (v1.size() != 223) {
        return fail("iext lv codec: V1 长度应为 223，实际 " +
                    std::to_string(v1.size()));
    }
    std::vector<text::IExtListViewColumn> cols;
    if (!text::decode_iext_listview_columns(v1, cols, error)) {
        return fail("iext lv codec: V1 decode 失败: " + error);
    }
    const char* v1_titles[] = {"序号", "公司名称", "账号", "密码",
                               "自动码放_代码", "毛重差值_代码", "自动码放",
                               "毛重差值", "延时等待", "延时等待_代码"};
    const std::int32_t v1_widths[] = {50, 210, 110, 0, 0, 0, 140, 70, 70, 0};
    if (cols.size() != 10) {
        return fail("iext lv codec: V1 列数应为 10");
    }
    for (std::size_t i = 0; i < cols.size(); ++i) {
        if (cols[i].title != v1_titles[i] ||
            cols[i].width != v1_widths[i] || cols[i].align != 0 ||
            cols[i].image != -1 || cols[i].image_right) {
            return fail("iext lv codec: V1 第 " + std::to_string(i) +
                        " 列字段不符");
        }
    }
    if (!text::is_iext_listview_columns(v1, cols, error)) {
        return fail("iext lv codec: V1 is_... 应为真");
    }
    std::vector<std::uint8_t> reencoded;
    if (!text::encode_iext_listview_columns(cols, reencoded, error) ||
        reencoded != v1) {
        return fail("iext lv codec: V1 decode→encode 不逐字节相同");
    }
    common::json::Value json;
    if (!text::iext_listview_columns_bytes_to_json(v1, json, error) ||
        !json.is_array() || json.items().size() != 10) {
        return fail("iext lv codec: V1 bytes→json 失败: " + error);
    }
    const common::json::Value& first = json.items()[0];
    if (first.find("标题") == nullptr || first.find("宽度") == nullptr ||
        first.find("对齐") == nullptr || first.find("图片索引") == nullptr ||
        first.find("图片居右") == nullptr) {
        return fail("iext lv codec: V1 列对象未显式输出 5 个字段");
    }
    if (first.find("标题")->as_string() != "序号" ||
        first.find("宽度")->as_int64(0) != 50 ||
        first.find("对齐")->as_int64(-1) != 0 ||
        first.find("图片索引")->as_int64(0) != -1 ||
        !first.find("图片居右")->is_bool() ||
        first.find("图片居右")->as_bool()) {
        return fail("iext lv codec: V1 列对象字段值不符");
    }
    std::vector<std::uint8_t> from_json;
    if (!text::iext_listview_columns_json_to_bytes(json, from_json, error) ||
        from_json != v1) {
        return fail("iext lv codec: V1 json→bytes 与原始载荷不同");
    }

    // ---- V2：180B / 9 列（最后两列对齐=1） ----
    const std::vector<std::uint8_t> v2 = wpp_hex(kIextLvV2Hex);
    if (v2.size() != 180) {
        return fail("iext lv codec: V2 长度应为 180，实际 " +
                    std::to_string(v2.size()));
    }
    if (!text::decode_iext_listview_columns(v2, cols, error) ||
        cols.size() != 9) {
        return fail("iext lv codec: V2 decode 失败: " + error);
    }
    const char* v2_titles[] = {"云编号", "主题", "客户公司", "操作员",
                               "发件时间", "提单号", "收发货人",
                               "件数", "毛重"};
    for (std::size_t i = 0; i < cols.size(); ++i) {
        const std::int32_t expected_align = i >= 7 ? 1 : 0;
        if (cols[i].title != v2_titles[i] ||
            cols[i].align != expected_align || cols[i].image != -1 ||
            cols[i].image_right) {
            return fail("iext lv codec: V2 第 " + std::to_string(i) +
                        " 列字段不符");
        }
    }
    if (!text::encode_iext_listview_columns(cols, reencoded, error) ||
        reencoded != v2) {
        return fail("iext lv codec: V2 decode→encode 不逐字节相同");
    }
    if (!text::iext_listview_columns_bytes_to_json(v2, json, error) ||
        json.items().size() != 9 ||
        json.items()[7].find("对齐")->as_int64(0) != 1 ||
        json.items()[8].find("对齐")->as_int64(0) != 1 ||
        json.items()[0].find("对齐")->as_int64(0) != 0) {
        return fail("iext lv codec: V2 JSON 对齐不符");
    }
    if (!text::iext_listview_columns_json_to_bytes(json, from_json, error) ||
        from_json != v2) {
        return fail("iext lv codec: V2 json→bytes 不同");
    }

    // ---- V3：78B / 5 列（空标题、对齐=3、图片索引/居右） ----
    const std::vector<std::uint8_t> v3 = wpp_hex(kIextLvV3Hex);
    if (v3.size() != 78) {
        return fail("iext lv codec: V3 长度应为 78，实际 " +
                    std::to_string(v3.size()));
    }
    if (!text::decode_iext_listview_columns(v3, cols, error) ||
        cols.size() != 5) {
        return fail("iext lv codec: V3 decode 失败: " + error);
    }
    const char* v3_titles[] = {"AA", "BB", "CC", "DD", ""};
    const std::int32_t v3_widths[] = {111, 222, 333, 444, 55};
    const std::int32_t v3_aligns[] = {0, 1, 2, 3, 1};
    const std::int32_t v3_images[] = {-1, 5, 7, -1, 0};
    const bool v3_rights[] = {false, true, false, true, false};
    for (std::size_t i = 0; i < cols.size(); ++i) {
        if (cols[i].title != v3_titles[i] ||
            cols[i].width != v3_widths[i] ||
            cols[i].align != v3_aligns[i] ||
            cols[i].image != v3_images[i] ||
            cols[i].image_right != v3_rights[i]) {
            return fail("iext lv codec: V3 第 " + std::to_string(i) +
                        " 列字段不符");
        }
    }
    if (!text::encode_iext_listview_columns(cols, reencoded, error) ||
        reencoded != v3) {
        return fail("iext lv codec: V3 decode→encode 不逐字节相同");
    }
    if (!text::iext_listview_columns_bytes_to_json(v3, json, error) ||
        json.items().size() != 5 ||
        json.items()[3].find("对齐")->as_int64(0) != 3 ||
        json.items()[4].find("标题")->as_string() != "" ||
        json.items()[1].find("图片索引")->as_int64(0) != 5 ||
        !json.items()[1].find("图片居右")->as_bool()) {
        return fail("iext lv codec: V3 JSON 字段不符");
    }
    if (!text::iext_listview_columns_json_to_bytes(json, from_json, error) ||
        from_json != v3) {
        return fail("iext lv codec: V3 json→bytes 不同");
    }

    // ---- V4：空载荷 ----
    std::vector<std::uint8_t> empty;
    if (!text::decode_iext_listview_columns(empty, cols, error) ||
        !cols.empty() || !text::is_iext_listview_columns(empty, cols, error)) {
        return fail("iext lv codec: V4 空载荷应解为 0 列且无损");
    }
    if (!text::encode_iext_listview_columns(cols, reencoded, error) ||
        !reencoded.empty()) {
        return fail("iext lv codec: V4 空列应编码为 0 字节");
    }
    if (!text::iext_listview_columns_bytes_to_json(empty, json, error) ||
        !json.is_array() || !json.items().empty()) {
        return fail("iext lv codec: V4 bytes→json 应为空数组");
    }
    if (!text::iext_listview_columns_json_to_bytes(
            common::json::Value::array(), from_json, error) ||
        !from_json.empty()) {
        return fail("iext lv codec: V4 空数组应编码为 0 字节");
    }

    // ---- V5：回退向量 ----
    const std::string_view bad_list[] = {
        "02FFFFFFFF0000000032000000C5C500",      // flag=2
        "00FFFFFFFF00000000320000008100",        // 非法 GBK
        "00FFFFFFFF0000000032000000C5C50000",    // 尾随 0x00
        "00FFFFFFFF00000000",                    // 头不足 13B
    };
    for (const std::string_view bad_hex : bad_list) {
        const std::vector<std::uint8_t> bad = wpp_hex(bad_hex);
        if (text::is_iext_listview_columns(bad, cols, error)) {
            return fail(std::string("iext lv codec: 应回退 hex: ") +
                        std::string(bad_hex));
        }
        common::json::Value bad_json;
        if (text::iext_listview_columns_bytes_to_json(bad, bad_json, error)) {
            return fail(std::string("iext lv codec: bytes→json 应失败: ") +
                        std::string(bad_hex));
        }
    }
    std::vector<std::uint8_t> trailing = v1;
    trailing.push_back(0x00);
    if (text::is_iext_listview_columns(trailing, cols, error)) {
        return fail("iext lv codec: V1 尾随字节应回退 hex");
    }

    // ---- JSON→bytes：缺省字段/空标题/未知键/越界/类型错误 ----
    const auto encode_single = [](const common::json::Value& col,
                                  std::vector<std::uint8_t>& out,
                                  std::string& reason) {
        common::json::Value list = common::json::Value::array();
        list.push(col);
        return text::iext_listview_columns_json_to_bytes(list, out, reason);
    };
    const auto make_col = [](std::string key, common::json::Value value) {
        common::json::Value col = common::json::Value::object();
        col.set("标题", common::json::Value::string("A"));
        col.set(std::move(key), std::move(value));
        return col;
    };
    {
        common::json::Value col = common::json::Value::object();
        col.set("标题", common::json::Value::string("A"));
        std::vector<std::uint8_t> bytes;
        if (!encode_single(col, bytes, error) ||
            bytes != wpp_hex("00FFFFFFFF00000000000000004100")) {
            return fail("iext lv codec: 缺省字段编码不符: " + error);
        }
        if (!text::decode_iext_listview_columns(bytes, cols, error) ||
            cols.size() != 1 || cols[0].title != "A" ||
            cols[0].width != 0 || cols[0].align != 0 ||
            cols[0].image != -1 || cols[0].image_right) {
            return fail("iext lv codec: 缺省字段解码不符");
        }
    }
    {
        common::json::Value list = common::json::Value::array();
        common::json::Value col = common::json::Value::object();
        col.set("标题", common::json::Value::string(""));
        col.set("未知字段", common::json::Value::integer(1));
        list.push(std::move(col));
        std::vector<std::string> warnings;
        std::vector<std::uint8_t> bytes;
        if (!text::iext_listview_columns_json_to_bytes(list, bytes, error,
                                                       &warnings) ||
            warnings.size() != 1 ||
            warnings[0].find("未知字段") == std::string::npos) {
            return fail("iext lv codec: 空标题/未知字段 warning 不符");
        }
        if (!text::decode_iext_listview_columns(bytes, cols, error) ||
            cols.size() != 1 || !cols[0].title.empty()) {
            return fail("iext lv codec: 空标题解码不符");
        }
    }
    {
        // 宽度接受 [-2147483648, 4294967295] 低 32 位。
        std::vector<std::uint8_t> bytes;
        if (!encode_single(
                make_col("宽度", common::json::Value::integer(-2147483648LL)),
                bytes, error) ||
            !text::decode_iext_listview_columns(bytes, cols, error) ||
            cols.size() != 1 || cols[0].width != (-2147483647 - 1)) {
            return fail("iext lv codec: 宽度 -2147483648 不符");
        }
        if (!encode_single(
                make_col("宽度", common::json::Value::integer(4294967295LL)),
                bytes, error) ||
            !text::decode_iext_listview_columns(bytes, cols, error) ||
            cols.size() != 1 || cols[0].width != -1) {
            return fail("iext lv codec: 宽度 4294967295 应还原为 -1");
        }
        if (encode_single(
                make_col("宽度", common::json::Value::integer(4294967296LL)),
                bytes, error) ||
            encode_single(
                make_col("宽度", common::json::Value::integer(-2147483649LL)),
                bytes, error) ||
            encode_single(make_col("宽度", common::json::Value::string("5")),
                          bytes, error)) {
            return fail("iext lv codec: 宽度越界/类型错误应拒绝");
        }
    }
    {
        std::vector<std::uint8_t> bytes;
        if (!encode_single(
                make_col("对齐", common::json::Value::integer(2147483647LL)),
                bytes, error) ||
            !encode_single(
                make_col("图片索引",
                         common::json::Value::integer(-2147483648LL)),
                bytes, error)) {
            return fail("iext lv codec: 对齐/图片索引边界应接受");
        }
        if (encode_single(
                make_col("对齐", common::json::Value::integer(2147483648LL)),
                bytes, error) ||
            encode_single(
                make_col("图片索引",
                         common::json::Value::integer(2147483648LL)),
                bytes, error) ||
            encode_single(
                make_col("图片索引",
                         common::json::Value::integer(-2147483649LL)),
                bytes, error)) {
            return fail("iext lv codec: 对齐/图片索引越界应拒绝");
        }
        if (encode_single(
                make_col("图片居右", common::json::Value::integer(1)), bytes,
                error) ||
            encode_single(
                make_col("图片居右", common::json::Value::string("true")),
                bytes, error)) {
            return fail("iext lv codec: 图片居右非布尔应拒绝");
        }
    }
    {
        common::json::Value no_title = common::json::Value::object();
        no_title.set("宽度", common::json::Value::integer(5));
        common::json::Value bad_title = common::json::Value::object();
        bad_title.set("标题", common::json::Value::integer(1));
        common::json::Value nul_title = common::json::Value::object();
        nul_title.set("标题",
                      common::json::Value::string(std::string("A\0B", 3)));
        common::json::Value emoji_title = common::json::Value::object();
        emoji_title.set("标题",
                        common::json::Value::string("\xF0\x9F\x98\x80"));
        std::vector<std::uint8_t> bytes;
        if (encode_single(no_title, bytes, error) ||
            encode_single(bad_title, bytes, error) ||
            encode_single(nul_title, bytes, error) ||
            encode_single(emoji_title, bytes, error)) {
            return fail("iext lv codec: 非法标题应拒绝");
        }
        common::json::Value non_object_list = common::json::Value::array();
        non_object_list.push(common::json::Value::integer(1));
        if (text::iext_listview_columns_json_to_bytes(
                non_object_list, bytes, error)) {
            return fail("iext lv codec: 非对象列项应拒绝");
        }
        if (text::iext_listview_columns_json_to_bytes(
                common::json::Value::object(), bytes, error)) {
            return fail("iext lv codec: 非数组顶层应拒绝");
        }
    }
    return {};
}

// e2t：假探测源（不依赖 iext.fne/子进程），验证 V1 输出列对象数组、
// 畸形载荷回退 hex、默认空载荷省略。
Status test_iext_listview_cols_render() {
    const std::vector<std::uint8_t> v1 = wpp_hex(kIextLvV1Hex);
    const std::vector<std::uint8_t> default_block =
        wpp_hex(kIextLvDefaultBlockHex);
    struct ColsNames final : text::FormRenderNames {
        text::ProbeBlock block;
        text::ProbeBlock defaults;
        std::string type_name(std::uint32_t) const override {
            return "超级列表框";
        }
        std::string assembly_name(std::uint32_t) const override {
            return "窗口程序集_窗口1";
        }
        std::string property_name(std::uint32_t,
                                  std::uint32_t index) const override {
            if (index == 17) return "报表列";
            return {};
        }
        const text::ProbeBlock* probe_block(
            std::uint32_t,
            std::span<const std::uint8_t>) const override {
            return &block;
        }
        const text::ProbeBlock* probe_default(
            std::uint32_t) const override {
            return &defaults;
        }
        bool block_equals_default(
            std::uint32_t,
            std::span<const std::uint8_t>) const override {
            return true;
        }
    };
    const auto render = [&](std::span<const std::uint8_t> payload,
                            std::span<const std::uint8_t> extension) {
        ColsNames names;
        names.block.ok = true;
        text::ProbeProperty cols;
        cols.index = 9;  // libmeta 全表 17 - 8
        cols.ud = 1024;
        cols.kind = ProbeValueKind::kBytes;
        cols.bytes.assign(payload.begin(), payload.end());
        names.block.properties.push_back(cols);
        names.defaults.ok = true;
        text::ProbeProperty default_cols;
        default_cols.index = 9;
        default_cols.ud = 1024;
        default_cols.kind = ProbeValueKind::kBytes;
        names.defaults.properties.push_back(default_cols);

        model::WindowModel window;
        window.name = "窗口1";
        window.object_tag = 0x5201000Au;
        window.asm_tag = 0x1901000Eu;
        window.self_tag = 0x06010009u;
        window.self_entry.tag = window.self_tag;
        window.self_entry.visible = true;
        window.self_entry.unknown28.assign(28, 0);
        model::Control control;
        control.tag = 0x16000001u;
        control.type_code = 0x00010004u;  // 库序号 1 = iext，类型 index 3
        control.name = "超级列表框1";
        control.visible = true;
        control.unknown28.assign(28, 0);
        control.extension_raw.assign(extension.begin(), extension.end());
        window.control_tags.push_back(control.tag);
        window.controls.push_back(std::move(control));
        window.record_count = 2;
        model::WindowSet set;
        set.windows.push_back(std::move(window));
        model::ProgramSegment program;
        model::SupportLib lib;
        lib.short_name = "iext";
        program.support_libs.push_back(lib);
        return text::render_window_form(set.windows[0], set, 0, program,
                                        names, 0x10000, nullptr, true);
    };
    {
        const common::json::Value form = render(v1, v1);
        const common::json::Value* children = form.find("子控件");
        if (children == nullptr || children->items().size() != 1) {
            return fail("iext lv render: 缺少子控件");
        }
        const common::json::Value& control = children->items()[0];
        if (control.find("扩展数据") != nullptr) {
            return fail("iext lv render: 可解码时不应输出扩展数据");
        }
        const common::json::Value* props = control.find("属性");
        const common::json::Value* columns =
            props != nullptr ? props->find("报表列") : nullptr;
        if (columns == nullptr || !columns->is_array() ||
            columns->items().size() != 10) {
            return fail("iext lv render: 报表列应为 10 项数组");
        }
        const common::json::Value& first = columns->items()[0];
        if (first.find("标题") == nullptr || first.find("宽度") == nullptr ||
            first.find("对齐") == nullptr ||
            first.find("图片索引") == nullptr ||
            first.find("图片居右") == nullptr ||
            first.find("标题")->as_string() != "序号" ||
            first.find("宽度")->as_int64(0) != 50 ||
            first.find("对齐")->as_int64(-1) != 0 ||
            first.find("图片索引")->as_int64(0) != -1 ||
            first.find("图片居右")->as_bool()) {
            return fail("iext lv render: 首列字段不符");
        }
        const common::json::Value& last = columns->items()[9];
        if (last.find("标题")->as_string() != "延时等待_代码" ||
            last.find("宽度")->as_int64(0) != 0) {
            return fail("iext lv render: 末列字段不符");
        }
    }
    {
        const std::vector<std::uint8_t> bad =
            wpp_hex("02FFFFFFFF0000000032000000C5C500");
        const common::json::Value form = render(bad, bad);
        const common::json::Value* children = form.find("子控件");
        const common::json::Value* props =
            children != nullptr && !children->items().empty()
                ? children->items()[0].find("属性")
                : nullptr;
        const common::json::Value* columns =
            props != nullptr ? props->find("报表列") : nullptr;
        if (columns == nullptr || !columns->is_string() ||
            columns->as_string().rfind("02FF", 0) != 0) {
            return fail("iext lv render: 畸形载荷应回退 hex");
        }
    }
    {
        const std::vector<std::uint8_t> empty;
        const common::json::Value form = render(empty, default_block);
        const common::json::Value* children = form.find("子控件");
        if (children == nullptr || children->items().size() != 1) {
            return fail("iext lv render: 空载荷缺少子控件");
        }
        const common::json::Value& control = children->items()[0];
        const common::json::Value* props = control.find("属性");
        if (props != nullptr && props->find("报表列") != nullptr) {
            return fail("iext lv render: 空载荷应省略报表列");
        }
        const common::json::Value* marker = control.find("属性默认");
        if (marker == nullptr || !marker->is_bool() || !marker->as_bool()) {
            return fail("iext lv render: 全默认块应写 属性默认");
        }
        if (control.find("扩展数据") != nullptr) {
            return fail("iext lv render: 全默认块不应输出扩展数据");
        }
    }
    return {};
}

// t2e：数组→bytes 走 `__winprop write`（index 9）；真实 347B 块
// e2t→t2e 逐字节回环；旧 hex 字符串原样写回；非法数组诊断且不写坏块。
Status test_iext_listview_cols_t2e() {
    if (!libmeta::locate_library("iext").ok()) return {};
    const std::vector<std::uint8_t> v1 = wpp_hex(kIextLvV1Hex);
    const std::vector<std::uint8_t> real_block =
        wpp_hex(kIextLvRealBlockHex);
    if (real_block.size() != 347) {
        return fail("iext lv t2e: 真实块长度应为 347");
    }
    common::json::Value v1_json;
    std::string error;
    if (!text::iext_listview_columns_bytes_to_json(v1, v1_json, error)) {
        return fail("iext lv t2e: V1 bytes→json 失败: " + error);
    }
    text::FormJsonOptions options;
    options.support_libs.push_back("krnln");
    options.support_libs.push_back("iext");
    const auto build_form = [](common::json::Value properties) {
        common::json::Value form = common::json::Value::object();
        form.set("组件类型", common::json::Value::string("窗口"));
        form.set("名称", common::json::Value::string("窗口1"));
        common::json::Value control = common::json::Value::object();
        control.set("组件类型", common::json::Value::string("iext:3"));
        control.set("名称", common::json::Value::string("超级列表框1"));
        control.set("属性", std::move(properties));
        common::json::Value children = common::json::Value::array();
        children.push(std::move(control));
        form.set("子控件", std::move(children));
        return form;
    };
    const auto parse = [&](const common::json::Value& form) {
        return text::parse_form_json(common::json::serialize(form, 4),
                                     "窗口/窗口1.form.json", options);
    };
    // 1) 对象数组 + 标量 → 逐字节重建真实 347B 块。
    {
        common::json::Value props = common::json::Value::object();
        props.set("报表列", v1_json);
        props.set("类型", common::json::Value::integer(3));
        props.set("表头可单击", common::json::Value::boolean(false));
        props.set("整行选择", common::json::Value::boolean(true));
        props.set("显示表格线", common::json::Value::boolean(true));
        text::FormJsonResult parsed = parse(build_form(std::move(props)));
        if (!parsed.diagnostics.empty()) {
            return fail("iext lv t2e: 数组重建出现诊断: " +
                        parsed.diagnostics.front().message);
        }
        if (parsed.windows.windows.empty() ||
            parsed.windows.windows[0].controls.empty()) {
            return fail("iext lv t2e: 数组重建缺少控件");
        }
        const std::vector<std::uint8_t> block = combined_extension(
            parsed.windows.windows[0].controls[0]);
        if (block != real_block) {
            return fail("iext lv t2e: 数组重建块与真实 347B 块不一致（实际 " +
                        std::to_string(block.size()) + "B）");
        }
    }
    // 2) 旧 hex 字符串路径：不校验内容，原样写字节。
    {
        const std::vector<std::uint8_t> bad =
            wpp_hex("02FFFFFFFF0000000032000000C5C500");
        common::json::Value props = common::json::Value::object();
        props.set("报表列",
                  common::json::Value::string(common::format_hex_bytes(
                      bad, bad.size())));
        text::FormJsonResult parsed = parse(build_form(std::move(props)));
        if (!parsed.diagnostics.empty()) {
            return fail("iext lv t2e: hex 路径出现诊断: " +
                        parsed.diagnostics.front().message);
        }
        const std::vector<std::uint8_t> block = combined_extension(
            parsed.windows.windows[0].controls[0]);
        if (block.size() != 140 || egrid_u32(block, 112) != bad.size() ||
            !std::equal(bad.begin(), bad.end(), block.begin() + 116)) {
            return fail("iext lv t2e: 旧 hex 路径未原样写回");
        }
    }
    // 3) 非法数组：诊断并忽略，结果等同没有该属性。
    {
        common::json::Value bad_col = common::json::Value::object();
        bad_col.set("标题", common::json::Value::integer(1));
        common::json::Value bad_list = common::json::Value::array();
        bad_list.push(std::move(bad_col));
        common::json::Value props = common::json::Value::object();
        props.set("报表列", std::move(bad_list));
        props.set("类型", common::json::Value::integer(3));
        text::FormJsonResult bad = parse(build_form(std::move(props)));
        if (!has_diagnostic(bad, "报表列")) {
            return fail("iext lv t2e: 非法数组未产生诊断");
        }
        common::json::Value base_props = common::json::Value::object();
        base_props.set("类型", common::json::Value::integer(3));
        text::FormJsonResult base = parse(build_form(std::move(base_props)));
        if (!base.diagnostics.empty()) {
            return fail("iext lv t2e: 基准表单出现诊断");
        }
        if (combined_extension(bad.windows.windows[0].controls[0]) !=
            combined_extension(base.windows.windows[0].controls[0])) {
            return fail("iext lv t2e: 非法数组写坏了属性块");
        }
    }
    // 4) e2t（真实探测）→ t2e → e2t 字节/JSON 回环。
    {
        struct IextRenderNames final : text::FormRenderNames {
            libmeta::LibMetadataSet libs;
            const WindowPropertyProbe* probe = nullptr;
            IextRenderNames() { (void)libs.load("iext"); }
            std::string type_name(std::uint32_t code) const override {
                const libmeta::LibMetadata* metadata =
                    libs.find("iext");
                const std::uint32_t type =
                    (code & ~0x20000000u) & 0xFFFFu;
                if (metadata != nullptr && type > 0) {
                    if (const std::string* name =
                            metadata->type_name(type - 1)) {
                        return *name;
                    }
                }
                return "<TAG>";
            }
            std::string property_name(std::uint32_t code,
                                      std::uint32_t index) const override {
                const libmeta::LibMetadata* metadata =
                    libs.find("iext");
                const std::uint32_t type =
                    (code & ~0x20000000u) & 0xFFFFu;
                if (metadata != nullptr && type > 0) {
                    if (const std::string* name =
                            metadata->type_property_name(type - 1, index)) {
                        return *name;
                    }
                }
                return {};
            }
            std::string assembly_name(std::uint32_t) const override {
                return "窗口程序集_窗口1";
            }
            const text::ProbeBlock* probe_block(
                std::uint32_t code,
                std::span<const std::uint8_t> block) const override {
                return probe == nullptr
                           ? nullptr
                           : probe->find(code & ~0x20000000u, block);
            }
            const text::ProbeBlock* probe_default(
                std::uint32_t code) const override {
                return probe == nullptr
                           ? nullptr
                           : probe->find_default(code & ~0x20000000u);
            }
            bool block_equals_default(
                std::uint32_t code,
                std::span<const std::uint8_t> block) const override {
                if (probe == nullptr) return false;
                const std::vector<std::uint8_t>* defaults =
                    probe->default_block(code & ~0x20000000u);
                return defaults != nullptr &&
                       defaults->size() == block.size() &&
                       std::equal(defaults->begin(), defaults->end(),
                                  block.begin());
            }
        };
        constexpr std::uint32_t kListViewCode = 0x00020004u;
        WindowPropertyProbe probe;
        std::string warning;
        ProbeItem item;
        item.lib = "iext";
        item.type_code = kListViewCode;
        item.block = real_block;
        if (!probe.probe({item}, warning)) {
            return fail("iext lv t2e: 真实探测失败: " + warning);
        }
        model::WindowModel window;
        window.name = "窗口1";
        window.object_tag = 0x5201000Au;
        window.asm_tag = 0x1901000Eu;
        window.self_tag = 0x06010009u;
        window.self_entry.tag = window.self_tag;
        window.self_entry.visible = true;
        window.self_entry.unknown28.assign(28, 0);
        model::Control control;
        control.tag = 0x16000001u;
        control.type_code = kListViewCode;
        control.name = "超级列表框_码头电子放行账号";
        control.visible = true;
        control.unknown28.assign(28, 0);
        control.extension_raw = real_block;
        window.control_tags.push_back(control.tag);
        window.controls.push_back(std::move(control));
        window.record_count = 2;
        model::ProgramSegment program;
        model::SupportLib krnln_lib;
        krnln_lib.short_name = "krnln";
        program.support_libs.push_back(krnln_lib);
        model::SupportLib iext_lib;
        iext_lib.short_name = "iext";
        program.support_libs.push_back(iext_lib);
        IextRenderNames names;
        names.probe = &probe;
        if (names.libs.find("iext") == nullptr) {
            return {};
        }
        model::WindowSet set;
        set.windows.push_back(window);
        const common::json::Value form1 = text::render_window_form(
            set.windows[0], set, 0, program, names, 0x10000, nullptr, true);
        const common::json::Value* children = form1.find("子控件");
        if (children == nullptr || children->items().size() != 1) {
            return fail("iext lv e2t: 缺少子控件");
        }
        const common::json::Value& c1 = children->items()[0];
        if (c1.find("扩展数据") != nullptr) {
            return fail("iext lv e2t: 真实块不应回退扩展数据");
        }
        const common::json::Value* props1 = c1.find("属性");
        const common::json::Value* cols1 =
            props1 != nullptr ? props1->find("报表列") : nullptr;
        if (cols1 == nullptr || !cols1->is_array() ||
            cols1->items().size() != 10 ||
            props1->find("类型") == nullptr ||
            props1->find("类型")->as_int64(0) != 3 ||
            props1->find("表头可单击") == nullptr ||
            props1->find("表头可单击")->as_bool()) {
            return fail("iext lv e2t: 真实块属性输出不符");
        }
        text::FormJsonResult parsed =
            parse(form1);
        if (!parsed.diagnostics.empty()) {
            return fail("iext lv e2t→t2e: 诊断: " +
                        parsed.diagnostics.front().message);
        }
        if (parsed.windows.windows.empty() ||
            parsed.windows.windows[0].controls.empty() ||
            combined_extension(parsed.windows.windows[0].controls[0]) !=
                real_block) {
            return fail("iext lv e2t→t2e: 未逐字节还原真实 347B 块");
        }
        model::WindowSet set2 = parsed.windows;
        const common::json::Value form2 = text::render_window_form(
            set2.windows[0], set2, 0, program, names, 0x10000, nullptr, true);
        if (common::json::serialize(form2, 4) !=
            common::json::serialize(form1, 4)) {
            return fail("iext lv e2t→t2e→e2t: form.json 不一致");
        }
    }
    return {};
}

}  // namespace detail
}  // namespace ecxx::cli
