// ecxx — test_e2e_epk.cpp W35/W51-W57 EPK
// 批 51：自 src/cli/tests/test_e2e.cpp 纯移动拆分；测试名/注册顺序/full_only 不变。
#include "cli/tests/test_internal.h"

namespace ecxx::cli {
namespace detail {

//     0x30 固定值、export 只含公开普通方法（私有方法不可见）；
//   * 声明 `.ec` 段序 0x200/0x100/0x400/0x300/0x0D/0x08/0x07，0x200 改写，
//     公开方法 19B 空桩，0x0D = lenstr(输出名)，私有方法不写入。
Status test_w35_epk() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w35_epk: 无法创建临时目录");
    const std::string project = common::path_join(directory, "module");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"w35_epk\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"w35 epk module\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 加, , 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    标准输出 (, “public”)\n"
        ".子程序 私, ,\n"
        "    标准输出 (, “private”)\n";
    const std::string epk_path = common::path_join(directory, "w35_epk.epk");
    const std::string decl_path = common::path_join(directory, "w35_epk.ec");

    Status status;
    do {
        if (auto written = w19_write_file(
                common::path_join(project, "配置.config.json"), config);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(common::path_join(project, "代码"),
                                  "main.static.e.txt"),
                code);
            !written.ok()) {
            status = written;
            break;
        }
        const CliResult result = run_cli({"epk", project, epk_path, "--dump"});
        if (result.code != 0) {
            status = fail("w35_epk: epk exit=" +
                          std::to_string(result.code) + " out=" + result.out +
                          " err=" + result.err);
            break;
        }
        if (result.err.find("COFF ABI") != std::string::npos) {
            status = fail("w35_epk: 仍有 COFF ABI 告警: " + result.err);
            break;
        }
        if (result.out.find("exports=1") == std::string::npos ||
            result.out.find("epk: file=") == std::string::npos) {
            status = fail("w35_epk: --dump 输出缺少 EPK 摘要: " + result.out);
            break;
        }
        if (!common::path_exists(decl_path)) {
            status = fail("w35_epk: 未生成声明 .ec");
            break;
        }

        auto epk_read = common::read_all(epk_path);
        if (!epk_read.ok()) {
            status = epk_read.status();
            break;
        }
        const std::vector<std::uint8_t>& epk = epk_read.value();
        auto parsed_epk = codegen::parse_link_image(epk);
        if (!parsed_epk.ok()) {
            status = fail("w35_epk: EPK 解析失败: " +
                          parsed_epk.status().to_string());
            break;
        }
        const codegen::LinkImageSummary& summary = parsed_epk.value();
        const auto u32 = [&epk](std::size_t offset) {
            std::uint32_t value = 0;
            for (int i = 3; i >= 0; --i) {
                value = (value << 8) |
                        epk[offset + static_cast<std::size_t>(i)];
            }
            return value;
        };
        if (u32(0x28) != 1 || u32(0x2C) != 3 || u32(0x30) != 0 ||
            u32(0x24) != u32(0x54) || u32(0x24) < 0x58 ||
            u32(0x24) >= epk.size()) {
            status = fail("w35_epk: EPK 头部固定字段不符");
            break;
        }
        if (summary.entry < 0x58 || summary.entry >= epk.size()) {
            status = fail("w35_epk: EPK 入口偏移越界");
            break;
        }
        if (summary.import_count != 0) {
            status = fail("w35_epk: 纯核心命令模块导入表非空");
            break;
        }
        bool saw_code = false;
        bool saw_var = false;
        bool saw_export = false;
        std::uint32_t code_data = 0xFFFFFFFFu;
        std::uint32_t code_size = 0;
        for (const codegen::LinkImageRecordInfo& record : summary.records) {
            if (record.name == "code") {
                saw_code = record.flag == 5;
                code_data = record.data_offset;
                code_size = record.data_size;
            } else if (record.name == "var") {
                saw_var = record.flag == 0x13;
            } else if (record.name == "export") {
                saw_export = record.flag == 9;
            }
        }
        if (!saw_code || !saw_var || !saw_export) {
            status = fail("w35_epk: EPK 记录链缺 code/var/export");
            break;
        }
        if (summary.exports.size() != 1 ||
            summary.exports.front().name != "加") {
            status = fail("w35_epk: export 不是唯一的公开方法 加");
            break;
        }
        const std::uint32_t export_entry = summary.exports.front().entry;
        if (code_data == 0xFFFFFFFFu ||
            export_entry < code_data ||
            static_cast<std::uint64_t>(export_entry) >=
                static_cast<std::uint64_t>(code_data) + code_size) {
            status = fail("w35_epk: export 入口不在 code 数据内");
            break;
        }

        // ---- 声明 .ec ----
        auto decl_read = common::read_all(decl_path);
        if (!decl_read.ok()) {
            status = decl_read.status();
            break;
        }
        container::Container decl_container;
        if (!decl_container.parse_buffer(decl_read.take()).ok()) {
            status = fail("w35_epk: 声明 .ec 容器解析失败");
            break;
        }
        constexpr std::uint32_t kExpectedTags[] = {
            0x02007319u, 0x01007319u, 0x04007319u, 0x03007319u,
            0x0D007319u, 0x08007319u, 0x07007319u};
        if (decl_container.segment_count() != 7) {
            status = fail("w35_epk: 声明段数 " +
                          std::to_string(decl_container.segment_count()) +
                          " != 7");
            break;
        }
        for (std::size_t i = 0; i < 7; ++i) {
            if (decl_container.segments()[i].type_tag != kExpectedTags[i]) {
                status = fail("w35_epk: 声明段序不符 @" + std::to_string(i));
                break;
            }
        }
        if (!status.ok()) break;
        const auto decl_segment = [&decl_container](
                                      std::uint32_t tag)
            -> std::optional<std::span<const std::uint8_t>> {
            for (std::size_t i = 0; i < decl_container.segment_count(); ++i) {
                if (decl_container.segments()[i].type_tag == tag) {
                    return decl_container.data(i);
                }
            }
            return std::nullopt;
        };
        const auto system = decl_segment(0x02007319u);
        if (!system.has_value() || system->size() != 60) {
            status = fail("w35_epk: 声明 0x200 缺失/长度不符");
            break;
        }
        const auto load_u16 = [](std::span<const std::uint8_t> bytes,
                                 std::size_t offset) {
            return static_cast<std::uint16_t>(
                bytes[offset] |
                (static_cast<std::uint16_t>(bytes[offset + 1]) << 8));
        };
        const auto load_u32 = [](std::span<const std::uint8_t> bytes,
                                 std::size_t offset) {
            std::uint32_t value = 0;
            for (int i = 3; i >= 0; --i) {
                value = (value << 8) |
                        bytes[offset + static_cast<std::size_t>(i)];
            }
            return value;
        };
        if (load_u16(*system, 0) != 5 || load_u16(*system, 2) != 6 ||
            load_u16(*system, 12) != 1 || load_u16(*system, 14) != 7 ||
            load_u32(*system, 16) != 3 || load_u32(*system, 24) != 0) {
            status = fail("w35_epk: 声明 0x200 未按 ECL 改写");
            break;
        }

        const auto epkg = decl_segment(0x0D007319u);
        const std::string_view module_name = "w35_epk";
        if (!epkg.has_value() ||
            epkg->size() != 4 + module_name.size() ||
            load_u32(*epkg, 0) != module_name.size() ||
            std::memcmp(epkg->data() + 4, module_name.data(),
                        module_name.size()) != 0) {
            status = fail("w35_epk: 声明 0x0D 不是 lenstr(输出模块名)");
            break;
        }

        const auto program_segment = decl_segment(0x03007319u);
        if (!program_segment.has_value()) {
            status = fail("w35_epk: 声明缺 0x300");
            break;
        }
        auto model = model::ProgramSegment::parse(*program_segment);
        if (!model.ok()) {
            status = fail("w35_epk: 声明 0x300 解析失败: " +
                          model.status().to_string());
            break;
        }
        if (model.value().methods.size() != 1 ||
            !model.value().globals.empty() ||
            !model.value().types.empty() ||
            !model.value().dlls.empty()) {
            status = fail("w35_epk: 声明只应含一个公开方法（无全局/类型/DLL）");
            break;
        }
        const model::Method& method = model.value().methods.front();
        static constexpr std::uint8_t kStub[19] = {
            0x6A, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x36, 0x01};
        if (method.name != "加" || (method.attr & 8u) == 0 ||
            method.params.vars.size() != 2 ||
            method.sections.length(0) != 0 ||
            method.sections.length(1) != 0 ||
            method.sections.length(2) != 0 ||
            method.sections.length(3) != 0 ||
            method.sections.length(4) != 0 ||
            method.sections.length(5) != sizeof(kStub) ||
            std::memcmp(method.sections.data[5].data(), kStub,
                        sizeof(kStub)) != 0) {
            status = fail("w35_epk: 声明公开方法不是 19B 空桩/参数丢失");
            break;
        }
        for (const model::Method& candidate : model.value().methods) {
            if (candidate.name == "私") {
                status = fail("w35_epk: 私有方法泄漏到声明");
                break;
            }
        }
        if (!status.ok()) break;
        if (load_u32(*epkg, 0) !=
            static_cast<std::uint32_t>(module_name.size())) {
            status = fail("w35_epk: 0x0D 长度字段不符");
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// W35 回归（w35_epk_globals）：EPK/易模块不导出全局变量。模块即使声明了
// `公开` 全局，公开全局也不是 LinkPlan 的根，未被可达代码引用时不得进入
// 数据区——var 段必须是 0B（ECL `-p` 实测）。导出表不受影响：仍只有公开
// 方法「加」。
Status test_w35_epk_globals() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w35_epk_globals: 无法创建临时目录");
    }
    const std::string project = common::path_join(directory, "module");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"w35_epk_globals\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"w35 epk module globals\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 加, , 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    标准输出 (, “public”)\n"
        ".子程序 私, ,\n"
        "    标准输出 (, “private”)\n";
    const std::string globals =
        ".版本 2\n"
        "\n"
        ".全局变量 模块全局, 整数型, 公开\n";
    const std::string epk_path =
        common::path_join(directory, "w35_epk_globals.epk");

    Status status;
    do {
        if (auto written = w19_write_file(
                common::path_join(project, "配置.config.json"), config);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(common::path_join(project, "代码"),
                                  "main.static.e.txt"),
                code);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(project, "全局变量.e.txt"), globals);
            !written.ok()) {
            status = written;
            break;
        }
        const CliResult result = run_cli({"epk", project, epk_path, "--dump"});
        if (result.code != 0) {
            status = fail("w35_epk_globals: epk exit=" +
                          std::to_string(result.code) + " out=" + result.out +
                          " err=" + result.err);
            break;
        }
        if (result.err.find("COFF ABI") != std::string::npos) {
            status = fail("w35_epk_globals: 仍有 COFF ABI 告警: " +
                          result.err);
            break;
        }
        if (result.out.find("exports=1") == std::string::npos) {
            status = fail("w35_epk_globals: 公开全局改变了导出表: " +
                          result.out);
            break;
        }
        auto epk_read = common::read_all(epk_path);
        if (!epk_read.ok()) {
            status = epk_read.status();
            break;
        }
        auto parsed = codegen::parse_link_image(epk_read.value());
        if (!parsed.ok()) {
            status = fail("w35_epk_globals: EPK 解析失败: " +
                          parsed.status().to_string());
            break;
        }
        const codegen::LinkImageSummary& summary = parsed.value();
        bool saw_var = false;
        std::uint32_t var_size = 0;
        for (const codegen::LinkImageRecordInfo& record : summary.records) {
            if (record.name != "var") continue;
            saw_var = true;
            var_size = record.data_size;
        }
        if (!saw_var) {
            status = fail("w35_epk_globals: EPK 记录链缺 var");
            break;
        }
        if (var_size != 0) {
            status = fail("w35_epk_globals: 公开全局进入 var 段 size=" +
                          std::to_string(var_size));
            break;
        }
        if (summary.exports.size() != 1 ||
            summary.exports.front().name != "加") {
            status = fail("w35_epk_globals: export 不是唯一的公开方法 加");
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// N3-REVERT（用户决策 2026-11-14）：ECL `-p` 对公开输出签名中的 0x49
// 类/窗口类型报 10150，ecxx `epk` 也必须同语义拒绝，且不生成 .ec/.epk；
// 结构（0x41）返回不受影响。类在普通 exe 中仍然合法（另由既有用例覆盖）。
Status test_n3_epk_class_rejected() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("n3_epk_class_rejected: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"n3reject\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    const std::string class_module =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 造, 计数器, 公开\n"
        ".局部变量 c, 计数器\n"
        "    返回 (c)\n";
    const std::string class_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 计数器, 公开\n"
        ".程序集变量 n, 整数型\n"
        ".子程序 _初始化\n"
        ".子程序 _销毁\n";
    const std::string struct_module =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".数据类型 结构1, 公开\n"
        ".成员 n, 整数型\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 取结构, 结构1, 公开\n"
        ".局部变量 s, 结构1\n"
        "    返回 (s)\n";
    Status status;
    do {
        const std::string class_dir = common::path_join(directory, "class");
        if (auto written = w19_write_file(
                common::path_join(class_dir, "配置.config.json"), config);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(common::path_join(class_dir, "代码"),
                                  "程序集1.static.e.txt"),
                class_module);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(common::path_join(class_dir, "代码"),
                                  "计数器.class.e.txt"),
                class_code);
            !written.ok()) {
            status = written;
            break;
        }
        const std::string class_epk =
            common::path_join(directory, "class.epk");
        const CliResult rejected = run_cli({"epk", class_dir, class_epk});
        if (rejected.code != 3 ||
            rejected.err.find("错误(10150)") == std::string::npos ||
            rejected.err.find("计数器") == std::string::npos) {
            status = fail(
                "n3_epk_class_rejected: 类签名未被 10150 拒绝 code=" +
                std::to_string(rejected.code) + " err=" + rejected.err);
            break;
        }
        if (common::path_exists(class_epk) ||
            common::path_exists(common::path_join(directory, "class.ec"))) {
            status = fail("n3_epk_class_rejected: 拒绝后仍生成 .ec/.epk");
            break;
        }

        const std::string struct_dir =
            common::path_join(directory, "structure");
        if (auto written = w19_write_file(
                common::path_join(struct_dir, "配置.config.json"), config);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(common::path_join(struct_dir, "代码"),
                                  "程序集1.static.e.txt"),
                struct_module);
            !written.ok()) {
            status = written;
            break;
        }
        const std::string struct_epk =
            common::path_join(directory, "structure.epk");
        const CliResult accepted = run_cli({"epk", struct_dir, struct_epk});
        if (accepted.code != 0 ||
            !common::path_exists(struct_epk) ||
            !common::path_exists(
                common::path_join(directory, "structure.ec"))) {
            status = fail(
                "n3_epk_class_rejected: 结构返回 epk 失败 code=" +
                std::to_string(accepted.code) + " err=" + accepted.err);
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// G1（W51）：EPK 导出键 = uppercase(MD5(GBK 签名))、按签名 GBK 字典序
// 排序、显式启动桩 fixup 3 条、导出方法尾声为 ECL callee-clean `ret N`。
// 期望 GUID 由 Python hashlib 独立计算（签名串见括号）；`add`/`加法` 与
// tmp/r-epk/out/vectors.tsv 的 ECL 实测向量一致。
Status test_w51_epk_export_hash() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w51_epk_export_hash: 无法创建临时目录");
    }
    const std::string project = common::path_join(directory, "module");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"w51_epk_export_hash\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W51 EPK export hash/sort/ABI\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    const std::string types =
        ".版本 2\n"
        ".数据类型 我的类型, 公开\n"
        ".成员 x, 整数型\n";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 add, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 (0)\n"
        ".子程序 m0, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 (0)\n"
        ".子程序 m1, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 (0)\n"
        ".子程序 m10, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 (0)\n"
        ".子程序 加法, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 (0)\n"
        ".子程序 无返回, , 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 ()\n"
        ".子程序 取文本, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 t, 文本型\n"
        "    返回 (0)\n"
        ".子程序 取双精度, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 d, 双精度小数型\n"
        "    返回 (0)\n"
        ".子程序 数组参数, 整数型, 公开\n"
        ".参数 arr, 整数型, 数组\n"
        "    返回 (0)\n"
        ".子程序 结构参数, 整数型, 公开\n"
        ".参数 p, 我的类型\n"
        "    返回 (0)\n";
    const std::string epk_path =
        common::path_join(directory, "w51_epk_export_hash.epk");

    struct ExpectedExport {
        const char* name;
        const char* guid;
        std::uint32_t cleanup;  // 尾声 ret N；0 = 普通 ret
    };
    // 顺序 = 签名 GBK 字节字典序（add 的 ASCII 0x61 最小；中文按 GBK）。
    const ExpectedExport expected[] = {
        {"add", "C6A02E8E2719A1D4730C81EC097EAC6C", 8},
        {"m0", "373560F4651B29E4E0861DE2545B62A6", 8},
        {"m1", "E11555DF385CDF5E6B48AA892FD03035", 8},
        // 名字排序：`m1` 在 `m10` 前（完整签名排序会因 '@'>'0' 反转）。
        {"m10", "649A4FE0D0B31884D30C8B9ECE23C33D", 8},
        {"加法", "3F03B826EAA013DEBBB0006CC292DC6B", 8},
        {"结构参数", "F5E9D267308B32E1D250875F93FFEA78", 4},
        {"取双精度", "50F7F71A7A6AEC40FDA2FCAE6785A48B", 12},
        {"取文本", "45BAE6E62132F7A8ABCE92CDAADF32ED", 8},
        {"数组参数", "C52BFB803AF5685BA27A5CA59E6D4AF9", 4},
        {"无返回", "64E55D22BB49D5A3B58A1C94A28A6CC6", 8},
    };
    constexpr std::size_t kExpectedCount = sizeof(expected) / sizeof(expected[0]);

    Status status;
    do {
        if (auto written = w19_write_file(
                common::path_join(project, "配置.config.json"), config);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(common::path_join(project, "代码"),
                                  "程序集1.static.e.txt"),
                code);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(project, "自定义类型.e.txt"), types);
            !written.ok()) {
            status = written;
            break;
        }
        const CliResult result = run_cli({"epk", project, epk_path, "--dump"});
        if (result.code != 0) {
            status = fail("w51_epk_export_hash: epk exit=" +
                          std::to_string(result.code) + " out=" + result.out +
                          " err=" + result.err);
            break;
        }
        auto epk_read = common::read_all(epk_path);
        if (!epk_read.ok()) {
            status = epk_read.status();
            break;
        }
        const std::vector<std::uint8_t>& bytes = epk_read.value();
        auto parsed = codegen::parse_link_image(bytes);
        if (!parsed.ok()) {
            status = fail("w51_epk_export_hash: EPK 解析失败: " +
                          parsed.status().to_string());
            break;
        }
        const codegen::LinkImageSummary& summary = parsed.value();
        if (summary.exports.size() != kExpectedCount) {
            status = fail("w51_epk_export_hash: export 数量 " +
                          std::to_string(summary.exports.size()) + " != " +
                          std::to_string(kExpectedCount));
            break;
        }
        for (std::size_t i = 0; i < kExpectedCount; ++i) {
            if (summary.exports[i].name != expected[i].name ||
                summary.exports[i].guid != expected[i].guid) {
                status = fail(
                    "w51_epk_export_hash: export[" + std::to_string(i) +
                    "]=" + summary.exports[i].name + "@" +
                    summary.exports[i].guid + " 期望 " + expected[i].name +
                    "@" + expected[i].guid);
                break;
            }
        }
        if (!status.ok()) break;
        // 显式启动桩：call C3、push secondC3、help+0x30、help+0x28 = 3。
        if (summary.fixups.size() != 3) {
            status = fail("w51_epk_export_hash: 启动桩 fixup " +
                          std::to_string(summary.fixups.size()) + " != 3");
            break;
        }
        // 导出方法尾声 ret N（ECL callee-clean）。
        std::uint32_t code_data = 0xFFFFFFFFu;
        std::uint32_t code_size = 0;
        for (const codegen::LinkImageRecordInfo& record : summary.records) {
            if (record.name == "code") {
                code_data = record.data_offset;
                code_size = record.data_size;
            }
        }
        if (code_data == 0xFFFFFFFFu) {
            status = fail("w51_epk_export_hash: 缺少 code 记录");
            break;
        }
        std::vector<std::pair<std::uint32_t, const ExpectedExport*>> order;
        for (const codegen::LinkImageExport& export_info : summary.exports) {
            for (const ExpectedExport& item : expected) {
                if (export_info.name == item.name) {
                    order.emplace_back(export_info.entry - code_data, &item);
                }
            }
        }
        std::sort(order.begin(), order.end(),
                  [](const auto& left, const auto& right) {
                      return left.first < right.first;
                  });
        for (std::size_t i = 0; i < order.size(); ++i) {
            const std::uint32_t start = order[i].first;
            const std::uint32_t end =
                i + 1 < order.size() ? order[i + 1].first : code_size;
            bool found = false;
            std::uint32_t cleanup = 0xFFFFFFFFu;
            for (std::uint32_t at = start; at + 6 <= end; ++at) {
                if (bytes[code_data + at] != 0x8B ||
                    bytes[code_data + at + 1] != 0xE5 ||
                    bytes[code_data + at + 2] != 0x5D) {
                    continue;
                }
                if (bytes[code_data + at + 3] == 0xC3) {
                    found = true;
                    cleanup = 0;
                    break;
                }
                if (bytes[code_data + at + 3] == 0xC2) {
                    found = true;
                    cleanup = bytes[code_data + at + 4] |
                              (bytes[code_data + at + 5] << 8);
                    break;
                }
            }
            if (!found || cleanup != order[i].second->cleanup) {
                status = fail(
                    "w51_epk_export_hash: " +
                    std::string(order[i].second->name) + " 尾声 ret=" +
                    (cleanup == 0xFFFFFFFFu ? std::string("?")
                                            : std::to_string(cleanup)) +
                    " 期望 " +
                    std::to_string(order[i].second->cleanup));
                break;
            }
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// G2（W52）：EPK 派发签名键共用 helper。
// 直接用文本工程解析出公开方法 `add(整数型,整数型)->整数型`，
// 计算 `<name>@<MD5(GBK 签名)>`，与 ECL 实测向量一致。
Status test_w52_epk_dispatch_key() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w52_epk_dispatch_key: 临时目录失败");
    const std::string project = common::path_join(directory, "module");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"w52_key\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 add, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 (a ＋ b)\n";
    Status status;
    do {
        if (auto written = w19_write_file(
                common::path_join(project, "配置.config.json"), config);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(common::path_join(project, "代码"),
                                  "程序集1.static.e.txt"),
                code);
            !written.ok()) {
            status = written;
            break;
        }
        auto parsed = text::parse_txt(project);
        if (!parsed.ok()) {
            status = fail("w52_epk_dispatch_key: parse_txt: " +
                          parsed.status().to_string());
            break;
        }
        const ast::Method* add = nullptr;
        for (const ast::Method& method : parsed.value().program.methods) {
            if (ast::string_at(parsed.value().program, method.name) == "add") {
                add = &method;
                break;
            }
        }
        if (add == nullptr) {
            status = fail("w52_epk_dispatch_key: 找不到 add 方法");
            break;
        }
        auto key = codegen::epk_export_key_utf8(parsed.value().program, *add);
        if (!key.ok()) {
            status = fail("w52_epk_dispatch_key: " + key.status().to_string());
            break;
        }
        const std::string expected =
            "add@C6A02E8E2719A1D4730C81EC097EAC6C";
        if (key.value() != expected) {
            status = fail("w52_epk_dispatch_key: key=" + key.value() +
                          " 期望 " + expected);
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// B99：EPK 公开窗口事件方法的空 `this` 类型 0 归一化为整数型。
// ECL `-p edge.e` 黄金（b99 §2.5）：edge.epk 的两个窗口事件 GUID
//   A4DA5842AFCC03D2D65749420FE695E7
//   E28EED580A690F56FED6E37A4C984AB0
// 均等于 MD5(GBK("edge_事件样例_<名>@void/整数型/整数型"))；声明 edge.ec
// 的 this/event_id 为 0x80000301，返回类型保持 0（void）。
Status test_b99_epk_window_type0_signature() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    constexpr std::uint32_t kWindowAssembly = 0x19010FC9u;
    constexpr std::uint32_t kOpen = 0x04010F70u;
    constexpr std::uint32_t kMenu = 0x04010F71u;
    const std::uint32_t params_begin =
        static_cast<std::uint32_t>(program.vars.size());
    for (int i = 0; i < 4; ++i) {
        ast::VarDecl param;
        param.name = builder.intern(i % 2 == 0 ? "this" : "event_id");
        param.type = i % 2 == 0 ? 0u : 0x80000301u;
        program.vars.push_back(param);
    }
    ast::Method open;
    open.name = builder.intern("edge_事件样例_打开新窗口");
    open.tag = kOpen;
    open.owner = kWindowAssembly;
    open.attr = 8u;
    open.ret_type = 0;  // void
    open.params = ast::Range{params_begin, 2};
    program.methods.push_back(open);
    ast::Method menu;
    menu.name = builder.intern("edge_事件样例_菜单弹出");
    menu.tag = kMenu;
    menu.owner = kWindowAssembly;
    menu.attr = 8u;
    menu.ret_type = 0;
    menu.params = ast::Range{params_begin + 2, 2};
    program.methods.push_back(menu);
    ast::Assembly assembly;
    assembly.name = builder.intern("窗口程序集_样例");
    assembly.tag = kWindowAssembly;
    assembly.methods = ast::Range{0, 2};
    program.assemblies.push_back(assembly);

    const auto expect_key = [&](std::size_t index,
                                std::string_view guid,
                                std::string_view what) -> Status {
        auto key = codegen::epk_export_key_utf8(program, program.methods[index]);
        if (!key.ok()) {
            return fail("b99_epk_type0: " + std::string(what) + ": " +
                        key.status().to_string());
        }
        const std::string expected =
            std::string(ast::string_at(program,
                                       program.methods[index].name)) +
            "@" + std::string(guid);
        if (key.value() != expected) {
            return fail("b99_epk_type0: " + std::string(what) + " key=" +
                        key.value() + " 期望 " + expected);
        }
        return {};
    };
    if (auto status =
            expect_key(0, "A4DA5842AFCC03D2D65749420FE695E7", "打开新窗口");
        !status.ok()) {
        return status;
    }
    if (auto status =
            expect_key(1, "E28EED580A690F56FED6E37A4C984AB0", "菜单弹出");
        !status.ok()) {
        return status;
    }

    // 声明 `.ec`：公开导出方法的形参 0→整数型；返回类型保持 0。
    auto declaration = writer::emit_declaration_ec(program, "edge", {});
    if (!declaration.ok()) {
        return fail("b99_epk_type0: 声明生成失败: " +
                    declaration.status().to_string());
    }
    container::Container parsed;
    if (auto status = parsed.parse_buffer(declaration.take()); !status.ok()) {
        return fail("b99_epk_type0: 声明解析失败: " + status.to_string());
    }
    std::optional<std::span<const std::uint8_t>> program_data;
    for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
        if (parsed.segments()[i].type_tag == model::kProgramSegmentTypeTag) {
            program_data = parsed.data(i);
            break;
        }
    }
    if (!program_data.has_value()) {
        return fail("b99_epk_type0: 声明缺少 0x300 段");
    }
    auto segment = model::ProgramSegment::parse(program_data.value());
    if (!segment.ok()) {
        return fail("b99_epk_type0: 0x300 解析失败: " +
                    segment.status().to_string());
    }
    const model::ProgramSegment& info = segment.value();
    if (info.methods.size() != 2) {
        return fail("b99_epk_type0: 声明方法数=" +
                    std::to_string(info.methods.size()));
    }
    for (const model::Method& method : info.methods) {
        if (method.return_type != 0) {
            return fail("b99_epk_type0: 返回类型被改写为 " +
                        std::to_string(method.return_type));
        }
        if (method.params.vars.size() != 2) {
            return fail("b99_epk_type0: 形参数=" +
                        std::to_string(method.params.vars.size()));
        }
        for (const model::Variable& param : method.params.vars) {
            if ((param.type_code & ~0x20000000u) != 0x80000301u) {
                return fail("b99_epk_type0: 声明形参类型=0x" +
                            std::to_string(param.type_code) +
                            "（期望 0x80000301 整数型）");
            }
        }
    }
    return {};
}

// G2（W52）：--epk-dispatch 端到端。
//   1. 文本模块公开 epkadd(a,b)=a+b（避开 krnln 命令 egName `add` 的
//      txt 名称歧义）→ `ecxx epk` 生成 EPK + 声明 .ec；
//   2. 文本消费者导入声明 .ec，`载入易包文件` + `标准输出(epkadd(2,3))`；
//   3. 打开开关：加载 ecxx 生成的 EPK，stdout 逐字节 "5"；
//   4. 未加载/签名不符：运行期 ExitProcess(3)，stderr 含 EPK 名与键。
Status test_w52_epk_dispatch_runtime() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w52_epk_dispatch_runtime: 临时目录失败");
    const std::string module_dir = common::path_join(directory, "module");
    const std::string consumer_dir = common::path_join(directory, "consumer");
    const std::string epk_path = common::path_join(directory, "moduniq.epk");
    const std::string declaration_path =
        common::path_join(directory, "moduniq.ec");
    const std::string exe_path =
        common::path_join(consumer_dir, "consumer.exe");
    const std::string module_config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"moduniq\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 epkadd, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 (a ＋ b)\n";
    std::string declaration_in_json = declaration_path;
    for (char& ch : declaration_in_json) {
        if (ch == '\\') ch = '/';
    }
    const std::string consumer_config =
        "{\n"
        "    \"程序类型\": 0,\n"
        "    \"名称\": \"consuniq\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": [\"" + declaration_in_json + "\"]\n"
        "}\n";
    // ECL 语义：显式名字用于匹配；省略名字按文件名词干注册（只认反斜杠，
    // b99 已对齐）。运行目录不保证
    // 是 exe 目录，载入路径必须写绝对路径。
    std::string epk_in_code = epk_path;
    for (char& ch : epk_in_code) {
        if (ch == '\\') ch = '/';
    }
    const std::string consumer_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 ok, 逻辑型\n"
        "    ok ＝ 载入易包文件 (“" + epk_in_code + "”, “moduniq”)\n"
        "    标准输出 (1, “LOAD=” ＋ 到文本 (ok))\n"
        "    标准输出 (1, “|” ＋ 到文本 (epkadd (2, 3)))\n"
        "    返回 (0)\n";
    Status status;
    do {
        if (auto written = w19_write_file(
                common::path_join(module_dir, "配置.config.json"),
                module_config);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(common::path_join(module_dir, "代码"),
                                  "程序集1.static.e.txt"),
                module_code);
            !written.ok()) {
            status = written;
            break;
        }
        const CliResult epk_build = run_cli({"epk", module_dir, epk_path});
        if (epk_build.code != 0) {
            status = fail("w52_epk_dispatch_runtime: epk exit=" +
                          std::to_string(epk_build.code) + " err=" +
                          epk_build.err);
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(consumer_dir, "配置.config.json"),
                consumer_config);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(common::path_join(consumer_dir, "代码"),
                                  "程序集1.static.e.txt"),
                consumer_code);
            !written.ok()) {
            status = written;
            break;
        }
        const CliResult compiled =
            run_cli({"exe", "--epk-dispatch", consumer_dir, exe_path});
        if (compiled.code != 0 ||
            !exe_build_ok(compiled.out) ||
            compiled.out.find("epk-dispatch=on targets=") ==
                std::string::npos) {
            status = fail(
                "w52_epk_dispatch_runtime: exe exit=" +
                std::to_string(compiled.code) + " out=" + compiled.out +
                " err=" + compiled.err);
            break;
        }
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        // LOAD=真|5（GBK 真 = D5 E6）。
        if (exit_code != 0 || output != "LOAD=\xD5\xE6|5") {
            status = fail("w52_epk_dispatch_runtime: run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
            break;
        }
        // 普通编译的失败路径会弹 ECL 错误框并阻塞自动化；失败场景改用
        // `--debug-build`（stderr + ExitProcess(3)，stdout 必须保留）。
        const std::string debug_exe =
            common::path_join(consumer_dir, "consumer_dbg.exe");
        const CliResult debug_compiled = run_cli(
            {"exe", "--debug-build", "--epk-dispatch", consumer_dir,
             debug_exe});
        if (debug_compiled.code != 0 ||
            !exe_build_ok(debug_compiled.out)) {
            status = fail("w52_epk_dispatch_runtime: debug exe exit=" +
                          std::to_string(debug_compiled.code) + " out=" +
                          debug_compiled.out + " err=" + debug_compiled.err);
            break;
        }
        // 批 86（C86-1）：LinkImage 默认/独立下 EPK 缺包/签名错误由 krnln
        // 运行期接管（ECL 语义，可能模态），ecxx 不再有 658/659 COFF 桩的
        // exit 3/文案。自动化改测编译期硬错误（显式关闭派发，可达调用
        // 必须报错），不运行可能弹模态框的产物。
        const std::string off_exe =
            common::path_join(consumer_dir, "consumer_off.exe");
        const CliResult off_built = run_cli(
            {"exe", "--no-epk-dispatch", consumer_dir, off_exe});
        if (off_built.code != 3 ||
            off_built.err.find("EPK 派发被显式关闭") == std::string::npos) {
            status = fail("w52_epk_dispatch_runtime: no-dispatch exit=" +
                          std::to_string(off_built.code) + " err=" +
                          off_built.err.substr(0, 800));
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// G2（W52）：--no-epk-dispatch 关闭派发（诊断用）。默认普通编译会按
// ECL 对齐自动派发（W58-P2）；R12-10c 起，显式关闭后若可达代码仍调用
// 外部易包方法，编译期直接报错（禁止静默调用本地 19B 空桩）。
Status test_w52_epk_dispatch_default_off() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w52_epk_dispatch_default_off: 临时目录失败");
    }
    const std::string module_dir = common::path_join(directory, "module");
    const std::string consumer_dir = common::path_join(directory, "consumer");
    const std::string epk_path = common::path_join(directory, "moduniq.epk");
    const std::string exe_path =
        common::path_join(consumer_dir, "off.exe");
    const std::string module_config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"moduniq\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 epkadd, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 (a ＋ b)\n";
    std::string declaration_in_json =
        common::path_join(directory, "moduniq.ec");
    for (char& ch : declaration_in_json) {
        if (ch == '\\') ch = '/';
    }
    const std::string consumer_config =
        "{\n"
        "    \"程序类型\": 0,\n"
        "    \"名称\": \"consuniq_off\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": [\"" + declaration_in_json + "\"]\n"
        "}\n";
    const std::string consumer_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    标准输出 (1, 到文本 (epkadd (2, 3)))\n"
        "    返回 (0)\n";
    Status status;
    do {
        if (auto written = w19_write_file(
                common::path_join(module_dir, "配置.config.json"),
                module_config);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(common::path_join(module_dir, "代码"),
                                  "程序集1.static.e.txt"),
                module_code);
            !written.ok()) {
            status = written;
            break;
        }
        if (run_cli({"epk", module_dir, epk_path}).code != 0) {
            status = fail("w52_epk_dispatch_default_off: epk 失败");
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(consumer_dir, "配置.config.json"),
                consumer_config);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(common::path_join(consumer_dir, "代码"),
                                  "程序集1.static.e.txt"),
                consumer_code);
            !written.ok()) {
            status = written;
            break;
        }
        // R12-10c：--no-epk-dispatch 且可达外部方法调用是编译期硬错误，
        // 不再生成“静默调用本地空桩”的 exe。
        const CliResult compiled =
            run_cli({"exe", "--no-epk-dispatch", consumer_dir, exe_path});
        if (compiled.code == 0 ||
            compiled.err.find("EPK 派发被显式关闭") == std::string::npos ||
            compiled.err.find("--no-epk-dispatch") == std::string::npos) {
            status = fail("w52_epk_dispatch_default_off: 未报错 exit=" +
                          std::to_string(compiled.code) + " out=" +
                          compiled.out + " err=" + compiled.err);
            break;
        }
        if (common::path_exists(exe_path)) {
            status = fail("w52_epk_dispatch_default_off: 报错后仍产出 exe");
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// G3（W53）：EPK 生成端——非 krnln 库命令 `MCallLibCmd`
// （eax=库描述表下标、ebx=command.index*4、help+0x08）与导入表两张
// 并列数组（n×DLL 名偏移，随后 n×函数名偏移）。
Status test_w53_epk_mcalllib_import_split() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w53_epk_mcalllib_import_split: 无法创建临时目录");
    }
    const std::string project = common::path_join(directory, "project");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"w53_epk_mcalllib\",\n"
        "    \"支持库\": [\"krnln\", \"spec\"]\n"
        "}\n";
    const std::string dll_text =
        ".版本 2\n"
        "\n"
        ".DLL命令 API_GetTickCount, 整数型, \"kernel32\", "
        "\"GetTickCount\"\n"
        ".DLL命令 API_MessageBoxA, 整数型, \"user32\", \"MessageBoxA\"\n"
        ".参数 窗口句柄, 整数型\n"
        ".参数 内容, 文本型\n"
        ".参数 标题, 文本型\n"
        ".参数 类型, 整数型\n";
    const std::string code_text =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".支持库 spec\n"
        "\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 接口一, 整数型, 公开\n"
        "    延迟 (10)\n"
        "    返回 (API_GetTickCount ())\n"
        ".子程序 接口二, 整数型, 公开\n"
        "    返回 (API_MessageBoxA (0, \"a\", \"b\", 0))\n";
    const std::string epk_path =
        common::path_join(directory, "w53_epk_mcalllib.epk");

    Status status;
    do {
        if (auto written = w19_write_file(
                common::path_join(project, "配置.config.json"), config);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(project, "DLL.e.txt"), dll_text);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(common::path_join(project, "代码"),
                                  "程序集1.static.e.txt"),
                code_text);
            !written.ok()) {
            status = written;
            break;
        }
        const CliResult result = run_cli({"epk", project, epk_path});
        if (result.code != 0) {
            status = fail("w53_epk_mcalllib_import_split: epk exit=" +
                          std::to_string(result.code) + " err=" + result.err);
            break;
        }
        auto read = common::read_all(epk_path);
        if (!read.ok()) {
            status = read.status();
            break;
        }
        const std::vector<std::uint8_t>& bytes = read.value();
        auto parsed = codegen::parse_link_image(bytes);
        if (!parsed.ok()) {
            status = fail("w53: EPK 解析失败: " +
                          parsed.status().to_string());
            break;
        }
        const codegen::LinkImageSummary& summary = parsed.value();
        if (summary.import_count != 2) {
            status = fail("w53: imports=" +
                          std::to_string(summary.import_count) + " != 2");
            break;
        }
        const auto u32 = [&bytes](std::size_t offset) {
            return static_cast<std::uint32_t>(bytes[offset]) |
                   (static_cast<std::uint32_t>(bytes[offset + 1]) << 8) |
                   (static_cast<std::uint32_t>(bytes[offset + 2]) << 16) |
                   (static_cast<std::uint32_t>(bytes[offset + 3]) << 24);
        };
        std::uint32_t const_base = 0;
        std::size_t const_size = 0;
        std::uint32_t code_base = 0;
        std::size_t code_size = 0;
        for (const codegen::LinkImageRecordInfo& record : summary.records) {
            if (record.name == "const") {
                const_base = record.data_offset;
                const_size = record.data_size;
            }
            if (record.name == "code") {
                code_base = record.data_offset;
                code_size = record.data_size;
            }
        }
        const auto const_string = [&bytes, const_base,
                                   const_size](std::uint32_t offset) {
            std::string text;
            if (offset >= const_size) return text;
            for (std::size_t at = const_base + offset;
                 at < const_base + const_size && bytes[at] != 0; ++at) {
                text.push_back(static_cast<char>(bytes[at]));
            }
            return text;
        };
        // 两张并列数组：DLL 名区在 0x58..0x60，函数名区在 0x60..0x68。
        const std::string dll0 = const_string(u32(0x58));
        const std::string dll1 = const_string(u32(0x5C));
        const std::string func0 = const_string(u32(0x60));
        const std::string func1 = const_string(u32(0x64));
        const auto dll_ok = [](const std::string& name) {
            return name.rfind("kernel32", 0) == 0 ||
                   name.rfind("user32", 0) == 0 ||
                   name.rfind("User32", 0) == 0;
        };
        if (!dll_ok(dll0) || !dll_ok(dll1)) {
            status = fail("w53: 导入表 DLL 区不是两张数组 dll0=" + dll0 +
                          " dll1=" + dll1);
            break;
        }
        if (func0 != "GetTickCount" || func1 != "MessageBoxA") {
            status = fail("w53: 导入表函数名区 func0=" + func0 +
                          " func1=" + func1);
            break;
        }
        // MCallLibCmd：spec `取文本` 的 ebx = index*4，eax = 库表下标 1。
        auto spec = libmeta::load_library("spec");
        if (!spec.ok()) {
            status = fail("w53: 无法读取 spec 元数据");
            break;
        }
        std::uint32_t text_index = 0xFFFFFFFFu;
        for (std::size_t i = 0; i < spec.value()->commands.size(); ++i) {
            if (spec.value()->commands[i].name == "延迟") {
                text_index = static_cast<std::uint32_t>(i);
                break;
            }
        }
        if (text_index == 0xFFFFFFFFu) {
            status = fail("w53: spec 元数据缺少 延迟");
            break;
        }
        const std::uint32_t ebx = text_index * 4;
        bool mcalllib = false;
        for (std::size_t at = 0; at + 12 <= code_size; ++at) {
            // 6A 01; BB <ebx>; B8 01 00 00 00
            if (bytes[code_base + at] != 0x6A ||
                bytes[code_base + at + 1] != 0x01 ||
                bytes[code_base + at + 2] != 0xBB) {
                continue;
            }
            const std::uint32_t got_ebx = u32(code_base + at + 3);
            if (got_ebx != ebx) continue;
            if (bytes[code_base + at + 7] != 0xB8) continue;
            if (u32(code_base + at + 8) != 1u) continue;
            mcalllib = true;
            break;
        }
        if (!mcalllib) {
            status = fail("w53: 未找到 MCallLibCmd 序列 "
                          "(push 1; mov ebx," + std::to_string(ebx) +
                          "; mov eax,1)");
            break;
        }
        // help 0x08 thunk 必须进入 code fixup kind0。
        bool help8 = false;
        for (const codegen::LinkImageFixup& fixup : summary.fixups) {
            if (fixup.kind != 0) continue;
            if (u32(code_base + fixup.code_offset) == 8u) {
                help8 = true;
                break;
            }
        }
        if (!help8) {
            status = fail("w53: 缺少 help+0x08 thunk fixup");
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// G3（W53）：模块工程 export 只含本工程公开方法；0x0C 模块导入方法
// TAG（imported_method_tags）即使 attr&8 也不得写入 export。
Status test_w53_epk_export_own_only() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));

    ast::Assembly assembly;
    assembly.tag = 0x09000001u;
    assembly.methods = ast::Range{0, 2};
    program.assemblies.push_back(assembly);

    ast::Method own;
    own.tag = 0x04000010u;
    own.owner = assembly.tag;
    own.attr = 8;
    own.ret_type = 0;
    own.name = builder.intern("own");
    ast::Method imported;
    imported.tag = 0x04000011u;
    imported.owner = assembly.tag;
    imported.attr = 8;
    imported.ret_type = 0;
    imported.name = builder.intern("imported");
    program.methods.push_back(own);
    program.methods.push_back(imported);
    assembly.methods = ast::Range{0, 2};
    program.assemblies[0] = assembly;

    codegen::ProgramObject object;
    object.code = {0xC3};
    object.startup_method = "own";
    object.head0 = 0;
    object.methods.push_back(
        codegen::ProgramMethodInfo{own.tag, 0, 0, 1, "own", true});
    object.methods.push_back(
        codegen::ProgramMethodInfo{imported.tag, 1, 0, 1, "imported", false});

    std::vector<std::uint32_t> imported_tags{imported.tag};
    codegen::LinkImageOptions options;
    options.module = true;
    options.imported_method_tags = &imported_tags;
    auto image = codegen::emit_link_image(program, object, options);
    if (!image.ok()) {
        return fail("w53_epk_export_own_only: emit_link_image 失败: " +
                    image.status().to_string());
    }
    const std::vector<codegen::LinkImageExport>& exports =
        image.value().summary.exports;
    if (exports.size() != 1 || exports[0].name != "own") {
        return fail("w53_epk_export_own_only: exports=" +
                    std::to_string(exports.size()) +
                    "（应只含 own）");
    }
    return {};
}

// G3（W53）：声明 `.ec` 的库表由公开签名实际用到的库决定，并把类型码
// 的库下标重写为新表序号（ECL web.ec: 工程库表 3 → 声明表 2）。
Status test_w53_epk_declaration_libraries() {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.libraries.push_back(builder.intern("spec"));
    program.libraries.push_back(builder.intern("eDB"));

    ast::Assembly assembly;
    assembly.tag = 0x09000001u;
    assembly.methods = ast::Range{0, 1};
    program.assemblies.push_back(assembly);

    // 参数类型 0x00030001 = 工程库表第 3 项 eDB 的类型 1。
    ast::VarDecl param;
    param.tag = 0x25000001u;
    param.type = 0x00030001u;
    param.name = builder.intern("db");
    program.vars.push_back(param);
    ast::Method method;
    method.tag = 0x04000020u;
    method.owner = assembly.tag;
    method.attr = 8;
    method.ret_type = 0;
    method.name = builder.intern("decl");
    method.params = ast::Range{0, 1};
    program.methods.push_back(method);

    auto declaration = writer::emit_declaration_ec(program, "declmod", {});
    if (!declaration.ok()) {
        return fail("w53_epk_declaration_libraries: " +
                    declaration.status().to_string());
    }
    std::vector<std::uint8_t> bytes = declaration.take();
    container::Container parsed;
    if (!parsed.parse_buffer(std::move(bytes)).ok()) {
        return fail("w53_epk_declaration_libraries: 声明 .ec 解析失败");
    }
    std::optional<std::span<const std::uint8_t>> program_data;
    for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
        if (parsed.segments()[i].type_tag ==
            model::kProgramSegmentTypeTag) {
            program_data = parsed.data(i);
            break;
        }
    }
    if (!program_data.has_value()) {
        return fail("w53_epk_declaration_libraries: 缺少 0x300 段");
    }
    auto segment = model::ProgramSegment::parse(program_data.value());
    if (!segment.ok()) {
        return fail("w53_epk_declaration_libraries: 0x300 解析失败: " +
                    segment.status().to_string());
    }
    const model::ProgramSegment& info = segment.value();
    if (info.support_libs.size() != 2 ||
        info.support_libs[0].short_name != "krnln" ||
        info.support_libs[1].short_name != "eDB") {
        return fail("w53_epk_declaration_libraries: 库表不是 krnln+eDB");
    }
    if (info.methods.size() != 1 || info.methods[0].params.vars.size() != 1) {
        return fail("w53_epk_declaration_libraries: 方法/参数记录缺失");
    }
    const std::uint32_t type_code =
        info.methods[0].params.vars[0].type_code & ~0x20000000u;
    if (((type_code >> 16) & 0xFFFFu) != 2u) {
        return fail("w53_epk_declaration_libraries: 参数类型库下标未重写为 2"
                    "（实际 0x" + std::to_string(type_code) + "）");
    }
    return {};
}

// C（2026-12-16）：声明 `.ec` 必须导出“导出方法形参/返回类型引用的自定义
// 数据类型”，并沿类型成员传递闭包，命中类型置 flag=0x1；库表包含类型成员
// 引用的支持库。ECL 实测（`main_fix.e` → `bak.ec`）：源 `.e` 的 4 个
// flag=0 类型 0x4106C770..0x4106C773 因导出方法形参 0x4106C773（成员再
// 引用 770/771/772）全部进入声明 `.ec` 且 flag=0x1，lib 表含成员引用的
// eGrid。公开类程序集仍不进入声明（回归）。
Status test_epk_decl_export_signature_types() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("epk_decl_export_signature_types: 无法创建临时目录");
    }
    const std::string project = common::path_join(directory, "module");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"epk_decl_export_signature_types\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\", \"eDB\"],\n"
        "    \"模块\": []\n"
        "}\n";
    // 内层类型（未标公开）被外层类型的成员引用；外层类型含一个 eDB
    // `记录集` 成员。导出方法只引用外层类型，两者都必须进入声明。
    const std::string types =
        ".版本 2\n"
        ".数据类型 内层类型\n"
        ".成员 值, 整数型\n"
        ".数据类型 外层类型\n"
        ".成员 内, 内层类型\n"
        ".成员 记录, 记录集\n";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".支持库 eDB\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 取外层, 外层类型, 公开\n"
        ".局部变量 x, 外层类型\n"
        "    返回 (x)\n";
    // 公开类（0x49 程序集）不进入声明（回归）。
    const std::string klass =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 公开类, 公开\n"
        ".程序集变量 n, 整数型\n"
        ".子程序 _初始化\n"
        ".子程序 _销毁\n";
    const std::string epk_path =
        common::path_join(directory, "epk_decl_export_signature_types.epk");
    const std::string decl_path =
        common::path_join(directory, "epk_decl_export_signature_types.ec");
    Status status;
    do {
        if (auto written = w19_write_file(
                common::path_join(project, "配置.config.json"), config);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(common::path_join(project, "代码"),
                                  "程序集1.static.e.txt"),
                code);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(project, "自定义类型.e.txt"), types);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(common::path_join(project, "代码"),
                                  "公开类.class.e.txt"),
                klass);
            !written.ok()) {
            status = written;
            break;
        }
        const CliResult result = run_cli({"epk", project, epk_path});
        if (result.code != 0) {
            status = fail("epk_decl_export_signature_types: epk exit=" +
                          std::to_string(result.code) + " err=" + result.err);
            break;
        }
        auto decl_read = common::read_all(decl_path);
        if (!decl_read.ok()) {
            status = fail("epk_decl_export_signature_types: 缺少声明 .ec");
            break;
        }
        std::vector<std::uint8_t> bytes = decl_read.value();
        container::Container parsed;
        if (!parsed.parse_buffer(std::move(bytes)).ok()) {
            status = fail("epk_decl_export_signature_types: 声明容器解析失败");
            break;
        }
        std::optional<std::span<const std::uint8_t>> program_data;
        for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
            if (parsed.segments()[i].type_tag ==
                model::kProgramSegmentTypeTag) {
                program_data = parsed.data(i);
                break;
            }
        }
        if (!program_data.has_value()) {
            status = fail("epk_decl_export_signature_types: 缺少 0x300 段");
            break;
        }
        auto segment = model::ProgramSegment::parse(program_data.value());
        if (!segment.ok()) {
            status = fail(
                "epk_decl_export_signature_types: 0x300 解析失败: " +
                segment.status().to_string());
            break;
        }
        const model::ProgramSegment& info = segment.value();
        if (info.types.size() != 2) {
            status = fail("epk_decl_export_signature_types: 类型数 " +
                          std::to_string(info.types.size()) + " != 2");
            break;
        }
        const model::TypeDecl& inner = info.types[0];
        const model::TypeDecl& outer = info.types[1];
        if (inner.name != "内层类型" || (inner.flag & 1u) == 0 ||
            inner.members.vars.size() != 1) {
            status = fail(
                "epk_decl_export_signature_types: 内层类型不符 name=" +
                inner.name + " flag=" + std::to_string(inner.flag) +
                " members=" + std::to_string(inner.members.vars.size()));
            break;
        }
        if (outer.name != "外层类型" || (outer.flag & 1u) == 0 ||
            outer.members.vars.size() != 2) {
            status = fail(
                "epk_decl_export_signature_types: 外层类型不符 name=" +
                outer.name + " flag=" + std::to_string(outer.flag) +
                " members=" + std::to_string(outer.members.vars.size()));
            break;
        }
        // 成员闭包：外层成员引用内层类型；记录集成员指向 eDB（库序号 2）。
        if (outer.members.vars[0].type_code != inner.tag) {
            status = fail(
                "epk_decl_export_signature_types: 外层成员内层类型码 0x" +
                std::to_string(outer.members.vars[0].type_code) +
                " != 内层 TAG 0x" + std::to_string(inner.tag));
            break;
        }
        const std::uint32_t record_lib =
            (outer.members.vars[1].type_code >> 16) & 0xFFFFu;
        if (record_lib != 2u) {
            status = fail(
                "epk_decl_export_signature_types: 记录集成员库序号 " +
                std::to_string(record_lib) + " != 2（eDB）");
            break;
        }
        // 库表：krnln + eDB（eDB 只能由类型成员 记录集 引入）。
        if (info.support_libs.size() != 2 ||
            info.support_libs[0].short_name != "krnln" ||
            info.support_libs[1].short_name != "eDB") {
            std::string names;
            for (const model::SupportLib& library : info.support_libs) {
                if (!names.empty()) names += ",";
                names += library.short_name;
            }
            status = fail("epk_decl_export_signature_types: 库表=" + names +
                          "（期望 krnln,eDB）");
            break;
        }
        // 公开类程序集不进入声明（只有声明合成程序集与 1 个导出方法）。
        if (info.assemblies.size() != 1 || info.methods.size() != 1 ||
            info.methods[0].name != "取外层") {
            status = fail(
                "epk_decl_export_signature_types: 程序集/方法=" +
                std::to_string(info.assemblies.size()) + "/" +
                std::to_string(info.methods.size()) + "（期望 1/1 取外层）");
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// W10c 实现在本文件末尾（需先声明以便挂到 W18 快速段）。
// W53/G3-B：krnln 运行期命令表 OBJ（help+0x0c）。表项来自本机 krnln
// 元数据 + krnln_static.lib 符号；验证表符号与某个真实命令入口被引用。
Status test_w53_epk_krnln_table_object() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w53_epk_krnln_table_object: 无法创建临时目录");
    }
    const std::string obj_path = common::path_join(directory, "tbl.obj");
    Status status;
    do {
        auto built = codegen::compile_epk_krnln_table(obj_path);
        if (!built.ok()) {
            status = fail("w53_epk_krnln_table_object: " +
                          built.status().to_string());
            break;
        }
        auto bytes = common::read_all(obj_path);
        if (!bytes.ok()) {
            status = bytes.status();
            break;
        }
        const std::string raw(
            reinterpret_cast<const char*>(bytes.value().data()),
            bytes.value().size());
        if (raw.find("___ecxx_krnln_cmd_table") == std::string::npos) {
            status = fail("w53_epk_krnln_table_object: 缺少表符号");
            break;
        }
        // 命令 65（取运行目录 / GetRunPath）必须被解析进表；长符号名在
        // COFF string table 中。
        if (raw.find("_krnln_fnGetRunPath") == std::string::npos) {
            status = fail("w53_epk_krnln_table_object: 缺少 "
                          "_krnln_fnGetRunPath 重定位");
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// W53/G3-B：消费端通过 krnln 命令表派发 EPK 方法（help+0x0c）。
// 公开方法 `chr65(n)` 调用 `字符(n)`；消费者派发 65/66 应输出 A|B。
Status test_w53_epk_dispatch_krnln_runtime() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w53_epk_dispatch_krnln_runtime: 临时目录失败");
    }
    const std::string module_dir = common::path_join(directory, "module");
    const std::string consumer_dir = common::path_join(directory, "consumer");
    const std::string epk_path = common::path_join(directory, "w53rt.epk");
    const std::string declaration_path =
        common::path_join(directory, "w53rt.ec");
    const std::string exe_path = common::path_join(consumer_dir, "w53rt.exe");
    const std::string module_config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"w53rt\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 chr65, 文本型, 公开\n"
        ".参数 n, 整数型\n"
        "    返回 (字符 (n))\n";
    std::string declaration_in_json = declaration_path;
    for (char& ch : declaration_in_json) {
        if (ch == '\\') ch = '/';
    }
    const std::string consumer_config =
        "{\n"
        "    \"程序类型\": 0,\n"
        "    \"名称\": \"w53rtc\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": [\"" + declaration_in_json + "\"]\n"
        "}\n";
    std::string epk_in_code = epk_path;
    for (char& ch : epk_in_code) {
        if (ch == '\\') ch = '/';
    }
    const std::string consumer_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    载入易包文件 (“" + epk_in_code + "”, “w53rt”)\n"
        "    标准输出 (1, chr65 (65) ＋ “|” ＋ chr65 (66))\n"
        "    返回 (0)\n";
    Status status;
    do {
        if (auto written = w19_write_file(
                common::path_join(module_dir, "配置.config.json"),
                module_config);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(common::path_join(module_dir, "代码"),
                                  "程序集1.static.e.txt"),
                module_code);
            !written.ok()) {
            status = written;
            break;
        }
        const CliResult epk_build = run_cli({"epk", module_dir, epk_path});
        if (epk_build.code != 0) {
            status = fail("w53_epk_dispatch_krnln_runtime: epk exit=" +
                          std::to_string(epk_build.code) + " err=" +
                          epk_build.err);
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(consumer_dir, "配置.config.json"),
                consumer_config);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(common::path_join(consumer_dir, "代码"),
                                  "程序集1.static.e.txt"),
                consumer_code);
            !written.ok()) {
            status = written;
            break;
        }
        const CliResult compiled =
            run_cli({"exe", "--epk-dispatch", consumer_dir, exe_path});
        // 批 86（C86-1）：LinkImage 原生 import/help+0x34 派发，不再有
        // COFF 的 krnln 运行期命令表（`epk_krnln_table=`）。
        if (compiled.code != 0 || !exe_build_ok(compiled.out) ||
            compiled.out.find("epk-dispatch=on") == std::string::npos) {
            status = fail(
                "w53_epk_dispatch_krnln_runtime: exe exit=" +
                std::to_string(compiled.code) + " out=" + compiled.out +
                " err=" + compiled.err);
            break;
        }
        auto epk_bytes = common::read_all(epk_path);
        if (!epk_bytes.ok()) {
            status = epk_bytes.status();
            break;
        }
        const std::string deployed_epk =
            common::path_join(consumer_dir, "w53rt.epk");
        if (auto written =
                common::write_all(deployed_epk, epk_bytes.value());
            !written.ok()) {
            status = written;
            break;
        }
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        if (exit_code != 0 || output != "A|B") {
            status = fail("w53_epk_dispatch_krnln_runtime: run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// ---------- W54/G3-C：类对象/启动、数组外部帧、@reloc1 ----------



// 生成模块工程 + `ecxx epk`，返回 EPK/声明路径。

// 生成消费者（--epk-dispatch）并把 EPK 放到 exe 同目录。




// G3-C：导出方法数组形参 4B 外部帧（模块 EPK 生成 + 消费端派发）。
// 模块公开方法对“文本型数组”形参执行 `加入成员` 后返回元素数；消费者
// 传本地 3 元素数组，期望 4。内部 8B 帧/派发端 8B 帧都会在此失败。
Status test_w54_epk_array_param_external_frame() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w54_epk_array_param_external_frame: 临时目录失败");
    }
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 追加计数, 整数型, 公开\n"
        ".参数 数据, 文本型, 数组\n"
        "    加入成员 (数据, “d”)\n"
        "    返回 (取数组成员数 (数据))\n";
    const std::string consumer_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 a, 文本型, , \"0\"\n"
        "    重定义数组 (a, 假, 3)\n"
        "    a [1] ＝ “a”\n"
        "    a [2] ＝ “b”\n"
        "    a [3] ＝ “c”\n"
        "    载入易包文件 (“w54arr.epk”, )\n"
        "    标准输出 (1, 到文本 (追加计数 (a)))\n"
        "    返回 (0)\n";
    Status status;
    std::string epk_path;
    std::string declaration_path;
    std::string exe_path;
    do {
        status = w54_build_module_epk(directory, "w54arr", module_code,
                                      std::string(), std::string(),
                                      &epk_path, &declaration_path);
        if (!status.ok()) break;
        status = w54_build_consumer(directory, "w54arrc", declaration_path,
                                    epk_path, consumer_code, &exe_path);
        if (!status.ok()) break;
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        if (exit_code != 0 || output != "4") {
            status = fail(
                "w54_epk_array_param_external_frame: run exit=" +
                std::to_string(exit_code) + " out=" + w18_escape(output));
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// B132：EPK 外部派发的可空数组形参必须携带 4B 存在标志（先压标志、后压
// 槽地址），与 `link_image_cleanup_bytes`（被调方 `ret N`）同口径。
// 修复前 EPK 调用方只压 4B 槽地址，callee `ret 8` 大于实参帧 → codegen
// 报 "LinkImage callee-clean 槽 8 大于调用方实参帧 4"（关检融合大样本
// `功能_取申报要素录入状态V2` 的真实签名 `参考 可空 整数型 数组`）。
// 本用例覆盖 present（返回 3）与省略（标志 0，返回 0）两条路径。
Status test_b132_epk_optional_array_flag() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b132_epk_optional_array_flag: 临时目录失败");
    }
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 可空数组计数, 整数型, 公开\n"
        ".参数 数据, 整数型, 数组 可空\n"
        "    返回 (取数组成员数 (数据))\n";
    const std::string consumer_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 a, 整数型, , \"0\"\n"
        "    重定义数组 (a, 假, 3)\n"
        "    载入易包文件 (“b132arr.epk”, )\n"
        "    标准输出 (1, 到文本 (可空数组计数 (a)))\n"
        "    标准输出 (1, “|”)\n"
        "    标准输出 (1, 到文本 (可空数组计数 ()))\n"
        "    返回 (0)\n";
    Status status;
    std::string epk_path;
    std::string declaration_path;
    std::string exe_path;
    do {
        status = w54_build_module_epk(directory, "b132arr", module_code,
                                      std::string(), std::string(),
                                      &epk_path, &declaration_path);
        if (!status.ok()) break;
        status = w54_build_consumer(directory, "b132arrc", declaration_path,
                                    epk_path, consumer_code, &exe_path);
        if (!status.ok()) break;
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        if (exit_code != 0 || output != "3|0") {
            status = fail(
                "b132_epk_optional_array_flag: run exit=" +
                std::to_string(exit_code) + " out=" + w18_escape(output));
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// G3-C：@reloc1 两表。
//   A) 含 DLL 导入的模块 EPK：表 2 至少 1 项且落在 code 内；运行常量
//      文本长度（code fixup kind1）得到 10。
//   B) 无 _启动子程序 的自动启动桩：表 1 至少 1 项（push 0 立即数）且在
//      code 内。真实 ECL EPK（other_tool：n1=442/n2=1229）同路径加载。
Status test_w54_epk_reloc1_tables() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w54_epk_reloc1_tables: 临时目录失败");
    }
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 常量长度, 整数型, 公开\n"
        ".局部变量 t, 整数型\n"
        "    t ＝ API_GetTickCount ()\n"
        "    返回 (取文本长度 (“hello-常量”) ＋ t － t)\n";
    const std::string dll_text =
        ".版本 2\n"
        ".DLL命令 API_GetTickCount, 整数型, \"kernel32\", "
        "\"GetTickCount\"\n";
    const std::string consumer_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    载入易包文件 (“w54rel.epk”, )\n"
        "    标准输出 (1, 到文本 (常量长度 ()))\n"
        "    返回 (0)\n";
    Status status;
    std::string epk_path;
    std::string declaration_path;
    do {
        status = w54_build_module_epk(directory, "w54rel", module_code,
                                      dll_text, std::string(), &epk_path,
                                      &declaration_path);
        if (!status.ok()) break;
        auto bytes = common::read_all(epk_path);
        if (!bytes.ok()) {
            status = bytes.status();
            break;
        }
        auto parsed = codegen::parse_link_image(bytes.value());
        if (!parsed.ok()) {
            status = fail("w54_epk_reloc1_tables: 解析失败: " +
                          parsed.status().to_string());
            break;
        }
        const codegen::LinkImageSummary& summary = parsed.value();
        const codegen::LinkImageRecordInfo* code =
            w54_find_record(summary, "code");
        const codegen::LinkImageRecordInfo* reloc =
            w54_find_record(summary, "@reloc1");
        if (code == nullptr || reloc == nullptr || reloc->data_size < 8) {
            status = fail("w54_epk_reloc1_tables: 缺少 code/@reloc1 记录");
            break;
        }
        const std::size_t base = reloc->data_offset;
        const std::uint32_t n1 = w54_u32(bytes.value(), base);
        const std::size_t n2_pos = base + 4 + 4 * static_cast<std::size_t>(n1);
        if (n2_pos + 4 > base + reloc->data_size) {
            status = fail("w54_epk_reloc1_tables: 表 1 长度越界");
            break;
        }
        const std::uint32_t n2 = w54_u32(bytes.value(), n2_pos);
        if (n2 == 0) {
            status = fail("w54_epk_reloc1_tables: 表 2 为空（DLL 导入应产生）");
            break;
        }
        for (std::uint32_t i = 0; i < n2; ++i) {
            const std::uint32_t entry =
                w54_u32(bytes.value(), n2_pos + 4 + 4 * i);
            if (entry + 4 > code->data_size) {
                status = fail("w54_epk_reloc1_tables: 表 2 偏移越界");
                break;
            }
        }
        if (!status.ok()) break;
        std::string exe_path;
        status = w54_build_consumer(directory, "w54relc", declaration_path,
                                    epk_path, consumer_code, &exe_path);
        if (!status.ok()) break;
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        if (exit_code != 0 || output != "10") {
            status = fail("w54_epk_reloc1_tables: run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
            break;
        }

        // B) 自动启动桩（无 _启动子程序）产生 @reloc1 表 1。
        const std::string auto_code =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 程序集1\n"
            ".子程序 _启动子程序, 整数型\n"
            "    返回 (0)\n"
            ".子程序 常量长度, 整数型, 公开\n"
            "    返回 (取文本长度 (“hello-常量”))\n";
        std::string auto_epk;
        std::string auto_decl;
        status = w54_build_module_epk(directory, "w54rel1", auto_code,
                                      std::string(), std::string(),
                                      &auto_epk, &auto_decl);
        if (!status.ok()) break;
        auto auto_bytes = common::read_all(auto_epk);
        if (!auto_bytes.ok()) {
            status = auto_bytes.status();
            break;
        }
        auto auto_parsed = codegen::parse_link_image(auto_bytes.value());
        if (!auto_parsed.ok()) {
            status = fail("w54_epk_reloc1_tables: 自动桩解析失败: " +
                          auto_parsed.status().to_string());
            break;
        }
        const codegen::LinkImageRecordInfo* auto_code_rec =
            w54_find_record(auto_parsed.value(), "code");
        const codegen::LinkImageRecordInfo* auto_reloc =
            w54_find_record(auto_parsed.value(), "@reloc1");
        // 方案 A：无 `_启动子程序` 的无窗口 EPK/易模块自动桩不再调用
        // MLoadBeginWin(NULL)（krnln 会弹运行时错误框，c2g 实测挂起），
        // 因此模块 EPK 不产生 @reloc1 表 1。
        if (auto_code_rec == nullptr) {
            status = fail("w54_epk_reloc1_tables: 自动桩缺少 code");
            break;
        }
        if (auto_reloc != nullptr) {
            status = fail(
                "w54_epk_reloc1_tables: 无窗口模块自动桩不应有 @reloc1");
            break;
        }
        // 表 1 语义仍由非模块 LinkImage 的自动桩覆盖（MLoadBeginWin 的
        // `push 0` 立即数）。EPK 现在要求 `_启动子程序`，把同一工程源码
        // 换回无入口版本后走 `link-image`（非 --module，不做入口校验）。
        const std::string auto_project =
            common::path_join(directory, "w54rel1");
        const std::string image_auto_code =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 程序集1\n"
            ".子程序 常量长度, 整数型, 公开\n"
            "    返回 (取文本长度 (“hello-常量”))\n";
        if (auto write_status = w54_write_source(
                auto_project,
                common::path_join("代码", "程序集1.static.e.txt"),
                image_auto_code);
            !write_status.ok()) {
            status = write_status;
            break;
        }
        const std::string auto_bin =
            common::path_join(directory, "w54rel1.bin");
        const CliResult auto_image =
            run_cli({"link-image", auto_project, auto_bin});
        if (auto_image.code != 0) {
            status = fail("w54_epk_reloc1_tables: link-image 自动桩 exit=" +
                          std::to_string(auto_image.code) + " err=" +
                          auto_image.err);
            break;
        }
        auto auto_image_bytes = common::read_all(auto_bin);
        if (!auto_image_bytes.ok()) {
            status = auto_image_bytes.status();
            break;
        }
        auto auto_image_parsed =
            codegen::parse_link_image(auto_image_bytes.value());
        if (!auto_image_parsed.ok()) {
            status = fail("w54_epk_reloc1_tables: link-image 解析失败: " +
                          auto_image_parsed.status().to_string());
            break;
        }
        const codegen::LinkImageRecordInfo* image_code_rec =
            w54_find_record(auto_image_parsed.value(), "code");
        const codegen::LinkImageRecordInfo* image_reloc =
            w54_find_record(auto_image_parsed.value(), "@reloc1");
        if (image_code_rec == nullptr || image_reloc == nullptr ||
            image_reloc->data_size < 8) {
            status = fail("w54_epk_reloc1_tables: 自动桩缺少 @reloc1");
            break;
        }
        const std::uint32_t auto_n1 =
            w54_u32(auto_image_bytes.value(), image_reloc->data_offset);
        if (auto_n1 == 0) {
            status = fail("w54_epk_reloc1_tables: 表 1 为空");
            break;
        }
        for (std::uint32_t i = 0; i < auto_n1; ++i) {
            const std::uint32_t entry = w54_u32(
                auto_image_bytes.value(), image_reloc->data_offset + 4 + 4 * i);
            if (entry + 4 > image_code_rec->data_size) {
                status = fail("w54_epk_reloc1_tables: 表 1 偏移越界");
                break;
            }
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// G3-C：启动初始化顺序 + 类对象/方法表。
// 模块 `_启动子程序` 把程序集逻辑变量置真；公开方法读它，另一个公开方法
// 创建局部类对象并调用其方法。消费者默认启动（不设 SKIP）派发后应得到
// “真|7”，证明 EPK 启动桩先于导出方法执行且类对象/方法表可用。
Status test_w54_epk_startup_class_object() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w54_epk_startup_class_object: 临时目录失败");
    }
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".程序集变量 g_已启动, 逻辑型\n"
        ".子程序 _启动子程序, 整数型\n"
        "    g_已启动 ＝ 真\n"
        "    返回 (0)\n"
        ".子程序 已启动, 逻辑型, 公开\n"
        "    返回 (g_已启动)\n"
        ".子程序 类计算, 整数型, 公开\n"
        ".局部变量 c, 类_计数器\n"
        "    c.置值 (7)\n"
        "    返回 (c.取值 ())\n";
    const std::string class_text =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 类_计数器\n"
        ".程序集变量 m_值, 整数型\n"
        ".子程序 置值\n"
        ".参数 v, 整数型\n"
        "    m_值 ＝ v\n"
        ".子程序 取值, 整数型\n"
        "    返回 (m_值)\n";
    const std::string consumer_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    载入易包文件 (“w54start.epk”, )\n"
        "    标准输出 (1, 到文本 (已启动 ()) ＋ “|” ＋ 到文本 (类计算 ()))\n"
        "    返回 (0)\n";
    Status status;
    std::string epk_path;
    std::string declaration_path;
    std::string exe_path;
    do {
        status = w54_build_module_epk(directory, "w54start", module_code,
                                      std::string(), class_text, &epk_path,
                                      &declaration_path);
        if (!status.ok()) break;
        status = w54_build_consumer(directory, "w54startc", declaration_path,
                                    epk_path, consumer_code, &exe_path);
        if (!status.ok()) break;
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        // “真” 的 GBK 字节为 D5 E6。
        const std::string expected = "\xD5\xE6|7";
        if (exit_code != 0 || output != expected) {
            status = fail("w54_epk_startup_class_object: run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}


// 模块工程 + 全局类变量（w54_build_module_epk 不写 全局变量.e.txt）。
namespace {
Status w54_write_global_class_module(const std::string& directory,
                                     const std::string& name,
                                     const std::string& module_code,
                                     const std::string& class_text,
                                     std::string* epk_path,
                                     std::string* declaration_path) {
    const std::string project = common::path_join(directory, name);
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"" + name + "\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    if (auto status = w19_write_file(
            common::path_join(project, "配置.config.json"), config);
        !status.ok()) {
        return status;
    }
    if (auto status = w54_write_source(
            project, common::path_join("代码", "程序集1.static.e.txt"),
            module_code);
        !status.ok()) {
        return status;
    }
    if (auto status = w54_write_source(
            project, common::path_join("代码", "类_计数器.class.e.txt"),
            class_text);
        !status.ok()) {
        return status;
    }
    if (auto status = w54_write_source(
            project, "全局变量.e.txt",
            ".版本 2\n\n.全局变量 gc, 类_计数器\n");
        !status.ok()) {
        return status;
    }
    *epk_path = common::path_join(directory, name + ".epk");
    *declaration_path = common::path_join(directory, name + ".ec");
    const CliResult built = run_cli({"epk", project, *epk_path});
    if (built.code != 0) {
        return fail("w54 global-class epk " + name + ": exit=" +
                    std::to_string(built.code) + " err=" + built.err);
    }
    return {};
}
}  // namespace


// 方案 A + C90-2：EPK 类全局变量的独立 init/cleanup 片段。
//   * 模块启动方法不再注入全局构造/析构；
//   * code 布局 = 用户方法 | C3 C3 | init 片段 | cleanup 片段 | 启动桩 |
//     help thunk（b90-module-init.md §2.1/§2.3）；
//   * 启动桩在 MOtherHelp(3) 前 `call <init>`，`push <cleanup>` 由
//     MOtherHelp(3) 注册；无 `_启动子程序` 时不 `call method0`，也不生成
//     MLoadBeginWin(NULL)（无窗口模块会弹错误框）；
//   * 片段保存/恢复 ebx/esi/edi，末尾 ret。
Status test_w54_epk_global_class_init_layout() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w54_epk_global_class_init_layout: 临时目录失败");
    }
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 use_gc, 整数型, 公开\n"
        "    返回 (gc.mark ())\n";
    const std::string class_text =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 类_计数器\n"
        ".程序集变量 m_值, 整数型\n"
        ".子程序 _初始化\n"
        "    m_值 ＝ 0\n"
        ".子程序 mark, 整数型, 公开\n"
        "    m_值 ＝ m_值 ＋ 1\n"
        "    返回 (m_值)\n";
    Status status;
    std::string epk_path;
    std::string declaration_path;
    do {
        status = w54_write_global_class_module(
            directory, "w54ginit", module_code, class_text, &epk_path,
            &declaration_path);
        if (!status.ok()) break;
        const CliResult dump =
            run_cli({"epk", common::path_join(directory, "w54ginit"),
                     epk_path, "--dump"});
        if (dump.code != 0) {
            status = fail("w54_epk_global_class_init_layout: epk exit=" +
                          std::to_string(dump.code) + " err=" + dump.err);
            break;
        }
        if (dump.err.find("COFF ABI") != std::string::npos) {
            status = fail("w54_epk_global_class_init_layout: COFF ABI 告警: " +
                          dump.err);
            break;
        }
        const std::string marker = "init=0x";
        const std::size_t at = dump.out.find(marker);
        if (at == std::string::npos) {
            status = fail("w54_epk_global_class_init_layout: dump 缺 init 字段: " +
                          dump.out);
            break;
        }
        const std::size_t slash = dump.out.find('/', at);
        if (slash == std::string::npos) {
            status = fail("w54_epk_global_class_init_layout: init 字段无尺寸");
            break;
        }
        const std::uint32_t init_offset = static_cast<std::uint32_t>(
            std::strtoul(dump.out.substr(at + marker.size(),
                                         slash - at - marker.size())
                             .c_str(),
                         nullptr, 16));
        const std::uint32_t init_size = static_cast<std::uint32_t>(
            std::strtoul(dump.out.substr(slash + 1).c_str(), nullptr, 10));
        if (init_size < 8) {
            status = fail("w54_epk_global_class_init_layout: init 片段过短 " +
                          std::to_string(init_size));
            break;
        }
        const std::string cleanup_marker = "cleanup=0x";
        const std::size_t cleanup_at = dump.out.find(cleanup_marker);
        if (cleanup_at == std::string::npos) {
            status = fail(
                "w54_epk_global_class_init_layout: dump 缺 cleanup 字段: " +
                dump.out);
            break;
        }
        const std::size_t cleanup_slash =
            dump.out.find('/', cleanup_at);
        if (cleanup_slash == std::string::npos) {
            status = fail(
                "w54_epk_global_class_init_layout: cleanup 字段无尺寸");
            break;
        }
        const std::uint32_t cleanup_offset = static_cast<std::uint32_t>(
            std::strtoul(dump.out.substr(
                             cleanup_at + cleanup_marker.size(),
                             cleanup_slash - cleanup_at -
                                 cleanup_marker.size())
                             .c_str(),
                         nullptr, 16));
        const std::uint32_t cleanup_size = static_cast<std::uint32_t>(
            std::strtoul(dump.out.substr(cleanup_slash + 1).c_str(), nullptr,
                         10));
        if (cleanup_offset != init_offset + init_size || cleanup_size < 8) {
            status = fail(
                "w54_epk_global_class_init_layout: cleanup 偏移/尺寸不符 " +
                std::to_string(cleanup_offset) + "/" +
                std::to_string(cleanup_size));
            break;
        }
        auto epk_read = common::read_all(epk_path);
        if (!epk_read.ok()) {
            status = epk_read.status();
            break;
        }
        auto parsed = codegen::parse_link_image(epk_read.value());
        if (!parsed.ok()) {
            status = fail("w54_epk_global_class_init_layout: EPK 解析失败: " +
                          parsed.status().to_string());
            break;
        }
        const codegen::LinkImageRecordInfo* code_record = nullptr;
        for (const codegen::LinkImageRecordInfo& record :
             parsed.value().records) {
            if (record.name == "code") code_record = &record;
        }
        if (code_record == nullptr ||
            static_cast<std::uint64_t>(code_record->data_offset) +
                    code_record->data_size >
                epk_read.value().size()) {
            status = fail("w54_epk_global_class_init_layout: code 记录越界");
            break;
        }
        const std::uint8_t* code = epk_read.value().data() +
                                   code_record->data_offset;
        const std::uint32_t startup =
            init_offset + init_size + cleanup_size;
        if (static_cast<std::uint64_t>(startup) + 24 > code_record->data_size) {
            status = fail("w54_epk_global_class_init_layout: 启动桩越界");
            break;
        }
        // 布局：用户方法 | C3 C3 | init 片段 | cleanup 片段 | 启动桩。
        if (code[init_offset - 2] != 0xC3 || code[init_offset - 1] != 0xC3) {
            status = fail("w54_epk_global_class_init_layout: init 前缺 C3 C3");
            break;
        }
        if (code[init_offset] != 0x53 || code[init_offset + 1] != 0x56 ||
            code[init_offset + 2] != 0x57) {
            status = fail(
                "w54_epk_global_class_init_layout: 片段未保存 ebx/esi/edi");
            break;
        }
        const std::uint32_t tail = init_offset + init_size - 4;
        if (code[tail] != 0x5F || code[tail + 1] != 0x5E ||
            code[tail + 2] != 0x5B || code[tail + 3] != 0xC3) {
            status = fail(
                "w54_epk_global_class_init_layout: 片段尾部非 "
                "pop edi/esi/ebx; ret");
            break;
        }
        // C90-2 cleanup 片段：紧随 init，同形 prologue/epilogue。
        if (code[cleanup_offset] != 0x53 ||
            code[cleanup_offset + 1] != 0x56 ||
            code[cleanup_offset + 2] != 0x57) {
            status = fail(
                "w54_epk_global_class_init_layout: cleanup 未保存 "
                "ebx/esi/edi");
            break;
        }
        const std::uint32_t cleanup_tail =
            cleanup_offset + cleanup_size - 4;
        if (code[cleanup_tail] != 0x5F ||
            code[cleanup_tail + 1] != 0x5E ||
            code[cleanup_tail + 2] != 0x5B ||
            code[cleanup_tail + 3] != 0xC3) {
            status = fail(
                "w54_epk_global_class_init_layout: cleanup 尾部非 "
                "pop edi/esi/ebx; ret");
            break;
        }
        // 启动桩：cld; fninit; call C3; call init; push cleanup; ...
        if (code[startup] != 0xFC || code[startup + 1] != 0xDB ||
            code[startup + 2] != 0xE3) {
            status = fail("w54_epk_global_class_init_layout: 启动桩前缀不符");
            break;
        }
        const auto rel32 = [code](std::uint32_t operand) {
            std::int32_t value = 0;
            std::memcpy(&value, code + operand, 4);
            return value;
        };
        if (code[startup + 3] != 0xE8 ||
            static_cast<std::int64_t>(startup + 8) + rel32(startup + 4) !=
                static_cast<std::int64_t>(init_offset) - 2) {
            status = fail(
                "w54_epk_global_class_init_layout: 启动桩未 call C3 桩");
            break;
        }
        if (code[startup + 8] != 0xE8 ||
            static_cast<std::int64_t>(startup + 13) + rel32(startup + 9) !=
                static_cast<std::int64_t>(init_offset)) {
            status = fail(
                "w54_epk_global_class_init_layout: 启动桩未 call init 片段");
            break;
        }
        if (code[startup + 13] != 0x68) {
            status = fail(
                "w54_epk_global_class_init_layout: 缺 push cleanup 桩");
            break;
        }
        std::uint32_t pushed = 0;
        std::memcpy(&pushed, code + startup + 14, 4);
        if (pushed != cleanup_offset) {
            status = fail(
                "w54_epk_global_class_init_layout: push cleanup 值 " +
                std::to_string(pushed) + " != " +
                std::to_string(cleanup_offset));
            break;
        }
        // 无窗口模块：不生成 MLoadBeginWin(NULL)（否则 @reloc1 记录存在）。
        if (parsed.value().reloc1_record != 0xFFFFFFFFu) {
            status = fail(
                "w54_epk_global_class_init_layout: 无窗口模块生成了 @reloc1");
            break;
        }
        std::size_t kind0 = 0;
        std::size_t kind1 = 0;
        std::size_t kind2 = 0;
        for (const codegen::LinkImageFixup& fixup : parsed.value().fixups) {
            if (fixup.kind == 0) ++kind0;
            if (fixup.kind == 1) ++kind1;
            if (fixup.kind == 2) ++kind2;
        }
        // MMalloc(init) + MFree(cleanup) + MOtherHelp + MMessageLoop = 4 个
        // help thunk。kind2 同时覆盖 init 写槽与 cleanup 清槽。
        if (kind0 != 4 || kind2 == 0) {
            status = fail(
                "w54_epk_global_class_init_layout: fixup 计数不符 kind0=" +
                std::to_string(kind0) + " kind2=" + std::to_string(kind2));
            break;
        }
        // R15-4：全局类对象头在 init 片段内写 const vtable 偏移，恰 1 条
        // code kind1；vtable 槽在 const 记录中全部是 kind3。
        if (kind1 != 1) {
            status = fail(
                "w54_epk_global_class_init_layout: 对象头 kind1 数 " +
                std::to_string(kind1) + " != 1");
            break;
        }
        // 类无 `_销毁`：slot0 裸 ret + slot1 clone + mark = 3 个非 0 槽。
        if (parsed.value().const_fixups.size() != 3) {
            status = fail(
                "w54_epk_global_class_init_layout: const 槽数 " +
                std::to_string(parsed.value().const_fixups.size()) +
                " != 3");
            break;
        }
        for (const codegen::LinkImageFixup& fixup :
             parsed.value().const_fixups) {
            if (fixup.kind != 3) {
                status = fail(
                    "w54_epk_global_class_init_layout: const 槽 kind " +
                    std::to_string(fixup.kind) + " != 3");
                break;
            }
        }
        if (!status.ok()) break;
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// 方案 A 运行级：无 `_启动子程序` 的模块，导出方法读全局类对象。
// 旧实现会把 method0 当启动并注入构造，但自动桩不调用它 → 读 NULL；
// 现在 init 片段由启动桩调用，连续两次导出调用得到 1、2。
Status test_w54_epk_global_class_init_run() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w54_epk_global_class_init_run: 临时目录失败");
    }
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 use_gc, 整数型, 公开\n"
        "    返回 (gc.mark ())\n";
    const std::string class_text =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 类_计数器\n"
        ".程序集变量 m_值, 整数型\n"
        ".子程序 _初始化\n"
        "    m_值 ＝ 0\n"
        ".子程序 mark, 整数型, 公开\n"
        "    m_值 ＝ m_值 ＋ 1\n"
        "    返回 (m_值)\n";
    const std::string consumer_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    载入易包文件 (“w54ginit.epk”, “w54ginit”)\n"
        "    标准输出 (, “N1=” ＋ 到文本 (use_gc ()))\n"
        "    标准输出 (, “N2=” ＋ 到文本 (use_gc ()))\n"
        "    返回 (0)\n";
    Status status;
    std::string epk_path;
    std::string declaration_path;
    std::string exe_path;
    do {
        status = w54_write_global_class_module(
            directory, "w54ginit", module_code, class_text, &epk_path,
            &declaration_path);
        if (!status.ok()) break;
        status = w54_build_consumer(directory, "w54ginitc", declaration_path,
                                    epk_path, consumer_code, &exe_path);
        if (!status.ok()) break;
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        if (exit_code != 0 || output != "N1=1N2=2") {
            status = fail("w54_epk_global_class_init_run: run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// 回归：COFF/exe 路径（默认 ProgramObjectOptions）仍把全局类构造注入
// `_启动子程序` 序言，行为与字节路径不受 LinkImage 模块开关影响。
Status test_w54_exe_global_class_init() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w54_exe_global_class_init: 临时目录失败");
    }
    const std::string project = common::path_join(directory, "exeginit");
    const std::string config =
        "{\n"
        "    \"程序类型\": 0,\n"
        "    \"名称\": \"exeginit\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    标准输出 (, 到文本 (gc.mark ()))\n"
        "    返回 (0)\n";
    const std::string class_text =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 类_计数器\n"
        ".程序集变量 m_值, 整数型\n"
        ".子程序 _初始化\n"
        "    m_值 ＝ 0\n"
        ".子程序 mark, 整数型, 公开\n"
        "    m_值 ＝ m_值 ＋ 1\n"
        "    返回 (m_值)\n";
    const std::string globals =
        ".版本 2\n"
        "\n"
        ".全局变量 gc, 类_计数器\n";
    const std::string exe_path = common::path_join(directory, "exeginit.exe");
    Status status;
    do {
        if (auto written = w19_write_file(
                common::path_join(project, "配置.config.json"), config);
            !written.ok()) {
            status = written;
            break;
        }
        status = w54_write_source(
            project, common::path_join("代码", "程序集1.static.e.txt"), code);
        if (!status.ok()) break;
        status = w54_write_source(
            project, common::path_join("代码", "类_计数器.class.e.txt"),
            class_text);
        if (!status.ok()) break;
        status = w54_write_source(project, "全局变量.e.txt", globals);
        if (!status.ok()) break;
        const CliResult compiled = run_cli({"exe", project, exe_path});
        if (compiled.code != 0 ||
            !exe_build_ok(compiled.out)) {
            status = fail("w54_exe_global_class_init: exe exit=" +
                          std::to_string(compiled.code) + " out=" +
                          compiled.out + " err=" + compiled.err);
            break;
        }
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        if (exit_code != 0 || output != "1") {
            status = fail("w54_exe_global_class_init: run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

Status test_w10c_ast_emit();

// ---------- W55/G3-D：EPK 返回 const 指针的所有权 ----------


// 模块：公开方法直接返回文本常量 / 字节集静态块（均在 EPK 映像的
// const 记录内，派发到消费端时是指向 EPK 映像的指针）。
namespace {
const char* w55_const_module_code() {
    return
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 取常量文本, 文本型, 公开\n"
        "    返回 (“hello-常量”)\n"
        ".子程序 取常量字节集, 字节集, 公开\n"
        ".局部变量 b, 字节集\n"
        "    b ＝ { 1, 2, 3, 4 }\n"
        "    返回 (b)\n";
}
}  // namespace


// 赋值路径：每次循环先取得 EPK const 返回值，再赋给局部变量（释放上一
// 轮的堆副本）。若消费端直接把 EPK 映像内指针交给 MFree，首次迭代就会
// 堆损坏 0xc0000374；正确实现会在派发边界深拷贝到宿主堆。
Status test_w55_epk_const_return_assignment() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w55_epk_const_return_assignment: 临时目录失败");
    }
    const std::string consumer_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 t, 文本型\n"
        ".局部变量 b, 字节集\n"
        ".局部变量 bad, 整数型\n"
        ".局部变量 i, 整数型\n"
        "    载入易包文件 (“w55c.epk”, )\n"
        "    .计次循环首 (20000, i)\n"
        "        t ＝ 取常量文本 ()\n"
        "        b ＝ 取常量字节集 ()\n"
        "        .如果真 (t ≠ “hello-常量”)\n"
        "            bad ＝ bad ＋ 1\n"
        "        .如果真结束\n"
        "        .如果真 (取字节集长度 (b) ≠ 4)\n"
        "            bad ＝ bad ＋ 1\n"
        "        .如果真结束\n"
        "    .计次循环尾 ()\n"
        "    标准输出 (1, 到文本 (bad))\n"
        "    返回 (0)\n";
    Status status;
    std::string epk_path;
    std::string declaration_path;
    std::string exe_path;
    do {
        status = w54_build_module_epk(directory, "w55c",
                                      w55_const_module_code(),
                                      std::string(), std::string(),
                                      &epk_path, &declaration_path);
        if (!status.ok()) break;
        status = w54_build_consumer(directory, "w55ca", declaration_path,
                                    epk_path, consumer_code, &exe_path);
        if (!status.ok()) break;
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        if (exit_code != 0 || output != "0") {
            status = fail(
                "w55_epk_const_return_assignment: run exit=" +
                std::to_string(exit_code) + " out=" + w18_escape(output));
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// 语句丢弃路径：返回值不进入变量，直接由调用点释放。覆盖
// `as_statement` 的文本/字节集释放分支，循环 2 万次不崩溃。
Status test_w55_epk_const_return_discard() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w55_epk_const_return_discard: 临时目录失败");
    }
    const std::string consumer_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 i, 整数型\n"
        "    载入易包文件 (“w55c.epk”, )\n"
        "    .计次循环首 (20000, i)\n"
        "        取常量文本 ()\n"
        "        取常量字节集 ()\n"
        "    .计次循环尾 ()\n"
        "    标准输出 (1, “ok”)\n"
        "    返回 (0)\n";
    Status status;
    std::string epk_path;
    std::string declaration_path;
    std::string exe_path;
    do {
        status = w54_build_module_epk(directory, "w55c",
                                      w55_const_module_code(),
                                      std::string(), std::string(),
                                      &epk_path, &declaration_path);
        if (!status.ok()) break;
        status = w54_build_consumer(directory, "w55cd", declaration_path,
                                    epk_path, consumer_code, &exe_path);
        if (!status.ok()) break;
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        if (exit_code != 0 || output != "ok") {
            status = fail("w55_epk_const_return_discard: run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// EPK ABI 对齐 ECL：导出方法的文本形参是“调用方 4B 文本槽地址”。
// 生成端方法体 `[[ebp+8]]`，消费端派发压槽地址；EPK 内部调用导出方法
// 同样压槽地址（含 owned 临时文本实参的调用后释放）。
Status test_w56_epk_text_param_external_frame() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w56_epk_text_param: 临时目录失败");
    }
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 取长度, 整数型, 公开\n"
        ".参数 t, 文本型\n"
        "    返回 (取文本长度 (t))\n"
        ".子程序 格式化, 文本型, 公开\n"
        ".参数 n, 整数型\n"
        "    返回 (“N=” ＋ 到文本 (n))\n"
        ".子程序 输出, , 公开\n"
        ".参数 t, 文本型\n"
        "    标准输出 (, “C5_SAY:” ＋ t)\n"
        ".子程序 内部常量, 整数型, 公开\n"
        "    返回 (取长度 (“abcd”))\n"
        ".子程序 内部临时, 整数型, 公开\n"
        "    返回 (取长度 (到文本 (1234)))\n";
    const std::string consumer_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    载入易包文件 (“w56lib.epk”, )\n"
        "    标准输出 (, “LEN=” ＋ 到文本 (取长度 (“abcd”)))\n"
        "    标准输出 (, “FMT=” ＋ 格式化 (42))\n"
        "    输出 (“xyz”)\n"
        "    标准输出 (1, 到文本 (内部常量 ()) ＋ “,” ＋ "
        "到文本 (内部临时 ()))\n"
        "    返回 (0)\n";
    Status status;
    std::string epk_path;
    std::string declaration_path;
    std::string exe_path;
    do {
        status = w54_build_module_epk(directory, "w56lib", module_code,
                                      std::string(), std::string(),
                                      &epk_path, &declaration_path);
        if (!status.ok()) break;
        status = w54_build_consumer(directory, "w56libc", declaration_path,
                                    epk_path, consumer_code, &exe_path);
        if (!status.ok()) break;
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        if (exit_code != 0 ||
            output != "LEN=4FMT=N=42C5_SAY:xyz4,4") {
            status = fail(
                "w56_epk_text_param: run exit=" +
                std::to_string(exit_code) + " out=" + w18_escape(output));
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// EPK/模块导出方法含标量通用型形参：ECL 自身调用方 4B/被调方 12B ABI
// 不一致，ecxx 必须明确诊断并非零退出，不得静默生成错误 ABI。
Status test_w56_epk_generic_param_rejected() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w56_epk_generic: 临时目录失败");
    }
    const std::string project = common::path_join(directory, "gen");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"gen\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    Status status = w19_write_file(
        common::path_join(project, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(project, "代码"),
                              "程序集1.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 程序集1\n"
            ".子程序 _启动子程序, 整数型\n"
            "    返回 (0)\n"
            ".子程序 通用回显, 整数型, 公开\n"
            ".参数 x, 通用型\n"
            "    返回 (取运行时数据类型 (x))\n");
    }
    do {
        if (!status.ok()) break;
        const std::string epk_path =
            common::path_join(directory, "gen.epk");
        const CliResult built = run_cli({"epk", project, epk_path});
        const std::string all = built.out + built.err;
        if (built.code == 0) {
            status = fail("w56_epk_generic: 通用型 EPK 导出未被拒绝");
        } else if (all.find("通用型") == std::string::npos ||
                   all.find("not implemented") == std::string::npos) {
            status = fail("w56_epk_generic: 缺少明确诊断: " + all);
        } else if (common::path_exists(epk_path)) {
            status = fail("w56_epk_generic: 拒绝后仍写出 EPK");
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// 批 99：EPK 通用型（ALL）形参的拒绝必须只命中**真正进导出表**的方法
// （link_image_export_tags），不得用 module_mode 兜底。edge 的
// `辅助_com.调用com方法` 是私有方法、不在 edge.epk 的 13 条 export 中，
// ECL 对它没有外部 ALL ABI 约束（b99-epk-all-export-abi §1.2/§5.1）。
// 修复前本用例 rc=6（误拒私有方法），修复后 rc=0：私有方法按 legacy
// 4B/8B 形参帧发射，公开入口照常导出。
Status test_b99_epk_private_all_release() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b99_epk_private_all: 临时目录失败");
    }
    // 私有 COM 派发器形态（edge `调用com方法`）：6 个可空 `通用型` 形参
    // + 手写扫描帧的 `置入代码`；公开入口只是模块内部调用它。
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 调用com方法, 整数型\n"
        ".参数 this, 整数型\n"
        ".参数 方法序号, 整数型\n"
        ".参数 参数1, 通用型, 可空\n"
        ".参数 参数2, 通用型, 可空\n"
        ".参数 参数3, 通用型, 可空\n"
        ".参数 参数4, 通用型, 可空\n"
        ".参数 参数5, 通用型, 可空\n"
        ".参数 参数6, 通用型, 可空\n"
        ".局部变量 临时, 整数型\n"
        "    临时 ＝ this\n"
        "    置入代码 ({ 131, 197, 16, 139, 197, 128, 120, 4, 1 })\n"
        "    返回 (临时)\n"
        ".子程序 公开入口, 整数型, 公开\n"
        "    返回 (调用com方法 (1, 1, 0, 0, 0, 0, 0, 0))\n";
    Status status;
    do {
        std::string epk_path;
        std::string declaration_path;
        status = w54_build_module_epk(directory, "b99priv", module_code,
                                      std::string(), std::string(), &epk_path,
                                      &declaration_path);
        if (!status.ok()) break;
        auto epk_read = common::read_all(epk_path);
        if (!epk_read.ok()) {
            status = epk_read.status();
            break;
        }
        auto parsed = codegen::parse_link_image(epk_read.value());
        if (!parsed.ok()) {
            status = fail("b99_epk_private_all: EPK 解析失败: " +
                          parsed.status().to_string());
            break;
        }
        const codegen::LinkImageSummary& summary = parsed.value();
        if (summary.exports.size() != 1 ||
            summary.exports[0].name != "公开入口") {
            std::string names;
            for (const codegen::LinkImageExport& export_info :
                 summary.exports) {
                if (!names.empty()) names += ",";
                names += export_info.name;
            }
            status = fail("b99_epk_private_all: export=[" + names +
                          "] 期望只有 公开入口");
            break;
        }
        std::uint32_t code_data = 0xFFFFFFFFu;
        std::uint32_t code_size = 0;
        for (const codegen::LinkImageRecordInfo& record : summary.records) {
            if (record.name == "code") {
                code_data = record.data_offset;
                code_size = record.data_size;
            }
        }
        if (code_data == 0xFFFFFFFFu) {
            status = fail("b99_epk_private_all: 缺少 code 记录");
            break;
        }
        // b99 §2.1 记录的 edge 私有 `调用com方法` 方法体前缀：
        // add ebp,0x10 / mov eax,ebp / cmp byte [eax+4],1。
        const std::uint8_t needle[] = {0x83, 0xC5, 0x10, 0x8B, 0xC5,
                                       0x80, 0x78, 0x04, 0x01};
        const std::uint8_t* begin = epk_read.value().data() + code_data;
        const std::uint8_t* end = begin + code_size;
        if (std::search(begin, end, needle,
                        needle + sizeof(needle)) == end) {
            status = fail(
                "b99_epk_private_all: 私有方法体置入代码字节缺失");
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// 批 99b：legacy ALL（含 `置入代码` 的私有 COM 派发器）在**省略**可空
// `通用型` 实参时，调用方必须按 ECL 压 16B（b99 §2.3/§5.1，edge.epk
// 0x40d6 调用点）：存在标志 `push 0` + `push [ebp+0]` + `push [ebp-4]` +
// `push [ebp-8]`。callee 帧保持 4B 值 + 4B 标志（`ret 0x20`）；多压的
// 8B/参数由调用方清理（LinkImage 下 `add esp,remaining`）。
Status test_b99_epk_legacy_all_omitted() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b99_legacy_all_omitted: 临时目录失败");
    }
    // 公开入口只传 this/方法序号，6 个可空通用型全部省略。
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 调用com方法, 整数型\n"
        ".参数 this, 整数型\n"
        ".参数 方法序号, 整数型\n"
        ".参数 参数1, 通用型, 可空\n"
        ".参数 参数2, 通用型, 可空\n"
        ".参数 参数3, 通用型, 可空\n"
        ".参数 参数4, 通用型, 可空\n"
        ".参数 参数5, 通用型, 可空\n"
        ".参数 参数6, 通用型, 可空\n"
        ".局部变量 临时, 整数型\n"
        "    临时 ＝ this\n"
        "    置入代码 ({ 131, 197, 16, 139, 197, 128, 120, 4, 1 })\n"
        "    返回 (临时)\n"
        ".子程序 公开入口, 整数型, 公开\n"
        "    返回 (调用com方法 (1, 1))\n";
    Status status;
    do {
        std::string epk_path;
        std::string declaration_path;
        status = w54_build_module_epk(directory, "b99omit", module_code,
                                      std::string(), std::string(), &epk_path,
                                      &declaration_path);
        if (!status.ok()) break;
        auto epk_read = common::read_all(epk_path);
        if (!epk_read.ok()) {
            status = epk_read.status();
            break;
        }
        auto parsed = codegen::parse_link_image(epk_read.value());
        if (!parsed.ok()) {
            status = fail("b99_legacy_all_omitted: EPK 解析失败: " +
                          parsed.status().to_string());
            break;
        }
        const codegen::LinkImageSummary& summary = parsed.value();
        if (summary.exports.size() != 1 ||
            summary.exports[0].name != "公开入口") {
            std::string names;
            for (const codegen::LinkImageExport& export_info :
                 summary.exports) {
                if (!names.empty()) names += ",";
                names += export_info.name;
            }
            status = fail("b99_legacy_all_omitted: export=[" + names +
                          "] 期望只有 公开入口");
            break;
        }
        std::uint32_t code_data = 0xFFFFFFFFu;
        std::uint32_t code_size = 0;
        for (const codegen::LinkImageRecordInfo& record : summary.records) {
            if (record.name == "code") {
                code_data = record.data_offset;
                code_size = record.data_size;
            }
        }
        if (code_data == 0xFFFFFFFFu) {
            status = fail("b99_legacy_all_omitted: 缺少 code 记录");
            break;
        }
        const std::uint8_t* begin = epk_read.value().data() + code_data;
        const std::uint8_t* end = begin + code_size;
        // ECL 每个省略参数 = 6A 00 FF 75 00 FF 75 FC FF 75 F8。
        const std::uint8_t omitted[] = {0x6A, 0x00, 0xFF, 0x75, 0x00, 0xFF,
                                        0x75, 0xFC, 0xFF, 0x75, 0xF8};
        std::uint32_t omitted_count = 0;
        for (const std::uint8_t* hit = begin;
             (hit = std::search(hit, end, omitted,
                                omitted + sizeof(omitted))) != end;
             hit += sizeof(omitted)) {
            ++omitted_count;
        }
        if (omitted_count != 6) {
            status = fail("b99_legacy_all_omitted: 16B 省略帧出现 " +
                          std::to_string(omitted_count) + " 次，期望 6");
            break;
        }
        // callee 帧仍是 4B 值 + 4B 标志：方法尾声 `ret 0x20`（ECL 同形）。
        const std::uint8_t ret_0x20[] = {0xC2, 0x20, 0x00};
        if (std::search(begin, end, ret_0x20,
                        ret_0x20 + sizeof(ret_0x20)) == end) {
            status = fail("b99_legacy_all_omitted: 缺少 callee ret 0x20");
            break;
        }
        // 调用方清理：pushed = call_bytes(4+4+6×16=104) + 预留保存槽
        // (8×4=32) = 136；callee `ret 0x20` 弹 32，remaining = 104
        // → `add esp,0x68`（83 C4 68）。这是 ESP 平衡的静态证据。
        const std::uint8_t add_esp[] = {0x83, 0xC4, 0x68};
        if (std::search(begin, end, add_esp, add_esp + sizeof(add_esp)) ==
            end) {
            status = fail(
                "b99_legacy_all_omitted: 缺少调用方 add esp,0x68 清理");
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// 批 99b 回归：legacy ALL 目标的 `通用型` **数组** 可空形参被省略时，必须走
// 数组 ABI（可选标志 4B + 槽地址 4B），不得套用标量 `通用型` 的 16B 省略帧。
// 预扫描与发射期的 `legacy_omitted_all` 判定必须逐字段等价（尤其
// `!param_arrays[i]`），否则 `call_bytes` 多计 8B 会让调用方 `add esp` 失衡。
// 本用例锁定三处静态字节：
//   * 16B 省略帧只出现 1 次（标量 参数1），数组实参没有第二份；
//   * callee `ret 0x14` = this 4 + 序号 4 + ALL 标志 4 + 数组槽 4 + 数组标志 4；
//   * 调用方 `add esp,0x24`：pushed（call_bytes 40 + 预留保存槽 16）－
//     callee 清理 20 = 36。
Status test_b99_epk_legacy_all_omitted_array() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b99_legacy_all_omitted_array: 临时目录失败");
    }
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 调用com方法, 整数型\n"
        ".参数 this, 整数型\n"
        ".参数 方法序号, 整数型\n"
        ".参数 参数1, 通用型, 可空\n"
        ".参数 数组参数, 通用型, 数组 可空\n"
        ".局部变量 临时, 整数型\n"
        "    临时 ＝ this\n"
        "    置入代码 ({ 131, 197, 16, 139, 197, 128, 120, 4, 1 })\n"
        "    返回 (临时)\n"
        ".子程序 公开入口, 整数型, 公开\n"
        "    调用com方法 (1, 1)\n"
        "    返回 (0)\n";
    Status status;
    do {
        std::string epk_path;
        std::string declaration_path;
        status = w54_build_module_epk(directory, "b99omitarr", module_code,
                                      std::string(), std::string(), &epk_path,
                                      &declaration_path);
        if (!status.ok()) break;
        auto epk_read = common::read_all(epk_path);
        if (!epk_read.ok()) {
            status = epk_read.status();
            break;
        }
        auto parsed = codegen::parse_link_image(epk_read.value());
        if (!parsed.ok()) {
            status = fail("b99_legacy_all_omitted_array: EPK 解析失败: " +
                          parsed.status().to_string());
            break;
        }
        const codegen::LinkImageSummary& summary = parsed.value();
        std::uint32_t code_data = 0xFFFFFFFFu;
        std::uint32_t code_size = 0;
        for (const codegen::LinkImageRecordInfo& record : summary.records) {
            if (record.name == "code") {
                code_data = record.data_offset;
                code_size = record.data_size;
            }
        }
        if (code_data == 0xFFFFFFFFu) {
            status = fail("b99_legacy_all_omitted_array: 缺少 code 记录");
            break;
        }
        const std::uint8_t* begin = epk_read.value().data() + code_data;
        const std::uint8_t* end = begin + code_size;
        // 标量省略 = 6A 00 FF 75 00 FF 75 FC FF 75 F8；数组参数若被误套
        // legacy 16B 帧，这里会出现 2 次。
        const std::uint8_t omitted[] = {0x6A, 0x00, 0xFF, 0x75, 0x00, 0xFF,
                                        0x75, 0xFC, 0xFF, 0x75, 0xF8};
        std::uint32_t omitted_count = 0;
        for (const std::uint8_t* hit = begin;
             (hit = std::search(hit, end, omitted,
                                omitted + sizeof(omitted))) != end;
             hit += sizeof(omitted)) {
            ++omitted_count;
        }
        if (omitted_count != 1) {
            status = fail(
                "b99_legacy_all_omitted_array: 16B 省略帧出现 " +
                std::to_string(omitted_count) + " 次，期望 1（数组形参不得套用）");
            break;
        }
        const std::uint8_t ret_0x14[] = {0xC2, 0x14, 0x00};
        if (std::search(begin, end, ret_0x14,
                        ret_0x14 + sizeof(ret_0x14)) == end) {
            status = fail("b99_legacy_all_omitted_array: 缺少 callee ret 0x14");
            break;
        }
        // 调用方清理：pushed = call_bytes(40) + 预留保存槽(4×4=16) = 56；
        // callee `ret 0x14` 弹 20，remaining = 36 → `add esp,0x24`。
        const std::uint8_t add_esp_0x24[] = {0x83, 0xC4, 0x24};
        if (std::search(begin, end, add_esp_0x24,
                        add_esp_0x24 + sizeof(add_esp_0x24)) == end) {
            status = fail(
                "b99_legacy_all_omitted_array: 缺少调用方 add esp,0x24 清理");
            break;
        }
        // 若预扫描误加 8B，清理会变成 add esp,0x2C（多计），此断言防回归。
        const std::uint8_t add_esp_0x2c[] = {0x83, 0xC4, 0x2C};
        if (std::search(begin, end, add_esp_0x2c,
                        add_esp_0x2c + sizeof(add_esp_0x2c)) != end) {
            status = fail(
                "b99_legacy_all_omitted_array: 出现 add esp,0x2C（预扫描多计 8B）");
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// 批 100：legacy ALL（含 `置入代码` 的 COM 派发器）的可空 `通用型`
// **显式空实参 `()`** 必须与省略同形（ECL 样本2：`(指针, )` == `(指针)`）：
// 存在标志 `push 0`（6A 00）+ `push [ebp+0]` + `push [ebp-4]` +
// `push [ebp-8]`，每参数 16B。present 真实实参仍是 8B `{value, flag=1}`。
// 本用例公开入口同时覆盖“首参显式空 + 5 个 present”与“6 个全省略”：
//   * 16B 帧 7 份（1 + 6）；
//   * present 标志 5 份（6A 01，批 101 起与 ECL 同形）；
//   * callee `ret 0x20`；
//   * 两个调用点 `add esp,0x40`（pushed 96 − ret 32）与
//     `add esp,0x68`（pushed 136 − ret 32），证明 ESP 平衡；
//   * 若显式空仍按旧 8B 发射，首个调用会是 `add esp,0x38`（56−16+?），
//     断言其不存在。
Status test_b100_epk_legacy_all_empty() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b100_legacy_all_empty: 临时目录失败");
    }
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 调用com方法, 整数型\n"
        ".参数 this, 整数型\n"
        ".参数 方法序号, 整数型\n"
        ".参数 参数1, 通用型, 可空\n"
        ".参数 参数2, 通用型, 可空\n"
        ".参数 参数3, 通用型, 可空\n"
        ".参数 参数4, 通用型, 可空\n"
        ".参数 参数5, 通用型, 可空\n"
        ".参数 参数6, 通用型, 可空\n"
        ".局部变量 临时, 整数型\n"
        "    临时 ＝ this\n"
        "    置入代码 ({ 131, 197, 16, 139, 197, 128, 120, 4, 1 })\n"
        "    返回 (临时)\n"
        ".子程序 公开入口, 整数型, 公开\n"
        "    调用com方法 (1, 1, , 0, 0, 0, 0, 0)\n"
        "    调用com方法 (1, 1)\n"
        "    返回 (0)\n";
    Status status;
    do {
        std::string epk_path;
        std::string declaration_path;
        status = w54_build_module_epk(directory, "b100empty", module_code,
                                      std::string(), std::string(), &epk_path,
                                      &declaration_path);
        if (!status.ok()) break;
        auto epk_read = common::read_all(epk_path);
        if (!epk_read.ok()) {
            status = epk_read.status();
            break;
        }
        auto parsed = codegen::parse_link_image(epk_read.value());
        if (!parsed.ok()) {
            status = fail("b100_legacy_all_empty: EPK 解析失败: " +
                          parsed.status().to_string());
            break;
        }
        const codegen::LinkImageSummary& summary = parsed.value();
        if (summary.exports.size() != 1 ||
            summary.exports[0].name != "公开入口") {
            status = fail("b100_legacy_all_empty: 导出集合不是只有 公开入口");
            break;
        }
        std::uint32_t code_data = 0xFFFFFFFFu;
        std::uint32_t code_size = 0;
        for (const codegen::LinkImageRecordInfo& record : summary.records) {
            if (record.name == "code") {
                code_data = record.data_offset;
                code_size = record.data_size;
            }
        }
        if (code_data == 0xFFFFFFFFu) {
            status = fail("b100_legacy_all_empty: 缺少 code 记录");
            break;
        }
        const std::uint8_t* begin = epk_read.value().data() + code_data;
        const std::uint8_t* end = begin + code_size;
        const auto count_bytes = [begin, end](const std::uint8_t* needle,
                                              std::size_t size) {
            std::uint32_t count = 0;
            for (const std::uint8_t* hit = begin;
                 (hit = std::search(hit, end, needle, needle + size)) != end;
                 hit += size) {
                ++count;
            }
            return count;
        };
        const auto has = [begin, end](const std::uint8_t* needle,
                                      std::size_t size) {
            return std::search(begin, end, needle, needle + size) != end;
        };
        // ECL 16B 帧：6A 00 FF 75 00 FF 75 FC FF 75 F8。
        const std::uint8_t frame[] = {0x6A, 0x00, 0xFF, 0x75, 0x00, 0xFF,
                                      0x75, 0xFC, 0xFF, 0x75, 0xF8};
        const std::uint32_t frames =
            count_bytes(frame, sizeof(frame));
        if (frames != 7) {
            status = fail("b100_legacy_all_empty: 16B 帧出现 " +
                          std::to_string(frames) + " 次，期望 7（1 空 + 6 省略）");
            break;
        }
        // present 真实实参的 4B 存在标志（push 1，ECL 编码 6A 01）。
        const std::uint8_t present_flag[] = {0x6A, 0x01};
        const std::uint32_t present =
            count_bytes(present_flag, sizeof(present_flag));
        if (present != 5) {
            status = fail("b100_legacy_all_empty: present 标志出现 " +
                          std::to_string(present) + " 次，期望 5");
            break;
        }
        // present 真实实参：8B = push 1（标志 6A 01）+ push 0（值）。
        const std::uint8_t present_frame[] = {0x6A, 0x01,
                                              0xB8, 0x00, 0x00, 0x00, 0x00,
                                              0x50};
        const std::uint32_t present_frames =
            count_bytes(present_frame, sizeof(present_frame));
        if (present_frames != 5) {
            status = fail("b100_legacy_all_empty: present 8B 帧出现 " +
                          std::to_string(present_frames) + " 次，期望 5");
            break;
        }
        const std::uint8_t ret_0x20[] = {0xC2, 0x20, 0x00};
        if (!has(ret_0x20, sizeof(ret_0x20))) {
            status = fail("b100_legacy_all_empty: 缺少 callee ret 0x20");
            break;
        }
        // 首调用：call_bytes = this 4 + 序号 4 + 空 16 + present 5×8 = 64；
        // pushed = 64 + 预留保存槽 32 = 96；ret 0x20 弹 32 → add esp,0x40。
        const std::uint8_t add_esp_0x40[] = {0x83, 0xC4, 0x40};
        if (!has(add_esp_0x40, sizeof(add_esp_0x40))) {
            status = fail("b100_legacy_all_empty: 缺少调用方 add esp,0x40");
            break;
        }
        // 次调用：6×16 + 8 = 104；pushed 136 − 32 → add esp,0x68。
        const std::uint8_t add_esp_0x68[] = {0x83, 0xC4, 0x68};
        if (!has(add_esp_0x68, sizeof(add_esp_0x68))) {
            status = fail("b100_legacy_all_empty: 缺少调用方 add esp,0x68");
            break;
        }
        // 旧 8B 显式空：首调用会变成 add esp,0x38（56 + 32 − 32 = 56）。
        const std::uint8_t add_esp_0x38[] = {0x83, 0xC4, 0x38};
        if (has(add_esp_0x38, sizeof(add_esp_0x38))) {
            status = fail("b100_legacy_all_empty: 显式空仍按 8B 发射（add esp,0x38）");
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// 强制交换变量（reserved=51，命令 670）：同类型/同宽度可用（ECL 对拍
// 整数 `2,1`；长整数同为 8B 交换）。同宽异类型按槽宽原样互换，见下方
// w56_force_xchg_hetero / w56_force_xchg_long_double_bits。
Status test_w56_force_xchg_var() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w56_force_xchg: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w56sw\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 a, 整数型\n"
            "    .局部变量 b, 整数型\n"
            "    .局部变量 c, 长整数型\n"
            "    .局部变量 d, 长整数型\n"
            "    a ＝ 1\n"
            "    b ＝ 2\n"
            "    强制交换变量 (a, b)\n"
            "    标准输出 (, 到文本 (a) ＋ “,” ＋ 到文本 (b) ＋ “|”)\n"
            "    c ＝ 11\n"
            "    d ＝ 22\n"
            "    强制交换变量 (c, d)\n"
            "    标准输出 (, 到文本 (c) ＋ “,” ＋ 到文本 (d))\n"
            "    返回 (0)\n");
    }
    const std::string exe_path = common::path_join(directory, "w56sw.exe");
    do {
        if (!status.ok()) break;
        const CliResult built = run_cli({"exe", directory, exe_path});
        if (built.code != 0 ||
            !exe_build_ok(built.out)) {
            status = fail("w56_force_xchg: exe code=" +
                          std::to_string(built.code) + " out=" + built.out +
                          " err=" + built.err);
            break;
        }
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        if (exit_code != 0 || output != "2,1|22,11") {
            status = fail("w56_force_xchg: run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// 强制交换变量尺寸不一致：ECL 10159（4B 整数 vs 8B 长整数；B100-R5 Q2）。
Status test_w56_force_xchg_size_mismatch() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w56_force_xchg_mismatch: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w56swm\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 a, 整数型\n"
            "    .局部变量 b, 长整数型\n"
            "    强制交换变量 (a, b)\n"
            "    返回 (0)\n");
    }
    do {
        if (!status.ok()) break;
        const CliResult built = run_cli(
            {"exe", directory, common::path_join(directory, "w56swm.exe")});
        const std::string all = built.out + built.err;
        if (built.code == 0) {
            status = fail("w56_force_xchg_mismatch: 4B vs 8B 未被拒绝");
        } else if (all.find("10159") == std::string::npos) {
            status = fail("w56_force_xchg_mismatch: 缺少 10159 诊断: " + all);
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// 强制交换变量同宽异类型（4B 槽）：ECL 实测字节 1/整数 258 → `2,1`、
// 短整数 1/整数 258 → `258,1`（按 DWORD 原样互换，不做类型转换）。
Status test_w56_force_xchg_hetero_scalar() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w56_force_xchg_hetero: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w56swh\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 a, 字节型\n"
            "    .局部变量 sh, 短整数型\n"
            "    .局部变量 b, 整数型\n"
            "    a ＝ 1\n"
            "    b ＝ 258\n"
            "    强制交换变量 (a, b)\n"
            "    标准输出 (, 到文本 (a) ＋ “,” ＋ 到文本 (b) ＋ “|”)\n"
            "    sh ＝ 1\n"
            "    b ＝ 258\n"
            "    强制交换变量 (sh, b)\n"
            "    标准输出 (, 到文本 (sh) ＋ “,” ＋ 到文本 (b))\n"
            "    返回 (0)\n");
    }
    const std::string exe_path = common::path_join(directory, "w56swh.exe");
    do {
        if (!status.ok()) break;
        const CliResult built = run_cli({"exe", directory, exe_path});
        if (built.code != 0 || !exe_build_ok(built.out)) {
            status = fail("w56_force_xchg_hetero: exe code=" +
                          std::to_string(built.code) + " out=" + built.out +
                          " err=" + built.err);
            break;
        }
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        if (exit_code != 0 || output != "2,1|258,1") {
            status = fail("w56_force_xchg_hetero: run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// 强制交换变量同宽异类型（8B 槽）：长整数 0 ↔ 双精度 2.5 按 QWORD 位
// 模式原样互换；2.5 的位模式是 0x4004000000000000。
Status test_w56_force_xchg_long_double_bits() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w56_force_xchg_bits: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w56swb\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 a, 长整数型\n"
            "    .局部变量 b, 双精度小数型\n"
            "    a ＝ 0\n"
            "    b ＝ 2.5\n"
            "    强制交换变量 (a, b)\n"
            "    标准输出 (, 到文本 (a) ＋ “,” ＋ 到文本 (b))\n"
            "    返回 (0)\n");
    }
    const std::string exe_path = common::path_join(directory, "w56swb.exe");
    do {
        if (!status.ok()) break;
        const CliResult built = run_cli({"exe", directory, exe_path});
        if (built.code != 0 || !exe_build_ok(built.out)) {
            status = fail("w56_force_xchg_bits: exe code=" +
                          std::to_string(built.code) + " out=" + built.out +
                          " err=" + built.err);
            break;
        }
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        if (exit_code != 0 || output != "4612811918334230528,0") {
            status = fail("w56_force_xchg_bits: run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// B104-T8：ECL 语句型（条件语句型 0x80000008）是 8B {code, env} 存储槽。
// `强制交换变量(语句型, <4B 类型>)` → 10159（B104-R3 实测 7 例：整数/文本/
// 字节集/小数/逻辑/字节/子程序指针）。修复前 bind 把语句型当 4B 漏报。
Status test_b104_xchg_stmt_width_4b() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b104_xchg_stmt_width_4b: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b104sw4\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 取一, 整数型\n"
            "    返回 (1)\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 st, 语句型\n"
            "    .局部变量 i, 整数型\n"
            "    .局部变量 t, 文本型\n"
            "    .局部变量 sp, 子程序指针\n"
            "    i ＝ 1\n"
            "    t ＝ “x”\n"
            "    sp ＝ &取一\n"
            "    强制交换变量 (st, i)\n"
            "    强制交换变量 (st, t)\n"
            "    强制交换变量 (st, sp)\n"
            "    返回 (0)\n");
    }
    do {
        if (!status.ok()) break;
        const CliResult checked = run_cli({"check", directory});
        const std::string all = checked.out + checked.err;
        if (checked.code != 1 || all.find("10159") == std::string::npos) {
            status = fail("b104_xchg_stmt_width_4b: check code=" +
                          std::to_string(checked.code) + " out=" + all);
            break;
        }
        const CliResult built = run_cli(
            {"exe", directory, common::path_join(directory, "b104sw4.exe")});
        const std::string built_all = built.out + built.err;
        if (built.code != 3 || built_all.find("10159") == std::string::npos) {
            status = fail("b104_xchg_stmt_width_4b: exe code=" +
                          std::to_string(built.code) + " out=" + built_all);
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// B104-T8：语句型 ↔ 长整数/双精度/日期（均 8B）ECL 接受。修复前 bind 把
// 语句型当 4B 误报 10159；codegen 也须按 8B 槽全宽互换。
Status test_b104_xchg_stmt_width_8b() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b104_xchg_stmt_width_8b: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b104sw8\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 st, 语句型\n"
            "    .局部变量 ll, 长整数型\n"
            "    .局部变量 d, 双精度小数型\n"
            "    .局部变量 dt, 日期时间型\n"
            "    ll ＝ 1234567890123\n"
            "    d ＝ 3.5\n"
            "    dt ＝ 取现行时间 ()\n"
            "    强制交换变量 (st, ll)\n"
            "    强制交换变量 (st, d)\n"
            "    强制交换变量 (st, dt)\n"
            "    返回 (0)\n");
    }
    const std::string exe_path = common::path_join(directory, "b104sw8.exe");
    do {
        if (!status.ok()) break;
        const CliResult checked = run_cli({"check", directory});
        if (checked.code != 0) {
            status = fail("b104_xchg_stmt_width_8b: check code=" +
                          std::to_string(checked.code) + " out=" + checked.out +
                          " err=" + checked.err);
            break;
        }
        const CliResult built = run_cli({"exe", directory, exe_path});
        if (built.code != 0 || !exe_build_ok(built.out)) {
            status = fail("b104_xchg_stmt_width_8b: exe code=" +
                          std::to_string(built.code) + " out=" + built.out +
                          " err=" + built.err);
            break;
        }
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        if (exit_code != 0) {
            status = fail("b104_xchg_stmt_width_8b: run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// B104-T10：交换级判据按真实 ECL 重校准（tmp/t9/logs/ecl_long.log /
// ecl_double.log）：
//   `强制交换变量(变体型, 长整数/双精度)` → 10159（变体型 4B 块指针槽）；
//   `强制交换变量(变体型, 变体型)` → 接受。
// T9 原判据的“变体型↔整数 → 10044”来自 R3 C4 的赋值 `v ＝ 1` 记录污染，
// 真实 ECL 接受该交换（成功路径见 test_b104_xchg_variant_int_accept）。
Status test_b104_xchg_variant_numeric() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b104_xchg_variant_numeric: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b104var\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 v, 变体型\n"
            "    .局部变量 v2, 变体型\n"
            "    .局部变量 ll, 长整数型\n"
            "    .局部变量 d, 双精度小数型\n"
            "    ll ＝ 1234567890123\n"
            "    d ＝ 1.5\n"
            "    强制交换变量 (v, ll)\n"
            "    强制交换变量 (v, d)\n"
            "    强制交换变量 (v, v2)\n"
            "    返回 (0)\n");
    }
    const auto count_of = [](const std::string& text,
                             const std::string& needle) {
        std::size_t count = 0;
        for (std::size_t at = text.find(needle); at != std::string::npos;
             at = text.find(needle, at + needle.size())) {
            ++count;
        }
        return count;
    };
    do {
        if (!status.ok()) break;
        const CliResult checked = run_cli({"check", directory});
        const std::string all = checked.out + checked.err;
        if (checked.code != 1 || count_of(all, "ECL_10159") != 2 ||
            all.find("ECL_10044") != std::string::npos ||
            all.find("10157") != std::string::npos) {
            status = fail("b104_xchg_variant_numeric: check code=" +
                          std::to_string(checked.code) + " out=" + all);
            break;
        }
        const CliResult built = run_cli(
            {"exe", directory, common::path_join(directory, "b104var.exe")});
        const std::string built_all = built.out + built.err;
        if (built.code != 3 || count_of(built_all, "ECL_10159") != 2 ||
            built_all.find("ECL_10044") != std::string::npos) {
            status = fail("b104_xchg_variant_numeric: exe code=" +
                          std::to_string(built.code) + " out=" + built_all);
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// B104-T10：`强制交换变量(变体型, 整数)` 真实 ECL 接受（tmp/t9/logs/
// ecl_int.log；ECL 产物运行期退出 AV 属 ECL 自身的变体型清理行为，本用例
// 只验证 ecxx 编译链路同判据放行）。变体型与整数同为 4B 槽，codegen 走
// 既有 4B 原样互换路径。
Status test_b104_xchg_variant_int_accept() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b104_xchg_variant_int_accept: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b104varok\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 v, 变体型\n"
            "    .局部变量 v2, 变体型\n"
            "    .局部变量 i, 整数型\n"
            "    i ＝ 1\n"
            "    强制交换变量 (v, i)\n"
            "    强制交换变量 (v, v2)\n"
            "    返回 (0)\n");
    }
    do {
        if (!status.ok()) break;
        const CliResult checked = run_cli({"check", directory});
        const std::string all = checked.out + checked.err;
        if (checked.code != 0 || all.find("ECL_10159") != std::string::npos ||
            all.find("ECL_10044") != std::string::npos) {
            status = fail("b104_xchg_variant_int_accept: check code=" +
                          std::to_string(checked.code) + " out=" + all);
            break;
        }
        const CliResult built = run_cli(
            {"exe", directory, common::path_join(directory, "b104varok.exe")});
        if (built.code != 0) {
            status = fail("b104_xchg_variant_int_accept: exe code=" +
                          std::to_string(built.code) + " out=" + built.out +
                          " err=" + built.err);
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// B104-T10：变体型目标赋值类型检查（tmp/t9/logs/assign_int.log /
// assign_text.log）：`v ＝ 整数` / `v ＝ 文本` 均 ECL 10044，文案逐字
// `不能将“<源类型>”数据转换到“变体型”数据。`。
Status test_b104_var_assign_int_text() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b104_var_assign_int_text: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b104vassign\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 v, 变体型\n"
            "    .局部变量 i, 整数型\n"
            "    .局部变量 t, 文本型\n"
            "    i ＝ 1\n"
            "    t ＝ “x”\n"
            "    v ＝ i\n"
            "    v ＝ t\n"
            "    返回 (0)\n");
    }
    const auto count_of = [](const std::string& text,
                             const std::string& needle) {
        std::size_t count = 0;
        for (std::size_t at = text.find(needle); at != std::string::npos;
             at = text.find(needle, at + needle.size())) {
            ++count;
        }
        return count;
    };
    do {
        if (!status.ok()) break;
        const CliResult checked = run_cli({"check", directory});
        const std::string all = checked.out + checked.err;
        if (checked.code != 1 || count_of(all, "ECL_10044") != 2 ||
            all.find("不能将“整数型”数据转换到“变体型”数据。") ==
                std::string::npos ||
            all.find("不能将“文本型”数据转换到“变体型”数据。") ==
                std::string::npos) {
            status = fail("b104_var_assign_int_text: check code=" +
                          std::to_string(checked.code) + " out=" + all);
            break;
        }
        const CliResult built = run_cli(
            {"exe", directory,
             common::path_join(directory, "b104vassign.exe")});
        const std::string built_all = built.out + built.err;
        if (built.code != 3 || count_of(built_all, "ECL_10044") != 2) {
            status = fail("b104_var_assign_int_text: exe code=" +
                          std::to_string(built.code) + " out=" + built_all);
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// B107：变体型整体赋值的类型不匹配面。ECL 1.2.5.7 实测（tmp/b107-variant
// all_src/obj_var/obj_dst/font_dst/datasource_*）：
//   `v(变体型) = a(通用型)` / `= o(对象)` / `= f(字体)` → 10044；
//   `o(对象) = v` / `f(字体) = v` → 10044。
// 旧 check 只拒绝整数/文本源，通用型走通配、非枚举库类型走 library_pair 保守
// 放行，导致 ECL 报错而 ecxx check 全放行（exe 到 codegen 才拒）。
Status test_b107_variant_assign_lib_10044() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b107_variant_assign_lib_10044: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b107vassign\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 v, 变体型\n"
            "    .局部变量 w, 变体型\n"
            "    .局部变量 a, 通用型\n"
            "    .局部变量 o, 对象\n"
            "    .局部变量 f, 字体\n"
            "    v ＝ a\n"
            "    v ＝ o\n"
            "    o ＝ v\n"
            "    f ＝ v\n"
            "    v ＝ w\n"
            "    返回 (0)\n");
    }
    const auto count_of = [](const std::string& text,
                             const std::string& needle) {
        std::size_t count = 0;
        for (std::size_t at = text.find(needle); at != std::string::npos;
             at = text.find(needle, at + needle.size())) {
            ++count;
        }
        return count;
    };
    do {
        if (!status.ok()) break;
        const CliResult checked = run_cli({"check", directory});
        const std::string all = checked.out + checked.err;
        if (checked.code != 1 || count_of(all, "ECL_10044") != 4 ||
            all.find("不能将“通用型”数据转换到“变体型”数据。") ==
                std::string::npos ||
            all.find("不能将“对象”数据转换到“变体型”数据。") ==
                std::string::npos ||
            all.find("不能将“变体型”数据转换到“对象”数据。") ==
                std::string::npos ||
            all.find("不能将“变体型”数据转换到“字体”数据。") ==
                std::string::npos) {
            status = fail("b107_variant_assign_lib_10044: check code=" +
                          std::to_string(checked.code) + " out=" + all);
            break;
        }
        const CliResult built = run_cli(
            {"exe", directory,
             common::path_join(directory, "b107vassign.exe")});
        const std::string built_all = built.out + built.err;
        if (built.code != 3 || count_of(built_all, "ECL_10044") != 4) {
            status = fail("b107_variant_assign_lib_10044: exe code=" +
                          std::to_string(built.code) + " out=" + built_all);
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// B107：变体型元素数组的插入/加入值类型。ECL 1.2.5.7 实测
// （tmp/b107-variant ins_generic/ins_object/ins_enum/add_*）：
//   插入成员/加入成员(变体型数组, 通用型/对象/枚举库类型) → 10044；
//   枚举库类型（变体类型）文案显示“整数型”。变体型值本身合法。
Status test_b107_variant_element_type_10044() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b107_variant_element_type_10044: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b107velem\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 va, 变体型, , \"2\"\n"
            "    .局部变量 v, 变体型\n"
            "    .局部变量 a, 通用型\n"
            "    .局部变量 o, 对象\n"
            "    .局部变量 e, 变体类型\n"
            "    插入成员 (va, 1, a)\n"
            "    加入成员 (va, o)\n"
            "    插入成员 (va, 1, e)\n"
            "    插入成员 (va, 1, v)\n"
            "    加入成员 (va, v)\n"
            "    返回 (0)\n");
    }
    const auto count_of = [](const std::string& text,
                             const std::string& needle) {
        std::size_t count = 0;
        for (std::size_t at = text.find(needle); at != std::string::npos;
             at = text.find(needle, at + needle.size())) {
            ++count;
        }
        return count;
    };
    do {
        if (!status.ok()) break;
        const CliResult checked = run_cli({"check", directory});
        const std::string all = checked.out + checked.err;
        if (checked.code != 1 || count_of(all, "ECL_10044") != 3 ||
            all.find("不能将“通用型”数据转换到“变体型”数据。") ==
                std::string::npos ||
            all.find("不能将“对象”数据转换到“变体型”数据。") ==
                std::string::npos ||
            all.find("不能将“整数型”数据转换到“变体型”数据。") ==
                std::string::npos) {
            status = fail("b107_variant_element_type_10044: check code=" +
                          std::to_string(checked.code) + " out=" + all);
            break;
        }
        const CliResult built = run_cli(
            {"exe", directory,
             common::path_join(directory, "b107velem.exe")});
        const std::string built_all = built.out + built.err;
        if (built.code != 3 || count_of(built_all, "ECL_10044") != 3) {
            status = fail("b107_variant_element_type_10044: exe code=" +
                          std::to_string(built.code) + " out=" + built_all);
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// B108：变体型连续赋值的数组/成员数组元素目标。
// ECL 1.2.5.7 实测（tmp/b108-variant chain_var/chain_idx/chain_class）：
//   `连续赋值 (源, h.arr [1], la [2])`（结构成员数组元素 + 局部数组元素）
//   与 owned 临时源均合法；旧 ecxx 在 resolve_lvalue 对 Index 报
//   “codegen not implemented for assignment target Index”（rc=6）。
// 本测试锁定 check/exe 均成功。
Status test_b108_variant_chain_index_target() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b108_variant_chain_index_target: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b108vchainidx\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".数据类型 盒\n"
            ".成员 arr, 变体型, , \"2\"\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 src, 变体型\n"
            "    .局部变量 h, 盒\n"
            "    .局部变量 la, 变体型, , \"2\"\n"
            "    src.赋值 (6)\n"
            "    连续赋值 (src, h.arr [1], la [2])\n"
            "    连续赋值 (造变体 (8), h.arr [2], la [1])\n"
            "    返回 (0)\n"
            ".子程序 造变体, 变体型\n"
            ".参数 k, 整数型\n"
            ".局部变量 t, 变体型\n"
            "    t.赋值 (k)\n"
            "    返回 (t)\n");
    }
    do {
        if (!status.ok()) break;
        const CliResult checked = run_cli({"check", directory});
        if (checked.code != 0) {
            status = fail("b108_variant_chain_index_target: check code=" +
                          std::to_string(checked.code) + " out=" + checked.out +
                          checked.err);
            break;
        }
        const CliResult built = run_cli(
            {"exe", directory,
             common::path_join(directory, "b108vchainidx.exe")});
        const std::string all = built.out + built.err;
        if (built.code != 0) {
            status = fail("b108_variant_chain_index_target: exe code=" +
                          std::to_string(built.code) + " out=" + all);
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// B108：变体型连续赋值的双向类型不匹配 → ECL 10044（不做隐式转换）。
// 逐场景实测（tmp/b108-variant）：
//   双精度小数型/结构/通用型源 → 变体型目标：旧 ecxx 静默放行（rc=0）；
//   变体型源 → 结构目标：文案曾用“自定义数据类型”而非实际类型名“盒”；
//   变体型源 → 整数数组元素目标：旧 ecxx 报“assignment target Index”。
// 新实现统一在 codegen 拦截并复用 ECL 文案；exe rc=3。
Status test_b108_variant_chain_type_10044() {
    struct Scenario {
        const char* name;
        const char* type_decl;
        const char* locals;
        const char* body;
        const char* needle;
    };
    const Scenario scenarios[] = {
        {"double_src", "", "    .局部变量 s, 双精度小数型\n",
         "    连续赋值 (s, v, w)\n",
         "不能将“双精度小数型”数据转换到“变体型”数据。"},
        {"struct_src", ".数据类型 盒\n.成员 x, 整数型\n",
         "    .局部变量 s, 盒\n", "    连续赋值 (s, v, w)\n",
         "不能将“盒”数据转换到“变体型”数据。"},
        {"variant_to_struct", ".数据类型 盒\n.成员 x, 整数型\n",
         "    .局部变量 s, 盒\n", "    连续赋值 (v, s, w)\n",
         "不能将“变体型”数据转换到“盒”数据。"},
        {"variant_to_int_elem", "",
         "    .局部变量 ia, 整数型, , \"3\"\n",
         "    连续赋值 (v, ia [1], w)\n",
         "不能将“变体型”数据转换到“整数型”数据。"},
    };
    for (const Scenario& scenario : scenarios) {
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) {
            return fail("b108_variant_chain_type_10044: 临时目录失败");
        }
        const std::string config =
            "{\n"
            "    \"程序类型\": 1,\n"
            "    \"名称\": \"b108vchaintype\",\n"
            "    \"支持库\": [\"krnln\"],\n"
            "    \"模块\": []\n"
            "}\n";
        const std::string code =
            std::string(".版本 2\n"
                        ".支持库 krnln\n"
                        ".程序集 main\n") +
            scenario.type_decl +
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 v, 变体型\n"
            "    .局部变量 w, 变体型\n" +
            scenario.locals + scenario.body + "    返回 (0)\n";
        Status status = w19_write_file(
            common::path_join(directory, "配置.config.json"), config);
        if (status.ok()) {
            status = w19_write_file(
                common::path_join(common::path_join(directory, "代码"),
                                  "main.static.e.txt"),
                code);
        }
        if (status.ok()) {
            const CliResult built = run_cli(
                {"exe", directory,
                 common::path_join(directory, "b108vchaintype.exe")});
            const std::string all = built.out + built.err;
            if (built.code != 3 ||
                all.find(scenario.needle) == std::string::npos) {
                status = fail(std::string("b108_variant_chain_type_10044[") +
                              scenario.name + "]: exe code=" +
                              std::to_string(built.code) + " out=" + all);
            }
        }
        remove_directory_tree(directory);
        if (!status.ok()) return status;
    }
    return {};
}

// B110：字面量数组元素为**变量/表达式**时 ECL 在“正在编译”阶段报
// `错误(10040): 未定义错误。`，优先于变体型目标的 10044；元素全为常量时
// 才是 10044（`字节型 数组`→`变体型`）。ECL 1.2.5.7 逐形态实测见
// docs/reference/b110-arrlit-var-variant.md。锁住 10040 优先口径。
Status test_b110_arrlit_var_elem_variant_10040() {
    const auto write_project = [](const std::string& directory,
                                  const char* locals, const char* body,
                                  Status& status) {
        const std::string config =
            "{\n"
            "    \"程序类型\": 1,\n"
            "    \"名称\": \"b110arrlit\",\n"
            "    \"支持库\": [\"krnln\"],\n"
            "    \"模块\": []\n"
            "}\n";
        const std::string code =
            std::string(".版本 2\n"
                        ".支持库 krnln\n"
                        ".程序集 main\n"
                        ".子程序 _启动子程序, 整数型\n") +
            locals + body + "    返回 (0)\n";
        status = w19_write_file(
            common::path_join(directory, "配置.config.json"), config);
        if (status.ok()) {
            status = w19_write_file(
                common::path_join(common::path_join(directory, "代码"),
                                  "main.static.e.txt"),
                code);
        }
    };
    // 1) 元素为已声明变量：check/exe 均 ECL_10040 + ECL 原文。
    {
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) {
            return fail("b110 arrlit var: 临时目录失败");
        }
        Status status;
        write_project(directory,
                      "    .局部变量 v, 变体型\n"
                      "    .局部变量 b, 变体型\n"
                      "    .局部变量 i, 整数型\n"
                      "    .局部变量 j, 整数型\n",
                      "    i ＝ 1\n    j ＝ 2\n    连续赋值 ({i, j}, v, b)\n",
                      status);
        const std::string exe_path =
            common::path_join(directory, "b110arrlit.exe");
        if (status.ok()) {
            const CliResult checked = run_cli({"check", directory});
            const std::string all = checked.out + checked.err;
            if (checked.code != 1 ||
                all.find("ECL_10040") == std::string::npos ||
                all.find("错误(10040): 未定义错误。") == std::string::npos ||
                all.find("ECL_10044") != std::string::npos) {
                status = fail("b110 arrlit var: check rc=" +
                              std::to_string(checked.code) + " out=" + all);
            }
        }
        if (status.ok()) {
            const CliResult built = run_cli({"exe", directory, exe_path});
            const std::string all = built.out + built.err;
            const bool produced = common::path_exists(exe_path);
            if (built.code != 3 || produced ||
                all.find("ECL_10040") == std::string::npos ||
                all.find("错误(10040): 未定义错误。") == std::string::npos) {
                status = fail("b110 arrlit var: exe rc=" +
                              std::to_string(built.code) + " produced=" +
                              (produced ? "yes" : "no") + " out=" + all);
            }
        }
        remove_directory_tree(directory);
        if (!status.ok()) return status;
    }
    // 2) 对照：元素全为常量 → exe ECL_10044（“字节型 数组”），不得被
    //    10040 覆盖。
    {
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) {
            return fail("b110 arrlit const: 临时目录失败");
        }
        Status status;
        write_project(directory,
                      "    .局部变量 v, 变体型\n"
                      "    .局部变量 b, 变体型\n",
                      "    连续赋值 ({1, 2}, v, b)\n", status);
        const std::string exe_path =
            common::path_join(directory, "b110arrlit.exe");
        if (status.ok()) {
            const CliResult built = run_cli({"exe", directory, exe_path});
            const std::string all = built.out + built.err;
            const bool produced = common::path_exists(exe_path);
            if (built.code != 3 || produced ||
                all.find("ECL_10044") == std::string::npos ||
                all.find("字节型 数组") == std::string::npos) {
                status = fail("b110 arrlit const: exe rc=" +
                              std::to_string(built.code) + " produced=" +
                              (produced ? "yes" : "no") + " out=" + all);
            }
        }
        remove_directory_tree(directory);
        if (!status.ok()) return status;
    }
    return {};
}

// B111：`连续赋值`（StmtKind::AssignChain）的常量字面量数组源 → 变体型
// 目标的 10044 必须在 check 阶段报出。此前 bind 完全不看 AssignChain，
// 只有 codegen 报错，`check` rc=0 放行（B110 §5 盲区）。
Status test_b111_chain_arrlit_variant_10044() {
    const auto write_project = [](const std::string& directory,
                                  const char* locals, const char* body,
                                  Status& status) {
        const std::string config =
            "{\n"
            "    \"程序类型\": 1,\n"
            "    \"名称\": \"b111chain\",\n"
            "    \"支持库\": [\"krnln\"],\n"
            "    \"模块\": []\n"
            "}\n";
        const std::string code =
            std::string(".版本 2\n"
                        ".支持库 krnln\n"
                        ".程序集 main\n"
                        ".子程序 _启动子程序, 整数型\n") +
            locals + body + "    返回 (0)\n";
        status = w19_write_file(
            common::path_join(directory, "配置.config.json"), config);
        if (status.ok()) {
            status = w19_write_file(
                common::path_join(common::path_join(directory, "代码"),
                                  "main.static.e.txt"),
                code);
        }
    };
    // 1) `连续赋值 ({1,2}, v)`：check 必须提前报 10044，exe 同样 rc=3
    //    无产物。文案与 ECL 一致（“字节型 数组”→“变体型”）。
    {
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) {
            return fail("b111 chain arrlit: 临时目录失败");
        }
        Status status;
        write_project(directory, "    .局部变量 v, 变体型\n",
                      "    连续赋值 ({1, 2}, v)\n", status);
        const std::string exe_path =
            common::path_join(directory, "b111chain.exe");
        if (status.ok()) {
            const CliResult checked = run_cli({"check", directory});
            const std::string all = checked.out + checked.err;
            if (checked.code != 1 ||
                all.find("ECL_10044") == std::string::npos ||
                all.find("错误(10044): 不能将“字节型 数组”数据转换到"
                         "“变体型”数据。") == std::string::npos) {
                status = fail("b111 chain arrlit: check rc=" +
                              std::to_string(checked.code) + " out=" + all);
            }
        }
        if (status.ok()) {
            const CliResult built = run_cli({"exe", directory, exe_path});
            const std::string all = built.out + built.err;
            const bool produced = common::path_exists(exe_path);
            if (built.code != 3 || produced ||
                all.find("ECL_10044") == std::string::npos ||
                all.find("字节型 数组") == std::string::npos) {
                status = fail("b111 chain arrlit: exe rc=" +
                              std::to_string(built.code) + " produced=" +
                              (produced ? "yes" : "no") + " out=" + all);
            }
        }
        remove_directory_tree(directory);
        if (!status.ok()) return status;
    }
    // 2) 空 `{}` → 变体型数组：check 报“整数型 数组”→“变体型 数组”
    //    （ECL 对空字面量数组定型为整数型数组，不是字节型）。
    {
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) {
            return fail("b111 chain empty: 临时目录失败");
        }
        Status status;
        write_project(directory, "    .局部变量 va, 变体型, , \"3\"\n",
                      "    连续赋值 ({}, va)\n", status);
        if (status.ok()) {
            const CliResult checked = run_cli({"check", directory});
            const std::string all = checked.out + checked.err;
            if (checked.code != 1 ||
                all.find("ECL_10044") == std::string::npos ||
                all.find("“整数型 数组”数据转换到“变体型 数组”") ==
                    std::string::npos) {
                status = fail("b111 chain empty: check rc=" +
                              std::to_string(checked.code) + " out=" + all);
            }
        }
        remove_directory_tree(directory);
        if (!status.ok()) return status;
    }
    // 3) 正向对照：数值字面量数组 → 整数数组 ECL 接受，check 不得误报。
    {
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) {
            return fail("b111 chain arr ok: 临时目录失败");
        }
        Status status;
        write_project(directory,
                      "    .局部变量 ia, 整数型, , \"3\"\n"
                      "    .局部变量 bin, 字节集\n",
                      "    连续赋值 ({1, 2}, ia)\n"
                      "    连续赋值 ({1, 2}, bin)\n",
                      status);
        if (status.ok()) {
            const CliResult checked = run_cli({"check", directory});
            const std::string all = checked.out + checked.err;
            if (checked.code != 0 ||
                all.find("ECL_10044") != std::string::npos) {
                status = fail("b111 chain arr ok: check rc=" +
                              std::to_string(checked.code) + " out=" + all);
            }
        }
        remove_directory_tree(directory);
        if (!status.ok()) return status;
    }
    return {};
}

// B111b：`连续赋值`（AssignChain）**非字面量源**的 check 盲区。
// ECL 1.2.5.7 实测（tmp/b111/probes）：标量源 → 变体型目标 10044；源==目标整
// 变量 10092；通用型目标（标量/数组/元素）10051 —— 三者此前只在 codegen
// 报或漏报。codegen 分支保留兜底；正向对照（数值互转/变体型互换）不得误报。
Status test_b111b_chain_scalar_and_self_codes() {
    Status status;
    const auto write_project = [](const std::string& directory,
                                  const char* locals, const char* body,
                                  Status& status) {
        const std::string config =
            "{\n"
            "    \"程序类型\": 1,\n"
            "    \"名称\": \"b111bchain\",\n"
            "    \"支持库\": [\"krnln\"],\n"
            "    \"模块\": []\n"
            "}\n";
        const std::string code =
            std::string(".版本 2\n"
                        ".支持库 krnln\n"
                        ".程序集 main\n"
                        ".子程序 _启动子程序, 整数型\n") +
            locals + body + "    返回 (0)\n";
        status = w19_write_file(
            common::path_join(directory, "配置.config.json"), config);
        if (status.ok()) {
            status = w19_write_file(
                common::path_join(common::path_join(directory, "代码"),
                                  "main.static.e.txt"),
                code);
        }
    };
    // 期望 check 报 first_code 且含 first_text；exe 同 rc=3 无产物。
    const auto expect_check_error =
        [&write_project](const char* locals, const char* body, int check_rc,
           const char* first_code, const char* first_text,
           const std::string& tag, Status& status) {
            const std::string directory = unique_w16a_directory();
            if (directory.empty()) {
                status = fail(std::string(tag) + ": 临时目录失败");
                return;
            }
            write_project(directory, locals, body, status);
            const std::string exe_path =
                common::path_join(directory, "b111bchain.exe");
            if (status.ok()) {
                const CliResult checked = run_cli({"check", directory});
                const std::string all = checked.out + checked.err;
                if (checked.code != check_rc ||
                    all.find(first_code) == std::string::npos ||
                    all.find(first_text) == std::string::npos) {
                    status = fail(std::string(tag) + ": check rc=" +
                                  std::to_string(checked.code) + " out=" + all);
                }
            }
            if (status.ok()) {
                const CliResult built = run_cli({"exe", directory, exe_path});
                const std::string all = built.out + built.err;
                const bool produced = common::path_exists(exe_path);
                if (built.code != 3 || produced ||
                    all.find(first_code) == std::string::npos) {
                    status = fail(std::string(tag) + ": exe rc=" +
                                  std::to_string(built.code) + " produced=" +
                                  (produced ? "yes" : "no") + " out=" + all);
                }
            }
            remove_directory_tree(directory);
        };
    // 1) 标量源 → 变体型目标：10044 整数型→变体型（check 提前）。
    expect_check_error(
        "    .局部变量 v, 变体型\n"
        "    .局部变量 i, 整数型\n",
        "    连续赋值 (i, v)\n", 1, "ECL_10044",
        "错误(10044): 不能将“整数型”数据转换到“变体型”数据。",
        "b111b scalar->variant", status);
    if (!status.ok()) return status;
    // 2) 源==目标整变量：10092（变体型源/目标）。ECL_10092 是编译期硬错误，
    //    check 与 exe 同码 rc=3（check_diagnostic_exit_code）。
    expect_check_error(
        "    .局部变量 v, 变体型\n",
        "    连续赋值 (v, v)\n", 3, "ECL_10092",
        "错误(10092): 不能将变量自身赋值给自身。", "b111b self assign",
        status);
    if (!status.ok()) return status;
    // 3) 通用型目标（标量）→ 10051，文案带“连续赋值”。
    expect_check_error(
        "    .局部变量 g, 通用型\n",
        "    连续赋值 ({1, 2}, g)\n", 1, "ECL_10051",
        "错误(10051): “连续赋值”库命令的参数“被赋值的变量或变量数组”"
        "需要直接提供数组或非数组变量。",
        "b111b generic target", status);
    if (!status.ok()) return status;
    // 4) 正向对照：数值互转、变体型↔变体型、字面量数组→数值数组/字节集
    //    均被 ECL 接受，check 不得误报。
    {
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) return fail("b111b positive: 临时目录失败");
        write_project(
            directory,
            "    .局部变量 i, 整数型\n"
            "    .局部变量 j, 整数型\n"
            "    .局部变量 d, 双精度小数型\n"
            "    .局部变量 v, 变体型\n"
            "    .局部变量 b, 变体型\n"
            "    .局部变量 ia, 整数型, , \"3\"\n"
            "    .局部变量 bin, 字节集\n",
            "    连续赋值 (i, j)\n"
            "    连续赋值 (d, i)\n"
            "    连续赋值 (v, b)\n"
            "    连续赋值 ({1, 2}, ia)\n"
            "    连续赋值 ({1, 2}, bin)\n",
            status);
        if (status.ok()) {
            const CliResult checked = run_cli({"check", directory});
            const std::string all = checked.out + checked.err;
            if (checked.code != 0 || all.find("ECL_") != std::string::npos) {
                status = fail("b111b positive: check rc=" +
                              std::to_string(checked.code) + " out=" + all);
            }
        }
        remove_directory_tree(directory);
        if (!status.ok()) return status;
    }
    return {};
}

// B112：`连续赋值` 的**成员**目标（`s.x`）与**数组元素**目标（`a[i]`）。
// ECL 1.2.5.7 实测（tmp/b112 矩阵）：
//   - 成员自赋值 `(s.x, s.x)` 与元素自赋值 `(a[1], a[1])` 均接受；10092
//     只对整变量同名报（此前 codegen 对变体型成员误报 10092，exe rc=3）；
//   - 整数/双精度/文本/日期/字节集/结构/通用型/变体型源写入匹配的元素目标
//     均合法，复用普通赋值发射（此前 resolve_lvalue 对 Index 报 rc=6
//     “not implemented”）。
// 本测试锁定合法形态：check rc=0、exe rc=0，且运行输出与 ECL 一致。
Status test_b112_chain_member_and_index_targets() {
    Status status;
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b112_chain_targets: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b112chain\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main\n"
        ".数据类型 盒\n"
        ".成员 x, 变体型\n"
        ".成员 n, 整数型\n"
        ".子程序 _启动子程序, 整数型\n"
        "    .局部变量 s, 盒\n"
        "    .局部变量 i, 整数型\n"
        "    .局部变量 j, 整数型\n"
        "    .局部变量 d, 双精度小数型\n"
        "    .局部变量 t, 文本型\n"
        "    .局部变量 ia, 整数型, , \"3\"\n"
        "    .局部变量 da, 双精度小数型, , \"3\"\n"
        "    .局部变量 ta, 文本型, , \"3\"\n"
        "    s.x.赋值 (5)\n"
        "    连续赋值 (s.x, s.x)\n"
        "    i ＝ 7\n"
        "    连续赋值 (i, ia [1], ia [2])\n"
        "    d ＝ 2.5\n"
        "    连续赋值 (d, da [1])\n"
        "    t ＝ “hi”\n"
        "    连续赋值 (t, ta [1], ta [2])\n"
        "    s.n ＝ 0\n"
        "    连续赋值 (i, s.n, j)\n"
        "    标准输出 (, “M=” ＋ 到文本 (s.x.取数值 ()) ＋ “|I=” ＋ "
        "到文本 (ia [1]) ＋ “,” ＋ 到文本 (ia [2]) ＋ “|D=” ＋ "
        "到文本 (da [1]) ＋ “|T=” ＋ ta [1] ＋ “,” ＋ ta [2] ＋ “|S=” ＋ "
        "到文本 (s.n) ＋ “,” ＋ 到文本 (j))\n"
        "    返回 (0)\n";
    status = w19_write_file(common::path_join(directory, "配置.config.json"),
                            config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            code);
    }
    if (status.ok()) {
        const CliResult checked = run_cli({"check", directory});
        const std::string all = checked.out + checked.err;
        if (checked.code != 0 || all.find("ECL_") != std::string::npos) {
            status = fail("b112_chain_targets: check rc=" +
                          std::to_string(checked.code) + " out=" + all);
        }
    }
    const std::string exe_path = common::path_join(directory, "b112chain.exe");
    if (status.ok()) {
        const CliResult built = run_cli({"exe", directory, exe_path});
        const std::string all = built.out + built.err;
        if (built.code != 0 || all.find("ECL_") != std::string::npos) {
            status = fail("b112_chain_targets: exe rc=" +
                          std::to_string(built.code) + " out=" + all);
        }
    }
    if (status.ok()) {
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
        } else if (exit_code != 0 ||
                   output != "M=5|I=7,7|D=2.5|T=hi,hi|S=7,7") {
            status = fail("b112_chain_targets: run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
        }
    }
    remove_directory_tree(directory);
    return status;
}

// B113：多目标 + 带副作用调用源（整数/文本/字节集）+ 数组元素目标。
// ECL 1.2.5.7 实测（tmp/b113）：源只求值一次，逐目标安装；元素目标与整
// 变量目标同值。此前 codegen 对非纯读取源 + 多目标元素报 rc=6
// “not implemented for assignment target Index”。本测试用全局计数器证明
// 每个造值方法各只被调用一次（g=3），并锁定运行输出与 ECL 一致。
Status test_b113_chain_side_effect_once_index_targets() {
    Status status;
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b113_chain_side_effect: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b113side\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main\n"
        ".程序集变量 g, 整数型\n"
        ".子程序 _启动子程序, 整数型\n"
        "    .局部变量 i, 整数型\n"
        "    .局部变量 ia, 整数型, , \"3\"\n"
        "    .局部变量 t, 文本型\n"
        "    .局部变量 ta, 文本型, , \"3\"\n"
        "    .局部变量 b, 字节集\n"
        "    .局部变量 ba, 字节集, , \"3\"\n"
        "    连续赋值 (造整数 (), i, ia [1], ia [2])\n"
        "    连续赋值 (造文本 (), t, ta [1], ta [2])\n"
        "    连续赋值 (造字节集 (), b, ba [1], ba [2])\n"
        "    标准输出 (, “g=” ＋ 到文本 (g) ＋ “;i=” ＋ 到文本 (i) ＋ "
        "“;a1=” ＋ 到文本 (ia [1]) ＋ “;a2=” ＋ 到文本 (ia [2]) ＋ "
        "“;t=” ＋ t ＋ “;t1=” ＋ ta [1] ＋ “;t2=” ＋ ta [2] ＋ "
        "“;b=” ＋ 到文本 (取字节集长度 (b)) ＋ “;b1=” ＋ 到文本 (取字节集"
        "长度 (ba [1])) ＋ “;b2=” ＋ 到文本 (取字节集长度 (ba [2])))\n"
        "    返回 (0)\n"
        ".子程序 造整数, 整数型\n"
        "    g ＝ g ＋ 1\n"
        "    返回 (7)\n"
        ".子程序 造文本, 文本型\n"
        "    g ＝ g ＋ 1\n"
        "    返回 (“X”)\n"
        ".子程序 造字节集, 字节集\n"
        "    g ＝ g ＋ 1\n"
        "    返回 ({1,2,3})\n";
    status = w19_write_file(common::path_join(directory, "配置.config.json"),
                            config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            code);
    }
    if (status.ok()) {
        const CliResult checked = run_cli({"check", directory});
        const std::string all = checked.out + checked.err;
        if (checked.code != 0 || all.find("ECL_") != std::string::npos) {
            status = fail("b113_chain_side_effect: check rc=" +
                          std::to_string(checked.code) + " out=" + all);
        }
    }
    const std::string exe_path =
        common::path_join(directory, "b113side.exe");
    if (status.ok()) {
        const CliResult built = run_cli({"exe", directory, exe_path});
        const std::string all = built.out + built.err;
        if (built.code != 0 || all.find("ECL_") != std::string::npos) {
            status = fail("b113_chain_side_effect: exe rc=" +
                          std::to_string(built.code) + " out=" + all);
        }
    }
    if (status.ok()) {
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
        } else if (exit_code != 0 ||
                   output !=
                       "g=3;i=7;a1=7;a2=7;t=X;t1=X;t2=X;b=3;b1=3;b2=3") {
            status = fail("b113_chain_side_effect: run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
        }
    }
    remove_directory_tree(directory);
    return status;
}

// B113：结构源 → 整结构变量 / 结构数组元素目标的连续赋值（ECL 接受；
// 此前 rc=6 “not implemented for struct in assignment chain”）。借用源逐
// 目标 clone-new 深拷贝：修改某一目标不影响源与其它目标。ECL 1.2.5.7
// 实测输出 s=5;s2=9;s3=5;e1=11。
Status test_b113_chain_struct_whole_deep_copy() {
    Status status;
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b113_chain_struct: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b113struct\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main\n"
        ".数据类型 盒\n"
        ".成员 x, 整数型\n"
        ".子程序 _启动子程序, 整数型\n"
        "    .局部变量 s, 盒\n"
        "    .局部变量 s2, 盒\n"
        "    .局部变量 s3, 盒\n"
        "    .局部变量 sa, 盒, , \"3\"\n"
        "    s.x ＝ 5\n"
        "    连续赋值 (s, s2, s3, sa [1])\n"
        "    s2.x ＝ 9\n"
        "    sa [1].x ＝ 11\n"
        "    标准输出 (, “s=” ＋ 到文本 (s.x) ＋ “;s2=” ＋ 到文本 (s2.x) ＋ "
        "“;s3=” ＋ 到文本 (s3.x) ＋ “;e1=” ＋ 到文本 (sa [1].x))\n"
        "    返回 (0)\n";
    status = w19_write_file(common::path_join(directory, "配置.config.json"),
                            config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            code);
    }
    if (status.ok()) {
        const CliResult checked = run_cli({"check", directory});
        const std::string all = checked.out + checked.err;
        if (checked.code != 0 || all.find("ECL_") != std::string::npos) {
            status = fail("b113_chain_struct: check rc=" +
                          std::to_string(checked.code) + " out=" + all);
        }
    }
    const std::string exe_path =
        common::path_join(directory, "b113struct.exe");
    if (status.ok()) {
        const CliResult built = run_cli({"exe", directory, exe_path});
        const std::string all = built.out + built.err;
        if (built.code != 0 || all.find("ECL_") != std::string::npos) {
            status = fail("b113_chain_struct: exe rc=" +
                          std::to_string(built.code) + " out=" + all);
        }
    }
    if (status.ok()) {
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
        } else if (exit_code != 0 || output != "s=5;s2=9;s3=5;e1=11") {
            status = fail("b113_chain_struct: run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
        }
    }
    remove_directory_tree(directory);
    return status;
}

// B112：字面量数组元素为 `#常量`（txt 的 RefExpr/RefKind::Constant）时的
// 赋值矩阵。此前 check_literal_array_assignment 只认 Literal，`{#K}` 被当
// “非常量元素”提前放行，漏报 ECL 10044（`连续赋值 ({#K}, v)`）。ECL
// 1.2.5.7 实测（tmp/b112）：
//   {#K}(整数常量 5) → 变体型/整数/文本目标 10044（“字节型 数组”→“…”），
//                     → 字节集接受；
//   {#TK}(文本常量)  → 变体型目标 10044（“文本型 数组”→“变体型”）。
Status test_b112_chain_const_literal_array_10044() {
    Status status;
    const auto write_project = [](const std::string& directory,
                                  const char* locals, const char* body,
                                  const char* consts, Status& status) {
        const std::string config =
            "{\n"
            "    \"程序类型\": 1,\n"
            "    \"名称\": \"b112const\",\n"
            "    \"支持库\": [\"krnln\"],\n"
            "    \"模块\": []\n"
            "}\n";
        const std::string code =
            std::string(".版本 2\n"
                        ".支持库 krnln\n"
                        ".程序集 main\n"
                        ".子程序 _启动子程序, 整数型\n") +
            locals + body + "    返回 (0)\n";
        status = w19_write_file(
            common::path_join(directory, "配置.config.json"), config);
        if (status.ok()) {
            status = w19_write_file(
                common::path_join(common::path_join(directory, "代码"),
                                  "main.static.e.txt"),
                code);
        }
        if (status.ok()) {
            status = w19_write_file(
                common::path_join(common::path_join(directory, "代码"),
                                  "常量.e.txt"),
                std::string(".版本 2\n") + consts);
        }
    };
    const auto expect_check =
        [&write_project](const char* locals, const char* body,
                          const char* consts, int check_rc,
                          const char* first_code, const char* first_text,
                          const std::string& tag, Status& status) {
            const std::string directory = unique_w16a_directory();
            if (directory.empty()) {
                status = fail(tag + ": 临时目录失败");
                return;
            }
            write_project(directory, locals, body, consts, status);
            if (status.ok()) {
                const CliResult checked = run_cli({"check", directory});
                const std::string all = checked.out + checked.err;
                if (checked.code != check_rc ||
                    all.find(first_code) == std::string::npos ||
                    all.find(first_text) == std::string::npos) {
                    status = fail(tag + ": check rc=" +
                                  std::to_string(checked.code) + " out=" + all);
                }
            }
            remove_directory_tree(directory);
        };
    const char* kConsts = ".常量 K, \"5\"\n.常量 TK, \"abc\"\n";
    // 1) {#K} 数值常量数组 → 变体型：10044“字节型 数组”→“变体型”。
    expect_check(
        "    .局部变量 v, 变体型\n", "    连续赋值 ({#K}, v)\n", kConsts,
        1, "ECL_10044",
        "错误(10044): 不能将“字节型 数组”数据转换到“变体型”数据。",
        "b112 {#K}->variant", status);
    if (!status.ok()) return status;
    // 2) {#K} → 整数型：数组→标量 10044。
    expect_check(
        "    .局部变量 i, 整数型\n", "    连续赋值 ({#K}, i)\n", kConsts,
        1, "ECL_10044",
        "错误(10044): 不能将“字节型 数组”数据转换到“整数型”数据。",
        "b112 {#K}->int", status);
    if (!status.ok()) return status;
    // 3) {#TK} 文本常量数组 → 文本型：10044“文本型 数组”。
    expect_check(
        "    .局部变量 t, 文本型\n", "    连续赋值 ({#TK}, t)\n", kConsts,
        1, "ECL_10044",
        "错误(10044): 不能将“文本型 数组”数据转换到“文本型”数据。",
        "b112 {#TK}->text", status);
    if (!status.ok()) return status;
    // 4) 正向：{#K} → 字节集目标 ECL 接受，check 不得误报。
    expect_check(
        "    .局部变量 bin, 字节集\n", "    连续赋值 ({#K}, bin)\n", kConsts,
        0, "", "", "b112 {#K}->bin", status);
    if (!status.ok()) return status;
    // 5) 数组元素目标类型不匹配：`连续赋值 (t, ia[1])` → 10044 文本型→整数型
    //    （元素目标的类型检查在 check 阶段报，不落到 codegen rc=6）。
    expect_check(
        "    .局部变量 t, 文本型\n"
        "    .局部变量 ia, 整数型, , \"3\"\n",
        "    连续赋值 (t, ia [1])\n", "", 1, "ECL_10044",
        "错误(10044): 不能将“文本型”数据转换到“整数型”数据。",
        "b112 elem mismatch", status);
    return status;
}

// B104-T8：`强制交换变量(整数组, 整数组)` ECL 接受并按数组值交换
// （B104-R3 `a2_array_array` 运行 `A2|7,1`）。复用 669 的克隆/释放路径。
Status test_b104_force_xchg_array_values() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b104_force_xchg_array_values: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b104arr\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 a, 整数型, , “3”\n"
            "    .局部变量 b, 整数型, , “3”\n"
            "    a [1] ＝ 1\n"
            "    a [2] ＝ 2\n"
            "    a [3] ＝ 3\n"
            "    b [1] ＝ 7\n"
            "    b [2] ＝ 8\n"
            "    b [3] ＝ 9\n"
            "    强制交换变量 (a, b)\n"
            "    标准输出 (, 到文本 (a [1]) ＋ “,” ＋ 到文本 (b [1]))\n"
            "    返回 (0)\n");
    }
    const std::string exe_path = common::path_join(directory, "b104arr.exe");
    do {
        if (!status.ok()) break;
        const CliResult checked = run_cli({"check", directory});
        if (checked.code != 0) {
            status = fail("b104_force_xchg_array_values: check code=" +
                          std::to_string(checked.code) + " out=" + checked.out +
                          " err=" + checked.err);
            break;
        }
        const CliResult built = run_cli({"exe", directory, exe_path});
        if (built.code != 0 || !exe_build_ok(built.out)) {
            status = fail("b104_force_xchg_array_values: exe code=" +
                          std::to_string(built.code) + " out=" + built.out +
                          " err=" + built.err);
            break;
        }
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        if (exit_code != 0 || output != "7,1") {
            status = fail("b104_force_xchg_array_values: run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// B104-T12：标量组件局部变量的 `强制交换变量`。ECL OBJ 反汇编（B104-R6）
// 证明组件槽是 8B `{obj, unit}`、按两组 DWORD 原样互换、无 AddRef/Release；
// 窗口 0x00010001 与编辑框 0x00010005 机器码逐字节相同。下列用例覆盖
// 窗口/编辑框同型交换与跨类型尺寸判定（窗口↔整数 10159、窗口↔长整数接受）。
Status run_b104_component_swap_accept(const char* label,
                                      const std::string& type_a,
                                      const std::string& type_b) {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail(std::string(label) + ": 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b104cswap\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 a, " +
                type_a +
                "\n"
                "    .局部变量 b, " +
                type_b +
                "\n"
                "    强制交换变量 (a, b)\n"
                "    标准输出 (, “A2|after”)\n"
                "    返回 (0)\n");
    }
    const std::string exe_path = common::path_join(directory, "b104cswap.exe");
    do {
        if (!status.ok()) break;
        const CliResult checked = run_cli({"check", directory});
        if (checked.code != 0) {
            status = fail(std::string(label) + ": check code=" +
                          std::to_string(checked.code) + " out=" + checked.out +
                          " err=" + checked.err);
            break;
        }
        const CliResult built = run_cli({"exe", directory, exe_path});
        if (built.code != 0 || !exe_build_ok(built.out)) {
            status = fail(std::string(label) + ": exe code=" +
                          std::to_string(built.code) + " out=" + built.out +
                          " err=" + built.err);
            break;
        }
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        if (exit_code != 0 || output != "A2|after") {
            status = fail(std::string(label) + ": run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

Status run_b104_component_swap_reject(const char* label,
                                      const std::string& type_a,
                                      const std::string& type_b) {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail(std::string(label) + ": 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b104cswapr\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 a, " +
                type_a +
                "\n"
                "    .局部变量 b, " +
                type_b +
                "\n"
                "    强制交换变量 (a, b)\n"
                "    返回 (0)\n");
    }
    const std::string exe_path = common::path_join(directory, "b104cswapr.exe");
    do {
        if (!status.ok()) break;
        const CliResult checked = run_cli({"check", directory});
        const std::string check_all = checked.out + checked.err;
        if (checked.code != 1 ||
            check_all.find("10159") == std::string::npos) {
            status = fail(std::string(label) + ": check code=" +
                          std::to_string(checked.code) + " out=" + check_all);
            break;
        }
        const CliResult built = run_cli({"exe", directory, exe_path});
        const std::string exe_all = built.out + built.err;
        if (built.code != 3 ||
            exe_all.find("10159") == std::string::npos) {
            status = fail(std::string(label) + ": exe code=" +
                          std::to_string(built.code) + " out=" + exe_all);
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

Status test_b104_force_xchg_component_window() {
    return run_b104_component_swap_accept("b104_force_xchg_component_window",
                                          "窗口", "窗口");
}

Status test_b104_force_xchg_component_edit() {
    return run_b104_component_swap_accept("b104_force_xchg_component_edit",
                                          "编辑框", "编辑框");
}

Status test_b104_xchg_component_int_width() {
    return run_b104_component_swap_reject("b104_xchg_component_int_width",
                                          "窗口", "整数型");
}

Status test_b104_xchg_component_long_width() {
    return run_b104_component_swap_accept("b104_xchg_component_long_width",
                                          "窗口", "长整数型");
}

// `交换变量` 仍按声明类型比较：字节 vs 整数 → 10157。
Status test_w56_swap_type_mismatch() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w56_swap_type_mismatch: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w56swt\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 a, 字节型\n"
            "    .局部变量 b, 整数型\n"
            "    交换变量 (a, b)\n"
            "    返回 (0)\n");
    }
    do {
        if (!status.ok()) break;
        const CliResult built = run_cli(
            {"exe", directory, common::path_join(directory, "w56swt.exe")});
        const std::string all = built.out + built.err;
        if (built.code == 0) {
            status = fail("w56_swap_type_mismatch: 异类型未被拒绝");
        } else if (all.find("10157") == std::string::npos) {
            status = fail("w56_swap_type_mismatch: 缺少 10157 诊断: " + all);
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// B100-R8 Q1：`强制交换变量` 把非零整数换进文本/字节集槽后，方法退出清理
// 必须走 HeapValidate 门控（ECL 编译成功且 rc0；ecxx 修复前 0xC0000374）。
// `--static`（COFF 直连 _krnl_MFree）覆盖修复路径。
Status test_b100r8_force_xchg_text_bin_cleanup() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b100r8_force_xchg_cleanup: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"r8swc\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 t, 文本型\n"
            "    .局部变量 bs, 字节集\n"
            "    .局部变量 i, 整数型\n"
            "    t ＝ “abc”\n"
            "    i ＝ 42\n"
            "    强制交换变量 (t, i)\n"
            "    bs ＝ { 1, 2, 3 }\n"
            "    i ＝ 42\n"
            "    强制交换变量 (bs, i)\n"
            "    强制交换变量 (i, t)\n"
            "    标准输出 (, “after”)\n"
            "    返回 (0)\n");
    }
    const std::string exe_path = common::path_join(directory, "r8swc.exe");
    do {
        if (!status.ok()) break;
        const CliResult built =
            run_cli({"exe", "--static", directory, exe_path});
        if (built.code != 0 || !exe_build_ok(built.out)) {
            status = fail("b100r8_force_xchg_cleanup: exe code=" +
                          std::to_string(built.code) + " out=" + built.out +
                          " err=" + built.err);
            break;
        }
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        // 0xC0000374 = 堆损坏（3221226356）。
        if (exit_code != 0 || output != "after") {
            status = fail("b100r8_force_xchg_cleanup: run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// B100-R8 Q1：`强制交换变量` 的尺寸判定日期按 8B（与长整数/双精度同宽）：
// 日期 vs 整数 → 10159；日期 vs 长整数 → 编译成功。
Status test_b100r8_force_xchg_date_width() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b100r8_force_xchg_date: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"r8swd\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    const std::string code_dir = common::path_join(directory, "代码");
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(code_dir, "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 dt, 日期时间型\n"
            "    .局部变量 i, 整数型\n"
            "    dt ＝ 取现行时间 ()\n"
            "    i ＝ 42\n"
            "    强制交换变量 (dt, i)\n"
            "    返回 (0)\n");
    }
    do {
        if (!status.ok()) break;
        const CliResult built = run_cli(
            {"exe", "--static", directory,
             common::path_join(directory, "r8swd_bad.exe")});
        const std::string all = built.out + built.err;
        if (built.code == 0) {
            status = fail("b100r8_force_xchg_date: 日期/整数未被拒绝");
            break;
        }
        if (all.find("10159") == std::string::npos) {
            status = fail("b100r8_force_xchg_date: 缺少 10159 诊断: " + all);
            break;
        }
        // 日期 vs 长整数：同为 8B，ECL 编译成功（不得误报 10159）。
        status = w19_write_file(
            common::path_join(code_dir, "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 dt, 日期时间型\n"
            "    .局部变量 l, 长整数型\n"
            "    dt ＝ 取现行时间 ()\n"
            "    l ＝ 1234567890123\n"
            "    强制交换变量 (dt, l)\n"
            "    返回 (0)\n");
        if (!status.ok()) break;
        const CliResult ok = run_cli(
            {"exe", "--static", directory,
             common::path_join(directory, "r8swd_ok.exe")});
        if (ok.code != 0 || !exe_build_ok(ok.out)) {
            status = fail("b100r8_force_xchg_date: 日期/长整数被误拒 code=" +
                          std::to_string(ok.code) + " out=" + ok.out +
                          " err=" + ok.err);
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// B100-R8 Q1：类指针（4B 对象块指针）↔ 整数 ECL 编译成功，ecxx 按 4B
// 原样互换（运行期清理属 ECL 自身 0xC0000005，本用例只验证可编译）。
Status test_b100r8_force_xchg_class_int() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b100r8_force_xchg_class: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"r8swk\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    const std::string code_dir = common::path_join(directory, "代码");
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(code_dir, "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 c, 类_C\n"
            "    .局部变量 i, 整数型\n"
            "    i ＝ 42\n"
            "    强制交换变量 (c, i)\n"
            "    强制交换变量 (i, c)\n"
            "    返回 (0)\n");
    }
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(code_dir, "类_C.class.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 类_C, 公开\n"
            ".程序集变量 v, 整数型\n");
    }
    do {
        if (!status.ok()) break;
        const CliResult built = run_cli(
            {"exe", "--static", directory,
             common::path_join(directory, "r8swk.exe")});
        if (built.code != 0 || !exe_build_ok(built.out)) {
            status = fail("b100r8_force_xchg_class: exe code=" +
                          std::to_string(built.code) + " out=" + built.out +
                          " err=" + built.err);
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// B101 §2/§3：结构变量是 **4B 指针槽**；`强制交换变量(整数,结构)`、
// `(结构,结构)` ECL 编译成功且 rc0（结构块指针原样互换）。结构元素/
// 结构数组成员同口径。
Status test_b101_force_xchg_struct_slot() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b101_force_xchg_struct_slot: 临时目录失败");
    }
    const std::string project = common::path_join(directory, "p");
    Status status = w20d_build_project(
        project, "B101 结构 4B 指针槽",
        ".数据类型 点\n"
        ".成员 x, 整数型\n"
        ".成员 y, 整数型\n",
        "    .局部变量 s, 点\n"
        "    .局部变量 t, 点\n"
        "    .局部变量 sa, 点, , “2”\n"
        "    .局部变量 i, 整数型\n"
        "    s.x ＝ 5\n"
        "    s.y ＝ 6\n"
        "    t.x ＝ 1\n"
        "    t.y ＝ 2\n"
        "    强制交换变量 (s, t)\n"
        "    标准输出 (, “A” ＋ 到文本 (s.x) ＋ “,” ＋ 到文本 (s.y) ＋ "
        "“,” ＋ 到文本 (t.x) ＋ “,” ＋ 到文本 (t.y) ＋ “|”)\n"
        "    sa [1].x ＝ 7\n"
        "    sa [1].y ＝ 8\n"
        "    强制交换变量 (sa [1], s)\n"
        "    标准输出 (, “B” ＋ 到文本 (sa [1].x) ＋ “,” ＋ "
        "到文本 (sa [1].y) ＋ “,” ＋ 到文本 (s.x) ＋ “,” ＋ "
        "到文本 (s.y) ＋ “|”)\n"
        "    i ＝ 42\n"
        "    强制交换变量 (sa [1], i)\n"
        "    标准输出 (, “C” ＋ 选择 (i ≠ 0, “nonzero”, “zero”) ＋ “|”)\n"
        "    i ＝ 42\n"
        "    强制交换变量 (i, t)\n"
        "    标准输出 (, “D” ＋ 选择 (i ≠ 0, “nonzero”, “zero”))\n");
    std::string output;
    if (status.ok()) {
        status = w20d_compile_run("b101_force_xchg_struct_slot", project,
                                  "A1,2,5,6|B1,2,7,8|Cnonzero|Dnonzero",
                                  output);
    }
    remove_directory_tree(directory);
    return status;
}

// B101 §4：数组元素按**存储槽**交换：字节/短整数元素槽也是 4B，会覆盖
// 相邻元素（ECL 实测 `9,0,0,0,1` / `9,0,3,4,1`）。
Status test_b101_force_xchg_elem_slot4() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b101_force_xchg_elem_slot4: 临时目录失败");
    }
    const std::string project = common::path_join(directory, "p");
    Status status = w20d_build_project(
        project, "B101 元素 4B 槽", "",
        "    .局部变量 a, 字节型, , “4”\n"
        "    .局部变量 s, 短整数型, , “4”\n"
        "    .局部变量 b, 字节型\n"
        "    .局部变量 w, 短整数型\n"
        "    a [1] ＝ 1\n"
        "    a [2] ＝ 2\n"
        "    a [3] ＝ 3\n"
        "    a [4] ＝ 4\n"
        "    b ＝ 9\n"
        "    强制交换变量 (a [1], b)\n"
        "    标准输出 (, 到文本 (a [1]) ＋ “,” ＋ 到文本 (a [2]) ＋ "
        "“,” ＋ 到文本 (a [3]) ＋ “,” ＋ 到文本 (a [4]) ＋ “,” ＋ "
        "到文本 (b) ＋ “|”)\n"
        "    s [1] ＝ 1\n"
        "    s [2] ＝ 2\n"
        "    s [3] ＝ 3\n"
        "    s [4] ＝ 4\n"
        "    w ＝ 9\n"
        "    强制交换变量 (s [1], w)\n"
        "    标准输出 (, 到文本 (s [1]) ＋ “,” ＋ 到文本 (s [2]) ＋ "
        "“,” ＋ 到文本 (s [3]) ＋ “,” ＋ 到文本 (s [4]) ＋ “,” ＋ "
        "到文本 (w))\n");
    std::string output;
    if (status.ok()) {
        status = w20d_compile_run("b101_force_xchg_elem_slot4", project,
                                  "9,0,0,0,1|9,0,3,4,1", output);
    }
    remove_directory_tree(directory);
    return status;
}

// B101 §4：`交换变量` 的字节/短整数元素同样按 4B 槽覆盖相邻元素
// （ECL 与 `强制交换变量` 输出相同）。
Status test_b101_swap_elem_slot4() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b101_swap_elem_slot4: 临时目录失败");
    }
    const std::string project = common::path_join(directory, "p");
    Status status = w20d_build_project(
        project, "B101 交换变量元素 4B 槽", "",
        "    .局部变量 a, 字节型, , “4”\n"
        "    .局部变量 s, 短整数型, , “4”\n"
        "    .局部变量 b, 字节型\n"
        "    .局部变量 w, 短整数型\n"
        "    a [1] ＝ 1\n"
        "    a [2] ＝ 2\n"
        "    a [3] ＝ 3\n"
        "    a [4] ＝ 4\n"
        "    b ＝ 9\n"
        "    交换变量 (a [1], b)\n"
        "    标准输出 (, 到文本 (a [1]) ＋ “,” ＋ 到文本 (a [2]) ＋ "
        "“,” ＋ 到文本 (a [3]) ＋ “,” ＋ 到文本 (a [4]) ＋ “,” ＋ "
        "到文本 (b) ＋ “|”)\n"
        "    s [1] ＝ 1\n"
        "    s [2] ＝ 2\n"
        "    s [3] ＝ 3\n"
        "    s [4] ＝ 4\n"
        "    w ＝ 9\n"
        "    交换变量 (s [1], w)\n"
        "    标准输出 (, 到文本 (s [1]) ＋ “,” ＋ 到文本 (s [2]) ＋ "
        "“,” ＋ 到文本 (s [3]) ＋ “,” ＋ 到文本 (s [4]) ＋ “,” ＋ "
        "到文本 (w))\n");
    std::string output;
    if (status.ok()) {
        status = w20d_compile_run("b101_swap_elem_slot4", project,
                                  "9,0,0,0,1|9,0,3,4,1", output);
    }
    remove_directory_tree(directory);
    return status;
}

// B101 §4：异型元素（整数元素↔文本元素）ECL 接受并按 4B 原样互换；文本
// 元素槽被写成整数后，退出清理必须走 HeapValidate 门控（ECL rc0）。
Status test_b101_force_xchg_hetero_elem() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b101_force_xchg_hetero_elem: 临时目录失败");
    }
    const std::string project = common::path_join(directory, "p");
    Status status = w20d_build_project(
        project, "B101 异型元素", "",
        "    .局部变量 a, 整数型, , “2”\n"
        "    .局部变量 t, 文本型, , “2”\n"
        "    .局部变量 i, 整数型\n"
        "    a [1] ＝ 1\n"
        "    t [1] ＝ “abc”\n"
        "    强制交换变量 (a [1], t [1])\n"
        "    标准输出 (, “after|”)\n"
        "    i ＝ 42\n"
        "    强制交换变量 (t [2], i)\n"
        "    标准输出 (, “after2”)\n");
    std::string output;
    if (status.ok()) {
        status = w20d_compile_run("b101_force_xchg_hetero_elem", project,
                                  "after|after2", output);
    }
    remove_directory_tree(directory);
    return status;
}

// B101 §4/§5：类元素槽是 4B 对象块指针；写成整数 42 后 ECL 运行期
// 0xC0000005。ecxx 在 COFF（`--static`）下用 HeapValidate 门控跳过无效
// 元素（rc0），永不出现 0xC0000374 堆损坏。默认 LinkImage 模式无
// HeapValidate 符号，其崩溃码与 ECL 一致（另由 b101-swap 探针记录）。
Status test_b101_force_xchg_class_elem() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b101_force_xchg_class_elem: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b101ce\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    const std::string code_dir = common::path_join(directory, "代码");
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(code_dir, "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 ca, 类_C, , “2”\n"
            "    .局部变量 i, 整数型\n"
            "    i ＝ 42\n"
            "    强制交换变量 (ca [1], i)\n"
            "    标准输出 (, “after”)\n"
            "    返回 (0)\n");
    }
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(code_dir, "类_C.class.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 类_C, 公开\n"
            ".程序集变量 v, 整数型\n");
    }
    const std::string exe_path = common::path_join(directory, "b101ce.exe");
    do {
        if (!status.ok()) break;
        const CliResult built =
            run_cli({"exe", "--static", directory, exe_path});
        if (built.code != 0 || !exe_build_ok(built.out)) {
            status = fail("b101_force_xchg_class_elem: exe code=" +
                          std::to_string(built.code) + " out=" + built.out +
                          " err=" + built.err);
            break;
        }
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        // 0xC0000374 = 堆损坏（3221226356）；门控后应完全 rc0。
        if (exit_code != 0 || output != "after") {
            status = fail("b101_force_xchg_class_elem: run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// B100-R8 项2：`{1}＋{2}` 整数字面量数组锚点按字节集常量拼接（ECL 实测
// 长度 2、字节 1,2；`{1,2}＋{3}` → 1,2,3；`{1}＋{}` → 长度 1）。
Status test_b100r8_literal_array_add_byteset() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b100r8_litarr_add: 临时目录失败");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"r8laa\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(directory, "代码"),
                              "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            "    .局部变量 b, 字节集\n"
            "    b ＝ { 1 } ＋ { 2 }\n"
            "    标准输出 (, 到文本 (取字节集长度 (b)) ＋ “|” ＋ "
            "到文本 (取字节集数据 (b, #字节型, 1)) ＋ “,” ＋ "
            "到文本 (取字节集数据 (b, #字节型, 2)) ＋ “|”)\n"
            "    b ＝ { 1, 2 } ＋ { 3 }\n"
            "    标准输出 (, 到文本 (取字节集长度 (b)) ＋ “|” ＋ "
            "到文本 (取字节集数据 (b, #字节型, 3)) ＋ “|”)\n"
            "    b ＝ { 1 } ＋ {}\n"
            "    标准输出 (, 到文本 (取字节集长度 (b)))\n"
            "    返回 (0)\n");
    }
    const std::string exe_path = common::path_join(directory, "r8laa.exe");
    do {
        if (!status.ok()) break;
        const CliResult built =
            run_cli({"exe", "--static", directory, exe_path});
        if (built.code != 0 || !exe_build_ok(built.out)) {
            status = fail("b100r8_litarr_add: exe code=" +
                          std::to_string(built.code) + " out=" + built.out +
                          " err=" + built.err);
            break;
        }
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        if (exit_code != 0 || output != "2|1,2|3|3|1") {
            status = fail("b100r8_litarr_add: run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// ---------- W57：--epk-dispatch 行为对齐 ECL ----------


namespace {
std::string w57_slashes(std::string path) {
    for (char& ch : path) {
        if (ch == '\\') ch = '/';
    }
    return path;
}
}  // namespace

// 文本消费者工程：模块声明 + 单程序集源码。
namespace {
Status w57_write_consumer(const std::string& project,
                          const std::string& name,
                          const std::string& declaration_path,
                          const std::string& code) {
    const std::string config =
        "{\n"
        "    \"程序类型\": 0,\n"
        "    \"名称\": \"" + name + "\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": [\"" + w57_slashes(declaration_path) + "\"]\n"
        "}\n";
    if (auto status = w19_write_file(
            common::path_join(project, "配置.config.json"), config);
        !status.ok()) {
        return status;
    }
    return w19_write_file(
        common::path_join(project, common::path_join("代码",
                                                     "程序集1.static.e.txt")),
        code);
}
}  // namespace

// 在 work_dir 下运行（fixture 消费者按当前目录读 EPK）；退出后恢复 CWD。
namespace {
Status w57_run_in_directory(const std::string& work_dir,
                            const std::string& exe_path, int* exit_code,
                            std::string* output) {
    wchar_t previous[32768] = {};
    const DWORD length = GetCurrentDirectoryW(32768, previous);
    auto wide = common::utf8_to_wide(work_dir);
    if (!wide.ok()) return wide.status();
    if (SetCurrentDirectoryW(wide.value().c_str()) == 0) {
        return fail("w57: SetCurrentDirectoryW failed");
    }
    Status status =
        run_executable_capture(exe_path, *exit_code, *output);
    if (length != 0) {
        (void)SetCurrentDirectoryW(previous);
    }
    return status;
}
}  // namespace



// G2 对齐：`.e` + 0x0C 的 IDE 消费者（内联 19B 空桩）也必须派发到 EPK。
// fixture 的 0x0C 记录用相对路径 `c9fix.ec`，测试目录内同步放入
// `ecxx epk` 生成的 c9fix.ec/c9fix.epk；消费者按当前目录读 c9fix.epk。
Status test_w57_epk_dispatch_e_0x0c() {
    const std::string root = w16_repo_root();
    if (root.empty()) return fail("w57_e0c: 找不到仓库根目录");
    const std::string fixture = common::path_join(
        root, common::path_join(
                  "tests", common::path_join("fixtures",
                                             common::path_join(
                                                 "epk-e0c", "consumer.e"))));
    if (!common::path_exists(fixture)) {
        return fail("w57_e0c: 缺少 fixtures/epk-e0c/consumer.e");
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w57_e0c: 临时目录失败");
    const std::string work = common::path_join(directory, "work");
    const std::string exe_path = common::path_join(work, "consumer.exe");
    Status status;
    do {
        std::string epk_path;
        std::string declaration_path;
        status = w54_build_module_epk(directory, "c9fix",
                                      w57_c9fix_module_code(), std::string(),
                                      std::string(), &epk_path,
                                      &declaration_path);
        if (!status.ok()) break;
        auto fixture_bytes = common::read_all(fixture);
        if (!fixture_bytes.ok()) {
            status = fixture_bytes.status();
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(work, "consumer.e"),
                std::string(fixture_bytes.value().begin(),
                            fixture_bytes.value().end()));
            !written.ok()) {
            status = written;
            break;
        }
        auto ec_bytes = common::read_all(declaration_path);
        if (!ec_bytes.ok()) {
            status = ec_bytes.status();
            break;
        }
        if (auto written = common::write_all(
                common::path_join(work, "c9fix.ec"), ec_bytes.value());
            !written.ok()) {
            status = written;
            break;
        }
        auto epk_bytes = common::read_all(epk_path);
        if (!epk_bytes.ok()) {
            status = epk_bytes.status();
            break;
        }
        if (auto written = common::write_all(
                common::path_join(work, "c9fix.epk"), epk_bytes.value());
            !written.ok()) {
            status = written;
            break;
        }
        const CliResult compiled = run_cli(
            {"exe", "--epk-dispatch", common::path_join(work, "consumer.e"),
             exe_path});
        if (compiled.code != 0 ||
            !exe_build_ok(compiled.out)) {
            status = fail("w57_e0c: exe exit=" +
                          std::to_string(compiled.code) + " out=" +
                          compiled.out + " err=" + compiled.err);
            break;
        }
        int exit_code = -1;
        std::string output;
        if (auto run =
                w57_run_in_directory(work, exe_path, &exit_code, &output);
            !run.ok()) {
            status = run;
            break;
        }
        if (exit_code != 0 || output != "\xD5\xE6|5") {
            status = fail("w57_e0c: run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// G2 对齐：658/659 的 ECL 载入语义。
//   * 显式名字用于匹配，比较大小写不敏感（`C9FIX` 也能派发）；
//   * 658 省略名字注册文件名词干（B99）：表达式返回真；文件名与 import
//     的 EPK 名段不同时随后派发失败；
//   * 659 字节集载入返回真并注册。
Status test_w57_epk_dispatch_load_semantics() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w57_load: 临时目录失败");
    const std::string exe_path =
        common::path_join(directory, "w57load.exe");
    const std::string omitted_exe =
        common::path_join(directory, "w57omitted.exe");
    Status status;
    do {
        std::string epk_path;
        std::string declaration_path;
        status = w54_build_module_epk(directory, "c9fix",
                                      w57_c9fix_module_code(), std::string(),
                                      std::string(), &epk_path,
                                      &declaration_path);
        if (!status.ok()) break;
        const std::string epk_in_code = w57_slashes(epk_path);
        const std::string project = common::path_join(directory, "load");
        status = w57_write_consumer(
            project, "w57load", declaration_path,
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 程序集1\n"
            ".子程序 _启动子程序, 整数型\n"
            ".局部变量 ok, 逻辑型\n"
            ".局部变量 data, 字节集\n"
            "    ok ＝ 载入易包文件 (“" + epk_in_code + "”, “C9FIX”)\n"
            "    标准输出 (, “LOADF=” ＋ 到文本 (ok))\n"
            "    data ＝ 读入文件 (“" + epk_in_code + "”)\n"
            "    ok ＝ 载入易包数据 (“c9fix”, data)\n"
            "    标准输出 (, “|LOADD=” ＋ 到文本 (ok))\n"
            "    标准输出 (, “|” ＋ 到文本 (c9add (2, 3)))\n"
            "    返回 (0)\n");
        if (!status.ok()) break;
        const CliResult built =
            run_cli({"exe", "--epk-dispatch", project, exe_path});
        if (built.code != 0 ||
            !exe_build_ok(built.out)) {
            status = fail("w57_load: exe exit=" +
                          std::to_string(built.code) + " out=" + built.out +
                          " err=" + built.err);
            break;
        }
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        if (exit_code != 0 ||
            output != "LOADF=\xD5\xE6|LOADD=\xD5\xE6|5") {
            status = fail("w57_load: run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
            break;
        }
        // 省略名字：注册文件名词干 payload → 658 返回真；与 import 键的
        // C9FIX 名段不符，首次派发失败（debug 模式）。
        // R17-5b：派发未命中时桩会按 EPK 名惰性加载
        // `<exe目录|当前目录>\<名>.epk`；为了验证“真正找不到”的失败路径，
        // 把 EPK 换到不可按名发现的位置（子目录 + 不同文件名）。
        const std::string hidden_epk = common::path_join(
            common::path_join(directory, "hidden"), "payload.bin");
        {
            auto epk_bytes = common::read_all(epk_path);
            if (!epk_bytes.ok()) {
                status = epk_bytes.status();
                break;
            }
            const std::string content(
                reinterpret_cast<const char*>(epk_bytes.value().data()),
                epk_bytes.value().size());
            if (auto written = w19_write_file(hidden_epk, content);
                !written.ok()) {
                status = written;
                break;
            }
            (void)common::remove_file(epk_path);
        }
        const std::string omitted = common::path_join(directory, "omitted");
        status = w57_write_consumer(
            omitted, "w57omitted", declaration_path,
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 程序集1\n"
            ".子程序 _启动子程序, 整数型\n"
            ".局部变量 ok, 逻辑型\n"
            "    ok ＝ 载入易包文件 (“" + w57_slashes(hidden_epk) + "”)\n"
            "    标准输出 (, “LOADF=” ＋ 到文本 (ok))\n"
            "    标准输出 (, “|” ＋ 到文本 (c9add (2, 3)))\n"
            "    返回 (0)\n");
        if (!status.ok()) break;
        const CliResult omitted_built =
            run_cli({"exe", "--debug-build", "--epk-dispatch", omitted,
                     omitted_exe});
        if (omitted_built.code != 0 ||
            !exe_build_ok(omitted_built.out)) {
            status = fail("w57_load omitted: exe exit=" +
                          std::to_string(omitted_built.code) + " out=" +
                          omitted_built.out + " err=" + omitted_built.err);
            break;
        }
        if (auto run = run_executable_capture(omitted_exe, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        // 批 86（C86-1）：LinkImage + krnln 运行期派发下，未加载 EPK 的
        // 首次调用由 krnln 报运行期错误并以 -1 退出（ECL 语义）；ecxx
        // COFF 桩的 exit 3 / stdout 错误文案不再存在。LOADF=真 仍保留。
        if (exit_code != -1 ||
            output.find("LOADF=\xD5\xE6") == std::string::npos) {
            status = fail("w57_load omitted: exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output));
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// B99：静态 EPK 桩的 658 省略/空名字注册名 = 文件名词干（只认反斜杠），
// 659 空名返回假，661 `易包是否被载入` 用桩注册表（空名恒真）。
// 端到端 fast：生成真实 EPK + `--epk-dispatch` 消费者并运行成功路径。
Status test_b99_epk_stem_name_e2e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b99_stem: 临时目录失败");
    const std::string work = common::path_join(directory, "work");
    const std::string exe_path = common::path_join(work, "b99stem.exe");
    Status status;
    do {
        std::string epk_path;
        std::string declaration_path;
        status = w54_build_module_epk(directory, "c9fix",
                                      w57_c9fix_module_code(), std::string(),
                                      std::string(), &epk_path,
                                      &declaration_path);
        if (!status.ok()) break;
        auto epk_bytes = common::read_all(epk_path);
        if (!epk_bytes.ok()) {
            status = epk_bytes.status();
            break;
        }
        // write_all 不建目录；先用 w19_write_file 建 work。
        if (auto created = w19_write_file(
                common::path_join(work, ".keep"), "");
            !created.ok()) {
            status = created;
            break;
        }
        const auto copy_as = [&](const std::string& name) -> Status {
            return common::write_all(common::path_join(work, name),
                                     epk_bytes.value());
        };
        for (const char* name :
             {"stem.epk", "empty.epk", "fwd.epk", "explicit.epk"}) {
            if (auto copy = copy_as(name); !copy.ok()) {
                status = copy;
                break;
            }
        }
        if (!status.ok()) break;
        const std::string stem_path =
            common::path_join(work, "stem.epk");
        const std::string empty_path =
            common::path_join(work, "empty.epk");
        const std::string fwd_path = common::path_join(work, "fwd.epk");
        const std::string explicit_path =
            common::path_join(work, "explicit.epk");
        std::string fwd_in_code = w57_slashes(fwd_path);  // 不含反斜杠
        std::string fwd_stem = fwd_in_code;
        const std::size_t fwd_dot = fwd_stem.find_last_of('.');
        if (fwd_dot != std::string::npos && fwd_dot > 5) {
            fwd_stem.erase(fwd_dot);
        }
        const std::string project = common::path_join(directory, "consumer");
        status = w57_write_consumer(
            project, "b99stem", declaration_path,
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 程序集1\n"
            ".子程序 _启动子程序, 整数型\n"
            ".局部变量 ok, 逻辑型\n"
            ".局部变量 data, 字节集\n"
            "    ok ＝ 载入易包文件 (“" + stem_path + "”, )\n"
            "    标准输出 (, “LOAD=” ＋ 到文本 (ok))\n"
            "    标准输出 (, “|STEM=” ＋ 到文本 (易包是否被载入 (“stem”)))\n"
            "    标准输出 (, “|EMPTYQ=” ＋ 到文本 (易包是否被载入 (“”)))\n"
            "    data ＝ 读入文件 (“" + stem_path + "”)\n"
            "    ok ＝ 载入易包数据 (“”, data)\n"
            "    标准输出 (, “|DATAEMPTY=” ＋ 到文本 (ok))\n"
            "    ok ＝ 载入易包文件 (“" + empty_path + "”, “”)\n"
            "    标准输出 (, “|EMPTYNAME=” ＋ 到文本 (ok))\n"
            "    标准输出 (, “|EMPTYSTEM=” ＋ 到文本 (易包是否被载入 (“empty”)))\n"
            "    ok ＝ 载入易包文件 (“" + fwd_in_code + "”)\n"
            "    标准输出 (, “|FWDSTEM=” ＋ 到文本 (易包是否被载入 (“" +
                fwd_stem + "”)))\n"
            "    标准输出 (, “|FWDBARE=” ＋ 到文本 (易包是否被载入 (“fwd”)))\n"
            "    ok ＝ 载入易包文件 (“" + explicit_path + "”, “ExplicitName”)\n"
            "    标准输出 (, “|EXPLICIT=” ＋ 到文本 (易包是否被载入 (“ExplicitName”)))\n"
            "    标准输出 (, “|EXPLICITSTEM=” ＋ 到文本 (易包是否被载入 (“explicit”)))\n"
            "    返回 (0)\n");
        if (!status.ok()) break;
        const CliResult built =
            run_cli({"exe", "--epk-dispatch", project, exe_path});
        if (built.code != 0 || !exe_build_ok(built.out)) {
            status = fail("b99_stem: exe exit=" +
                          std::to_string(built.code) + " out=" + built.out +
                          " err=" + built.err);
            break;
        }
        int exit_code = -1;
        std::string output;
        if (auto run = run_executable_capture(exe_path, exit_code, output);
            !run.ok()) {
            status = run;
            break;
        }
        const std::string truth = "\xD5\xE6";   // GBK 真
        const std::string falsity = "\xBC\xD9";  // GBK 假
        const std::string expected =
            "LOAD=" + truth + "|STEM=" + truth + "|EMPTYQ=" + truth +
            "|DATAEMPTY=" + falsity + "|EMPTYNAME=" + truth +
            "|EMPTYSTEM=" + truth + "|FWDSTEM=" + truth +
            "|FWDBARE=" + falsity + "|EXPLICIT=" + truth +
            "|EXPLICITSTEM=" + falsity;
        if (exit_code != 0 || output != expected) {
            status = fail("b99_stem: run exit=" +
                          std::to_string(exit_code) + " out=" +
                          w18_escape(output) + " 期望 " + w18_escape(expected));
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// G2 对齐：调用期签名错配/EPK 缺失在 `--debug-build` 下不弹窗，
// stderr 诊断 + ExitProcess(3)，且 stdout 已打印内容不丢失。
Status test_w57_epk_dispatch_debug_error() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w57_debug: 临时目录失败");
    const std::string exe_path =
        common::path_join(directory, "w57debug.exe");
    Status status;
    do {
        std::string truth_epk;
        std::string declaration_path;
        status = w54_build_module_epk(directory, "c9fix",
                                      w57_c9fix_module_code(), std::string(),
                                      std::string(), &truth_epk,
                                      &declaration_path);
        if (!status.ok()) break;
        std::string wrong_epk;
        std::string wrong_declaration;
        const std::string wrong_code =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 程序集1\n"
            ".子程序 _启动子程序, 整数型\n"
            "    返回 (0)\n"
            ".子程序 c9add, 整数型, 公开\n"
            ".参数 a, 整数型\n"
            "    返回 (a)\n";
        status = w54_build_module_epk(directory, "c9fixcount", wrong_code,
                                      std::string(), std::string(),
                                      &wrong_epk, &wrong_declaration);
        if (!status.ok()) break;
        const std::string project = common::path_join(directory, "debug");
        status = w57_write_consumer(
            project, "w57debug", declaration_path,
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 程序集1\n"
            ".子程序 _启动子程序, 整数型\n"
            ".局部变量 ok, 逻辑型\n"
            "    ok ＝ 载入易包文件 (“" + w57_slashes(wrong_epk) +
                "”, “c9fix”)\n"
            "    标准输出 (, “LOAD=” ＋ 到文本 (ok))\n"
            "    标准输出 (, “|” ＋ 到文本 (c9add (2, 3)))\n"
            "    返回 (0)\n");
        if (!status.ok()) break;
        // 批 86（C86-1）：默认/`--debug-build` 走 LinkImage，EPK 缺包/
        // 签名错误由 krnln 运行期接管（ECL 语义，可能模态），ecxx 的
        // 658/659 COFF 桩 exit 3 语义不再适用于默认路径。自动化改测
        // 编译期硬错误（显式关闭派发），不运行可能弹模态框的产物。
        (void)truth_epk;
        (void)wrong_epk;
        const CliResult built = run_cli(
            {"exe", "--no-epk-dispatch", project, exe_path});
        if (built.code != 3 ||
            built.err.find("EPK 派发被显式关闭") == std::string::npos) {
            status = fail("w57_debug: no-dispatch exit=" +
                          std::to_string(built.code) + " err=" +
                          built.err.substr(0, 800));
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// B101g：EPK 短名含 `.` 必须在写产物前拒绝（rc=3）。EPK 运行期按 import
// 键的第一个 `.` 拆分“模块名.方法名”（docs/reference/b82-epk-import.md
// §0/§2），含 `.` 的模块名必然加载失败。正常名字保持 rc=0。
Status test_b101g_epk_dot_name() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b101g_epk_dot: 无法创建临时目录");
    const std::string project = common::path_join(directory, "mod");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"b101g\",\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 加, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 (a ＋ b)\n";
    Status status;
    do {
        if (auto written = w13b_write_project(
                project, {{"配置.config.json", config},
                          {"代码/main.e.txt", code}});
            !written.ok()) {
            status = written;
            break;
        }
        const std::string bad_path =
            common::path_join(directory, "bad.name.epk");
        const CliResult rejected = run_cli({"epk", project, bad_path});
        if (rejected.code != 3 ||
            rejected.err.find("bad.name") == std::string::npos ||
            rejected.err.find("包含“.”") == std::string::npos) {
            status = fail("b101g_epk_dot: reject rc=" +
                          std::to_string(rejected.code) + " err=" +
                          rejected.err);
            break;
        }
        if (common::path_exists(bad_path)) {
            status = fail("b101g_epk_dot: 被拒绝时仍写出 EPK");
            break;
        }
        const std::string bad_declaration =
            common::path_join(directory, "bad.name.ec");
        if (common::path_exists(bad_declaration)) {
            status = fail("b101g_epk_dot: 被拒绝时仍写出声明 .ec");
            break;
        }
        const std::string good_path =
            common::path_join(directory, "goodmod.epk");
        const CliResult accepted = run_cli({"epk", project, good_path});
        if (accepted.code != 0 ||
            !common::path_exists(good_path) ||
            !common::path_exists(
                common::path_join(directory, "goodmod.ec"))) {
            status = fail("b101g_epk_dot: 正常名 rc=" +
                          std::to_string(accepted.code) + " err=" +
                          accepted.err);
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// B102：`epk` 写声明 `.ec` 前拒绝覆盖带实现模块；声明桩可幂等重跑；
// `--force` 跳过检查。
Status test_b102_epk_overwrite_guard() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b102_epk_guard: 无法创建临时目录");
    }
    const std::string project = common::path_join(directory, "module");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"b102_epk_guard\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B102 epk overwrite guard\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 加, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 (a ＋ b)\n";
    const std::string impl_ec = common::path_join(directory, "guard.ec");
    const std::string epk_path = common::path_join(directory, "guard.epk");

    Status status;
    do {
        if (auto written = w13b_write_project(
                project, {{"配置.config.json", config},
                          {"代码/main.e.txt", code}});
            !written.ok()) {
            status = written;
            break;
        }
        const CliResult impl = run_cli({"ec", project, impl_ec});
        if (impl.code != 0) {
            status = fail("b102_epk_guard: ec 实现模块 rc=" +
                          std::to_string(impl.code) + " err=" + impl.err);
            break;
        }
        auto impl_before = common::read_all(impl_ec);
        if (!impl_before.ok()) {
            status = impl_before.status();
            break;
        }

        // 1. 目标已有带实现模块 → rc=3，EPK/声明 .ec 都不写，原文件不变。
        const CliResult blocked = run_cli({"epk", project, epk_path});
        if (blocked.code != 3 ||
            blocked.err.find("--force") == std::string::npos ||
            blocked.err.find("guard.ec") == std::string::npos) {
            status = fail("b102_epk_guard: 未拒绝覆盖实现模块 rc=" +
                          std::to_string(blocked.code) + " err=" +
                          blocked.err);
            break;
        }
        if (common::path_exists(epk_path)) {
            status = fail("b102_epk_guard: 被拒绝时仍写出 EPK");
            break;
        }
        auto impl_after = common::read_all(impl_ec);
        if (!impl_after.ok()) {
            status = impl_after.status();
            break;
        }
        if (impl_after.value() != impl_before.value()) {
            status = fail("b102_epk_guard: 被拒绝时实现 .ec 字节改变");
            break;
        }

        // `--dump` 仍写产物，因此同样受保护；--force 才放行。
        const CliResult dump_blocked =
            run_cli({"epk", project, epk_path, "--dump"});
        if (dump_blocked.code != 3 ||
            dump_blocked.err.find("--force") == std::string::npos) {
            status = fail("b102_epk_guard: --dump 未拒绝实现模块 rc=" +
                          std::to_string(dump_blocked.code) + " err=" +
                          dump_blocked.err);
            break;
        }
        if (common::path_exists(epk_path)) {
            status = fail("b102_epk_guard: --dump 被拒绝时仍写出 EPK");
            break;
        }
        auto dump_after = common::read_all(impl_ec);
        if (!dump_after.ok() ||
            dump_after.value() != impl_before.value()) {
            status = fail("b102_epk_guard: --dump 被拒绝时实现 .ec 字节改变");
            break;
        }
        const CliResult dump_forced =
            run_cli({"epk", project, epk_path, "--dump", "--force"});
        if (dump_forced.code != 0 || !common::path_exists(epk_path)) {
            status = fail("b102_epk_guard: --dump --force rc=" +
                          std::to_string(dump_forced.code) + " err=" +
                          dump_forced.err);
            break;
        }

        // 3. --force 覆盖成功。
        const CliResult forced =
            run_cli({"epk", project, epk_path, "--force"});
        if (forced.code != 0 || !common::path_exists(epk_path)) {
            status = fail("b102_epk_guard: --force rc=" +
                          std::to_string(forced.code) + " err=" + forced.err);
            break;
        }

        // 2. 目标已是上一次的声明桩 → rc=0，产物与首次相同（幂等重跑）。
        const std::string rerun_epk =
            common::path_join(directory, "rerun.epk");
        const std::string rerun_ec =
            common::path_join(directory, "rerun.ec");
        const CliResult first = run_cli({"epk", project, rerun_epk});
        if (first.code != 0) {
            status = fail("b102_epk_guard: 首次 rerun rc=" +
                          std::to_string(first.code) + " err=" + first.err);
            break;
        }
        auto first_epk = common::read_all(rerun_epk);
        auto first_ec = common::read_all(rerun_ec);
        if (!first_epk.ok() || !first_ec.ok()) {
            status = fail("b102_epk_guard: 首次产物读取失败");
            break;
        }
        const CliResult second = run_cli({"epk", project, rerun_epk});
        if (second.code != 0) {
            status = fail("b102_epk_guard: 声明桩重跑 rc=" +
                          std::to_string(second.code) + " err=" + second.err);
            break;
        }
        auto second_epk = common::read_all(rerun_epk);
        auto second_ec = common::read_all(rerun_ec);
        if (!second_epk.ok() || !second_ec.ok() ||
            second_epk.value() != first_epk.value() ||
            second_ec.value() != first_ec.value()) {
            status = fail("b102_epk_guard: 声明桩重跑产物不一致");
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// B102：`ec` 写实现 `.ec` 前拒绝覆盖声明桩；`--force` 跳过；目标是旧实现
// 模块时放行；无法解析的目标拒绝。
Status test_b102_ec_overwrite_guard() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b102_ec_guard: 无法创建临时目录");
    }
    const std::string project = common::path_join(directory, "module");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"b102_ec_guard\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B102 ec overwrite guard\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 加, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 (a ＋ b)\n";
    const std::string impl_ec = common::path_join(directory, "impl.ec");
    const std::string epk_path = common::path_join(directory, "impl.epk");

    Status status;
    do {
        if (auto written = w13b_write_project(
                project, {{"配置.config.json", config},
                          {"代码/main.e.txt", code}});
            !written.ok()) {
            status = written;
            break;
        }
        if (run_cli({"ec", project, impl_ec}).code != 0) {
            status = fail("b102_ec_guard: 实现模块生成失败");
            break;
        }
        // 用声明桩覆盖同名 .ec（epk --force）。
        const CliResult stub = run_cli({"epk", project, epk_path, "--force"});
        if (stub.code != 0) {
            status = fail("b102_ec_guard: 生成声明桩 rc=" +
                          std::to_string(stub.code) + " err=" + stub.err);
            break;
        }
        auto stub_before = common::read_all(impl_ec);
        if (!stub_before.ok()) {
            status = stub_before.status();
            break;
        }

        // 4. 目标是声明桩 → rc=3；--force → rc=0。
        const CliResult blocked = run_cli({"ec", project, impl_ec});
        if (blocked.code != 3 ||
            blocked.err.find("--force") == std::string::npos ||
            blocked.err.find("impl.ec") == std::string::npos) {
            status = fail("b102_ec_guard: 未拒绝覆盖声明桩 rc=" +
                          std::to_string(blocked.code) + " err=" +
                          blocked.err);
            break;
        }
        auto stub_after = common::read_all(impl_ec);
        if (!stub_after.ok() ||
            stub_after.value() != stub_before.value()) {
            status = fail("b102_ec_guard: 被拒绝时声明桩字节改变");
            break;
        }
        const CliResult forced =
            run_cli({"ec", project, impl_ec, "--force"});
        if (forced.code != 0) {
            status = fail("b102_ec_guard: --force rc=" +
                          std::to_string(forced.code) + " err=" + forced.err);
            break;
        }

        // 5. 目标是旧实现模块 → 不加 force 仍 rc=0。
        const CliResult rebuild = run_cli({"ec", project, impl_ec});
        if (rebuild.code != 0) {
            status = fail("b102_ec_guard: 旧实现重编 rc=" +
                          std::to_string(rebuild.code) + " err=" +
                          rebuild.err);
            break;
        }

        // 未知目标（非 CNWTEPRG）→ epk/ec 均拒绝，--force 放行。
        const std::string unknown_ec =
            common::path_join(directory, "unknown.ec");
        const std::string unknown_epk =
            common::path_join(directory, "unknown.epk");
        if (auto written = w19_write_file(unknown_ec, "not a container");
            !written.ok()) {
            status = written;
            break;
        }
        const CliResult ec_unknown = run_cli({"ec", project, unknown_ec});
        if (ec_unknown.code != 3 ||
            ec_unknown.err.find("--force") == std::string::npos) {
            status = fail("b102_ec_guard: 未知目标 rc=" +
                          std::to_string(ec_unknown.code) + " err=" +
                          ec_unknown.err);
            break;
        }
        const CliResult epk_unknown =
            run_cli({"epk", project, unknown_epk});
        if (epk_unknown.code != 3 ||
            epk_unknown.err.find("--force") == std::string::npos ||
            common::path_exists(unknown_epk)) {
            status = fail("b102_ec_guard: epk 未知目标 rc=" +
                          std::to_string(epk_unknown.code) + " err=" +
                          epk_unknown.err);
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// B102：`ec` 的 `.e` 直读通路同样拒绝覆盖声明桩；`--force` 放行。
Status test_b102_ec_dot_e_overwrite_guard() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b102_ec_dot_e_guard: 无法创建临时目录");
    }
    const std::string project = common::path_join(directory, "module");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"b102_ec_dot_e_guard\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"B102 ec .e overwrite guard\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 加, 整数型, 公开\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 (a ＋ b)\n";
    const std::string module_e = common::path_join(directory, "module.e");
    const std::string stub_epk = common::path_join(directory, "stub.epk");
    const std::string stub_ec = common::path_join(directory, "stub.ec");

    Status status;
    do {
        if (auto written = w13b_write_project(
                project, {{"配置.config.json", config},
                          {"代码/main.e.txt", code}});
            !written.ok()) {
            status = written;
            break;
        }
        const CliResult t2e = run_cli({"t2e", project, module_e});
        if (t2e.code != 0 || !common::path_exists(module_e)) {
            status = fail("b102_ec_dot_e_guard: t2e rc=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
            break;
        }
        // 用 EPK 声明桩占据目标 `.ec`。
        const CliResult stub = run_cli({"epk", project, stub_epk, "--force"});
        if (stub.code != 0 || !common::path_exists(stub_ec)) {
            status = fail("b102_ec_dot_e_guard: 生成声明桩 rc=" +
                          std::to_string(stub.code) + " err=" + stub.err);
            break;
        }
        auto stub_before = common::read_all(stub_ec);
        if (!stub_before.ok()) {
            status = stub_before.status();
            break;
        }

        const CliResult blocked = run_cli({"ec", module_e, stub_ec});
        if (blocked.code != 3 ||
            blocked.err.find("--force") == std::string::npos ||
            blocked.err.find("stub.ec") == std::string::npos) {
            status = fail("b102_ec_dot_e_guard: 未拒绝覆盖声明桩 rc=" +
                          std::to_string(blocked.code) + " err=" +
                          blocked.err);
            break;
        }
        auto stub_after = common::read_all(stub_ec);
        if (!stub_after.ok() ||
            stub_after.value() != stub_before.value()) {
            status = fail("b102_ec_dot_e_guard: 被拒绝时声明桩字节改变");
            break;
        }
        const CliResult forced =
            run_cli({"ec", module_e, stub_ec, "--force"});
        if (forced.code != 0) {
            status = fail("b102_ec_dot_e_guard: --force rc=" +
                          std::to_string(forced.code) + " err=" + forced.err);
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// B104：`ec` 写侧拒绝模块源码内重复 DLL/数据类型（ECL 10131/10129）：
// 目录输入与 `.e` 输入两条路径都 rc=3、不写产物；私有重复同样拒绝（ECL
// 模块 `make` 对任何重复声明都不产出 `.ec`）；合法模块仍 rc=0 写出。
Status test_b104_ec_refuses_dup_dll_type() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b104_ec_dup: 无法创建临时目录");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"b104_ec_dup\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    const std::string tail =
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n";
    const std::string dll_dup_pub =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".DLL命令 同名DLL, 整数型, \"kernel32.dll\", \"GetTickCount\", 公开\n"
        ".DLL命令 同名DLL, 整数型, \"kernel32.dll\", \"GetTickCount\", 公开\n" +
        tail;
    const std::string dll_dup_priv =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".DLL命令 同名DLL, 整数型, \"kernel32.dll\", \"GetTickCount\"\n"
        ".DLL命令 同名DLL, 整数型, \"kernel32.dll\", \"GetTickCount\"\n" +
        tail;
    const std::string type_dup_pub =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".数据类型 重复类型, 公开\n"
        ".成员 x, 整数型\n"
        ".数据类型 重复类型, 公开\n"
        ".成员 y, 整数型\n" +
        tail;
    const std::string legal =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".常量 公开常量, \"7\", 公开\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n";

    const std::string dup_dll_pub_dir =
        common::path_join(directory, "dup_dll_pub");
    const std::string dup_dll_priv_dir =
        common::path_join(directory, "dup_dll_priv");
    const std::string dup_type_pub_dir =
        common::path_join(directory, "dup_type_pub");
    const std::string legal_dir = common::path_join(directory, "legal");

    Status status;
    do {
        const auto write_module = [&](const std::string& project,
                                      const std::string& code) -> Status {
            return w13b_write_project(
                project, {{"配置.config.json", config},
                          {"代码/main.e.txt", code}});
        };
        if (auto written = write_module(dup_dll_pub_dir, dll_dup_pub);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = write_module(dup_dll_priv_dir, dll_dup_priv);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = write_module(dup_type_pub_dir, type_dup_pub);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = write_module(legal_dir, legal); !written.ok()) {
            status = written;
            break;
        }
        const auto expect_blocked = [&](const std::string& project,
                                        const std::string& out,
                                        const char* code,
                                        const char* label) -> Status {
            const CliResult result = run_cli({"ec", project, out});
            if (result.code != 3) {
                return fail(std::string("b104_ec_dup: ") + label +
                            " rc=" + std::to_string(result.code) + " err=" +
                            result.err);
            }
            if (common::path_exists(out)) {
                return fail(std::string("b104_ec_dup: ") + label +
                            " 拒绝后仍写出产物");
            }
            if (result.err.find(code) == std::string::npos ||
                result.err.find("已拒绝写出") == std::string::npos) {
                return fail(std::string("b104_ec_dup: ") + label +
                            " 诊断缺少 " + code + " err=" + result.err);
            }
            return {};
        };
        const std::string out_dll_pub =
            common::path_join(directory, "dup_dll_pub.ec");
        const std::string out_dll_priv =
            common::path_join(directory, "dup_dll_priv.ec");
        const std::string out_type_pub =
            common::path_join(directory, "dup_type_pub.ec");
        if (auto checked = expect_blocked(dup_dll_pub_dir, out_dll_pub,
                                          "ECL_10131", "公开重复 DLL");
            !checked.ok()) {
            status = checked;
            break;
        }
        if (auto checked = expect_blocked(dup_dll_priv_dir, out_dll_priv,
                                          "ECL_10131", "私有重复 DLL");
            !checked.ok()) {
            status = checked;
            break;
        }
        if (auto checked = expect_blocked(dup_type_pub_dir, out_type_pub,
                                          "ECL_10129", "公开重复类型");
            !checked.ok()) {
            status = checked;
            break;
        }
        // `.e` 输入路径：t2e 容错写出 `.e` 后，ec 必须同样拒绝。
        const std::string module_e = common::path_join(directory, "module.e");
        {
            const CliResult t2e = run_cli({"t2e", dup_dll_pub_dir, module_e});
            if (t2e.code != 0 || !common::path_exists(module_e)) {
                status = fail("b104_ec_dup: .e 输入 t2e rc=" +
                              std::to_string(t2e.code) + " err=" + t2e.err);
                break;
            }
            const std::string out_e =
                common::path_join(directory, "dup_dll_pub_e.ec");
            if (auto checked = expect_blocked(module_e, out_e, "ECL_10131",
                                              ".e 输入公开重复 DLL");
                !checked.ok()) {
                status = checked;
                break;
            }
        }
        // 合法模块：目录输入与 `.e` 输入都 rc=0 并写出。
        const std::string out_legal =
            common::path_join(directory, "legal.ec");
        {
            const CliResult result = run_cli({"ec", legal_dir, out_legal});
            if (result.code != 0 || !common::path_exists(out_legal)) {
                status = fail("b104_ec_dup: 合法模块 rc=" +
                              std::to_string(result.code) + " err=" +
                              result.err);
                break;
            }
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// T15：`ec` 写侧拒绝模块源码内重复子程序/方法（ECL 10128）与重复全局变量
// （ECL 10134）。ECL 模块 `make` 对这两类重复同样不产出 `.ec`（b104 §3.3），
// 尽管消费者导入可接受（§6）。目录输入与 `.e` 输入两条路径都 rc=3、不写
// 产物；合法模块仍 rc=0 写出。
Status test_b104_ec_refuses_dup_method_global() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b104_ec_dup_mg: 无法创建临时目录");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"b104_ec_dup_mg\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}\n";
    const std::string tail =
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n";
    const std::string sub_dup =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main\n"
        ".子程序 同名, 整数型, 公开\n"
        "    返回 (1)\n"
        ".子程序 同名, 整数型, 公开\n"
        "    返回 (2)\n" +
        tail;
    const std::string global_dup =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".全局变量 公开全局, 整数型, , \"0\", 公开\n"
        ".全局变量 公开全局, 整数型, , \"0\", 公开\n" +
        tail;
    const std::string legal =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".常量 公开常量, \"7\", 公开\n"
        ".全局变量 公开全局, 整数型, , \"0\", 公开\n"
        ".程序集 main\n"
        ".子程序 公开子, 整数型, 公开\n"
        "    返回 (1)\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n";

    const std::string sub_dup_dir = common::path_join(directory, "sub_dup");
    const std::string global_dup_dir =
        common::path_join(directory, "global_dup");
    const std::string legal_dir = common::path_join(directory, "legal");

    Status status;
    do {
        const auto write_module = [&](const std::string& project,
                                      const std::string& code) -> Status {
            return w13b_write_project(
                project, {{"配置.config.json", config},
                          {"代码/main.e.txt", code}});
        };
        const auto expect_blocked = [&](const std::string& project,
                                        const std::string& out,
                                        const char* code,
                                        const char* label) -> Status {
            const CliResult result = run_cli({"ec", project, out});
            if (result.code != 3) {
                return fail(std::string("b104_ec_dup_mg: ") + label +
                            " rc=" + std::to_string(result.code) + " err=" +
                            result.err);
            }
            if (common::path_exists(out)) {
                return fail(std::string("b104_ec_dup_mg: ") + label +
                            " 拒绝后仍写出产物");
            }
            if (result.err.find(code) == std::string::npos ||
                result.err.find("已拒绝写出") == std::string::npos) {
                return fail(std::string("b104_ec_dup_mg: ") + label +
                            " 诊断缺少 " + code + " err=" + result.err);
            }
            return {};
        };
        if (auto written = write_module(sub_dup_dir, sub_dup);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = write_module(global_dup_dir, global_dup);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = write_module(legal_dir, legal); !written.ok()) {
            status = written;
            break;
        }
        const std::string out_sub = common::path_join(directory, "sub.ec");
        const std::string out_global =
            common::path_join(directory, "global.ec");
        if (auto checked = expect_blocked(sub_dup_dir, out_sub, "ECL_10128",
                                          "重复子程序");
            !checked.ok()) {
            status = checked;
            break;
        }
        if (auto checked = expect_blocked(global_dup_dir, out_global,
                                          "ECL_10134", "重复全局变量");
            !checked.ok()) {
            status = checked;
            break;
        }
        // `.e` 输入路径：t2e 容错写出 `.e` 后，ec 必须同样拒绝。
        const std::string sub_e = common::path_join(directory, "sub.e");
        {
            const CliResult t2e = run_cli({"t2e", sub_dup_dir, sub_e});
            if (t2e.code != 0 || !common::path_exists(sub_e)) {
                status = fail("b104_ec_dup_mg: .e 输入 t2e rc=" +
                              std::to_string(t2e.code) + " err=" + t2e.err);
                break;
            }
            const std::string out_e =
                common::path_join(directory, "sub_e.ec");
            if (auto checked = expect_blocked(sub_e, out_e, "ECL_10128",
                                              ".e 输入重复子程序");
                !checked.ok()) {
                status = checked;
                break;
            }
        }
        // 合法模块：目录输入与 `.e` 输入都 rc=0 并写出。
        const std::string out_legal =
            common::path_join(directory, "legal.ec");
        {
            const CliResult result = run_cli({"ec", legal_dir, out_legal});
            if (result.code != 0 || !common::path_exists(out_legal)) {
                status = fail("b104_ec_dup_mg: 合法模块 rc=" +
                              std::to_string(result.code) + " err=" +
                              result.err);
                break;
            }
        }
        const std::string legal_e = common::path_join(directory, "legal.e");
        const std::string out_legal_e =
            common::path_join(directory, "legal_e.ec");
        {
            const CliResult t2e = run_cli({"t2e", legal_dir, legal_e});
            if (t2e.code != 0 || !common::path_exists(legal_e)) {
                status = fail("b104_ec_dup_mg: 合法 .e t2e rc=" +
                              std::to_string(t2e.code) + " err=" + t2e.err);
                break;
            }
            const CliResult result = run_cli({"ec", legal_e, out_legal_e});
            if (result.code != 0 || !common::path_exists(out_legal_e)) {
                status = fail("b104_ec_dup_mg: 合法 .e 输入 rc=" +
                              std::to_string(result.code) + " err=" +
                              result.err);
                break;
            }
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// G3/EPK：库描述表必须包含工程声明的全部库（krnln 恒第一），且
// MCallLibCmd 的 `mov eax,<库下标>` 立即数与描述表中的 0 基下标一致。
Status test_epk_dynamic_library_description() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("epk_dynamic_library_description: 无法创建临时目录");
    }
    const std::string project = common::path_join(directory, "project");
    const std::string epk_path =
        common::path_join(directory, "epkdesc.epk");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"epkdesc\",\n"
        "    \"支持库\": [\"krnln\", \"spec\"],\n"
        "    \"模块\": []\n"
        "}\n";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".支持库 spec\n"
        "\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 接口一, 整数型, 公开\n"
        "    延迟 (10)\n"
        "    返回 (0)\n";
    Status status;
    do {
        if (auto written = w19_write_file(
                common::path_join(project, "配置.config.json"), config);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(common::path_join(project, "代码"),
                                  "程序集1.static.e.txt"),
                code);
            !written.ok()) {
            status = written;
            break;
        }
        const CliResult result = run_cli({"epk", project, epk_path});
        if (result.code != 0) {
            status = fail("epk_dynamic_library_description: epk rc=" +
                          std::to_string(result.code) + " err=" + result.err);
            break;
        }
        auto read = common::read_all(epk_path);
        if (!read.ok()) {
            status = read.status();
            break;
        }
        const std::vector<std::uint8_t>& bytes = read.value();
        auto parsed = codegen::parse_link_image(bytes);
        if (!parsed.ok()) {
            status = fail("epk_dynamic_library_description: EPK 解析失败: " +
                          parsed.status().to_string());
            break;
        }
        const codegen::LinkImageSummary& summary = parsed.value();
        if (summary.libraries.size() != 2 ||
            summary.libraries[0] != "krnln" ||
            summary.libraries[1] != "spec") {
            std::string names;
            for (const std::string& name : summary.libraries) {
                if (!names.empty()) names += ",";
                names += name;
            }
            status = fail(
                "epk_dynamic_library_description: 描述表=" + names +
                "（期望 krnln,spec）");
            break;
        }
        auto spec = libmeta::load_library("spec");
        if (!spec.ok()) {
            status = fail("epk_dynamic_library_description: 无法读取 spec "
                          "元数据");
            break;
        }
        std::uint32_t delay_index = 0xFFFFFFFFu;
        for (std::size_t i = 0; i < spec.value()->commands.size(); ++i) {
            if (spec.value()->commands[i].name == "延迟") {
                delay_index = static_cast<std::uint32_t>(i);
                break;
            }
        }
        if (delay_index == 0xFFFFFFFFu) {
            status = fail("epk_dynamic_library_description: spec 缺少延迟");
            break;
        }
        const auto u32 = [&bytes](std::size_t offset) {
            return static_cast<std::uint32_t>(bytes[offset]) |
                   (static_cast<std::uint32_t>(bytes[offset + 1]) << 8) |
                   (static_cast<std::uint32_t>(bytes[offset + 2]) << 16) |
                   (static_cast<std::uint32_t>(bytes[offset + 3]) << 24);
        };
        std::uint32_t code_base = 0;
        std::size_t code_size = 0;
        for (const codegen::LinkImageRecordInfo& record : summary.records) {
            if (record.name != "code") continue;
            code_base = record.data_offset;
            code_size = record.data_size;
        }
        const std::uint32_t ebx = delay_index * 4;
        bool mcalllib = false;
        for (std::size_t at = 0; at + 12 <= code_size; ++at) {
            // 6A 01; BB <ebx>; B8 <库下标>
            if (bytes[code_base + at] != 0x6A ||
                bytes[code_base + at + 1] != 0x01 ||
                bytes[code_base + at + 2] != 0xBB) {
                continue;
            }
            if (u32(code_base + at + 3) != ebx) continue;
            if (bytes[code_base + at + 7] != 0xB8) continue;
            // 描述表中 spec 是第 1 项（krnln=0）。
            if (u32(code_base + at + 8) != 1u) continue;
            mcalllib = true;
            break;
        }
        if (!mcalllib) {
            status = fail(
                "epk_dynamic_library_description: 未找到 MCallLibCmd 序列 "
                "(push 1; mov ebx," + std::to_string(ebx) +
                "; mov eax,1)");
            break;
        }
        bool help8 = false;
        for (const codegen::LinkImageFixup& fixup : summary.fixups) {
            if (fixup.kind == 0 &&
                u32(code_base + fixup.code_offset) == 8u) {
                help8 = true;
                break;
            }
        }
        if (!help8) {
            status = fail(
                "epk_dynamic_library_description: 缺少 help+0x08 thunk "
                "fixup");
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// G3/EPK：只有 `.fne`、没有 `<短名>_static.lib` 的动态库（rocket_support）
// 必须能生成 EPK——MCallLibCmd 运行期按描述表加载 .fne，不得要求静态库。
// 本机无 rocket_support.fne 时跳过。
Status test_epk_dynamic_library_no_static_lib() {
    if (!common::path_exists("D:\\e\\lib\\rocket_support.fne")) {
        return {};
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("epk_dynamic_library_no_static_lib: 无法创建临时目录");
    }
    const std::string project = common::path_join(directory, "project");
    const std::string epk_path =
        common::path_join(directory, "epkrocket.epk");
    const std::string config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"epkrocket\",\n"
        "    \"支持库\": [\"krnln\", \"rocket_support\"],\n"
        "    \"模块\": []\n"
        "}\n";
    const std::string code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".支持库 rocket_support\n"
        "\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        ".子程序 接口一, 整数型, 公开\n"
        "    .局部变量 n, 整数型\n"
        "    n ＝ 火箭_缓冲_取条数 ()\n"
        "    返回 (n)\n";
    Status status;
    do {
        if (auto written = w19_write_file(
                common::path_join(project, "配置.config.json"), config);
            !written.ok()) {
            status = written;
            break;
        }
        if (auto written = w19_write_file(
                common::path_join(common::path_join(project, "代码"),
                                  "程序集1.static.e.txt"),
                code);
            !written.ok()) {
            status = written;
            break;
        }
        const CliResult result = run_cli({"epk", project, epk_path});
        if (result.code != 0) {
            // 修复前：静态支持库 "rocket_support" 缺少
            // rocket_support_static.lib（rc=6）。
            status = fail("epk_dynamic_library_no_static_lib: epk rc=" +
                          std::to_string(result.code) + " err=" + result.err);
            break;
        }
        auto read = common::read_all(epk_path);
        if (!read.ok()) {
            status = read.status();
            break;
        }
        const std::vector<std::uint8_t>& bytes = read.value();
        auto parsed = codegen::parse_link_image(bytes);
        if (!parsed.ok()) {
            status = fail(
                "epk_dynamic_library_no_static_lib: EPK 解析失败: " +
                parsed.status().to_string());
            break;
        }
        const codegen::LinkImageSummary& summary = parsed.value();
        if (summary.libraries.size() != 2 ||
            summary.libraries[0] != "krnln" ||
            summary.libraries[1] != "rocket_support") {
            std::string names;
            for (const std::string& name : summary.libraries) {
                if (!names.empty()) names += ",";
                names += name;
            }
            status = fail(
                "epk_dynamic_library_no_static_lib: 描述表=" + names +
                "（期望 krnln,rocket_support）");
            break;
        }
        auto rocket = libmeta::load_library("rocket_support");
        if (!rocket.ok()) {
            status = fail("epk_dynamic_library_no_static_lib: 无法读取 "
                          "rocket_support 元数据");
            break;
        }
        std::uint32_t count_index = 0xFFFFFFFFu;
        for (std::size_t i = 0; i < rocket.value()->commands.size(); ++i) {
            if (rocket.value()->commands[i].name == "火箭_缓冲_取条数") {
                count_index = static_cast<std::uint32_t>(i);
                break;
            }
        }
        if (count_index == 0xFFFFFFFFu) {
            status = fail("epk_dynamic_library_no_static_lib: 元数据缺少 "
                          "火箭_缓冲_取条数");
            break;
        }
        const auto u32 = [&bytes](std::size_t offset) {
            return static_cast<std::uint32_t>(bytes[offset]) |
                   (static_cast<std::uint32_t>(bytes[offset + 1]) << 8) |
                   (static_cast<std::uint32_t>(bytes[offset + 2]) << 16) |
                   (static_cast<std::uint32_t>(bytes[offset + 3]) << 24);
        };
        std::uint32_t code_base = 0;
        std::size_t code_size = 0;
        for (const codegen::LinkImageRecordInfo& record : summary.records) {
            if (record.name != "code") continue;
            code_base = record.data_offset;
            code_size = record.data_size;
        }
        const std::uint32_t ebx = count_index * 4;
        bool mcalllib = false;
        for (std::size_t at = 0; at + 12 <= code_size; ++at) {
            // 6A 00; BB <ebx>; B8 01 00 00 00（无参命令 argc=0）
            if (bytes[code_base + at] != 0x6A ||
                bytes[code_base + at + 1] != 0x00 ||
                bytes[code_base + at + 2] != 0xBB) {
                continue;
            }
            if (u32(code_base + at + 3) != ebx) continue;
            if (bytes[code_base + at + 7] != 0xB8) continue;
            if (u32(code_base + at + 8) != 1u) continue;
            mcalllib = true;
            break;
        }
        if (!mcalllib) {
            status = fail(
                "epk_dynamic_library_no_static_lib: 未找到 MCallLibCmd 序列 "
                "(push 0; mov ebx," + std::to_string(ebx) +
                "; mov eax,1)");
            break;
        }
        bool help8 = false;
        for (const codegen::LinkImageFixup& fixup : summary.fixups) {
            if (fixup.kind == 0 &&
                u32(code_base + fixup.code_offset) == 8u) {
                help8 = true;
                break;
            }
        }
        if (!help8) {
            status = fail("epk_dynamic_library_no_static_lib: 缺少 "
                          "help+0x08 thunk fixup");
            break;
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

}  // namespace detail
}  // namespace ecxx::cli