// ecxx — test_e2e_w6b_module.cpp W6b 模块/EPK 导入/声明
// 批 51：自 src/cli/tests/test_e2e.cpp 纯移动拆分；测试名/注册顺序/full_only 不变。
#include "cli/tests/test_internal.h"

namespace ecxx::cli {
namespace detail {

// ---------- W6b P0：模块类/窗口方法体完整克隆 ----------


namespace {
constexpr std::uint32_t kModuleSegmentTypeTag = 0x0C007319u;
}  // namespace

namespace {
void w6b_put32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<std::uint8_t>((value >> (8 * i)) & 0xFF));
    }
}
}  // namespace

namespace {
void w6b_put64(std::vector<std::uint8_t>& out, std::uint64_t value) {
    for (int i = 0; i < 8; ++i) {
        out.push_back(static_cast<std::uint8_t>((value >> (8 * i)) & 0xFF));
    }
}
}  // namespace

namespace {
void w6b_lenstr(std::vector<std::uint8_t>& out, std::string_view text) {
    w6b_put32(out, static_cast<std::uint32_t>(text.size()));
    out.insert(out.end(), text.begin(), text.end());
}
}  // namespace

namespace {
std::uint32_t w6b_read32(const std::uint8_t* data) {
    return static_cast<std::uint32_t>(data[0]) |
           (static_cast<std::uint32_t>(data[1]) << 8) |
           (static_cast<std::uint32_t>(data[2]) << 16) |
           (static_cast<std::uint32_t>(data[3]) << 24);
}
}  // namespace

namespace {
void w6b_put32_at(std::array<std::uint8_t, 100>& header, std::size_t offset,
                  std::uint32_t value) {
    for (int i = 0; i < 4; ++i) {
        header[offset + static_cast<std::size_t>(i)] =
            static_cast<std::uint8_t>((value >> (8 * i)) & 0xFF);
    }
}
}  // namespace

namespace {
struct W6bModuleProject {
    std::string directory;
    std::string config;
};
}  // namespace

namespace {
W6bModuleProject w6b_module_files() {
    W6bModuleProject project;
    project.config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"mod\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W6b class module\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    return project;
}
}  // namespace

namespace {
const char* const kW6bModuleCode =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 mod, , 模块平坦程序集\n"
    ".子程序 加, 整数型, 公开\n"
    ".参数 a, 整数型\n"
    ".参数 b, 整数型\n"
    "    返回 (a ＋ b)\n"
    ".子程序 模块求和, 整数型, 公开, 数组参数\n"
    ".参数 数组, 整数型, 数组\n"
    ".局部变量 i, 整数型\n"
    ".局部变量 s, 整数型\n"
    "    s ＝ 0\n"
    ".计次循环首 (取数组成员数 (数组), i)\n"
    "    s ＝ s ＋ 数组 [i]\n"
    ".计次循环尾 ()\n"
    "    返回 (s)\n"
    ".子程序 类自检, 整数型, 公开, 类方法体克隆探针\n"
    ".局部变量 c, 计数器\n"
    ".局部变量 d, 计数器\n"
    "    c.加数 (5)\n"
    "    d.加数 (3)\n"
    "    d.加数 (2)\n"
    "    返回 (c.取数 () ＋ d.取数 () × 100)\n"
    ".子程序 输出探针, , 公开\n"
    ".局部变量 arr, 整数型, , \"3\"\n"
    ".局部变量 c, 计数器\n"
    "    arr [1] ＝ 10\n"
    "    arr [2] ＝ 20\n"
    "    arr [3] ＝ 12\n"
    "    标准输出 (, \"flat:\" ＋ 到文本 (加 (1, 2)) ＋ \",\" ＋ 到文本 (模块求和 (arr)) ＋ 字符 (10))\n"
    "    标准输出 (, \"class:\" ＋ 到文本 (类自检 ()) ＋ 字符 (10))\n"
    "    标准输出 (, \"ctor:\" ＋ 到文本 (c.取数 ()) ＋ 字符 (10))\n"
    "    标准输出 (, \"add:\" ＋ 到文本 (c.加数 (5)) ＋ 字符 (10))\n"
    "    标准输出 (, \"final:\" ＋ 到文本 (c.取数 ()) ＋ 字符 (10))\n"
    ".子程序 写标记, , 公开, 写文件探针\n"
    ".参数 路径, 文本型\n"
    "    写到文件 (路径, 到字节集 (“ok”))\n"
    ".子程序 秘密, 整数型, , 私有\n"
    ".参数 x, 整数型\n"
    "    返回 (x × 2)\n";
}  // namespace

namespace {
const char* const kW6bClassCode =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 计数器, 公开, 模块公开类\n"
    ".程序集变量 值, 整数型\n"
    ".子程序 _初始化, , , 构造\n"
    "    值 ＝ 1\n"
    ".子程序 _销毁, , , 析构\n"
    "    值 ＝ 0\n"
    ".子程序 取数, 整数型, 公开\n"
    "    返回 (值)\n"
    ".子程序 加数, 整数型, 公开\n"
    ".参数 n, 整数型\n"
    "    值 ＝ 值 ＋ n\n"
    "    返回 (值)\n";
}  // namespace

namespace {
const char* const kW6bTypeCode =
    ".版本 2\n"
    "\n"
    ".数据类型 点, 公开\n"
    ".成员 x, 整数型\n"
    ".成员 y, 整数型\n";
}  // namespace

namespace {
Status w6b_write_module_project(const std::string& directory) {
    return w13b_write_project(
        directory,
        {{"配置.config.json", w6b_module_files().config},
         {"代码/mod.static.e.txt", kW6bModuleCode},
         {"代码/计数器.class.e.txt", kW6bClassCode},
         {"自定义类型.e.txt", kW6bTypeCode},
         {"常量.e.txt", ".版本 2\n\n.常量 模块答案, \"42\", 公开\n"},
         {"全局变量.e.txt", ".版本 2\n\n.全局变量 模块全局, 整数型, 公开\n"},
         {"DLL.e.txt", ".版本 2\n"}});
}
}  // namespace

namespace {
struct W6bModuleTags {
    std::uint32_t print_tag = 0;   // 输出探针
    std::uint32_t class_tag = 0;   // 0x49 类程序集
    std::uint32_t type_tag = 0;    // 点
    std::uint32_t member_tag = 0;  // 点.x
};
}  // namespace

namespace {
Status w6b_parse_module_tags(const std::string& path, W6bModuleTags& tags) {
    container::Container parsed;
    if (auto status = parsed.parse_file(path); !status.ok()) return status;
    std::size_t program_index = parsed.segment_count();
    for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
        if (parsed.segments()[i].type_tag == model::kProgramSegmentTypeTag) {
            program_index = i;
        }
    }
    if (program_index == parsed.segment_count()) {
        return fail("w6b_module_class: 模块缺少程序段");
    }
    auto program_model =
        model::ProgramSegment::parse(parsed.data(program_index));
    if (!program_model.ok()) return program_model.status();
    const model::ModuleInfo info = model::parse_module_info(parsed);
    const model::ModuleInfoScope scope(&info);
    auto ast = codec::parse_e(program_model.value(), nullptr);
    if (!ast.ok()) return ast.status();
    const ast::Program& module = ast.value();
    for (const ast::Method& method : module.methods) {
        if (ast::string_at(module, method.name) == "输出探针") {
            tags.print_tag = method.tag;
        }
    }
    for (const ast::Assembly& assembly : module.assemblies) {
        if ((assembly.tag >> 24) == 0x49u) tags.class_tag = assembly.tag;
    }
    for (const ast::TypeDecl& type : module.types) {
        if (ast::string_at(module, type.name) != "点") continue;
        tags.type_tag = type.tag;
        if (type.members.count != 0) {
            tags.member_tag = module.vars[type.members.begin].tag;
        }
    }
    if (tags.print_tag == 0 || tags.class_tag == 0 || tags.type_tag == 0) {
        return fail("w6b_module_class: 模块 TAG 解析不完整");
    }
    return {};
}
}  // namespace

// 在 t2e 生成的 .e 里补 0x0C 模块记录（IDE 声明格式），让 `exe` 走
// `.e` 消费者导入路径。
namespace {
Status w6b_insert_module_record(std::vector<std::uint8_t>& bytes,
                                std::string_view module_name,
                                std::string_view module_file,
                                std::uint32_t range_tag = 0,
                                std::uint32_t range_count = 0) {
    if (bytes.size() < container::kFileSignatureSize) {
        return fail("w6b_module_class: 容器过短");
    }
    struct RawSegment {
        std::array<std::uint8_t, 100> header{};
        std::vector<std::uint8_t> data;
    };
    std::vector<RawSegment> segments;
    std::size_t offset = container::kFileSignatureSize;
    while (offset + container::kSegmentHeaderSize <= bytes.size()) {
        RawSegment segment;
        std::memcpy(segment.header.data(), bytes.data() + offset,
                    container::kSegmentHeaderSize);
        const std::uint32_t length =
            w6b_read32(segment.header.data() + 56);
        offset += container::kSegmentHeaderSize;
        if (length > bytes.size() - offset) {
            return fail("w6b_module_class: 段长度越界");
        }
        segment.data.assign(bytes.begin() + static_cast<std::ptrdiff_t>(offset),
                            bytes.begin() +
                                static_cast<std::ptrdiff_t>(offset + length));
        offset += length;
        const std::uint32_t type = w6b_read32(segment.header.data() + 8);
        segments.push_back(std::move(segment));
        if (type == 0x07007319u) break;
    }
    std::vector<std::uint8_t> record;
    w6b_put32(record, 1);  // 模块数
    w6b_put32(record, 2);  // marker
    w6b_put32(record, 0);  // .ec 大小（ecxx 不校验）
    w6b_put64(record, 0);  // FILETIME
    w6b_put32(record, 0);
    w6b_lenstr(record, module_name);
    w6b_lenstr(record, module_file);
    // TAG 区间表（首 TAG 数组）与计数表；range_tag=0 表示不写区间（合成
    // 样本按名匹配）。真实 IDE 记录按区间把消费者声明桩归属到模块。
    if (range_tag != 0) {
        w6b_put32(record, 4);  // TAG 表字节数
        w6b_put32(record, range_tag);
        w6b_put32(record, 4);  // 计数表字节数
        w6b_put32(record, range_count);
    } else {
        w6b_put32(record, 0);
        w6b_put32(record, 0);
    }

    RawSegment inserted;
    w6b_put32_at(inserted.header, 0, container::kSegmentMagic);
    w6b_put32_at(inserted.header, 8, kModuleSegmentTypeTag);
    inserted.data = std::move(record);
    std::vector<RawSegment> rebuilt;
    rebuilt.reserve(segments.size() + 1);
    bool inserted_done = false;
    for (RawSegment& segment : segments) {
        rebuilt.push_back(std::move(segment));
        if (!inserted_done &&
            w6b_read32(rebuilt.back().header.data() + 8) == 0x08007319u) {
            rebuilt.push_back(std::move(inserted));
            inserted_done = true;
        }
    }
    if (!inserted_done) return fail("w6b_module_class: 未找到 0x08 段");

    std::vector<std::uint8_t> output(bytes.begin(),
                                     bytes.begin() + container::kFileSignatureSize);
    for (std::size_t i = 0; i < rebuilt.size(); ++i) {
        RawSegment& segment = rebuilt[i];
        w6b_put32_at(segment.header, 44,
                     static_cast<std::uint32_t>(i + 1));
        w6b_put32_at(segment.header, 48, 0);
        w6b_put32_at(
            segment.header, 52,
            container::segment_checksum(
                std::span<const std::uint8_t>(segment.data.data(),
                                              segment.data.size())));
        w6b_put32_at(segment.header, 56,
                     static_cast<std::uint32_t>(segment.data.size()));
        w6b_put32_at(
            segment.header, 4,
            container::segment_checksum(std::span<const std::uint8_t>(
                segment.header.data() + 8, container::kSegmentHeaderSize - 8)));
        output.insert(output.end(), segment.header.begin(), segment.header.end());
        output.insert(output.end(), segment.data.begin(), segment.data.end());
    }
    bytes = std::move(output);
    return {};
}
}  // namespace

// 合成一个 IDE 格式消费者 .e：只有 _启动子程序，按模块旧 TAG 调用
// 输出探针（lib=0xFFFE），不含任何模块内联副本。
namespace {
Status w6b_write_consumer_e(const std::string& path,
                            std::uint32_t callee_tag,
                            std::string_view callee_name = "输出探针",
                            std::string_view module_name = "mod",
                            std::string_view module_file = "mod.ec") {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));

    ast::Ref callee;
    callee.tag = callee_tag;
    callee.name = builder.intern(callee_name);
    callee.lib = 0xFFFEu;
    callee.kind = ast::RefKind::Method;
    callee.bound = 1;
    const ast::RefId callee_id = builder.add_ref(callee);

    ast::Stmt call;
    call.kind = ast::StmtKind::CallStmt;
    call.ref = callee_id;
    const ast::StmtId call_id = builder.add_stmt(call);

    ast::Expr zero;
    zero.kind = ast::ExprKind::Literal;
    zero.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
    zero.value = 0;
    const ast::ExprId zero_id = builder.add_expr(zero);

    ast::Stmt ret;
    ret.kind = ast::StmtKind::Return;
    ret.expr_a = zero_id;
    const ast::StmtId ret_id = builder.add_stmt(ret);

    const ast::StmtId statements[] = {call_id, ret_id};
    ast::Stmt root;
    root.kind = ast::StmtKind::Block;
    root.kids = builder.add_stmt_children(statements);
    const ast::StmtId body_id = builder.add_stmt(root);

    ast::Method method;
    method.name = builder.intern("_启动子程序");
    method.tag = 0x04010001u;
    method.owner = 0x09010001u;
    method.attr = 0;
    method.ret_type = 0x80000301u;
    method.body = body_id;
    method.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
    program.methods.push_back(method);

    ast::Assembly assembly;
    assembly.name = builder.intern("main");
    assembly.tag = 0x09010001u;
    assembly.methods = ast::Range{0, 1};
    program.assemblies.push_back(assembly);

    writer::ContainerWriteRequest request;
    request.program = &program;
    auto written = writer::write_container(request);
    if (!written.ok()) return written.status();
    std::vector<std::uint8_t> bytes = written.take();
    if (auto status =
            w6b_insert_module_record(bytes, module_name, module_file);
        !status.ok()) {
        return status;
    }
    return common::write_all(path, std::span<const std::uint8_t>(bytes));
}
}  // namespace

namespace {
Status w6b_expect_class_output(const std::string& directory,
                               const std::string& exe_path) {
    auto result = run_cli({"exe", directory, exe_path});
    if (result.code != 0) {
        return fail("w6b_module_class: exe 失败 code=" +
                    std::to_string(result.code) + " err=" + result.err);
    }
    int code = 0;
    std::string output;
    if (auto status = run_executable_capture(exe_path, code, output);
        !status.ok()) {
        return status;
    }
    if (code != 0) {
        return fail("w6b_module_class: 退出码 " + std::to_string(code));
    }
    if (output != "flat:3,42\nclass:606\nctor:1\nadd:6\nfinal:6\n" &&
        output != "flat:3,42\r\nclass:606\r\nctor:1\r\nadd:6\r\nfinal:6\r\n") {
        return fail("w6b_module_class: stdout " + w18_escape(output));
    }
    return {};
}
}  // namespace

// ---------- W6b P1：多模块导入去重 / 模块项目不重导出 ----------



namespace {
Status w6b_read_method_attr(const std::string& path, std::string_view wanted,
                            std::uint32_t& attr) {
    container::Container parsed;
    if (auto status = parsed.parse_file(path); !status.ok()) return status;
    std::size_t program_index = parsed.segment_count();
    for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
        if (parsed.segments()[i].type_tag == model::kProgramSegmentTypeTag) {
            program_index = i;
        }
    }
    if (program_index == parsed.segment_count()) {
        return fail("w6b_multi_module: 缺少程序段: " + path);
    }
    auto program_model =
        model::ProgramSegment::parse(parsed.data(program_index));
    if (!program_model.ok()) return program_model.status();
    const model::ModuleInfo info = model::parse_module_info(parsed);
    const model::ModuleInfoScope scope(&info);
    auto ast = codec::parse_e(program_model.value(), nullptr);
    if (!ast.ok()) return ast.status();
    bool found = false;
    for (const ast::Method& method : ast.value().methods) {
        if (ast::string_at(ast.value(), method.name) != wanted) continue;
        attr = method.attr;
        found = true;
        break;
    }
    if (!found) {
        return fail("w6b_multi_module: 找不到方法 " + std::string(wanted) +
                    " in " + path);
    }
    return {};
}
}  // namespace

namespace {
Status w6b_run_project(const std::string& project, const std::string& exe_path,
                       std::string_view expected, std::string_view label) {
    const CliResult compiled = run_cli({"exe", project, exe_path});
    if (compiled.code != 0) {
        return fail("w6b_multi_module " + std::string(label) +
                    ": exe 失败 code=" + std::to_string(compiled.code) +
                    " err=" + compiled.err);
    }
    int code = 0;
    std::string output;
    if (auto status = run_executable_capture(exe_path, code, output);
        !status.ok()) {
        return status;
    }
    if (code != 0) {
        return fail("w6b_multi_module " + std::string(label) +
                    ": 退出码 " + std::to_string(code));
    }
    std::string crlf(expected);
    crlf.insert(crlf.size() - 1, "\r");
    if (output != expected && output != crlf) {
        return fail("w6b_multi_module " + std::string(label) + ": stdout " +
                    w18_escape(output) + " != " + w18_escape(expected));
    }
    return {};
}
}  // namespace

namespace {
const char* const kW6bMultiModuleA =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 modA\n"
    ".子程序 甲, 整数型, 公开\n"
    ".参数 x, 整数型\n"
    "    返回 (x ＋ 1)\n";
}  // namespace

namespace {
const char* const kW6bMultiModuleB =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 modB\n"
    ".子程序 乙, 整数型, 公开\n"
    ".参数 x, 整数型\n"
    "    返回 (甲 (x) × 2)\n";
}  // namespace

namespace {
const char* const kW6bMultiConsumerAB =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 main\n"
    ".子程序 _启动子程序, 整数型\n"
    "    标准输出 (, 到文本 (甲 (10)) ＋ “,” ＋ 到文本 (乙 (3)) ＋ 字符 "
    "(10))\n"
    "    返回 (0)\n";
}  // namespace

namespace {
const char* const kW6bMultiConsumerB =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 main\n"
    ".子程序 _启动子程序, 整数型\n"
    "    标准输出 (, 到文本 (乙 (3)) ＋ 字符 (10))\n"
    "    返回 (0)\n";
}  // namespace

Status test_w6b_multi_module() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w6b_multi_module: 临时目录失败");
    const std::string dir_a = common::path_join(directory, "moda");
    const std::string dir_b = common::path_join(directory, "modb");
    const std::string a_ec = common::path_join(directory, "A.ec");
    const std::string b_ec = common::path_join(directory, "B.ec");

    // 1) A 模块：甲(x) = x + 1。
    Status status =
        w6b_write_text_project(dir_a, "modA", 1000, "[]", kW6bMultiModuleA);
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", dir_a, a_ec});
        if (t2e.code != 0) {
            status = fail("w6b_multi_module: A.ec t2e 失败: " + t2e.err);
        }
    }
    // 2) B 模块引用 A：乙(x) = 甲(x) * 2。
    if (status.ok()) {
        status = w6b_write_text_project(dir_b, "modB", 1000, "[\"A.ec\"]",
                                        kW6bMultiModuleB);
    }
    if (status.ok()) status = w6b_copy_ec(a_ec, common::path_join(dir_b, "A.ec"));
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", dir_b, b_ec});
        if (t2e.code != 0) {
            status = fail("w6b_multi_module: B.ec t2e 失败: " + t2e.err);
        }
    }
    // 3) B 不再重导出 A 的公开方法：甲 内部化，乙 保持公开。
    if (status.ok()) {
        std::uint32_t attr = 0;
        status = w6b_read_method_attr(b_ec, "甲", attr);
        if (status.ok() && (attr & 0x8u) != 0) {
            status = fail("w6b_multi_module: B.ec 重复导出 甲（attr=" +
                          w12_hex(attr) + "）");
        }
        if (status.ok()) {
            status = w6b_read_method_attr(b_ec, "乙", attr);
        }
        if (status.ok() && (attr & 0x8u) == 0) {
            status = fail("w6b_multi_module: B.ec 的 乙 丢失公开标志");
        }
    }
    // 4) 消费者同时引用 A+B：甲 不得歧义；ECL 实测输出 11,8。
    if (status.ok()) {
        const std::string project = common::path_join(directory, "multi");
        status = w6b_write_text_project(project, "main", 1,
                                        "[\"A.ec\",\"B.ec\"]",
                                        kW6bMultiConsumerAB);
        if (status.ok()) {
            status = w6b_copy_ec(a_ec, common::path_join(project, "A.ec"));
        }
        if (status.ok()) {
            status = w6b_copy_ec(b_ec, common::path_join(project, "B.ec"));
        }
        if (status.ok()) {
            status = w6b_run_project(
                project, common::path_join(directory, "multi.exe"),
                "11,8\n", "A+B");
        }
    }
    // 5) 只引用 B：乙(3) = 8。
    const std::string cons_b = common::path_join(directory, "consb");
    if (status.ok()) {
        status = w6b_write_text_project(cons_b, "main", 1, "[\"B.ec\"]",
                                        kW6bMultiConsumerB);
        if (status.ok()) {
            status = w6b_copy_ec(b_ec, common::path_join(cons_b, "B.ec"));
        }
        if (status.ok()) {
            status = w6b_run_project(
                cons_b, common::path_join(directory, "consb.exe"), "8\n",
                "B-only");
        }
    }
    // 6) 已内联 + 0x0C 记录的 .e：不得重复导入（self_mod.e 回归）。
    if (status.ok()) {
        // B.ec 已在 directory 下，模块记录写 "B.ec" 即可按 .e 所在目录解析。
        const std::string plain_e = common::path_join(directory, "consb.e");
        const CliResult t2e = run_cli({"t2e", cons_b, plain_e});
        if (t2e.code != 0) {
            status =
                fail("w6b_multi_module: 去重样本 t2e 失败: " + t2e.err);
        }
        const std::string patched =
            common::path_join(directory, "consb_mod.e");
        if (status.ok()) {
            auto bytes = common::read_all(plain_e);
            if (!bytes.ok()) {
                status = bytes.status();
            } else {
                std::vector<std::uint8_t> data = bytes.take();
                status = w6b_insert_module_record(data, "modB", "B.ec");
                if (status.ok()) {
                    status = common::write_all(
                        patched,
                        std::span<const std::uint8_t>(data.data(), data.size()));
                }
            }
        }
        if (status.ok()) {
            const CliResult compiled = run_cli(
                {"exe", patched,
                 common::path_join(directory, "out_dedupe.exe")});
            if (compiled.code != 0) {
                status = fail("w6b_multi_module: 已内联 .e 编译失败: " +
                              compiled.err);
            } else if (compiled.out.find("methods=3/3") ==
                       std::string::npos) {
                // 去重成功时方法数为 3（启动子程序 + 甲 + 乙）；
                // 重复导入会多出 2 个副本（methods=5/5）或直接报歧义。
                status = fail(
                    "w6b_multi_module: 已内联模块未触发去重: " +
                    compiled.out.substr(0, 200));
            }
        }
        if (status.ok()) {
            int code = 0;
            std::string output;
            if (auto run = run_executable_capture(
                    common::path_join(directory, "out_dedupe.exe"),
                    code, output);
                !run.ok()) {
                status = run;
            } else if (code != 0 || (output != "8\n" && output != "8\r\n")) {
                status = fail("w6b_multi_module: 去重样本 stdout " +
                              w18_escape(output));
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- R19：非 IDE 全符号 TAG 碰撞（b19-symbol-tag-collision） ----------
//
// 消费者 `.e` 与模块 `.ec` 内部的符号 TAG 是两套独立编号，数值相同不代表
// 同一符号。修复前：公开方法映射按裸 TAG 改写消费者 `lib=0xFFFE` 调用
// （方法样本 99 而非 10）；类型/常量/全局/DLL 的“精确 TAG 复用”把模块
// 符号并进消费者声明（全局 5,5、常量 7,7、DLL 两次 tick、类型 exe rc=3）。
// fixture 的 `.e` 由 t2e 生成 + 依赖 `.ec` 放在同一目录，exe 编译时走非
// IDE 全量合并路径。

namespace {
Status r19_tag_collision_build_and_run(const char* fixture_name,
                                       std::string& output, int& exit_code) {
    const std::string root = w13b_repo_root();
    const std::string e_path = common::path_join(
        root, std::string("tests/fixtures/r19-tag-collision/") + fixture_name);
    if (!common::path_exists(e_path)) {
        return fail(std::string("r19_tag_collision: 缺少 fixture ") +
                    fixture_name);
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("r19_tag_collision: 临时目录失败");
    const std::string exe_path = common::path_join(directory, "collision.exe");
    const CliResult compiled = run_cli({"exe", e_path, exe_path});
    Status status;
    if (compiled.code != 0 ||
        !exe_build_ok(compiled.out)) {
        status = fail(std::string("r19_tag_collision: exe 失败 ") +
                      fixture_name + " code=" +
                      std::to_string(compiled.code) + " err=" + compiled.err);
    } else if (auto run = run_executable_capture(exe_path, exit_code, output);
               !run.ok()) {
        status = run;
    } else if (exit_code != 0) {
        status = fail(std::string("r19_tag_collision: 运行 exit=") +
                      std::to_string(exit_code) + " " + fixture_name);
    }
    remove_directory_tree(directory);
    return status;
}
}  // namespace

namespace {
Status r19_tag_collision_expect(const char* fixture_name,
                                const char* expected) {
    std::string output;
    int exit_code = 0;
    Status status =
        r19_tag_collision_build_and_run(fixture_name, output, exit_code);
    if (status.ok() && output != expected &&
        output != std::string(expected) + "\r\n") {
        status = fail(std::string("r19_tag_collision: ") + fixture_name +
                      " stdout " + w18_escape(output) + "（期望 " +
                      w18_escape(expected) + "）");
    }
    return status;
}
}  // namespace

// DLL 碰撞：模块 `GetCurrentProcessId` 与消费者 `GetTickCount` 同 TAG。
// 模块启动先打印 PID，消费者启动打印 `|` + tick。正确行为是两个不同
// 数值；错绑时模块调用被解析成消费者 tick，两侧数值相同。
namespace {
Status r19_tag_collision_dll() {
    std::string output;
    int exit_code = 0;
    Status status =
        r19_tag_collision_build_and_run("dll_collision.e", output, exit_code);
    if (!status.ok()) return status;
    const std::size_t split = output.find('|');
    const std::string first =
        split == std::string::npos ? output : output.substr(0, split);
    const std::string second =
        split == std::string::npos ? std::string() : output.substr(split + 1);
    const auto all_digits = [](const std::string& text) {
        if (text.empty()) return false;
        for (const char value : text) {
            if (value < '0' || value > '9') return false;
        }
        return true;
    };
    if (!all_digits(first) || !all_digits(second)) {
        return fail("r19_tag_collision: dll stdout " + w18_escape(output));
    }
    if (first == second) {
        return fail("r19_tag_collision: dll 两次调用同值（错绑）" +
                    w18_escape(output));
    }
    return {};
}
}  // namespace


Status test_r19_tag_collision_method() {
    return r19_tag_collision_expect("method_collision.e", "10");
}

// 样本用 `标准输出 (, 到文本 (...))` 连续打印、不插入换行：实际字节分别
// 是 `597` / `50` / `57`（研究文档的 “5\n9\n7” 是分次打印的语义读法）。
Status test_r19_tag_collision_type() {
    return r19_tag_collision_expect("type_collision.e", "597");
}

Status test_r19_tag_collision_global() {
    return r19_tag_collision_expect("global_collision.e", "50");
}

Status test_r19_tag_collision_const() {
    return r19_tag_collision_expect("const_collision.e", "57");
}

Status test_r19_tag_collision_dll() {
    return r19_tag_collision_dll();
}

// R20/A5：t2e 生成的消费者 `.e` 已含模块公开符号的声明桩（本模块 0x0C
// 区间内 TAG / `__ecmodN_kind_HEX8` 隐藏名 / 导入标记）。修复前非 IDE
// 通路整体跳过“复用消费者声明”，模块符号被克隆成第二份同名声明，`check`
// 报 DECL_DUPLICATE。修复后导入期识别声明桩并复用其 TAG。
Status test_r20_check_module_decl_stub_reuse() {
    const std::string root = w13b_repo_root();
    const char* fixtures[] = {"const_collision.e", "type_collision.e",
                              "dll_collision.e"};
    for (const char* fixture : fixtures) {
        const std::string path =
            common::path_join(root, std::string("tests/fixtures/"
                                                "r19-tag-collision/") +
                                        fixture);
        if (!common::path_exists(path)) {
            return fail(std::string("r20_check_module_decl_stub_reuse: 缺少 "
                                    "fixture ") +
                        fixture);
        }
        const CliResult check = run_cli({"check", path});
        if (check.code != 0) {
            return fail(std::string("r20_check_module_decl_stub_reuse: ") +
                        fixture + " check code=" +
                        std::to_string(check.code) + " out=" + check.out +
                        " err=" + check.err);
        }
        if (check.out.find("DECL_DUPLICATE") != std::string::npos ||
            check.err.find("DECL_DUPLICATE") != std::string::npos) {
            return fail(std::string("r20_check_module_decl_stub_reuse: ") +
                        fixture + " 仍报 DECL_DUPLICATE");
        }
    }
    return {};
}

// R20/A5 + B101：消费者自己声明的同名常量（TAG 不在本模块 0x0C 区间、
// 名字不是隐藏名、flags 无导入标记）不是声明桩，不得被复用。
// ECL 1.2.5.7 实测（docs/reference/b101-consumer-diag-probes.md §2.3）：
// 本地常量与模块同名常量并存时**本地优先、不报重复**；本工程内两个本地
// 同名常量仍报 DECL_DUPLICATE（CLAUDE.md 验收口径第 0 条）。
Status test_r20_check_consumer_duplicate_kept() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r20_check_consumer_duplicate_kept: 临时目录失败");
    }
    const std::string source_ec = common::path_join(
        w13b_repo_root(), "tests/fixtures/r19-tag-collision/coll_const.ec");
    if (!common::path_exists(source_ec)) {
        remove_directory_tree(directory);
        return fail("r20_check_consumer_duplicate_kept: 缺少 coll_const.ec");
    }
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"r20_dup\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"R20-C4/B101：本地常量优先，本工程重复仍报\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": [\"coll_const.ec\"]\n"
        "}";
    const std::string base_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集1\n"
        ".子程序 _启动子程序, 整数型\n"
        "    标准输出 (, 到文本 (0))\n"
        "    返回 (0)\n";
    // 1) 一个本地常量 + 模块同名常量：ECL 本地优先、不报重复。
    const std::string consumer = common::path_join(directory, "cons");
    Status status = w13b_write_project(
        consumer,
        {{"配置.config.json", config},
         {"常量.e.txt",
          ".版本 2\n"
          "\n"
          ".常量 模块常量, \"7\"\n"},
         {"代码/程序集1.static.e.txt", base_code}});
    if (status.ok()) {
        status = w6b_copy_ec(
            source_ec, common::path_join(consumer, "coll_const.ec"));
    }
    if (status.ok()) {
        const CliResult check = run_cli({"check", consumer});
        if (check.code != 0) {
            status = fail("r20_check_consumer_duplicate_kept: 本地与模块同名"
                          "常量被误报重复（check rc=" +
                          std::to_string(check.code) + "）: " + check.out);
        } else if (check.out.find("DECL_DUPLICATE") != std::string::npos &&
                   check.out.find("模块常量") != std::string::npos) {
            status = fail("r20_check_consumer_duplicate_kept: 本地与模块同名"
                          "常量仍报 DECL_DUPLICATE: " + check.out);
        }
    }
    // 2) 本工程两个本地同名常量：仍报 DECL_DUPLICATE（不得放宽）。
    const std::string duplicate = common::path_join(directory, "cons_dup");
    if (status.ok()) {
        status = w13b_write_project(
            duplicate,
            {{"配置.config.json", config},
             {"常量.e.txt",
              ".版本 2\n"
              "\n"
              ".常量 本地重复, \"7\"\n"
              ".常量 本地重复, \"8\"\n"},
             {"代码/程序集1.static.e.txt", base_code}});
    }
    if (status.ok()) {
        status = w6b_copy_ec(
            source_ec, common::path_join(duplicate, "coll_const.ec"));
    }
    if (status.ok()) {
        const CliResult check = run_cli({"check", duplicate});
        if (check.code == 0) {
            status = fail("r20_check_consumer_duplicate_kept: 本工程本地重复"
                          "常量未报错（check rc=0）");
        } else if (check.out.find("DECL_DUPLICATE") == std::string::npos ||
                   check.out.find("本地重复") == std::string::npos) {
            status = fail("r20_check_consumer_duplicate_kept: 缺少本地重复 "
                          "DECL_DUPLICATE: " + check.out);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// W6b：IDE 0x0C 消费者按名字（记录空间顺序）填充声明桩。
// 消费者声明桩 TAG（0x04C6A101）与模块 .ec 内部 TAG（0x0401....）不相等，
// 只能按名字匹配；填充后 TAG/owner/名字保持消费者侧，实现体来自模块。
Status test_w6b_fill_by_name() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w6b_fill_by_name: 临时目录失败");
    const std::string module_project = common::path_join(directory, "modsrc");
    const std::string module_ec = common::path_join(directory, "mod.ec");
    Status status = w6b_write_module_project(module_project);
    if (status.ok()) {
        const CliResult t2e = run_cli(
            {"t2e", module_project, module_ec});
        if (t2e.code != 0) {
            status = fail("w6b_fill_by_name: 模块 t2e 失败: " + t2e.err);
        }
    }
    if (status.ok()) {
        ast::Program consumer;
        ast::AstBuilder builder(consumer.arena);
        consumer.libraries.push_back(builder.intern("krnln"));
        // 声明桩：名字「加」，TAG 在消费者空间（与模块内部 TAG 不同）。
        constexpr std::uint32_t kStubTag = 0x04C6A101u;
        constexpr std::uint32_t kStubOwner = 0x09C6A100u;
        ast::Stmt empty;
        empty.kind = ast::StmtKind::Empty;
        consumer.arena.stmts.push_back(empty);
        ast::Stmt root;
        root.kind = ast::StmtKind::Block;
        const ast::StmtId empty_id =
            static_cast<ast::StmtId>(consumer.arena.stmts.size());
        const ast::StmtId stub_kids[] = {empty_id};
        root.kids = builder.add_stmt_children(stub_kids);
        consumer.arena.stmts.push_back(root);
        ast::Method stub;
        stub.name = builder.intern("加");
        stub.tag = kStubTag;
        stub.owner = kStubOwner;
        stub.attr = 0x80u;
        stub.ret_type = 0x80000301u;
        stub.body = static_cast<ast::StmtId>(consumer.arena.stmts.size());
        consumer.methods.push_back(stub);
        // 仅按名字的模块引用：关闭“TAG 无交集即整模块不可达”的裁剪，
        // 让真实 IDE 工程同一路径（按名填充）被覆盖。
        ast::Ref by_name;
        by_name.kind = ast::RefKind::Method;
        by_name.lib = 0xFFFEu;
        by_name.tag = 0;
        by_name.name = builder.intern("加");
        by_name.bound = 1;
        (void)builder.add_ref(by_name);

        auto imported = bind::import_modules(consumer, {module_ec}, directory);
        if (!imported.ok()) {
            status = imported.status();
        } else if (imported.value().stats.filled_declaration_methods == 0) {
            status = fail(
                "w6b_fill_by_name: 未按名填充声明桩 filled=" +
                std::to_string(
                    imported.value().stats.filled_declaration_methods) +
                " ambiguous=" +
                std::to_string(
                    imported.value().stats.ambiguous_declaration_methods) +
                " unmatched=" +
                std::to_string(
                    imported.value().stats.unmatched_declaration_stubs) +
                " modules=" +
                std::to_string(imported.value().stats.modules));
        } else {
            const ast::Method& filled = consumer.methods[0];
            if (filled.tag != kStubTag || filled.owner != kStubOwner ||
                ast::string_at(consumer, filled.name) != "加") {
                status = fail("w6b_fill_by_name: 填充后 TAG/owner/名字未保持");
            } else if ((filled.attr & 0x80u) != 0 ||
                       (filled.attr & 0x8u) != 0) {
                status = fail("w6b_fill_by_name: 声明位/公开位未清除");
            } else {
                const ast::Stmt* body = ast::stmt_at(consumer, filled.body);
                if (body == nullptr || body->kind != ast::StmtKind::Block ||
                    body->kids.count == 0) {
                    status =
                        fail("w6b_fill_by_name: 声明桩未填充模块实现体");
                }
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 合成 IDE 声明格式消费者 .e：0x0C 记录把模块方法区间指向消费者声明桩
// （attr=0x80、19B 空体）。call_stub=true 时 `_启动子程序` 直接调用该桩
// （传入 text_arg，用于模块的“写标记”方法），验证默认按名/记录区间填充后
// 真实模块实现可运行。
namespace {
struct W6bStubConsumerSpec {
    std::uint32_t stub_tag = 0;
    std::string stub_name;
    bool call_stub = false;
    std::string text_arg;
};
}  // namespace

namespace {
Status w6b_write_stub_consumer_e(const std::string& path,
                                 const W6bStubConsumerSpec& spec) {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));

    ast::StmtId call_stmt_id = 0;
    if (spec.call_stub) {
        ast::Ref callee;
        callee.tag = spec.stub_tag;
        callee.name = builder.intern(spec.stub_name);
        callee.lib = 0xFFFEu;
        callee.kind = ast::RefKind::Method;
        callee.bound = 1;
        const ast::RefId callee_id = builder.add_ref(callee);
        ast::Expr text;
        text.kind = ast::ExprKind::Literal;
        text.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Text);
        text.text = builder.intern(spec.text_arg);
        const ast::ExprId kids[] = {builder.add_expr(text)};
        // CallStmt 的实参区间直接在 stmt.kids（parse_e 同口径），不包
        // CallExpr：codegen 的语句调用路径只读 stmt.kids。
        ast::Stmt call_stmt;
        call_stmt.kind = ast::StmtKind::CallStmt;
        call_stmt.ref = callee_id;
        call_stmt.kids = builder.add_expr_children(kids);
        call_stmt_id = builder.add_stmt(call_stmt);
    }

    ast::Expr zero;
    zero.kind = ast::ExprKind::Literal;
    zero.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
    zero.value = 0;
    ast::Stmt ret;
    ret.kind = ast::StmtKind::Return;
    ret.expr_a = builder.add_expr(zero);
    const ast::StmtId ret_id = builder.add_stmt(ret);

    ast::Stmt root;
    root.kind = ast::StmtKind::Block;
    if (call_stmt_id != 0) {
        const ast::StmtId statements[] = {call_stmt_id, ret_id};
        root.kids = builder.add_stmt_children(statements);
    } else {
        const ast::StmtId statements[] = {ret_id};
        root.kids = builder.add_stmt_children(statements);
    }
    const ast::StmtId body_id = builder.add_stmt(root);

    ast::Method startup;
    startup.name = builder.intern("_启动子程序");
    startup.tag = 0x04010001u;
    startup.owner = 0x09010001u;
    startup.attr = 0;
    startup.ret_type = 0x80000301u;
    startup.body = body_id;
    startup.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
    program.methods.push_back(startup);

    ast::Method stub;
    stub.name = builder.intern(spec.stub_name);
    stub.tag = spec.stub_tag;
    stub.owner = 0x09010001u;
    stub.attr = 0x80u;
    stub.ret_type = 0;
    // 19B 声明桩在真实 IDEAST 里 body=0；writer 校验要求 Block，这里给
    // 一个空 Block（声明位 0x80 仍触发按名填充）。
    ast::Stmt empty;
    empty.kind = ast::StmtKind::Empty;
    const ast::StmtId empty_id = builder.add_stmt(empty);
    ast::Stmt stub_block;
    stub_block.kind = ast::StmtKind::Block;
    const ast::StmtId stub_kids[] = {empty_id};
    stub_block.kids = builder.add_stmt_children(stub_kids);
    stub.body = builder.add_stmt(stub_block);
    stub.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
    program.methods.push_back(stub);

    ast::Assembly assembly;
    assembly.name = builder.intern("main");
    assembly.tag = 0x09010001u;
    assembly.methods = ast::Range{0, 2};
    program.assemblies.push_back(assembly);

    writer::ContainerWriteRequest request;
    request.program = &program;
    auto written = writer::write_container(request);
    if (!written.ok()) return written.status();
    std::vector<std::uint8_t> bytes = written.take();
    // 0x0C 记录：方法区间首 TAG=声明桩 TAG、计数=1，触发默认填充判据。
    if (auto status = w6b_insert_module_record(bytes, "mod", "mod.ec",
                                               spec.stub_tag, 1);
        !status.ok()) {
        return status;
    }
    return common::write_all(path, std::span<const std::uint8_t>(bytes));
}
}  // namespace

// 默认（未设置 ECXX_MODULE_FILL）必须按 0x0C 记录区间填充消费者声明桩，
// 且填充后的模块实现可直接运行：模块“写标记”方法把标记文件写成 "ok"。
Status test_module_fill_default_on() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("module_fill_default_on: 临时目录失败");
    }
    struct ScopedEnv {
        const char* name;
        std::string saved;
        bool had = false;
        ScopedEnv(const char* key, const char* value) : name(key) {
            const char* old = std::getenv(key);
            if (old != nullptr) {
                saved = old;
                had = true;
            }
            _putenv((std::string(key) + "=" + value).c_str());
        }
        ~ScopedEnv() {
            _putenv(had ? (std::string(name) + "=" + saved).c_str()
                        : (std::string(name) + "=").c_str());
        }
    };
    // 显式清空两个开关：验证“未设置”走默认填充，而不是依赖测试环境。
    ScopedEnv fill("ECXX_MODULE_FILL", "");
    ScopedEnv fill_foreign("ECXX_MODULE_FILL_FOREIGN", "");

    const std::string module_project = common::path_join(directory, "modsrc");
    const std::string module_ec = common::path_join(directory, "mod.ec");
    Status status = w6b_write_module_project(module_project);
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", module_project, module_ec});
        if (t2e.code != 0) {
            status = fail("module_fill_default_on: 模块 t2e 失败: " +
                          t2e.err);
        }
    }
    const std::string consumer_e = common::path_join(directory, "cons.e");
    const std::string marker = common::path_join(directory, "fill_marker.txt");
    W6bStubConsumerSpec spec;
    spec.stub_tag = 0x04C60001u;
    spec.stub_name = "写标记";
    spec.call_stub = true;
    spec.text_arg = marker;
    if (status.ok()) {
        status = w6b_write_stub_consumer_e(consumer_e, spec);
    }
    const std::string exe_path = common::path_join(directory, "cons.exe");
    CliResult build;
    if (status.ok()) {
        build = run_cli({"exe", consumer_e, exe_path});
        if (build.code != 0) {
            status = fail("module_fill_default_on: exe 失败 code=" +
                          std::to_string(build.code) + " err=" + build.err);
        } else if (!exe_build_ok(build.out)) {
            status = fail("module_fill_default_on: link 失败: " + build.out);
        } else if (build.err.find("填充了 1 个") == std::string::npos) {
            status = fail("module_fill_default_on: 默认未填充声明桩: " +
                          build.err);
        } else if (build.err.find("ECL_10044") != std::string::npos) {
            status = fail("module_fill_default_on: 填充模式误报调用检查: " +
                          build.err);
        }
    }
    if (status.ok()) {
        int code = 0;
        std::string output;
        if (auto run = run_executable_capture(exe_path, code, output);
            !run.ok()) {
            status = run;
        } else if (code != 0) {
            status = fail("module_fill_default_on: 退出码 " +
                          std::to_string(code));
        } else {
            auto bytes = common::read_all(marker);
            if (!bytes.ok()) {
                status = fail("module_fill_default_on: 填充后的模块方法未执行"
                              "（标记文件缺失）: " + bytes.status().to_string());
            } else {
                const std::string text(bytes.value().begin(),
                                       bytes.value().end());
                if (text != "ok") {
                    status = fail("module_fill_default_on: 标记内容 " +
                                  w18_escape(text));
                }
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// W43：模块 `.ec` 私有库表（dp1）→ 内部模块库表。
// 消费者 `.e` 库表只有 krnln；模块方法调用 dp1 命令 4（解密数据）。
// 导入后必须登记 consumer.module_libraries，且模块体里的 Lib Ref 带
// module_lib 下标（ref.lib 仍是 0xFFFF 哨兵），codegen/链接按短名解析。
namespace {
const char* const kW43ModuleCode =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".支持库 dp1\n"
    ".程序集 mod, , 模块平坦程序集\n"
    ".子程序 取配置, 整数型, 公开\n"
    ".参数 路径, 文本型\n"
    "    解密数据 ({ }, “rocket”, 0)\n"
    "    标准输出 (, “dp1”)\n"
    "    返回 (42)\n";
}  // namespace

namespace {
Status w43_write_module_project(const std::string& directory) {
    return w13b_write_project(
        directory,
        {{"配置.config.json",
          "{\n"
          "    \"程序类型\": 1000,\n"
          "    \"名称\": \"w43mod\",\n"
          "    \"作者\": \"\",\n"
          "    \"描述\": \"W43 module private library\",\n"
          "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
          "    \"支持库\": [\"krnln\", \"dp1\"],\n"
          "    \"模块\": []\n"
          "}"},
         {"代码/mod.static.e.txt", kW43ModuleCode}});
}
}  // namespace

Status test_w43_module_private_library_bind() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w43_private_lib_bind: 临时目录失败");
    const std::string module_project =
        common::path_join(directory, "modsrc");
    const std::string module_ec = common::path_join(directory, "mod.ec");
    Status status = w43_write_module_project(module_project);
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", module_project, module_ec});
        if (t2e.code != 0) {
            status = fail("w43_private_lib_bind: 模块 t2e 失败: " + t2e.err);
        }
    }
    if (status.ok()) {
        ast::Program consumer;
        ast::AstBuilder builder(consumer.arena);
        consumer.libraries.push_back(builder.intern("krnln"));
        constexpr std::uint32_t kStubTag = 0x04C6D101u;
        constexpr std::uint32_t kStubOwner = 0x09C6D100u;
        ast::Stmt empty;
        empty.kind = ast::StmtKind::Empty;
        const ast::StmtId empty_id = builder.add_stmt(empty);
        ast::Stmt root;
        root.kind = ast::StmtKind::Block;
        const ast::StmtId stub_kids[] = {empty_id};
        root.kids = builder.add_stmt_children(stub_kids);
        const ast::StmtId root_id = builder.add_stmt(root);
        ast::Method stub;
        stub.name = builder.intern("取配置");
        stub.tag = kStubTag;
        stub.owner = kStubOwner;
        stub.attr = 0x80u;
        stub.ret_type = 0x80000301u;
        stub.body = root_id;
        consumer.methods.push_back(stub);
        // 仅按名字引用：关闭 TAG 交集裁剪，走默认按名填充路径。
        ast::Ref by_name;
        by_name.kind = ast::RefKind::Method;
        by_name.lib = 0xFFFEu;
        by_name.tag = 0;
        by_name.name = builder.intern("取配置");
        by_name.bound = 1;
        (void)builder.add_ref(by_name);

        auto imported = bind::import_modules(consumer, {module_ec}, directory);
        if (!imported.ok()) {
            status = imported.status();
        } else if (imported.value().stats.filled_declaration_methods == 0) {
            status = fail("w43_private_lib_bind: 未填充声明桩");
        } else {
            bool has_dp1 = false;
            for (const ast::StringId id : consumer.module_libraries) {
                if (ast::string_at(consumer, id) == "dp1") has_dp1 = true;
            }
            if (!has_dp1) {
                status = fail("w43_private_lib_bind: 内部模块库表缺少 dp1");
            }
            bool ref_ok = false;
            for (const ast::Ref& ref : consumer.arena.refs) {
                if (ref.kind != ast::RefKind::Lib ||
                    ref.module_lib == ast::kNoModuleLibrary) {
                    continue;
                }
                if (ast::library_name_for_ref(consumer, ref) == "dp1" &&
                    ref.tag == 4u && ref.lib == 0xFFFFu) {
                    ref_ok = true;
                }
            }
            if (!ref_ok) {
                status = fail("w43_private_lib_bind: dp1#4 未带 module_lib 映射");
            }
            // 缺库诊断：同一加载函数（load_static_libraries）对模块库与
            // 消费者库一视同仁，缺静态库必须直接报错，不得静默回退。
            auto missing = codegen::load_static_libraries(
                {"krnln", "w43_absent_lib"}, ".", "D:\\e\\static_lib",
                false);
            if (missing.ok() ||
                missing.status().to_string().find("STATIC_LIB_MISSING") ==
                    std::string::npos) {
                status = fail("w43_private_lib_bind: 缺库未报 STATIC_LIB_MISSING");
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 默认/--static 都要能链接并运行模块里的 dp1#4：dp1_static.lib 在本机
// 存在，静态模式必须通过；运行输出 "dp1" 证明模块实现真的执行。
Status test_w43_module_private_library_runtime() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w43_private_lib_runtime: 临时目录失败");
    }
    const std::string module_project =
        common::path_join(directory, "modsrc");
    const std::string module_ec = common::path_join(directory, "mod.ec");
    Status status = w43_write_module_project(module_project);
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", module_project, module_ec});
        if (t2e.code != 0) {
            status =
                fail("w43_private_lib_runtime: 模块 t2e 失败: " + t2e.err);
        }
    }
    const std::string consumer_e = common::path_join(directory, "cons.e");
    W6bStubConsumerSpec spec;
    spec.stub_tag = 0x04C6D201u;
    spec.stub_name = "取配置";
    spec.call_stub = true;
    if (status.ok()) status = w6b_write_stub_consumer_e(consumer_e, spec);
    const auto run_case = [&](bool static_mode, const char* label) -> Status {
        const std::string exe_path = common::path_join(
            directory, std::string(label) + ".exe");
        std::vector<std::string> args = {"exe"};
        if (static_mode) args.push_back("--static");
        args.push_back(consumer_e);
        args.push_back(exe_path);
        const CliResult build = run_cli(args);
        if (build.code != 0) {
            return fail(std::string(label) + ": exe 失败 code=" +
                        std::to_string(build.code) + " err=" + build.err);
        }
        if (!exe_build_ok(build.out)) {
            return fail(std::string(label) + ": link 失败: " + build.out);
        }
        int code = 0;
        std::string output;
        if (auto run = run_executable_capture(exe_path, code, output);
            !run.ok()) {
            return run;
        }
        if (code != 0 || output.find("dp1") == std::string::npos) {
            return fail(std::string(label) + ": 运行失败 code=" +
                        std::to_string(code) + " stdout=" +
                        w18_escape(output));
        }
        return {};
    };
    if (status.ok()) status = run_case(false, "w43_private_lib_dynamic");
    if (status.ok()) status = run_case(true, "w43_private_lib_static");
    remove_directory_tree(directory);
    return status;
}

// ECXX_MODULE_FILL=0 回退回归：旧行为下 0x0C 模块按 TAG 交集裁剪，
// 不填充声明桩（不出现“填充了 N 个”），但仍成功产出可运行映像。
Status test_module_fill_disabled() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("module_fill_disabled: 临时目录失败");
    struct ScopedEnv {
        const char* name;
        std::string saved;
        bool had = false;
        ScopedEnv(const char* key, const char* value) : name(key) {
            const char* old = std::getenv(key);
            if (old != nullptr) {
                saved = old;
                had = true;
            }
            _putenv((std::string(key) + "=" + value).c_str());
        }
        ~ScopedEnv() {
            _putenv(had ? (std::string(name) + "=" + saved).c_str()
                        : (std::string(name) + "=").c_str());
        }
    };
    ScopedEnv fill("ECXX_MODULE_FILL", "0");

    const std::string module_project = common::path_join(directory, "modsrc");
    const std::string module_ec = common::path_join(directory, "mod.ec");
    Status status = w6b_write_module_project(module_project);
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", module_project, module_ec});
        if (t2e.code != 0) {
            status = fail("module_fill_disabled: 模块 t2e 失败: " + t2e.err);
        }
    }
    const std::string consumer_e = common::path_join(directory, "cons.e");
    if (status.ok()) {
        W6bStubConsumerSpec spec;
        spec.stub_tag = 0x04C60001u;
        spec.stub_name = "写标记";
        spec.call_stub = false;
        status = w6b_write_stub_consumer_e(consumer_e, spec);
    }
    const std::string exe_path = common::path_join(directory, "cons.exe");
    if (status.ok()) {
        const CliResult build = run_cli({"exe", consumer_e, exe_path});
        if (build.code != 0) {
            status = fail("module_fill_disabled: exe 失败 code=" +
                          std::to_string(build.code) + " err=" + build.err);
        } else if (build.err.find("填充了") != std::string::npos) {
            status = fail("module_fill_disabled: 关闭后仍填充: " + build.err);
        } else if (build.err.find("已跳过静态合并") == std::string::npos) {
            status = fail("module_fill_disabled: 未走旧裁剪路径: " +
                          build.err);
        } else if (!common::path_exists(exe_path)) {
            status = fail("module_fill_disabled: 产物不存在");
        }
    }
    remove_directory_tree(directory);
    return status;
}


Status test_w6b_module_class() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w6b_module_class: 临时目录失败");
    const std::string module_project = common::path_join(directory, "modsrc");
    const std::string module_ec = common::path_join(directory, "mod.ec");
    Status status = w6b_write_module_project(module_project);
    if (status.ok()) {
        const CliResult t2e = run_cli(
            {"t2e", module_project, module_ec});
        if (t2e.code != 0) {
            status = fail("w6b_module_class: 模块 t2e 失败: " + t2e.err);
        }
    }
    if (status.ok()) {
        const std::string consumer_project =
            common::path_join(directory, "cons");
        status = w13b_write_project(
            consumer_project,
            {{"配置.config.json",
              "{\n"
              "    \"程序类型\": 1,\n"
              "    \"名称\": \"cons\",\n"
              "    \"作者\": \"\",\n"
              "    \"描述\": \"W6b class consumer\",\n"
              "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
              "    \"支持库\": [\"krnln\"],\n"
              "    \"模块\": [\"mod.ec\"]\n"
              "}"},
             {"代码/main.static.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 main\n"
              ".子程序 _启动子程序, 整数型\n"
              "    输出探针 ()\n"
              "    返回 (0)\n"}});
        if (status.ok()) {
            auto copied = common::read_all(module_ec);
            if (!copied.ok()) {
                status = copied.status();
            } else {
                status = common::write_all(
                    common::path_join(consumer_project, "mod.ec"),
                    std::span<const std::uint8_t>(copied.value()));
            }
        }
        const std::string consumer_e = common::path_join(directory, "cons.e");
        if (status.ok()) {
            const CliResult t2e = run_cli(
                {"t2e", consumer_project, consumer_e});
            if (t2e.code != 0) {
                status = fail("w6b_module_class: 消费工程 t2e 失败: " +
                              t2e.err);
            }
        }
        // txt 路径：模块类方法体克隆后直接编译消费工程。
        if (status.ok()) {
            status = w6b_expect_class_output(
                consumer_project,
                common::path_join(directory, "cons_txt.exe"));
        }
        // .e 路径：t2e 产物（含合并后的类程序集与方法体）再编译。
        if (status.ok()) {
            status = w6b_expect_class_output(
                consumer_e, common::path_join(directory, "cons_e.exe"));
        }
    }
    remove_directory_tree(directory);
    return status;
}

Status test_w6b_module_class_e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w6b_module_class_e: 临时目录失败");
    const std::string module_project = common::path_join(directory, "modsrc");
    const std::string module_ec = common::path_join(directory, "mod.ec");
    Status status = w6b_write_module_project(module_project);
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", module_project, module_ec});
        if (t2e.code != 0) {
            status = fail("w6b_module_class_e: 模块 t2e 失败: " + t2e.err);
        }
    }
    W6bModuleTags tags;
    if (status.ok()) status = w6b_parse_module_tags(module_ec, tags);
    if (status.ok()) {
        // IDE 格式消费者 .e：只有模块声明引用，没有内联副本。
        const std::string consumer_e =
            common::path_join(directory, "cons_explicit.e");
        status = w6b_write_consumer_e(consumer_e, tags.print_tag);
        if (status.ok()) {
            auto copied = common::read_all(module_ec);
            if (!copied.ok()) {
                status = copied.status();
            } else {
                status = common::write_all(
                    common::path_join(directory, "mod.ec"),
                    std::span<const std::uint8_t>(copied.value()));
            }
        }
        if (status.ok()) {
            status = w6b_expect_class_output(
                consumer_e, common::path_join(directory, "cons_explicit.exe"));
        }
    }
    // 消费者类型码/成员标签重映射（item 3）：类 TAG、类型 TAG、0x20000000
    // 数组位、成员 Member 映射。
    if (status.ok()) {
        ast::Program probe;
        ast::AstBuilder builder(probe.arena);
        ast::VarDecl var;
        var.tag = 0x25010001u;
        var.type = tags.class_tag;
        var.name = builder.intern("c");
        probe.vars.push_back(var);
        ast::Method method;
        method.tag = 0x04010001u;
        method.ret_type = tags.class_tag | 0x20000000u;
        method.body = 0;
        probe.methods.push_back(method);
        ast::DllDecl dll;
        dll.ret_type = tags.type_tag;
        probe.dlls.push_back(dll);
        ast::Assembly assembly;
        assembly.tag = 0x09010001u;
        assembly.base = tags.class_tag;
        probe.assemblies.push_back(assembly);
        ast::Expr member;
        member.kind = ast::ExprKind::Member;
        member.u32a = tags.class_tag;
        probe.arena.exprs.push_back(member);

        auto imported = bind::import_modules(probe, {module_ec}, directory);
        if (!imported.ok()) {
            status = imported.status();
        } else {
            if (auto remap =
                    bind::remap_module_refs(probe, imported.value());
                !remap.ok()) {
                status = remap;
            }
        }
        if (status.ok()) {
            std::uint32_t class_new = 0;
            std::uint32_t member_new = 0;
            for (const bind::ModuleTagMapping& mapping :
                 imported.value().tag_map) {
                if (mapping.old_tag == tags.class_tag &&
                    mapping.kind == ast::RefKind::Type) {
                    class_new = mapping.new_tag;
                }
                if (mapping.old_tag == tags.member_tag &&
                    mapping.kind == ast::RefKind::Member) {
                    member_new = mapping.new_tag;
                }
            }
            if (class_new == 0) {
                status = fail("w6b_module_class_e: 类 TAG 无公开 Type 映射");
            } else if (probe.vars[0].type != class_new) {
                status = fail("w6b_module_class_e: VarDecl.type 未重映射");
            } else if (probe.methods[0].ret_type !=
                       (class_new | 0x20000000u)) {
                status = fail("w6b_module_class_e: 数组位 ret_type 未重映射");
            } else if (probe.assemblies[0].base != class_new) {
                status = fail("w6b_module_class_e: Assembly.base 未重映射");
            } else if (probe.arena.exprs[0].u32a != class_new) {
                status = fail("w6b_module_class_e: Expr.u32a 未重映射");
            } else if (member_new == 0 ||
                       probe.dlls[0].ret_type == tags.type_tag) {
                status = fail("w6b_module_class_e: 成员/类型映射缺失");
            }
        }
        // 克隆后的类方法必须有真实 Block 体；ctor/dtor 保留原名。
        if (status.ok()) {
            bool ctor = false;
            bool dtor = false;
            for (const ast::Method& method : probe.methods) {
                if (method.tag <= 0x04010001u) continue;
                const std::string_view name =
                    ast::string_at(probe, method.name);
                const ast::Stmt* body = ast::stmt_at(probe, method.body);
                if (body == nullptr || body->kind != ast::StmtKind::Block) {
                    status = fail("w6b_module_class_e: 导入方法无 Block 体: " +
                                  std::string(name));
                    break;
                }
                if (name == "_初始化") ctor = true;
                if (name == "_销毁") dtor = true;
            }
            if (status.ok() && (!ctor || !dtor)) {
                status = fail("w6b_module_class_e: ctor/dtor 名字未保留");
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- W6b A5：消费者模块类型码重映射 ----------
//
// 模块公开自定义类型 `点` + 返回 `点` 的公开方法；消费者文本工程在模块
// 导入之前解析类型名（parse_txt 先于 import_modules），`.局部变量 p, 点`
// 只能落成 type=0，随后 bind 报 BIND_RECEIVER_UNKNOWN（变量未声明类型）。
// import_modules 必须按声明行补回模块公开类型 TAG，并重映射消费者自身的
// 模块类型码（结构变量/参数/返回/成员基座/数组位），否则 p.x 无法定位。

const char* const kW6bTypeRemapTypeCode =
    ".版本 2\n"
    "\n"
    ".数据类型 点, 公开\n"
    ".成员 x, 整数型\n"
    ".成员 y, 整数型\n"
    ".成员 坐标, 整数型, , \"2\"\n";

const char* const kW6bTypeRemapModuleCode =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 mod, , 模块平坦程序集\n"
    ".子程序 模块取点, 点, 公开, 返回自定义类型\n"
    ".参数 x, 整数型\n"
    ".参数 y, 整数型\n"
    ".局部变量 p, 点\n"
    "    p.x ＝ x\n"
    "    p.y ＝ y\n"
    "    p.坐标 [1] ＝ x\n"
    "    返回 (p)\n";

Status w6b_find_type_tag(const std::string& path, std::string_view wanted,
                         std::uint32_t& tag) {
    container::Container parsed;
    if (auto status = parsed.parse_file(path); !status.ok()) return status;
    std::size_t program_index = parsed.segment_count();
    for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
        if (parsed.segments()[i].type_tag == model::kProgramSegmentTypeTag) {
            program_index = i;
        }
    }
    if (program_index == parsed.segment_count()) {
        return fail("w6b_module_type_remap: 模块缺少程序段");
    }
    auto program_model =
        model::ProgramSegment::parse(parsed.data(program_index));
    if (!program_model.ok()) return program_model.status();
    const model::ModuleInfo info = model::parse_module_info(parsed);
    const model::ModuleInfoScope scope(&info);
    auto ast = codec::parse_e(program_model.value(), nullptr);
    if (!ast.ok()) return ast.status();
    for (const ast::TypeDecl& type : ast.value().types) {
        if (ast::string_at(ast.value(), type.name) != wanted) continue;
        tag = type.tag;
        return {};
    }
    return fail("w6b_module_type_remap: 模块缺少类型 " +
                std::string(wanted));
}

// 模块导入声明标记：t2e 消费者产物里，模块公开类型必须带 0x2、模块公开
// 全局必须带 0x200（IDE 据此区分模块导入与工程自身声明；黄金 test3.e
// 69/69 类型 flag=0x2、5/5 全局 flags=0x200）。工程自身声明不得被误标。
Status test_w6b_module_decl_import_flags() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w6b_module_decl_import_flags: 临时目录失败");
    }
    const std::string module_project = common::path_join(directory, "modsrc");
    const std::string module_ec = common::path_join(directory, "mod.ec");
    Status status = w6b_write_module_project(module_project);
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", module_project, module_ec});
        if (t2e.code != 0) {
            status = fail("w6b_module_decl_import_flags: 模块 t2e 失败: " +
                          t2e.err);
        }
    }
    const std::string consumer_project = common::path_join(directory, "cons");
    if (status.ok()) {
        status = w13b_write_project(
            consumer_project,
            {{"配置.config.json",
              "{\n"
              "    \"程序类型\": 1,\n"
              "    \"名称\": \"consflags\",\n"
              "    \"作者\": \"\",\n"
              "    \"描述\": \"W6b module decl import flags\",\n"
              "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
              "    \"支持库\": [\"krnln\"],\n"
              "    \"模块\": [\"mod.ec\"]\n"
              "}"},
             {"代码/main.static.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 main\n"
              ".子程序 _启动子程序, 整数型\n"
              "    返回 (0)\n"},
             {"自定义类型.e.txt",
              ".版本 2\n"
              "\n"
              ".数据类型 本地类型, 公开\n"
              ".成员 a, 整数型\n"},
             {"全局变量.e.txt",
              ".版本 2\n"
              "\n"
              ".全局变量 本地全局, 整数型, 公开\n"}});
    }
    if (status.ok()) {
        auto copied = common::read_all(module_ec);
        if (!copied.ok()) {
            status = copied.status();
        } else {
            status = common::write_all(
                common::path_join(consumer_project, "mod.ec"),
                std::span<const std::uint8_t>(copied.value()));
        }
    }
    const std::string consumer_e = common::path_join(directory, "cons.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", consumer_project, consumer_e});
        if (t2e.code != 0) {
            status = fail("w6b_module_decl_import_flags: 消费工程 t2e 失败: " +
                          t2e.err);
        }
    }
    const auto named = [](const common::json::Value& root,
                          std::string_view key,
                          std::string_view name) -> const common::json::Value* {
        const common::json::Value* array = root.find(key);
        if (array == nullptr || !array->is_array()) return nullptr;
        for (const common::json::Value& item : array->items()) {
            const common::json::Value* item_name = item.find("name");
            if (item_name != nullptr &&
                item_name->as_string() == name) {
                return &item;
            }
        }
        return nullptr;
    };
    const auto flags_of = [](const common::json::Value* item,
                             std::string_view key) -> std::uint32_t {
        if (item == nullptr) return 0;
        const common::json::Value* flags = item->find(key);
        return flags == nullptr
                   ? 0
                   : static_cast<std::uint32_t>(flags->as_int64(0));
    };
    if (status.ok()) {
        const CliResult info = run_cli({"ec-info", consumer_e, "--types",
                                        "--limit", "all", "--json"});
        if (info.code != 0) {
            status = fail("w6b_module_decl_import_flags: --types rc=" +
                          std::to_string(info.code) + " err=" + info.err);
        } else {
            auto parsed = common::json::parse(info.out);
            if (!parsed.ok()) {
                status = fail("w6b_module_decl_import_flags: --types JSON: " +
                              parsed.status().to_string());
            } else {
                const common::json::Value& root = parsed.value();
                const std::uint32_t module_flag =
                    flags_of(named(root, "types", "点"), "flag");
                if ((module_flag & 0x2u) == 0) {
                    status = fail(
                        "w6b_module_decl_import_flags: 模块类型 flag=" +
                        w12_hex(module_flag) + "（期望含 0x2）");
                } else {
                    const std::uint32_t local_flag =
                        flags_of(named(root, "types", "本地类型"), "flag");
                    if ((local_flag & 0x2u) != 0) {
                        status = fail(
                            "w6b_module_decl_import_flags: 工程类型被误标 "
                            "flag=" + w12_hex(local_flag));
                    }
                }
            }
        }
    }
    if (status.ok()) {
        const CliResult info = run_cli({"ec-info", consumer_e, "--globals",
                                        "--limit", "all", "--json"});
        if (info.code != 0) {
            status = fail("w6b_module_decl_import_flags: --globals rc=" +
                          std::to_string(info.code) + " err=" + info.err);
        } else {
            auto parsed = common::json::parse(info.out);
            if (!parsed.ok()) {
                status = fail(
                    "w6b_module_decl_import_flags: --globals JSON: " +
                    parsed.status().to_string());
            } else {
                const common::json::Value& root = parsed.value();
                const std::uint32_t module_flags =
                    flags_of(named(root, "globals", "模块全局"), "flags");
                if ((module_flags & 0x200u) == 0) {
                    status = fail(
                        "w6b_module_decl_import_flags: 模块全局 flags=" +
                        w12_hex(module_flags) + "（期望含 0x200）");
                } else {
                    const std::uint32_t local_flags =
                        flags_of(named(root, "globals", "本地全局"), "flags");
                    if ((local_flags & 0x200u) != 0) {
                        status = fail(
                            "w6b_module_decl_import_flags: 工程全局被误标 "
                            "flags=" + w12_hex(local_flags));
                    }
                }
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

Status test_w6b_module_type_remap() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w6b_module_type_remap: 临时目录失败");
    }
    const std::string module_project = common::path_join(directory, "modsrc");
    const std::string module_ec = common::path_join(directory, "mod.ec");
    Status status = w13b_write_project(
        module_project,
        {{"配置.config.json",
          "{\n"
          "    \"程序类型\": 1000,\n"
          "    \"名称\": \"mod\",\n"
          "    \"作者\": \"\",\n"
          "    \"描述\": \"A5 type remap module\",\n"
          "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
          "    \"支持库\": [\"krnln\"],\n"
          "    \"模块\": []\n"
          "}"},
         {"代码/mod.static.e.txt", kW6bTypeRemapModuleCode},
         {"自定义类型.e.txt", kW6bTypeRemapTypeCode}});
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", module_project, module_ec});
        if (t2e.code != 0) {
            status = fail("w6b_module_type_remap: 模块 t2e 失败: " + t2e.err);
        }
    }
    std::uint32_t type_tag = 0;
    if (status.ok()) {
        status = w6b_find_type_tag(module_ec, "点", type_tag);
    }
    // 消费者自身的模块类型码重映射（不依赖 remap_module_refs：txt 通路
    // 只调用 import_modules）。可变参数、数组位、结构返回、成员基座都要改指。
    if (status.ok()) {
        ast::Program probe;
        ast::AstBuilder builder(probe.arena);
        ast::VarDecl local;
        local.tag = 0x25010001u;
        local.type = type_tag;
        local.name = builder.intern("p");
        probe.vars.push_back(local);
        ast::VarDecl param;
        param.tag = 0x25010002u;
        param.type = type_tag;
        param.flags = 2u;  // 参考参数
        param.name = builder.intern("q");
        probe.vars.push_back(param);
        ast::Method method;
        method.tag = 0x04010001u;
        method.ret_type = type_tag | 0x20000000u;
        method.body = 0;
        probe.methods.push_back(method);
        ast::DllDecl dll;
        dll.ret_type = type_tag;
        probe.dlls.push_back(dll);
        ast::Assembly assembly;
        assembly.tag = 0x09010001u;
        assembly.base = type_tag;
        probe.assemblies.push_back(assembly);
        ast::Expr member;
        member.kind = ast::ExprKind::Member;
        member.u32a = type_tag;
        probe.arena.exprs.push_back(member);

        auto imported = bind::import_modules(probe, {module_ec}, directory);
        if (!imported.ok()) {
            status = imported.status();
        } else {
            std::uint32_t type_new = 0;
            for (const bind::ModuleTagMapping& mapping :
                 imported.value().tag_map) {
                if (mapping.old_tag == type_tag &&
                    mapping.kind == ast::RefKind::Type) {
                    type_new = mapping.new_tag;
                }
            }
            if (type_new == 0) {
                status = fail("w6b_module_type_remap: 类型无公开 Type 映射");
            } else if (probe.vars[0].type != type_new ||
                       probe.vars[1].type != type_new) {
                status = fail(
                    "w6b_module_type_remap: 局部/参数类型码未重映射");
            } else if (probe.methods[0].ret_type !=
                       (type_new | 0x20000000u)) {
                status = fail(
                    "w6b_module_type_remap: 结构返回数组位未重映射");
            } else if (probe.dlls[0].ret_type != type_new) {
                status = fail("w6b_module_type_remap: DLL 返回类型未重映射");
            } else if (probe.assemblies[0].base != type_new) {
                status = fail("w6b_module_type_remap: 继承基类未重映射");
            } else if (probe.arena.exprs[0].u32a != type_new) {
                status = fail("w6b_module_type_remap: 成员基座未重映射");
            }
        }
    }
    // 端到端：文本消费者 `.局部变量 p, 点`（parse_txt 解析不到模块类型）
    // 经 import_modules 回填后编译运行，输出 type:23（7+9+7，与 ECL 一致）。
    if (status.ok()) {
        const std::string consumer_project =
            common::path_join(directory, "cons");
        status = w13b_write_project(
            consumer_project,
            {{"配置.config.json",
              "{\n"
              "    \"程序类型\": 1,\n"
              "    \"名称\": \"cons\",\n"
              "    \"作者\": \"\",\n"
              "    \"描述\": \"A5 type remap consumer\",\n"
              "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
              "    \"支持库\": [\"krnln\"],\n"
              "    \"模块\": [\"mod.ec\"]\n"
              "}"},
             {"代码/main.static.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 zzmain\n"
              ".子程序 _启动子程序, 整数型\n"
              ".局部变量 p, 点\n"
              "    p ＝ 模块取点 (7, 9)\n"
              "    标准输出 (, \"type:\" ＋ 到文本 (p.x ＋ p.y ＋ "
              "p.坐标 [1]) ＋ 字符 (10))\n"
              "    返回 (0)\n"}});
        if (status.ok()) {
            auto copied = common::read_all(module_ec);
            if (!copied.ok()) {
                status = copied.status();
            } else {
                status = common::write_all(
                    common::path_join(consumer_project, "mod.ec"),
                    std::span<const std::uint8_t>(copied.value()));
            }
        }
        if (status.ok()) {
            const std::string exe_path =
                common::path_join(directory, "type_remap.exe");
            const CliResult compiled = run_cli({"exe", consumer_project,
                                               exe_path});
            if (compiled.code != 0 ||
                !exe_build_ok(compiled.out)) {
                status = fail(
                    "w6b_module_type_remap: exe 失败 code=" +
                    std::to_string(compiled.code) + " err=" + compiled.err);
            } else {
                int code = 0;
                std::string output;
                if (auto run = run_executable_capture(exe_path, code, output);
                    !run.ok()) {
                    status = run;
                } else if (code != 0 ||
                           (output != "type:23\n" &&
                            output != "type:23\r\n")) {
                    status = fail("w6b_module_type_remap: stdout " +
                                  w18_escape(output));
                }
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- W6b P2：模块窗口记录与 0x0A 事件合并 ----------
//
// 模块含 1 个窗口 + 1 个按钮 + 两个事件方法：
//   窗口对象 0x52 / 自身 0x06 / 控件 0x16 / 程序集 0x19 / 方法 0x04
// 导入后必须整体迁移到消费者 TAG 空间，事件三元组
// (window_tag, target_tag, method_tag) 同步重映射；窗口程序集 attr 改为
// 新窗口对象 TAG；事件方法（`_窗口_事件`）保留原名。
// ECL 侧实测（最小模块窗口工程）：模块 .ec 为 1 窗口 / 2 事件 /
// `_窗口1_创建完毕`、`_按钮1_被单击`；ECL 编译消费 .e 成功且只读取 .e 自身
// 窗口表（模块窗口在 IDE 写 .e 期合并，无 IDE 通道，见任务回报）。

namespace {
struct W6bWindowModule {
    std::uint32_t asm_tag = 0;       // 0x19 窗口程序集
    std::uint32_t object_tag = 0;    // 0x52 窗口对象（程序集 attr）
    std::uint32_t self_tag = 0;      // 0x06 窗口自身条目
    std::uint32_t control_tag = 0;   // 0x16 按钮
    std::uint32_t create_tag = 0;    // _窗口1_创建完毕
    std::uint32_t click_tag = 0;     // _按钮1_被单击
    std::uint32_t popup_tag = 0;     // 弹出（公开载入窗口方法，可选）
    std::vector<model::EventRecord> events;
};
}  // namespace

namespace {
Status w6b_parse_window_module(const std::string& path,
                               W6bWindowModule& out) {
    container::Container parsed;
    if (auto status = parsed.parse_file(path); !status.ok()) return status;
    std::size_t program_index = parsed.segment_count();
    std::size_t resource_index = parsed.segment_count();
    for (std::size_t i = 0; i < parsed.segment_count(); ++i) {
        if (parsed.segments()[i].type_tag == model::kProgramSegmentTypeTag) {
            program_index = i;
        }
        if (parsed.segments()[i].type_tag == model::kResourceSegmentTypeTag) {
            resource_index = i;
        }
    }
    if (program_index == parsed.segment_count() ||
        resource_index == parsed.segment_count()) {
        return fail("w6b_module_window: 模块缺少程序段/资源段");
    }
    auto program_model =
        model::ProgramSegment::parse(parsed.data(program_index));
    if (!program_model.ok()) return program_model.status();
    auto resource_model = model::ResourceSegment::parse(
        parsed.data(resource_index));
    if (!resource_model.ok()) return resource_model.status();
    const model::ModuleInfo info = model::parse_module_info(parsed);
    model::ModuleInfoScope scope(&info);
    auto ast = codec::parse_e(program_model.value(), &resource_model.value());
    if (!ast.ok()) return ast.status();
    if (resource_model.value().windows.empty() ||
        resource_model.value().window_tags.empty()) {
        return fail("w6b_module_window: 模块窗口表为空");
    }
    const model::WindowHeader& header = resource_model.value().windows[0];
    out.object_tag = resource_model.value().window_tags[0];
    out.self_tag = header.self_tag;
    if (!header.control_tags.empty()) out.control_tag = header.control_tags[0];
    for (const ast::Assembly& assembly : ast.value().assemblies) {
        if ((assembly.tag >> 24) != 0x19u) continue;
        out.asm_tag = assembly.tag;
        if (out.object_tag == 0) out.object_tag = assembly.attr;
    }
    for (const ast::Method& method : ast.value().methods) {
        const std::string_view name = ast::string_at(ast.value(), method.name);
        if (name == "_窗口1_创建完毕") out.create_tag = method.tag;
        if (name == "_按钮1_被单击") out.click_tag = method.tag;
        if (name == "弹出") out.popup_tag = method.tag;
    }
    out.events = info.events;
    if (out.asm_tag == 0 || out.object_tag == 0 || out.self_tag == 0 ||
        out.control_tag == 0 || out.create_tag == 0 || out.click_tag == 0) {
        return fail("w6b_module_window: 模块窗口 TAG/事件方法不完整");
    }
    return {};
}
}  // namespace

namespace {
const char* const kW6bMwFormJson =
    "{\n"
    "    \"备注\": \"\",\n"
    "    \"鼠标指针\": \"00000000\",\n"
    "    \"组件类型\": \"窗口\",\n"
    "    \"禁止\": false,\n"
    "    \"属性\": {},\n"
    "    \"高度\": 250,\n"
    "    \"宽度\": 380,\n"
    "    \"左边\": 50,\n"
    "    \"名称\": \"窗口1\",\n"
    "    \"标记\": \"\",\n"
    "    \"顶边\": 50,\n"
    "    \"可视\": true,\n"
    "    \"可获焦点\": false,\n"
    "    \"类名\": \"窗口程序集_窗口1\",\n"
    "    \"菜单\": [],\n"
    "    \"子控件\": [\n"
    "        {\n"
    "            \"备注\": \"\",\n"
    "            \"鼠标指针\": \"00000000\",\n"
    "            \"组件类型\": \"按钮\",\n"
    "            \"禁止\": false,\n"
    "            \"属性\": {},\n"
    "            \"高度\": 40,\n"
    "            \"宽度\": 88,\n"
    "            \"左边\": 216,\n"
    "            \"名称\": \"按钮1\",\n"
    "            \"标记\": \"\",\n"
    "            \"顶边\": 96,\n"
    "            \"可视\": true,\n"
    "            \"可获焦点\": true,\n"
    "            \"子控件\": []\n"
    "        }\n"
    "    ]\n"
    "}";
}  // namespace

namespace {
const char* const kW6bMwConfig =
    "{\n"
    "    \"程序类型\": 1000,\n"
    "    \"名称\": \"modwin\",\n"
    "    \"作者\": \"\",\n"
    "    \"描述\": \"W6b module window\",\n"
    "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
    "    \"支持库\": [\"krnln\"],\n"
    "    \"模块\": []\n"
    "}";
}  // namespace

namespace {
const char* const kW6bMwCode =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 mod\n"
    ".子程序 模块探针, 整数型, 公开\n"
    "    返回 (42)\n";
}  // namespace

namespace {
const char* const kW6bMwWindowCode =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 窗口程序集_窗口1\n"
    ".子程序 _窗口1_创建完毕\n"
    "    标准输出 (, \"mw_create\" ＋ 字符 (10))\n"
    ".子程序 _按钮1_被单击\n"
    "    标准输出 (, \"mw_click\" ＋ 字符 (10))\n"
    ".子程序 弹出, , 公开\n"
    "    _窗口1_创建完毕 ()\n";
}  // namespace

namespace {
const char* const kW6bMwConsumerConfig =
    "{\n"
    "    \"程序类型\": 1,\n"
    "    \"名称\": \"cons\",\n"
    "    \"作者\": \"\",\n"
    "    \"描述\": \"W6b module window consumer\",\n"
    "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
    "    \"支持库\": [\"krnln\"],\n"
    "    \"模块\": [\"mod.ec\"]\n"
    "}";
}  // namespace

namespace {
const char* const kW6bMwConsumerCode =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 main\n"
    ".子程序 _启动子程序, 整数型\n"
    "    标准输出 (, 到文本 (模块探针 ()) ＋ 字符 (10))\n"
    "    返回 (0)\n";
}  // namespace

// 模块 .ec → 导入探针：窗口记录/事件三元组 TAG 重映射断言。
namespace {
Status w6b_check_window_import(const std::string& module_ec,
                               const std::string& directory) {
    W6bWindowModule module;
    if (auto status = w6b_parse_window_module(module_ec, module); !status.ok()) {
        return status;
    }
    if (module.events.size() != 2) {
        return fail("w6b_module_window: 模块 0x0A 事件数 " +
                    std::to_string(module.events.size()) + "（期望 2）");
    }
    if ((module.asm_tag >> 24) != 0x19u ||
        (module.object_tag >> 24) != 0x52u ||
        (module.self_tag >> 24) != 0x06u ||
        (module.control_tag >> 24) != 0x16u) {
        return fail("w6b_module_window: 模块窗口 TAG 空间不符合预期");
    }

    ast::Program probe;
    ast::AstBuilder builder(probe.arena);
    // 消费者自身窗口：导入后必须原样保留（不得被模块 TAG 映射污染）。
    constexpr std::uint32_t kOwnAsm = 0x19010009u;
    constexpr std::uint32_t kOwnObject = 0x52010009u;
    constexpr std::uint32_t kOwnSelf = 0x06010009u;
    ast::Assembly own_assembly;
    own_assembly.name = builder.intern("窗口程序集_主窗口");
    own_assembly.tag = kOwnAsm;
    own_assembly.attr = kOwnObject;
    probe.assemblies.push_back(own_assembly);
    ast::Window own_window;
    own_window.asm_tag = kOwnAsm;
    own_window.self_tag = kOwnSelf;
    own_window.name = builder.intern("主窗口");
    probe.windows.push_back(own_window);
    // 消费者侧窗口对象引用：remap_module_refs 不得改它。
    ast::Ref own_ref;
    own_ref.kind = ast::RefKind::Window;
    own_ref.tag = kOwnSelf;
    own_ref.bound = 1;
    own_ref.name = builder.intern("主窗口");
    const ast::RefId own_ref_id = builder.add_ref(own_ref);
    (void)own_ref_id;

    auto imported = bind::import_modules(probe, {module_ec}, directory);
    if (!imported.ok()) return imported.status();
    const bind::ModuleImportResult& result = imported.value();
    if (auto status = bind::remap_module_refs(probe, result); !status.ok()) {
        return status;
    }
    if (probe.arena.refs[0].tag != kOwnSelf) {
        return fail("w6b_module_window: 消费者窗口引用被误改");
    }

    const auto mapping = [&result](std::uint32_t old_tag,
                                   ast::RefKind kind) -> std::uint32_t {
        for (const bind::ModuleTagMapping& entry : result.tag_map) {
            if (entry.old_tag == old_tag && entry.kind == kind) {
                return entry.new_tag;
            }
        }
        return 0;
    };
    const auto preserved = [&result](std::uint32_t tag) {
        return std::find(result.preserved_tags.begin(),
                         result.preserved_tags.end(),
                         tag) != result.preserved_tags.end();
    };

    if (probe.windows.size() != 2) {
        return fail("w6b_module_window: 导入后窗口数 " +
                    std::to_string(probe.windows.size()) + "（期望 2）");
    }
    const ast::Window* merged = nullptr;
    for (const ast::Window& window : probe.windows) {
        if (ast::string_at(probe, window.name) == "窗口1") merged = &window;
    }
    if (merged == nullptr) {
        return fail("w6b_module_window: 未合并模块窗口「窗口1」");
    }
    if (probe.windows[0].self_tag != kOwnSelf ||
        probe.windows[0].asm_tag != kOwnAsm) {
        return fail("w6b_module_window: 消费者窗口 TAG 被改动");
    }
    if ((merged->asm_tag >> 24) != 0x19u || merged->asm_tag == module.asm_tag) {
        return fail("w6b_module_window: 窗口程序集 TAG 未重映射");
    }
    if ((merged->self_tag >> 24) != 0x06u ||
        merged->self_tag == module.self_tag) {
        return fail("w6b_module_window: 窗口自身 TAG 未重映射");
    }
    if (merged->self_tag == kOwnSelf || merged->asm_tag == kOwnAsm) {
        return fail("w6b_module_window: 窗口 TAG 与消费者已有 TAG 冲突");
    }

    const ast::Assembly* merged_assembly = nullptr;
    for (const ast::Assembly& assembly : probe.assemblies) {
        if (assembly.tag == merged->asm_tag) merged_assembly = &assembly;
    }
    if (merged_assembly == nullptr) {
        return fail("w6b_module_window: 合并窗口缺少 0x19 程序集");
    }
    if (ast::string_at(probe, merged_assembly->name) !=
        "窗口程序集_窗口1") {
        return fail("w6b_module_window: 窗口程序集名未保留");
    }
    const std::uint32_t object_new =
        mapping(module.object_tag, ast::RefKind::Window);
    if (object_new == 0 || merged_assembly->attr != object_new) {
        return fail("w6b_module_window: 窗口对象 TAG 未重映射到程序集 attr");
    }
    if ((object_new >> 24) != 0x52u || object_new == module.object_tag) {
        return fail("w6b_module_window: 窗口对象 TAG 空间/值非法");
    }

    // 事件方法：原名 + owner=新窗口程序集 + TAG 重映射。
    const auto find_method = [&probe](std::string_view name)
        -> const ast::Method* {
        for (const ast::Method& method : probe.methods) {
            if (ast::string_at(probe, method.name) == name) return &method;
        }
        return nullptr;
    };
    const ast::Method* create = find_method("_窗口1_创建完毕");
    const ast::Method* click = find_method("_按钮1_被单击");
    if (create == nullptr || click == nullptr) {
        return fail("w6b_module_window: 事件方法未保留原名");
    }
    if (create->owner != merged->asm_tag || click->owner != merged->asm_tag) {
        return fail("w6b_module_window: 事件方法 owner 未指向新窗口程序集");
    }
    if (create->tag != mapping(module.create_tag, ast::RefKind::Method) ||
        click->tag != mapping(module.click_tag, ast::RefKind::Method)) {
        return fail("w6b_module_window: 事件方法 TAG 未重映射");
    }
    if ((create->attr & 0x8u) != 0 || (click->attr & 0x8u) != 0) {
        return fail("w6b_module_window: 模块事件方法被错误导出");
    }

    // 0x0A 事件三元组：window/target/method 全部按 tag_map 重映射。
    const std::uint32_t control_new =
        mapping(module.control_tag, ast::RefKind::Window);
    if (control_new == 0 || (control_new >> 24) != 0x16u ||
        control_new == module.control_tag) {
        return fail("w6b_module_window: 控件 TAG 未重映射");
    }
    std::size_t window_events = 0;
    std::size_t control_events = 0;
    for (const model::EventRecord& event : module.events) {
        const std::uint32_t window_tag =
            mapping(event.window_tag, ast::RefKind::Window);
        const std::uint32_t target_tag =
            mapping(event.target_tag, ast::RefKind::Window);
        const std::uint32_t method_tag =
            mapping(event.method_tag, ast::RefKind::Method);
        if (window_tag == 0 || target_tag == 0 || method_tag == 0) {
            return fail("w6b_module_window: 0x0A 事件三元组存在未映射 TAG");
        }
        if (window_tag != object_new) {
            return fail("w6b_module_window: 事件 window_tag 未指向窗口对象");
        }
        if (method_tag != create->tag && method_tag != click->tag) {
            return fail("w6b_module_window: 事件 method_tag 未指向导入方法");
        }
        if (target_tag == merged->self_tag) {
            ++window_events;
            if (method_tag != create->tag) {
                return fail("w6b_module_window: 窗口事件方法对应错误");
            }
        } else if (target_tag == control_new) {
            ++control_events;
            if (method_tag != click->tag) {
                return fail("w6b_module_window: 控件事件方法对应错误");
            }
        } else {
            return fail("w6b_module_window: 事件 target_tag 未指向窗口/控件");
        }
    }
    if (window_events != 1 || control_events != 1) {
        return fail("w6b_module_window: 导入后事件数 " +
                    std::to_string(window_events + control_events) +
                    "（期望 2）");
    }

    // bind 的 assign_tags 依赖 preserved_tags 原样保留这些 TAG。
    for (const std::uint32_t tag :
         {merged->self_tag, object_new, control_new, create->tag, click->tag}) {
        if (!preserved(tag)) {
            return fail("w6b_module_window: 合并 TAG 未进入 preserved_tags");
        }
    }
    return {};
}
}  // namespace


Status test_w6b_module_window() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w6b_module_window: 临时目录失败");
    const std::string module_project = common::path_join(directory, "modsrc");
    const std::string module_ec = common::path_join(directory, "mod.ec");
    Status status = w13b_write_project(
        module_project,
        {{"配置.config.json", kW6bMwConfig},
         {"代码/mod.static.e.txt", kW6bMwCode},
         {"代码/窗口程序集_窗口1.form.e.txt", kW6bMwWindowCode},
         {"窗口/窗口1.form.json", kW6bMwFormJson}});
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", module_project, module_ec});
        if (t2e.code != 0) {
            status = fail("w6b_module_window: 模块 t2e 失败: " + t2e.err);
        }
    }
    if (status.ok()) {
        status = w6b_check_window_import(module_ec, directory);
    }
    // 消费者：调用模块公开方法；导入后窗口记录不得影响编译/运行。
    const std::string consumer_project =
        common::path_join(directory, "cons");
    if (status.ok()) {
        status = w13b_write_project(
            consumer_project, {{"配置.config.json", kW6bMwConsumerConfig},
                               {"代码/main.static.e.txt", kW6bMwConsumerCode}});
    }
    if (status.ok()) status = w6b_copy_ec(module_ec, common::path_join(consumer_project, "mod.ec"));
    if (status.ok()) {
        status = w6b_run_project(
            consumer_project, common::path_join(directory, "cons_txt.exe"),
            "42\n", "module-window txt");
    }
    const std::string consumer_e = common::path_join(directory, "cons.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", consumer_project, consumer_e});
        if (t2e.code != 0) {
            status = fail("w6b_module_window: 消费工程 t2e 失败: " + t2e.err);
        }
    }
    if (status.ok()) {
        status = w6b_run_project(
            consumer_e, common::path_join(directory, "cons_e.exe"), "42\n",
            "module-window .e");
    }
    remove_directory_tree(directory);
    return status;
}

// W6b P2：模块 0x400 窗口/控件与 0x0A 事件落盘 + e2t/t2e 往返。
// 模块 .ec 有 1 窗口 / 1 控件 / 2 事件；消费者 .e 必须写出同样记录，
// e2t 读回 窗口/*.form.json 后再 t2e，窗口/控件计数保持稳定。
Status test_w6b_module_window_roundtrip() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w6b_module_window_roundtrip: 临时目录失败");
    }
    const std::string module_project = common::path_join(directory, "modsrc");
    const std::string module_ec = common::path_join(directory, "mod.ec");
    Status status = w13b_write_project(
        module_project,
        {{"配置.config.json", kW6bMwConfig},
         {"代码/mod.static.e.txt", kW6bMwCode},
         {"代码/窗口程序集_窗口1.form.e.txt", kW6bMwWindowCode},
         {"窗口/窗口1.form.json", kW6bMwFormJson}});
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", module_project, module_ec});
        if (t2e.code != 0) {
            status = fail("w6b_module_window_roundtrip: 模块 t2e 失败: " +
                          t2e.err);
        }
    }
    const std::string consumer_project = common::path_join(directory, "cons");
    if (status.ok()) {
        status = w13b_write_project(
            consumer_project, {{"配置.config.json", kW6bMwConsumerConfig},
                               {"代码/main.static.e.txt", kW6bMwConsumerCode}});
    }
    if (status.ok()) {
        status = w6b_copy_ec(module_ec,
                             common::path_join(consumer_project, "mod.ec"));
    }
    const std::string consumer_e = common::path_join(directory, "cons.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", consumer_project, consumer_e});
        if (t2e.code != 0) {
            status = fail("w6b_module_window_roundtrip: 消费工程 t2e 失败: " +
                          t2e.err);
        }
    }
    const auto expect_counts = [](const CliResult& windows,
                                  std::string_view label,
                                  std::string* error) {
        if (windows.code != 0) {
            *error = std::string(label) + " windows 失败: " + windows.err;
            return false;
        }
        if (windows.out.find("windows: windows=1 controls=1 menus=0") ==
            std::string::npos) {
            *error = std::string(label) + " windows 计数: " + windows.out;
            return false;
        }
        return true;
    };
    // 模块 .ec 的窗口是私有资源：windows 命令必须拒绝；内部计数用
    // `ec-info --internal` 验证作为基准。消费者 .e 必须带出同样的窗口/控件。
    if (status.ok()) {
        const CliResult refused = run_cli({"windows", module_ec});
        if (refused.code != 3 ||
            refused.err.find("EC 模块不公开窗口资源") == std::string::npos) {
            status = fail("w6b_module_window_roundtrip: 模块 windows 未拒绝: " +
                          refused.err);
        }
    }
    if (status.ok()) {
        const CliResult internal = run_cli({"ec-info", module_ec, "--internal"});
        if (internal.code != 0 ||
            internal.out.find(" windows=1 controls=1 menus=0 ") ==
                std::string::npos) {
            status = fail(
                "w6b_module_window_roundtrip: 模块内部窗口计数: " +
                internal.out);
        }
    }
    if (status.ok()) {
        std::string error;
        if (!expect_counts(run_cli({"windows", consumer_e}), "消费者",
                           &error)) {
            status = fail("w6b_module_window_roundtrip: " + error);
        }
    }
    // 0x0A 事件必须随消费者 .e 写出（模块 2 条）。
    if (status.ok()) {
        const CliResult info = run_cli({"info", consumer_e});
        if (info.code != 0 ||
            info.out.find(" events=2 ") == std::string::npos) {
            status = fail("w6b_module_window_roundtrip: 0x0A 事件未写出: " +
                          info.out);
        }
    }
    // e2t 读回模块窗口 form；再 t2e 后计数不变（往返稳定）。
    const std::string roundtrip_dir = common::path_join(directory, "roundtrip");
    if (status.ok()) {
        const CliResult e2t = run_cli({"e2t", consumer_e, roundtrip_dir});
        if (e2t.code != 0) {
            status = fail("w6b_module_window_roundtrip: e2t 失败: " + e2t.err);
        }
    }
    if (status.ok()) {
        const std::string form = common::path_join(
            common::path_join(roundtrip_dir, "窗口"), "窗口1.form.json");
        if (!common::path_exists(form)) {
            status = fail("w6b_module_window_roundtrip: e2t 未输出 " + form);
        }
    }
    const std::string roundtrip_e = common::path_join(directory, "cons2.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", roundtrip_dir, roundtrip_e});
        if (t2e.code != 0) {
            status = fail("w6b_module_window_roundtrip: 往返 t2e 失败: " +
                          t2e.err);
        }
    }
    if (status.ok()) {
        std::string error;
        if (!expect_counts(run_cli({"windows", roundtrip_e}), "往返",
                           &error)) {
            status = fail("w6b_module_window_roundtrip: " + error);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- W6b：模块窗口事件（条目扩展数据） ----------
//
// 真实模块把窗口/控件事件写在 0x400 条目的 unknown28/扩展数据里，0x0A 段
// 为空。这里用 t2e 生成一个模块，再把 0x0A 事件搬进条目事件区（模拟真实
// 模块），验证：模块导入能解析并重定位事件方法 TAG，t2e 写出等价 0x0A
// 记录，消费者运行后窗口创建/按钮单击事件可触发。


namespace {
struct W6bEventSegment {
    std::array<std::uint8_t, 100> header{};
    std::vector<std::uint8_t> data;

    std::uint32_t type() const { return w6b_read32(header.data() + 8); }
};
}  // namespace

namespace {
Status w6b_split_container(const std::string& path,
                           std::vector<W6bEventSegment>& segments) {
    auto file = common::read_all(path);
    if (!file.ok()) return file.status();
    const std::vector<std::uint8_t>& bytes = file.value();
    if (bytes.size() <
        container::kFileSignatureSize + container::kSegmentHeaderSize) {
        return fail("w6b_module_window_event: 容器过短");
    }
    std::size_t offset = container::kFileSignatureSize;
    while (offset + container::kSegmentHeaderSize <= bytes.size()) {
        W6bEventSegment segment;
        std::memcpy(segment.header.data(), bytes.data() + offset,
                    container::kSegmentHeaderSize);
        offset += container::kSegmentHeaderSize;
        const std::uint32_t length = w6b_read32(segment.header.data() + 56);
        if (length > bytes.size() - offset) {
            return fail("w6b_module_window_event: 段长度越界");
        }
        segment.data.assign(bytes.begin() + static_cast<std::ptrdiff_t>(offset),
                            bytes.begin() +
                                static_cast<std::ptrdiff_t>(offset + length));
        offset += length;
        const std::uint32_t type = segment.type();
        segments.push_back(std::move(segment));
        if (type == 0x07007319u) break;
    }
    if (segments.empty() || segments.back().type() != 0x07007319u) {
        return fail("w6b_module_window_event: 缺少末段 0x07");
    }
    return {};
}
}  // namespace

namespace {
Status w6b_join_container(std::vector<W6bEventSegment>& segments,
                          const std::string& path) {
    std::vector<std::uint8_t> output;
    output.reserve(container::kFileSignatureSize + 1024);
    output.insert(output.end(), container::kFileSignature,
                  container::kFileSignature + container::kFileSignatureSize);
    for (std::size_t i = 0; i < segments.size(); ++i) {
        W6bEventSegment& segment = segments[i];
        w6b_put32_at(segment.header, 44,
                     static_cast<std::uint32_t>(i + 1));
        w6b_put32_at(segment.header, 48, w6b_read32(segment.header.data() + 48));
        w6b_put32_at(
            segment.header, 52,
            container::segment_checksum(
                std::span<const std::uint8_t>(segment.data.data(),
                                              segment.data.size())));
        w6b_put32_at(segment.header, 56,
                     static_cast<std::uint32_t>(segment.data.size()));
        w6b_put32_at(
            segment.header, 4,
            container::segment_checksum(std::span<const std::uint8_t>(
                segment.header.data() + 8, container::kSegmentHeaderSize - 8)));
        output.insert(output.end(), segment.header.begin(),
                      segment.header.end());
        output.insert(output.end(), segment.data.begin(), segment.data.end());
    }
    return common::write_all(
        path, std::span<const std::uint8_t>(output.data(), output.size()));
}
}  // namespace

namespace {
void w6b_write_u32_at(std::vector<std::uint8_t>& data, std::size_t offset,
                      std::uint32_t value) {
    data[offset] = static_cast<std::uint8_t>(value & 0xFF);
    data[offset + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
    data[offset + 2] = static_cast<std::uint8_t>((value >> 16) & 0xFF);
    data[offset + 3] = static_cast<std::uint8_t>((value >> 24) & 0xFF);
}
}  // namespace

// 与 model::decode_control 相同的条目前缀解析：返回 unknown28 起点。
namespace {
Status w6b_entry_unknown28_offset(const std::vector<std::uint8_t>& data,
                                  std::size_t start, std::size_t end,
                                  std::size_t& offset) {
    if (start > end || end > data.size() || end - start < 26) {
        return fail("w6b_module_window_event: 条目边界非法");
    }
    std::size_t name_nul = start + 24;
    while (name_nul < end && data[name_nul] != 0) ++name_nul;
    if (name_nul == end) {
        return fail("w6b_module_window_event: 条目名称缺少 NUL");
    }
    const std::size_t fields = name_nul + 2;
    if (fields + 32 > end) {
        return fail("w6b_module_window_event: 条目字段越界");
    }
    const std::uint32_t children = w6b_read32(data.data() + fields + 28);
    const std::size_t child_table = fields + 32;
    if (children > (end - child_table) / 4) {
        return fail("w6b_module_window_event: 子控件表越界");
    }
    std::size_t marker_nul = child_table + 4 * children + 8;
    while (marker_nul < end && data[marker_nul] != 0) ++marker_nul;
    if (marker_nul == end) {
        return fail("w6b_module_window_event: 条目标记缺少 NUL");
    }
    offset = marker_nul + 1 + 8;
    if (offset + 28 > end) {
        return fail("w6b_module_window_event: unknown28 越界");
    }
    return {};
}
}  // namespace

// 把 t2e 模块的 0x0A 事件改写为真实模块形态：事件表写进窗口自身条目与
// 按钮条目的 unknown28（[0][count][0][method,event]…），并删除 0x0A 段。
namespace {
Status w6b_move_module_events_into_entry(const std::string& path) {
    std::vector<W6bEventSegment> segments;
    if (auto status = w6b_split_container(path, segments); !status.ok()) {
        return status;
    }
    W6bEventSegment* resource = nullptr;
    W6bEventSegment* program = nullptr;
    for (W6bEventSegment& segment : segments) {
        if (segment.type() == model::kResourceSegmentTypeTag) resource = &segment;
        if (segment.type() == model::kProgramSegmentTypeTag) program = &segment;
    }
    if (resource == nullptr || program == nullptr) {
        return fail("w6b_module_window_event: 模块缺少 0x400/0x300");
    }
    auto program_model = model::ProgramSegment::parse(program->data);
    if (!program_model.ok()) return program_model.status();
    auto ast = codec::parse_e(program_model.value(), nullptr);
    if (!ast.ok()) return ast.status();
    std::uint32_t create_tag = 0;
    std::uint32_t click_tag = 0;
    for (const ast::Method& method : ast.value().methods) {
        const std::string_view name = ast::string_at(ast.value(), method.name);
        if (name == "_窗口1_创建完毕") create_tag = method.tag;
        if (name == "_按钮1_被单击") click_tag = method.tag;
    }
    if (create_tag == 0 || click_tag == 0) {
        return fail("w6b_module_window_event: 模块事件方法 TAG 未找到");
    }
    auto resource_model = model::ResourceSegment::parse(resource->data);
    if (!resource_model.ok()) return resource_model.status();
    auto windows = model::WindowSet::from_resource(
        resource_model.value(), resource->data);
    if (!windows.ok()) return windows.status();
    if (windows.value().windows.size() != 1) {
        return fail("w6b_module_window_event: 模块窗口数不是 1");
    }
    const model::WindowModel& window = windows.value().windows[0];
    const model::WindowHeader& header = resource_model.value().windows[0];
    std::size_t button_index = 0;
    bool found_button = false;
    for (std::size_t i = 0; i < window.controls.size(); ++i) {
        if (window.controls[i].name == "按钮1") {
            button_index = i;
            found_button = true;
            break;
        }
    }
    if (!found_button) {
        return fail("w6b_module_window_event: 模块窗口没有按钮1");
    }
    std::vector<std::uint8_t>& data = resource->data;
    const std::size_t self_start = header.entry_offset;
    const std::size_t self_end =
        self_start + header.entry_offsets[header.record_count - 1];
    const std::size_t button_start = header.entry_offset + header.entry_offsets[button_index];
    const std::size_t button_end =
        button_index + 2 < header.record_count
            ? header.entry_offset + header.entry_offsets[button_index + 1]
            : header.entry_offset + header.entry_area_size;
    const auto write_event_table = [&data](std::size_t offset,
                                           std::uint32_t method_tag) {
        for (std::size_t i = 0; i < 28; ++i) data[offset + i] = 0;
        w6b_write_u32_at(data, offset, 0);       // 保留
        w6b_write_u32_at(data, offset + 4, 1);   // 事件数
        w6b_write_u32_at(data, offset + 8, 0);   // 未知
        w6b_write_u32_at(data, offset + 12, method_tag);
        w6b_write_u32_at(data, offset + 16, 0);  // 创建/单击事件号
    };
    std::size_t self_unknown = 0;
    std::size_t button_unknown = 0;
    if (auto status = w6b_entry_unknown28_offset(data, self_start, self_end,
                                                 self_unknown);
        !status.ok()) {
        return status;
    }
    if (auto status = w6b_entry_unknown28_offset(data, button_start, button_end,
                                                 button_unknown);
        !status.ok()) {
        return status;
    }
    write_event_table(self_unknown, create_tag);
    write_event_table(button_unknown, click_tag);
    // 删除 0x0A 事件段：模拟真实模块（绑定只在条目扩展数据里）。
    std::vector<W6bEventSegment> filtered;
    filtered.reserve(segments.size());
    for (W6bEventSegment& segment : segments) {
        if (segment.type() == 0x0A007319u) continue;
        filtered.push_back(std::move(segment));
    }
    return w6b_join_container(filtered, path);
}
}  // namespace

namespace {
Status w6b_expect_events(const std::string& path, std::size_t expected,
                         std::string_view label) {
    const CliResult info = run_cli({"info", path});
    if (info.code != 0) {
        return fail("w6b_module_window_event " + std::string(label) +
                    ": info 失败: " + info.err);
    }
    const std::string needle = " events=" + std::to_string(expected) + " ";
    if (info.out.find(needle) == std::string::npos) {
        return fail("w6b_module_window_event " + std::string(label) +
                    ": 期望 events=" + std::to_string(expected) +
                    "，实际: " + info.out);
    }
    return {};
}
}  // namespace

namespace {
struct W6bWindowList {
    DWORD pid = 0;
    std::vector<HWND> windows;
};
}  // namespace

namespace {
BOOL CALLBACK w6b_enum_process_windows(HWND hwnd, LPARAM param) {
    auto* list = reinterpret_cast<W6bWindowList*>(param);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != list->pid || !IsWindowVisible(hwnd)) return TRUE;
    char class_name[64] = {};
    GetClassNameA(hwnd, class_name, sizeof(class_name) - 1);
    if (std::strcmp(class_name, "WTWindow") != 0) return TRUE;
    list->windows.push_back(hwnd);
    return TRUE;
}
}  // namespace

// 关闭 pid 的所有 WTWindow，直到进程退出或超时。返回进程是否退出。
namespace {
bool w6b_close_process_windows(PROCESS_INFORMATION& process) {
    W6bWindowList list;
    list.pid = process.dwProcessId;
    for (int attempt = 0; attempt < 60; ++attempt) {
        if (process.hProcess != nullptr &&
            WaitForSingleObject(process.hProcess, 0) == WAIT_OBJECT_0) {
            return true;
        }
        list.windows.clear();
        EnumWindows(w6b_enum_process_windows, reinterpret_cast<LPARAM>(&list));
        for (HWND hwnd : list.windows) PostMessageA(hwnd, WM_CLOSE, 0, 0);
        Sleep(100);
    }
    return process.hProcess != nullptr &&
           WaitForSingleObject(process.hProcess, 0) == WAIT_OBJECT_0;
}
}  // namespace


// ---------- 0x0D EPK 静态 10148 / 模块库表判定 ----------


// 生成一个最小模块 .ec：调用外部() 调用 外部方法()，两者都是公开方法。
namespace {
Status epk_write_module_ec(const std::string& path) {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));

    ast::Ref callee;
    callee.tag = 0x04010002u;
    callee.name = builder.intern("外部方法");
    callee.lib = 0xFFFEu;
    callee.kind = ast::RefKind::Method;
    callee.bound = 1;
    const ast::RefId callee_id = builder.add_ref(callee);

    ast::Expr call;
    call.kind = ast::ExprKind::CallExpr;
    call.ref = callee_id;
    const ast::ExprId call_id = builder.add_expr(call);

    ast::Stmt ret_call;
    ret_call.kind = ast::StmtKind::Return;
    ret_call.expr_a = call_id;

    ast::Expr zero;
    zero.kind = ast::ExprKind::Literal;
    zero.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
    zero.value = 0;
    const ast::ExprId zero_id = builder.add_expr(zero);

    ast::Stmt ret_zero;
    ret_zero.kind = ast::StmtKind::Return;
    ret_zero.expr_a = zero_id;

    ast::StmtId caller_stmts[] = {builder.add_stmt(ret_call)};
    ast::Stmt caller_block;
    caller_block.kind = ast::StmtKind::Block;
    caller_block.kids = builder.add_stmt_children(caller_stmts);
    const ast::StmtId caller_body = builder.add_stmt(caller_block);

    ast::StmtId callee_stmts[] = {builder.add_stmt(ret_zero)};
    ast::Stmt callee_block;
    callee_block.kind = ast::StmtKind::Block;
    callee_block.kids = builder.add_stmt_children(callee_stmts);
    const ast::StmtId callee_body = builder.add_stmt(callee_block);

    ast::Method caller;
    caller.name = builder.intern("调用外部");
    caller.tag = 0x04010001u;
    caller.owner = 0x09010001u;
    caller.attr = 8u;
    caller.ret_type = 0x80000301u;
    caller.body = caller_body;
    caller.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
    program.methods.push_back(caller);

    ast::Method callee_method;
    callee_method.name = builder.intern("外部方法");
    callee_method.tag = 0x04010002u;
    callee_method.owner = 0x09010001u;
    callee_method.attr = 8u;
    callee_method.ret_type = 0x80000301u;
    callee_method.body = callee_body;
    callee_method.extra.origin =
        static_cast<std::uint8_t>(ast::Origin::FromTxt);
    program.methods.push_back(callee_method);

    ast::Assembly assembly;
    assembly.name = builder.intern("main");
    assembly.tag = 0x09010001u;
    assembly.methods = ast::Range{0, 2};
    program.assemblies.push_back(assembly);

    writer::ContainerWriteRequest request;
    request.program = &program;
    auto written = writer::write_container(request);
    if (!written.ok()) return written.status();
    const std::vector<std::uint8_t> bytes = written.take();
    return common::write_all(path, bytes);
}
}  // namespace

// 把 0x0D 改写成“第 1 个方法本地、第 2 个方法 other_tool”；malformed=true
// 时只写 4 字节（第二个方法缺少 u32），用于验证显式失败。
namespace {
Status epk_patch_0d(const std::string& path, bool malformed) {
    std::vector<W6bEventSegment> segments;
    if (auto status = w6b_split_container(path, segments); !status.ok()) {
        return status;
    }
    bool patched = false;
    for (W6bEventSegment& segment : segments) {
        if (segment.type() != 0x0D007319u) continue;
        std::vector<std::uint8_t> data;
        w6b_put32(data, 0);
        if (!malformed) {
            const std::string epk = "other_tool";
            w6b_put32(data, static_cast<std::uint32_t>(epk.size()));
            data.insert(data.end(), epk.begin(), epk.end());
        }
        segment.data = std::move(data);
        patched = true;
        break;
    }
    if (!patched) return fail("epk_patch_0d: 缺少 0x0D 段");
    return w6b_join_container(segments, path);
}
}  // namespace

// 生成带 0x0C 模块记录的消费者 .e；call_module=false 时不调用模块方法
//（用于验证“声明但不可达”的 EPK 方法不触发 10148）。
namespace {
Status epk_write_consumer_e(const std::string& path, bool call_module,
                            std::string_view module_name = "epkmod",
                            std::string_view module_file = "mod.ec") {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));

    std::vector<ast::StmtId> statements;
    if (call_module) {
        ast::Ref callee;
        callee.tag = 0x04010001u;
        callee.name = builder.intern("调用外部");
        callee.lib = 0xFFFEu;
        callee.kind = ast::RefKind::Method;
        callee.bound = 1;
        ast::Stmt call;
        call.kind = ast::StmtKind::CallStmt;
        call.ref = builder.add_ref(callee);
        statements.push_back(builder.add_stmt(call));
    }
    ast::Expr zero;
    zero.kind = ast::ExprKind::Literal;
    zero.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
    zero.value = 0;
    ast::Stmt ret;
    ret.kind = ast::StmtKind::Return;
    ret.expr_a = builder.add_expr(zero);
    statements.push_back(builder.add_stmt(ret));

    ast::Stmt root;
    root.kind = ast::StmtKind::Block;
    root.kids = builder.add_stmt_children(statements);
    const ast::StmtId body_id = builder.add_stmt(root);

    ast::Method method;
    method.name = builder.intern("_启动子程序");
    method.tag = 0x04020001u;
    method.owner = 0x09020001u;
    method.ret_type = 0x80000301u;
    method.body = body_id;
    method.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
    program.methods.push_back(method);

    ast::Assembly assembly;
    assembly.name = builder.intern("main");
    assembly.tag = 0x09020001u;
    assembly.methods = ast::Range{0, 1};
    program.assemblies.push_back(assembly);

    writer::ContainerWriteRequest request;
    request.program = &program;
    auto written = writer::write_container(request);
    if (!written.ok()) return written.status();
    std::vector<std::uint8_t> bytes = written.take();
    if (auto status =
            w6b_insert_module_record(bytes, module_name, module_file);
        !status.ok()) {
        return status;
    }
    return common::write_all(path, bytes);
}
}  // namespace


Status test_epk_static_10148() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("epk_static_10148: 临时目录失败");
    const std::string module_ec = common::path_join(directory, "mod.ec");
    const std::string consumer_e = common::path_join(directory, "consumer.e");
    const std::string out_exe = common::path_join(directory, "out.exe");
    Status status;
    do {
        if (auto s = epk_write_module_ec(module_ec); !s.ok()) {
            status = s;
            break;
        }
        if (auto s = epk_patch_0d(module_ec, false); !s.ok()) {
            status = s;
            break;
        }
        if (auto s = epk_write_consumer_e(consumer_e, true); !s.ok()) {
            status = s;
            break;
        }
        const CliResult build =
            run_cli({"exe", "--static", consumer_e, out_exe});
        if (build.code == 0) {
            status = fail("epk_static_10148: 静态编译未失败");
            break;
        }
        if (build.err.find("错误(10148)") == std::string::npos ||
            build.err.find("模块:\"mod\"") == std::string::npos ||
            build.err.find("子程序:\"调用外部\"") == std::string::npos) {
            status = fail("epk_static_10148: 缺少 ECL 同款诊断: " + build.err);
            break;
        }
        if (common::path_exists(out_exe)) {
            status = fail("epk_static_10148: 失败仍产出 exe");
            break;
        }
        // 0x0D 格式不合法必须显式失败（不能当全 0 放行）。
        if (auto s = epk_patch_0d(module_ec, true); !s.ok()) {
            status = s;
            break;
        }
        const CliResult broken =
            run_cli({"exe", "--static", consumer_e, out_exe});
        if (broken.code == 0 ||
            broken.err.find("0x0D 易包信息段格式不合法") ==
                std::string::npos) {
            status = fail("epk_static_10148: 坏 0x0D 未显式失败: " +
                          broken.err);
            break;
        }
        // 可达性：声明但从未调用的 EPK 方法不得误报 10148（并正常链接）。
        if (auto s = epk_patch_0d(module_ec, false); !s.ok()) {
            status = s;
            break;
        }
        const std::string idle_consumer =
            common::path_join(directory, "idle.e");
        if (auto s = epk_write_consumer_e(idle_consumer, false); !s.ok()) {
            status = s;
            break;
        }
        const std::string idle_exe = common::path_join(directory, "idle.exe");
        const CliResult idle =
            run_cli({"exe", "--static", idle_consumer, idle_exe});
        if (idle.code != 0 ||
            !exe_build_ok(idle.out) ||
            idle.err.find("错误(10148)") != std::string::npos) {
            status = fail("epk_static_10148: 不可达调用误报/链接失败 code=" +
                          std::to_string(idle.code) + " out=" + idle.out +
                          " err=" + idle.err);
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// ---------- 10148 直达边：消费者声明桩 → 0x0D 外部易包方法 ----------


// 生成“全部方法都是 0x0D 外部易包”的模块（两个方法，名称不同）。
namespace {
Status epk_write_module_two_epk(const std::string& path) {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    const auto add_method = [&](const char* name, std::uint32_t tag) {
        ast::Expr zero;
        zero.kind = ast::ExprKind::Literal;
        zero.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
        zero.value = 0;
        ast::Stmt ret;
        ret.kind = ast::StmtKind::Return;
        ret.expr_a = builder.add_expr(zero);
        const ast::StmtId statements[] = {builder.add_stmt(ret)};
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        block.kids = builder.add_stmt_children(statements);
        ast::Method method;
        method.name = builder.intern(name);
        method.tag = tag;
        method.owner = 0x09010001u;
        method.attr = 8u;
        method.ret_type = 0x80000301u;
        method.body = builder.add_stmt(block);
        method.extra.origin =
            static_cast<std::uint8_t>(ast::Origin::FromTxt);
        program.methods.push_back(method);
    };
    add_method("外部方法A", 0x04010001u);
    add_method("外部方法B", 0x04010002u);
    ast::Assembly assembly;
    assembly.name = builder.intern("main");
    assembly.tag = 0x09010001u;
    assembly.methods = ast::Range{0, 2};
    program.assemblies.push_back(assembly);
    writer::ContainerWriteRequest request;
    request.program = &program;
    auto written = writer::write_container(request);
    if (!written.ok()) return written.status();
    return common::write_all(path, written.take());
}
}  // namespace

// 把 0x0D 全部方法标记为 other_tool（段原为 4×方法数 全 0）。
namespace {
Status epk_patch_0d_all(const std::string& path) {
    std::vector<W6bEventSegment> segments;
    if (auto status = w6b_split_container(path, segments); !status.ok()) {
        return status;
    }
    bool patched = false;
    for (W6bEventSegment& segment : segments) {
        if (segment.type() != 0x0D007319u) continue;
        const std::string epk = "other_tool";
        const std::size_t count = segment.data.size() / 4;
        std::vector<std::uint8_t> data;
        data.reserve(count * (4 + epk.size()));
        for (std::size_t i = 0; i < count; ++i) {
            w6b_put32(data, static_cast<std::uint32_t>(epk.size()));
            data.insert(data.end(), epk.begin(), epk.end());
        }
        segment.data = std::move(data);
        patched = true;
        break;
    }
    if (!patched) return fail("epk_patch_0d_all: 缺少 0x0D 段");
    return w6b_join_container(segments, path);
}
}  // namespace

// 消费者：两个 attr=0x80 的声明桩，`_启动子程序` 直接调用两个桩。
namespace {
Status epk_write_consumer_two_stubs(const std::string& path) {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    constexpr std::uint32_t kStubOwner = 0x09C60101u;
    constexpr std::uint32_t kStubTagA = 0x04C60101u;
    constexpr std::uint32_t kStubTagB = 0x04C60102u;
    const auto make_call = [&](std::uint32_t tag, const char* name) {
        ast::Ref callee;
        callee.tag = tag;
        callee.name = builder.intern(name);
        callee.lib = 0xFFFEu;
        callee.kind = ast::RefKind::Method;
        callee.bound = 1;
        ast::Stmt call;
        call.kind = ast::StmtKind::CallStmt;
        call.ref = builder.add_ref(callee);
        return builder.add_stmt(call);
    };
    ast::Expr zero;
    zero.kind = ast::ExprKind::Literal;
    zero.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
    zero.value = 0;
    ast::Stmt ret;
    ret.kind = ast::StmtKind::Return;
    ret.expr_a = builder.add_expr(zero);
    const ast::StmtId statements[] = {
        make_call(kStubTagA, "外部方法A"),
        make_call(kStubTagB, "外部方法B"),
        builder.add_stmt(ret)};
    ast::Stmt root;
    root.kind = ast::StmtKind::Block;
    root.kids = builder.add_stmt_children(statements);
    ast::Method startup;
    startup.name = builder.intern("_启动子程序");
    startup.tag = 0x04010009u;
    startup.owner = 0x09010001u;
    startup.ret_type = 0x80000301u;
    startup.body = builder.add_stmt(root);
    startup.extra.origin =
        static_cast<std::uint8_t>(ast::Origin::FromTxt);
    program.methods.push_back(startup);
    const auto add_stub = [&](const char* name, std::uint32_t tag) {
        ast::Stmt empty;
        empty.kind = ast::StmtKind::Empty;
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        const ast::StmtId kids[] = {builder.add_stmt(empty)};
        block.kids = builder.add_stmt_children(kids);
        ast::Method stub;
        stub.name = builder.intern(name);
        stub.tag = tag;
        stub.owner = kStubOwner;
        stub.attr = 0x80u;
        stub.ret_type = 0x80000301u;
        stub.body = builder.add_stmt(block);
        stub.extra.origin =
            static_cast<std::uint8_t>(ast::Origin::FromTxt);
        program.methods.push_back(stub);
    };
    add_stub("外部方法A", kStubTagA);
    add_stub("外部方法B", kStubTagB);
    ast::Assembly main_assembly;
    main_assembly.name = builder.intern("main");
    main_assembly.tag = 0x09010001u;
    main_assembly.methods = ast::Range{0, 1};
    program.assemblies.push_back(main_assembly);
    ast::Assembly hidden;
    hidden.name = builder.intern("__HIDDEN_TEMP_MOD__");
    hidden.tag = kStubOwner;
    hidden.methods = ast::Range{1, 2};
    program.assemblies.push_back(hidden);
    writer::ContainerWriteRequest request;
    request.program = &program;
    auto written = writer::write_container(request);
    if (!written.ok()) return written.status();
    std::vector<std::uint8_t> bytes = written.take();
    // 0x0C 记录方法区间覆盖两个声明桩 TAG。
    if (auto status = w6b_insert_module_record(bytes, "epkmod2", "mod.ec",
                                               0x04C60100u, 4);
        !status.ok()) {
        return status;
    }
    return common::write_all(path, std::span<const std::uint8_t>(bytes));
}
}  // namespace


// 静态模式必须对“消费者声明桩 → 0x0D 外部易包方法”的直达边报 10148；
// 存在多条可达边时只打印第一条（ECL 口径），且不产出 exe。
Status test_epk_direct_stub_10148() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("epk_direct_stub_10148: 临时目录失败");
    }
    const std::string module_ec = common::path_join(directory, "mod.ec");
    const std::string consumer_e = common::path_join(directory, "cons.e");
    const std::string out_exe = common::path_join(directory, "out.exe");
    Status status;
    do {
        if (auto s = epk_write_module_two_epk(module_ec); !s.ok()) {
            status = s;
            break;
        }
        if (auto s = epk_patch_0d_all(module_ec); !s.ok()) {
            status = s;
            break;
        }
        if (auto s = epk_write_consumer_two_stubs(consumer_e); !s.ok()) {
            status = s;
            break;
        }
        const CliResult build =
            run_cli({"exe", "--static", consumer_e, out_exe});
        if (build.code == 0) {
            status = fail("epk_direct_stub_10148: 静态编译未失败");
            break;
        }
        std::size_t occurrences = 0;
        for (std::size_t at = build.err.find("错误(10148)");
             at != std::string::npos;
             at = build.err.find("错误(10148)", at + 1)) {
            ++occurrences;
        }
        if (occurrences != 1) {
            status = fail("epk_direct_stub_10148: 应只打印第一条，实际 " +
                          std::to_string(occurrences) + " 条: " + build.err);
            break;
        }
        if (build.err.find("模块:\"mod\"") == std::string::npos ||
            build.err.find("子程序:\"外部方法A\"") == std::string::npos) {
            status = fail("epk_direct_stub_10148: 直达边位置不正确: " +
                          build.err);
            break;
        }
        if (common::path_exists(out_exe)) {
            status = fail("epk_direct_stub_10148: 失败仍产出 exe");
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// ---------- 模块同名多候选：N == M 时按记录/声明顺序配对 ----------


// 模块：same_name 个同名方法（形参数均为 1），方法表顺序即记录顺序。
// return_values/attrs 可按方法序号覆盖返回常量/attr：
//   - 不同返回常量 → seg5 不等价（拒绝顺序配对）；
//   - attr 不含 8 → 私有同名方法（不进入导出实现 N/M 统计）。
namespace {
Status same_name_write_module_ec(const std::string& path,
                                 std::size_t same_name,
                                 const std::vector<std::uint32_t>&
                                     return_values = {},
                                 const std::vector<std::uint32_t>& attrs = {}) {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    for (std::size_t i = 0; i < same_name; ++i) {
        ast::VarDecl param;
        param.name = builder.intern("p");
        param.type = 0x80000301u;
        const std::uint32_t param_index =
            static_cast<std::uint32_t>(program.vars.size());
        program.vars.push_back(param);
        ast::Expr zero;
        zero.kind = ast::ExprKind::Literal;
        zero.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
        zero.value = i < return_values.size() ? return_values[i] : 0;
        ast::Stmt ret;
        ret.kind = ast::StmtKind::Return;
        ret.expr_a = builder.add_expr(zero);
        const ast::StmtId statements[] = {builder.add_stmt(ret)};
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        block.kids = builder.add_stmt_children(statements);
        ast::Method method;
        method.name = builder.intern("同名方法");
        method.tag = 0x04010001u + static_cast<std::uint32_t>(i);
        method.owner = 0x09010001u;
        method.attr = i < attrs.size() ? attrs[i] : 8u;
        method.ret_type = 0x80000301u;
        method.params = ast::Range{param_index, 1};
        method.body = builder.add_stmt(block);
        method.extra.origin =
            static_cast<std::uint8_t>(ast::Origin::FromTxt);
        program.methods.push_back(method);
    }
    ast::Assembly assembly;
    assembly.name = builder.intern("main");
    assembly.tag = 0x09010001u;
    assembly.methods =
        ast::Range{0, static_cast<std::uint32_t>(same_name)};
    program.assemblies.push_back(assembly);
    writer::ContainerWriteRequest request;
    request.program = &program;
    auto written = writer::write_container(request);
    if (!written.ok()) return written.status();
    return common::write_all(path, written.take());
}
}  // namespace

// 消费者：stub_count 个同名（形参数均为 1）的 attr=0x80 声明桩。
namespace {
ast::Program same_name_build_consumer(std::size_t stub_count) {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    constexpr std::uint32_t kStubOwner = 0x09C60201u;
    for (std::size_t i = 0; i < stub_count; ++i) {
        ast::VarDecl param;
        param.name = builder.intern("p");
        param.type = 0x80000301u;
        const std::uint32_t param_index =
            static_cast<std::uint32_t>(program.vars.size());
        program.vars.push_back(param);
        ast::Stmt empty;
        empty.kind = ast::StmtKind::Empty;
        ast::Stmt block;
        block.kind = ast::StmtKind::Block;
        const ast::StmtId kids[] = {builder.add_stmt(empty)};
        block.kids = builder.add_stmt_children(kids);
        ast::Method stub;
        stub.name = builder.intern("同名方法");
        stub.tag = 0x04C60201u + static_cast<std::uint32_t>(i);
        stub.owner = kStubOwner;
        stub.attr = 0x80u;
        stub.ret_type = 0x80000301u;
        stub.params = ast::Range{param_index, 1};
        stub.body = builder.add_stmt(block);
        stub.extra.origin =
            static_cast<std::uint8_t>(ast::Origin::FromTxt);
        program.methods.push_back(stub);
    }
    ast::Assembly hidden;
    hidden.name = builder.intern("__HIDDEN_TEMP_MOD__");
    hidden.tag = kStubOwner;
    hidden.methods =
        ast::Range{0, static_cast<std::uint32_t>(stub_count)};
    program.assemblies.push_back(hidden);
    return program;
}
}  // namespace


// 消费者同名桩数 N 与模块同名导出实现数 M 相等、签名一致且实现体语义
// 等价时按 0x0C 记录/声明顺序一一配对；N != M 时保留歧义告警（不配对）。
Status test_module_same_name_pairing() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("module_same_name_pairing: 临时目录失败");
    }
    Status status;
    do {
        // N == M == 2：第一桩对第一实现、第二桩对第二实现。
        const std::string module_ec = common::path_join(directory, "mod.ec");
        if (auto s = same_name_write_module_ec(module_ec, 2); !s.ok()) {
            status = s;
            break;
        }
        ast::Program consumer = same_name_build_consumer(2);
        auto imported =
            bind::import_modules(consumer, {module_ec}, directory);
        if (!imported.ok()) {
            status = imported.status();
            break;
        }
        if (imported.value().stats.filled_declaration_methods != 2 ||
            imported.value().stats.ambiguous_declaration_methods != 0) {
            status = fail(
                "module_same_name_pairing: N==M 未配对 filled=" +
                std::to_string(
                    imported.value().stats.filled_declaration_methods) +
                " ambiguous=" +
                std::to_string(
                    imported.value().stats.ambiguous_declaration_methods));
            break;
        }
        // 第一桩必须拿到第一实现（返回 0 的模块方法体；这里只校验填充）。
        bool ambiguous_warning = false;
        for (const std::string& warning : imported.value().warnings) {
            if (warning.find("同名多候选") != std::string::npos) {
                ambiguous_warning = true;
            }
        }
        if (ambiguous_warning) {
            status = fail("module_same_name_pairing: 配对后仍有歧义告警");
            break;
        }
        // N != M（消费者 2 桩、模块 1 实现）：保留歧义告警。
        const std::string module_one =
            common::path_join(directory, "mod_one.ec");
        if (auto s = same_name_write_module_ec(module_one, 1); !s.ok()) {
            status = s;
            break;
        }
        ast::Program consumer_odd = same_name_build_consumer(2);
        auto imported_odd =
            bind::import_modules(consumer_odd, {module_one}, directory);
        if (!imported_odd.ok()) {
            status = imported_odd.status();
            break;
        }
        bool odd_warning = false;
        for (const std::string& warning : imported_odd.value().warnings) {
            if (warning.find("同名多候选") != std::string::npos) {
                odd_warning = true;
            }
        }
        if (imported_odd.value().stats.ambiguous_declaration_methods == 0 ||
            !odd_warning) {
            status = fail(
                "module_same_name_pairing: N!=M 未保留歧义 ambiguous=" +
                std::to_string(imported_odd.value()
                                   .stats.ambiguous_declaration_methods));
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// 同名顺序配对的两道加固：
//   1) B100-R8 Q4：N==M 且签名一致但实现体不等价时，ECL 消费者仍 rc=1
//      接受并调用第一个实现（探针 q4_call_dup_method 运行输出 1），因此
//      继续按 0x0C/方法表顺序一一配对，不再保留空声明桩（否则调用点
//      误报 PARSE_DISGUISED_CODE）；
//   2) 私有同名方法不进入导出实现计数（3 个同名方法里 2 个 attr&8 + 2 桩
//      → 仍按顺序配对，不因私有方法把 M 抬高而退回歧义）。
Status test_module_same_name_equivalence_gate() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("module_same_name_gate: 临时目录失败");
    }
    Status status;
    do {
        // 1) 两份实现返回不同常量：seg0–seg4 相同、seg5 语义不同。
        const std::string module_diff =
            common::path_join(directory, "mod_diff.ec");
        const std::vector<std::uint32_t> values = {0, 1};
        if (auto s = same_name_write_module_ec(module_diff, 2, values);
            !s.ok()) {
            status = s;
            break;
        }
        ast::Program consumer_diff = same_name_build_consumer(2);
        auto imported_diff =
            bind::import_modules(consumer_diff, {module_diff}, directory);
        if (!imported_diff.ok()) {
            status = imported_diff.status();
            break;
        }
        if (imported_diff.value().stats.filled_declaration_methods != 2 ||
            imported_diff.value().stats.ambiguous_declaration_methods != 0) {
            status = fail(
                "module_same_name_gate: 不等价实现未按顺序配对 filled=" +
                std::to_string(imported_diff.value()
                                   .stats.filled_declaration_methods) +
                " ambiguous=" +
                std::to_string(imported_diff.value()
                                   .stats.ambiguous_declaration_methods));
            break;
        }
        for (const std::string& warning : imported_diff.value().warnings) {
            if (warning.find("同名多候选") != std::string::npos) {
                status = fail(
                    "module_same_name_gate: 不等价实现仍报同名多候选");
                break;
            }
        }
        // 2) 第 3 个同名方法 attr=0（私有）：不参与导出实现计数。
        const std::string module_export =
            common::path_join(directory, "mod_export.ec");
        const std::vector<std::uint32_t> attrs = {8u, 8u, 0u};
        if (auto s = same_name_write_module_ec(module_export, 3, {}, attrs);
            !s.ok()) {
            status = s;
            break;
        }
        ast::Program consumer_export = same_name_build_consumer(2);
        auto imported_export = bind::import_modules(
            consumer_export, {module_export}, directory);
        if (!imported_export.ok()) {
            status = imported_export.status();
            break;
        }
        if (imported_export.value().stats.filled_declaration_methods != 2 ||
            imported_export.value().stats.ambiguous_declaration_methods !=
                0) {
            status = fail(
                "module_same_name_gate: 私有同名方法混入 N/M filled=" +
                std::to_string(imported_export.value()
                                   .stats.filled_declaration_methods) +
                " ambiguous=" +
                std::to_string(imported_export.value()
                                   .stats.ambiguous_declaration_methods));
            break;
        }
        for (const std::string& warning : imported_export.value().warnings) {
            if (warning.find("同名多候选") != std::string::npos) {
                status = fail(
                    "module_same_name_gate: 导出实现配对被私有方法干扰");
                break;
            }
        }
    } while (false);
    remove_directory_tree(directory);
    return status;
}

// B100-R8 Q4：消费者导入含重复子程序（同一模块内同名同签名）的 `.ec`。
// ECL rc=1 接受，调用返回第一个实现（探针 q4_call_dup_method 输出 1）。
// ecxx 在文本通路与 `.e` 通路都必须按模块顺序取第一个；t2e 不得把调用
// 降级为无 TAG 文本行（否则 check/exe 误报 PARSE_DISGUISED_CODE）。
namespace {
const char* const kB100r8DupModuleCode =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 main\n"
    ".子程序 同名, 整数型, 公开\n"
    "    返回 (1)\n"
    ".子程序 同名, 整数型, 公开\n"
    "    返回 (2)\n"
    ".子程序 _启动子程序, 整数型\n"
    "    返回 (0)\n";

const char* const kB100r8DupConsumerCode =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".程序集 main\n"
    ".子程序 _启动子程序, 整数型\n"
    "    标准输出 (, 到文本 (同名 ()))\n"
    "    返回 (0)\n";
}  // namespace

Status test_b100r8_duplicate_module_method() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b100r8_dup_module_method: 临时目录失败");
    }
    const std::string module_project =
        common::path_join(directory, "dupsrc");
    const std::string module_ec =
        common::path_join(directory, "dupmod.ec");
    Status status = w6b_write_text_project(module_project, "dupmod", 1000,
                                           "[]", kB100r8DupModuleCode);
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", module_project, module_ec});
        if (t2e.code != 0) {
            status = fail("b100r8_dup_module_method: 模块 t2e 失败: " +
                          t2e.err);
        }
    }
    const std::string consumer_project =
        common::path_join(directory, "cons");
    if (status.ok()) {
        status = w6b_write_text_project(consumer_project, "main", 1,
                                        "[\"dupmod.ec\"]",
                                        kB100r8DupConsumerCode);
    }
    if (status.ok()) {
        status = w6b_copy_ec(module_ec,
                             common::path_join(consumer_project,
                                               "dupmod.ec"));
    }
    // 1) 文本通路：调用绑定模块顺序第一个实现 → 输出 1。
    if (status.ok()) {
        status = w6b_run_project(
            consumer_project, common::path_join(directory, "cons_txt.exe"),
            "1", "b100r8 重复模块方法 txt");
    }
    // 2) t2e → .e：调用必须编译为字节码，不得保留无 TAG 文本行。
    const std::string consumer_e = common::path_join(directory, "cons.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", consumer_project, consumer_e});
        if (t2e.code != 0) {
            status = fail("b100r8_dup_module_method: 消费 t2e 失败: " +
                          t2e.err);
        } else if (t2e.err.find("未解析语句已按文本代码行保留") !=
                   std::string::npos) {
            status = fail(
                "b100r8_dup_module_method: 同名调用被降级为文本行: " +
                t2e.err);
        }
    }
    if (status.ok()) {
        status = w6b_run_project(
            consumer_e, common::path_join(directory, "cons_e.exe"), "1",
            "b100r8 重复模块方法 .e");
    }
    remove_directory_tree(directory);
    return status;
}

// 模块方法体引用消费者已声明的支持库（短名/GUID 命中库表）时，即使
// ECXX_MODULE_FILL_FOREIGN=0 也必须按名填充声明桩（ECL 编译全部模块）。
Status test_module_library_scope() {
    struct ScopedEnv {
        const char* name;
        std::string saved;
        ScopedEnv(const char* key, const char* value) : name(key) {
            const char* old = std::getenv(key);
            if (old != nullptr) saved = old;
            _putenv((std::string(key) + "=" + value).c_str());
        }
        ~ScopedEnv() {
            _putenv((std::string(name) + "=" + saved).c_str());
        }
    };
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("module_library_scope: 临时目录失败");
    const std::string module_ec = common::path_join(directory, "libmod.ec");

    ast::Program module;
    ast::AstBuilder module_builder(module.arena);
    module.libraries.push_back(module_builder.intern("krnln"));
    module.libraries.push_back(module_builder.intern("eGrid"));
    ast::Ref lib_call;
    lib_call.kind = ast::RefKind::Lib;
    lib_call.lib = 1;  // eGrid
    lib_call.tag = 0;
    lib_call.bound = 1;
    ast::Stmt call_stmt;
    call_stmt.kind = ast::StmtKind::CallStmt;
    call_stmt.ref = module_builder.add_ref(lib_call);
    ast::Expr zero;
    zero.kind = ast::ExprKind::Literal;
    zero.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
    zero.value = 0;
    ast::Stmt ret;
    ret.kind = ast::StmtKind::Return;
    ret.expr_a = module_builder.add_expr(zero);
    ast::StmtId stmts[] = {module_builder.add_stmt(call_stmt),
                           module_builder.add_stmt(ret)};
    ast::Stmt block;
    block.kind = ast::StmtKind::Block;
    block.kids = module_builder.add_stmt_children(stmts);
    const ast::StmtId body = module_builder.add_stmt(block);
    ast::Method method;
    method.name = module_builder.intern("填表");
    method.tag = 0x04010001u;
    method.owner = 0x09010001u;
    method.attr = 8u;
    method.ret_type = 0x80000301u;
    method.body = body;
    method.extra.origin = static_cast<std::uint8_t>(ast::Origin::FromTxt);
    module.methods.push_back(method);
    ast::Assembly module_assembly;
    module_assembly.name = module_builder.intern("main");
    module_assembly.tag = 0x09010001u;
    module_assembly.methods = ast::Range{0, 1};
    module.assemblies.push_back(module_assembly);
    writer::ContainerWriteRequest request;
    request.program = &module;
    auto written = writer::write_container(request);
    if (!written.ok()) {
        remove_directory_tree(directory);
        return written.status();
    }
    const std::vector<std::uint8_t> module_bytes = written.take();
    if (auto s = common::write_all(module_ec, module_bytes); !s.ok()) {
        remove_directory_tree(directory);
        return s;
    }

    // 消费者：库表含 eGrid，声明桩 填表（attr=0x80，无实现体）。
    ast::Program consumer;
    ast::AstBuilder builder(consumer.arena);
    consumer.libraries.push_back(builder.intern("krnln"));
    consumer.libraries.push_back(builder.intern("eGrid"));
    ast::Method stub;
    stub.name = builder.intern("填表");
    stub.tag = 0x04020001u;
    stub.owner = 0x09020001u;
    stub.attr = 0x80u;
    stub.ret_type = 0x80000301u;
    consumer.methods.push_back(stub);
    ast::Assembly assembly;
    assembly.name = builder.intern("main");
    assembly.tag = 0x09020001u;
    assembly.methods = ast::Range{0, 1};
    consumer.assemblies.push_back(assembly);

    ScopedEnv fill("ECXX_MODULE_FILL", "1");
    ScopedEnv fill_foreign("ECXX_MODULE_FILL_FOREIGN", "0");
    auto imported = bind::import_modules(consumer, {module_ec}, directory);
    Status status;
    if (!imported.ok()) {
        status = fail("module_library_scope: import 失败 " +
                      imported.status().to_string());
    } else if (imported.value().stats.modules != 1) {
        status = fail("module_library_scope: modules != 1");
    } else if (imported.value().stats.filled_declaration_methods == 0) {
        status = fail("module_library_scope: 消费者已声明 eGrid 但未填充");
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- C22-5：DLL 悬空旧 TAG / 模块库表 GUID 归并 ----------

// 复用模块 DLL（消费者声明桩）时，消费者参数上的旧版本模块 0x41 类型
// 必须映射到本次合并后的模块类型；消费者已有 TypeDecl 的显式类型保留。
Status test_c22_dll_reused_param_dangling_tag() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("c22_dll_dangling: 临时目录失败");
    const std::string module_project = common::path_join(directory, "modsrc");
    const std::string module_ec = common::path_join(directory, "mod.ec");
    Status status = w13b_write_project(
        module_project,
        {{"配置.config.json",
          "{\n"
          "    \"程序类型\": 1000,\n"
          "    \"名称\": \"tagmod\",\n"
          "    \"作者\": \"\",\n"
          "    \"描述\": \"C22-5 dangling dll param\",\n"
          "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
          "    \"支持库\": [\"krnln\"],\n"
          "    \"模块\": []\n"
          "}"},
         {"代码/mod.static.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 程序集1\n"
          ".数据类型 P\n"
          ".成员 x, 长整数型\n"
          "\n"
          ".DLL命令 取P, 整数型, \"probe.dll\", \"@take_p\", 公开\n"
          ".参数 p, P\n"
          "\n"
          ".子程序 测试, 整数型, 公开\n"
          ".局部变量 q, P\n"
          "    q.x = 1\n"
          "    返回 (取P (q))\n"}});
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", module_project, module_ec});
        if (t2e.code != 0) {
            status =
                fail("c22_dll_dangling: 模块 t2e 失败: " + t2e.err);
        }
    }
    // 用真实 client 样本的旧模块类型区间（TagAllocator 不会分配该值），
    // 避免“映射后的新 TAG 恰好等于旧 TAG”导致断言歧义。
    constexpr std::uint32_t kStaleType = 0x41C61C31u;
    if (status.ok()) {
        // declare_local_type=false：参数类型是悬空旧 TAG（无 TypeDecl）；
        // true：消费者已声明该 TAG 的类型，属于“已可解析”，不得覆盖。
        const auto run_case = [&](bool declare_local_type) -> Status {
            ast::Program consumer;
            ast::AstBuilder builder(consumer.arena);
            consumer.libraries.push_back(builder.intern("krnln"));
            if (declare_local_type) {
                ast::VarDecl member;
                member.tag = 0x35E00001u;
                member.type = 0x80000301u;
                member.name = builder.intern("x");
                consumer.vars.push_back(member);
                ast::TypeDecl type;
                type.tag = kStaleType;
                type.name = builder.intern("PLocal");
                type.members = {
                    static_cast<std::uint32_t>(consumer.vars.size()) - 1,
                    1};
                consumer.types.push_back(type);
            }
            ast::VarDecl param;
            param.tag = 0x25020001u;
            param.type = kStaleType;
            param.name = builder.intern("p");
            consumer.vars.push_back(param);
            ast::DllDecl dll;
            dll.tag = 0x0A020001u;
            dll.flag = 4u;  // 导入声明桩标记
            dll.ret_type = 0x80000301u;
            dll.name = builder.intern("取P");
            dll.dll_name = builder.intern("probe.dll");
            dll.func_name = builder.intern("@take_p");
            dll.params = {
                static_cast<std::uint32_t>(consumer.vars.size()) - 1, 1};
            consumer.dlls.push_back(dll);
            auto imported = bind::import_modules(
                consumer, {bind::ModuleSpec(module_ec)}, directory);
            if (!imported.ok()) {
                return fail("c22_dll_dangling: import 失败 " +
                            imported.status().to_string());
            }
            if (consumer.dlls.size() != 1) {
                return fail("c22_dll_dangling: 模块 DLL 未复用/重复克隆");
            }
            const ast::DllDecl& reused = consumer.dlls[0];
            if (reused.params.count != 1 ||
                reused.params.begin >= consumer.vars.size()) {
                return fail("c22_dll_dangling: 复用 DLL 参数缺失");
            }
            const std::uint32_t type =
                consumer.vars[reused.params.begin].type & ~0x20000000u;
            if (declare_local_type) {
                if (type != kStaleType) {
                    return fail("c22_dll_dangling: 覆盖了已可解析的消费者"
                                "类型 tag=" + w12_hex(type));
                }
                return {};
            }
            if (type == kStaleType) {
                return fail("c22_dll_dangling: 悬空参数类型未映射");
            }
            bool declared = false;
            bool members_ok = false;
            for (const ast::TypeDecl& candidate : consumer.types) {
                if (candidate.tag != type) continue;
                declared = true;
                members_ok = candidate.members.count == 1 &&
                             candidate.members.begin < consumer.vars.size();
            }
            if (!declared) {
                return fail("c22_dll_dangling: 映射后的参数类型无 TypeDecl"
                            " tag=" + w12_hex(type));
            }
            if (!members_ok) {
                return fail("c22_dll_dangling: 补克隆类型缺少成员/成员范围");
            }
            return {};
        };
        status = run_case(false);
        if (status.ok()) status = run_case(true);
    }
    remove_directory_tree(directory);
    return status;
}

// 模块库表与消费者库表短名不同但 GUID 相同：lib_map 必须归并到消费者
// 下标，不再登记模块私有库（否则静态链接会同时拉入两个同 GUID 静态库）。
Status c22_write_guid_module(const std::string& path,
                             std::string_view shell_short_name,
                             std::string_view shell_guid) {
    ast::Program module;
    ast::AstBuilder builder(module.arena);
    module.libraries.push_back(builder.intern("krnln"));
    module.libraries.push_back(builder.intern("eGrid"));
    module.libraries.push_back(builder.intern(shell_short_name));
    ast::Ref lib_call;
    lib_call.kind = ast::RefKind::Lib;
    lib_call.lib = 2;  // shell 在模块库表的下标
    lib_call.tag = 12345;
    lib_call.bound = 1;
    ast::Stmt call_stmt;
    call_stmt.kind = ast::StmtKind::CallStmt;
    call_stmt.ref = builder.add_ref(lib_call);
    ast::Expr zero;
    zero.kind = ast::ExprKind::Literal;
    zero.lit_kind = static_cast<std::uint8_t>(ast::LitKind::Int);
    zero.value = 0;
    ast::Stmt ret;
    ret.kind = ast::StmtKind::Return;
    ret.expr_a = builder.add_expr(zero);
    ast::StmtId stmts[] = {builder.add_stmt(call_stmt), builder.add_stmt(ret)};
    ast::Stmt block;
    block.kind = ast::StmtKind::Block;
    block.kids = builder.add_stmt_children(stmts);
    const ast::StmtId body = builder.add_stmt(block);
    ast::Method method;
    method.name = builder.intern("建快捷");
    method.tag = 0x04010001u;
    method.owner = 0x09010001u;
    method.attr = 8u;
    method.ret_type = 0x80000301u;
    method.body = body;
    module.methods.push_back(method);
    ast::Assembly assembly;
    assembly.name = builder.intern("main");
    assembly.tag = 0x09010001u;
    assembly.methods = ast::Range{0, 1};
    module.assemblies.push_back(assembly);

    writer::FromTxtMeta meta;
    meta.program_type = 1000;
    meta.name = "guidmod";
    writer::SupportLibraryDescriptor krnln;
    krnln.short_name = "krnln";
    writer::SupportLibraryDescriptor grid;
    grid.short_name = "eGrid";
    writer::SupportLibraryDescriptor shell;
    shell.short_name = std::string(shell_short_name);
    shell.guid = std::string(shell_guid);
    shell.major = "3";
    shell.minor = "0";
    meta.support_libraries = {krnln, grid, shell};
    writer::ContainerWriteRequest request;
    request.program = &module;
    request.from_txt = &meta;
    request.module_ec = true;
    auto written = writer::write_container(request);
    if (!written.ok()) return written.status();
    return common::write_all(path,
                             std::span<const std::uint8_t>(written.value()));
}

Status c22_library_guid_case(std::string_view module_short,
                             std::string_view consumer_short,
                             std::string_view label) {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail(std::string(label) + ": 临时目录失败");
    constexpr const char* kShellGuid = "52F260023059454187AF826A3C07AF2A";
    const std::string module_ec = common::path_join(directory, "mod.ec");
    Status status =
        c22_write_guid_module(module_ec, module_short, kShellGuid);
    if (status.ok()) {
        ast::Program consumer;
        ast::AstBuilder builder(consumer.arena);
        consumer.libraries.push_back(builder.intern("krnln"));
        consumer.libraries.push_back(builder.intern(consumer_short));
        consumer.libraries.push_back(builder.intern("eGrid"));
        ast::SupportLibDeclaration declaration;
        declaration.index = 1;
        declaration.short_name = builder.intern(consumer_short);
        declaration.guid = builder.intern(kShellGuid);
        consumer.library_declarations.push_back(declaration);
        auto imported = bind::import_modules(
            consumer, {bind::ModuleSpec(module_ec)}, directory);
        if (!imported.ok()) {
            status = fail(std::string(label) + ": import 失败 " +
                          imported.status().to_string());
        } else {
            for (const std::string& warning : imported.value().warnings) {
                if (warning.find("消费者支持库表外的库") !=
                    std::string::npos) {
                    status = fail(std::string(label) +
                                  ": 同 GUID 库仍被判定为表外: " + warning);
                    break;
                }
            }
            if (status.ok() && !consumer.module_libraries.empty()) {
                status = fail(std::string(label) +
                              ": 同 GUID 库被重复登记到模块私有表");
            }
            if (status.ok() && consumer.libraries.size() != 3) {
                status = fail(std::string(label) +
                              ": 消费者库表被意外扩展");
            }
            // 模块 ref.lib=2（shell）必须映射到消费者下标 1。
            bool remapped = false;
            if (status.ok()) {
                for (const ast::Ref& ref : consumer.arena.refs) {
                    if (ref.tag == 12345 && ref.lib == 1) {
                        remapped = true;
                        break;
                    }
                }
                if (!remapped) {
                    status = fail(std::string(label) +
                                  ": 模块库引用未按 GUID 映射到消费者下标");
                }
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// 模块 `shell` / 消费者 `PBShell`（同 GUID）。
Status test_c22_library_guid_merge() {
    return c22_library_guid_case("shell", "PBShell",
                                 "c22_library_guid_merge");
}

// 反向：模块 `PBShell` / 消费者 `shell`（同 GUID，不同短名各归并一次）。
Status test_c22_library_guid_merge_reverse() {
    return c22_library_guid_case("PBShell", "shell",
                                 "c22_library_guid_merge_reverse");
}

Status test_w6b_module_window_event() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w6b_module_window_event: 临时目录失败");
    }
    const std::string create_marker =
        common::path_join(directory, "mw_create.txt");
    const std::string click_marker =
        common::path_join(directory, "mw_click.txt");
    const std::string module_project = common::path_join(directory, "modsrc");
    const std::string module_ec = common::path_join(directory, "mod.ec");
    const std::string module_window_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 窗口程序集_窗口1\n"
        ".子程序 _窗口1_创建完毕\n"
        "    写到文件 (\"" +
        create_marker +
        "\", 到字节集 (“c”))\n"
        ".子程序 _按钮1_被单击\n"
        "    写到文件 (\"" +
        click_marker +
        "\", 到字节集 (“b”))\n"
        ".子程序 弹出, , 公开\n"
        "    载入 (窗口1, , 假)\n";
    Status status = w13b_write_project(
        module_project,
        {{"配置.config.json", kW6bMwConfig},
         {"代码/mod.static.e.txt", kW6bMwCode},
         {"代码/窗口程序集_窗口1.form.e.txt", module_window_code},
         {"窗口/窗口1.form.json", kW6bMwFormJson}});
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", module_project, module_ec});
        if (t2e.code != 0) {
            status = fail("w6b_module_window_event: 模块 t2e 失败: " + t2e.err);
        }
    }
    // 0x0A 事件搬进条目扩展数据，并删除 0x0A 段。
    if (status.ok()) {
        status = w6b_move_module_events_into_entry(module_ec);
    }
    if (status.ok()) {
        status = w6b_expect_events(module_ec, 0, "模块 0x0A 清理");
    }
    // 消费者：仅调用模块公开的“弹出”，由它载入模块窗口。
    const std::string consumer_project = common::path_join(directory, "cons");
    const std::string consumer_config =
        "{\n"
        "    \"程序类型\": 0,\n"
        "    \"名称\": \"cons\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W6b module window event consumer\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": [\"mod.ec\"]\n"
        "}";
    const std::string consumer_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        "    弹出 ()\n"
        "    返回 (0)\n";
    if (status.ok()) {
        status = w13b_write_project(
            consumer_project,
            {{"配置.config.json", consumer_config},
             {"代码/main.static.e.txt", consumer_code}});
    }
    if (status.ok()) {
        status = w6b_copy_ec(module_ec,
                             common::path_join(consumer_project, "mod.ec"));
    }
    const std::string consumer_e = common::path_join(directory, "cons.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", consumer_project, consumer_e});
        if (t2e.code != 0) {
            status = fail("w6b_module_window_event: 消费工程 t2e 失败: " +
                          t2e.err);
        }
    }
    // 核心断言：条目扩展数据的事件被还原成 0x0A 记录并可被方法 TAG 解析。
    if (status.ok()) {
        status = w6b_expect_events(consumer_e, 2, "消费者 0x0A 事件");
    }
    if (status.ok()) {
        const CliResult objects = run_cli({"windows", "--objects", "--verbose",
                                          consumer_e});
        if (objects.code != 0) {
            status = fail("w6b_module_window_event: windows --objects 失败: " +
                          objects.err);
        } else if (objects.out.find("events=2") == std::string::npos ||
                   objects.out.find("resolved=yes") == std::string::npos) {
            status = fail("w6b_module_window_event: 事件未绑定: " + objects.out);
        }
    }
    // 编译运行：窗口创建事件 + BM_CLICK 按钮事件都写 marker。
    const std::string exe_path = common::path_join(directory, "cons.exe");
    if (status.ok()) {
        const CliResult build = run_cli({"exe", consumer_e, exe_path});
        if (build.code != 0) {
            status = fail("w6b_module_window_event: exe 失败 code=" +
                          std::to_string(build.code) + " err=" + build.err);
        } else if (build.out.find("exe: window=") == std::string::npos) {
            status = fail("w6b_module_window_event: 未发射窗口: " + build.out);
        }
    }
    if (status.ok()) {
        W24ProcessGuard guard;
        if (!w24_start_process(exe_path, guard.process)) {
            status = fail("w6b_module_window_event: CreateProcess 失败");
        } else {
            guard.hwnd = w24_find_main_window(guard.process.dwProcessId, 60,
                                              100);
            if (guard.hwnd == nullptr) {
                status = fail("w6b_module_window_event: 未找到模块窗口");
            } else if (!w24_wait_file(create_marker, 40, 100)) {
                status = fail("w6b_module_window_event: 窗口创建事件未触发");
            } else {
                const std::vector<HWND> buttons =
                    w24_child_buttons(guard.hwnd);
                if (buttons.empty()) {
                    status = fail("w6b_module_window_event: 未找到按钮控件");
                } else {
                    SendMessageA(buttons.front(), BM_CLICK, 0, 0);
                    if (!w24_wait_file(click_marker, 40, 100)) {
                        status = fail(
                            "w6b_module_window_event: 按钮单击事件未触发");
                    }
                }
            }
            if (status.ok() &&
                !w6b_close_process_windows(guard.process)) {
                status = fail("w6b_module_window_event: 关闭窗口后进程未退出");
            }
        }
    }
    // 真实模块（可选）：0x0A 为空、事件只在条目扩展数据。
    // 导入/t2e 后事件表必须被还原（不依赖图形界面）。
    const std::string real_module = "D:\\e\\ecom\\窗口滚动条.ec";
    if (status.ok() && common::path_exists(real_module)) {
        const std::string real_project =
            common::path_join(directory, "realcons");
        const std::string real_config =
            "{\n"
            "    \"程序类型\": 1,\n"
            "    \"名称\": \"realcons\",\n"
            "    \"作者\": \"\",\n"
            "    \"描述\": \"W6b real module events\",\n"
            "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
            "    \"支持库\": [\"krnln\", \"spec\"],\n"
            "    \"模块\": [\"D:/e/ecom/窗口滚动条.ec\"]\n"
            "}";
        const std::string real_code =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            "    返回 (0)\n";
        Status real_status = w13b_write_project(
            real_project,
            {{"配置.config.json", real_config},
             {"代码/main.static.e.txt", real_code}});
        const std::string real_e = common::path_join(directory, "realcons.e");
        if (real_status.ok()) {
            const CliResult t2e = run_cli({"t2e", real_project, real_e});
            if (t2e.code != 0) {
                real_status = fail(
                    "w6b_module_window_event: 真实模块 t2e 失败: " + t2e.err);
            }
        }
        // 窗口滚动条.ec 的窗口名称为空（`.ec` 内部临时窗口）：按 t2e 口径
        // 不写进消费者 `.e`（否则 IDE 工程树出现 `__ecmod*` 类、启动判定
        // 误当工程窗口）。其 0x0A 事件由编译期从 `.ec` 条目扩展数据重新
        // 导入并还原，因此这里断言产物 0 事件、check 导入期还原 2 条。
        if (real_status.ok()) {
            real_status = w6b_expect_events(real_e, 0, "真实模块无名窗口事件不写入");
        }
        if (real_status.ok()) {
            const CliResult check = run_cli({"check", real_e});
            if (check.code != 0 ||
                (check.out + check.err).find("还原 2 条事件绑定") ==
                    std::string::npos) {
                real_status = fail(
                    "w6b_module_window_event: 真实模块事件未在编译期还原: " +
                    check.out + check.err);
            }
        }
        if (status.ok() && !real_status.ok()) status = real_status;
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- W6b：直接 .e 消费者导入模块窗口 ----------
//
// IDE 格式的 `.e` 消费者只在 0x0C 记录模块声明，资源段 0x400 与 0x0A
// 都没有模块窗口/事件（t2e 消费者则把它们内联写出）。exe 通路必须在
// import_modules 之后把窗口/事件并入运行期 WindowSet + build_window_objects，
// 启动窗口选择继续复用“模块窗口段/载入目标”规则。
// 验证：直接 .e 自身 0 窗口/0 事件；编译输出窗口/控件/事件计数与模块一致；
// 运行期窗口可见、创建事件与按钮 BM_CLICK 事件均触发。
Status test_w6b_module_window_direct_e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w6b_module_window_direct_e: 临时目录失败");
    }
    const std::string create_marker =
        common::path_join(directory, "direct_create.txt");
    const std::string click_marker =
        common::path_join(directory, "direct_click.txt");
    const std::string module_project = common::path_join(directory, "modsrc");
    const std::string module_ec = common::path_join(directory, "mod.ec");
    const std::string module_window_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 窗口程序集_窗口1\n"
        ".子程序 _窗口1_创建完毕\n"
        "    写到文件 (\"" +
        create_marker +
        "\", 到字节集 (“c”))\n"
        ".子程序 _按钮1_被单击\n"
        "    写到文件 (\"" +
        click_marker +
        "\", 到字节集 (“b”))\n"
        ".子程序 弹出, , 公开\n"
        "    载入 (窗口1, , 假)\n";
    Status status = w13b_write_project(
        module_project,
        {{"配置.config.json", kW6bMwConfig},
         {"代码/mod.static.e.txt", kW6bMwCode},
         {"代码/窗口程序集_窗口1.form.e.txt", module_window_code},
         {"窗口/窗口1.form.json", kW6bMwFormJson}});
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", module_project, module_ec});
        if (t2e.code != 0) {
            status = fail("w6b_module_window_direct_e: 模块 t2e 失败: " +
                          t2e.err);
        }
    }
    W6bWindowModule module;
    if (status.ok()) status = w6b_parse_window_module(module_ec, module);
    if (status.ok() && module.popup_tag == 0) {
        status = fail("w6b_module_window_direct_e: 模块缺少公开方法「弹出」");
    }
    // 模块基准：1 窗口 / 1 控件 / 2 事件。模块私有窗口用 `--internal`
    // 读取；`windows` 命令必须拒绝。
    if (status.ok()) {
        const CliResult refused = run_cli({"windows", module_ec});
        if (refused.code != 3 ||
            refused.err.find("EC 模块不公开窗口资源") == std::string::npos) {
            status = fail("w6b_module_window_direct_e: 模块 windows 未拒绝: " +
                          refused.err);
        }
    }
    if (status.ok()) {
        const CliResult internal = run_cli({"ec-info", module_ec, "--internal"});
        if (internal.code != 0 ||
            internal.out.find(" windows=1 controls=1 menus=0 ") ==
                std::string::npos) {
            status = fail("w6b_module_window_direct_e: 模块窗口计数: " +
                          internal.out);
        }
    }
    if (status.ok()) status = w6b_expect_events(module_ec, 2, "模块");
    // 直接 .e 消费者：只有 0x0C 模块记录与对「弹出」旧 TAG 的调用，
    // 资源段无窗口、0x0A 无事件（IDE 格式）。
    const std::string consumer_e =
        common::path_join(directory, "cons_direct.e");
    if (status.ok()) {
        status = w6b_write_consumer_e(consumer_e, module.popup_tag, "弹出");
    }
    if (status.ok()) {
        status = w6b_copy_ec(module_ec, common::path_join(directory, "mod.ec"));
    }
    if (status.ok()) {
        const CliResult no_windows = run_cli({"windows", consumer_e});
        if (no_windows.code != 0 ||
            no_windows.out.find("windows: windows=0 controls=0 menus=0") ==
                std::string::npos) {
            status = fail(
                "w6b_module_window_direct_e: 直接 .e 不应内联模块窗口: " +
                no_windows.out);
        }
    }
    if (status.ok()) status = w6b_expect_events(consumer_e, 0, "直接 .e");
    // 编译：模块窗口/事件必须由导入结果补出（与模块计数一致）。
    const std::string exe_path =
        common::path_join(directory, "cons_direct.exe");
    if (status.ok()) {
        const CliResult build = run_cli({"exe", consumer_e, exe_path});
        if (build.code != 0) {
            status = fail("w6b_module_window_direct_e: exe 失败 code=" +
                          std::to_string(build.code) + " err=" + build.err);
        } else if (build.out.find("exe: window=窗口1") ==
                       std::string::npos ||
                   build.out.find("controls=1") == std::string::npos ||
                   build.out.find("events=2") == std::string::npos) {
            status = fail("w6b_module_window_direct_e: 未发射模块窗口: " +
                          build.out);
        }
    }
    // 运行期：窗口可见 → 创建事件写 marker → 按钮 BM_CLICK 写 marker → 关闭。
    if (status.ok()) {
        W24ProcessGuard guard;
        if (!w24_start_process(exe_path, guard.process)) {
            status = fail("w6b_module_window_direct_e: CreateProcess 失败");
        } else {
            guard.hwnd = w24_find_main_window(guard.process.dwProcessId, 60,
                                              100);
            if (guard.hwnd == nullptr) {
                status = fail("w6b_module_window_direct_e: 未找到模块窗口");
            } else if (!w24_wait_file(create_marker, 40, 100)) {
                status =
                    fail("w6b_module_window_direct_e: 窗口创建事件未触发");
            } else {
                const std::vector<HWND> buttons =
                    w24_child_buttons(guard.hwnd);
                if (buttons.empty()) {
                    status =
                        fail("w6b_module_window_direct_e: 未找到按钮控件");
                } else {
                    SendMessageA(buttons.front(), BM_CLICK, 0, 0);
                    if (!w24_wait_file(click_marker, 40, 100)) {
                        status = fail(
                            "w6b_module_window_direct_e: 按钮单击事件未触发");
                    }
                }
            }
            if (status.ok() && !w6b_close_process_windows(guard.process)) {
                status = fail(
                    "w6b_module_window_direct_e: 关闭窗口后进程未退出");
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- W6b：模块窗口菜单事件（菜单条目 mid_raw） ----------
//
// 真实模块的菜单事件不写在 0x0A 段，而是菜单条目 mid_raw 的首 u32：
//   mid_raw = [u32 方法 TAG][16B 0][u32 条目链接]
// （实测 D:/e/ecom/内存画板 v1.1.ec、单一窗口报关单编辑.ec、纸质委托书模块.ec、
//  批量修改单一窗口提单号(根据拼箱清单文件).ec；krnln 菜单只有「被选择」，
//  事件号恒 0）。本用例把 t2e 生成的 0x0A 菜单事件搬进 mid_raw 并删除 0x0A
//  段，验证导入后还原等价 0x0A 记录且运行期 WM_COMMAND 能触发模块菜单方法。

namespace {
Status w6b_move_menu_event_into_entry(const std::string& path) {
    std::vector<W6bEventSegment> segments;
    if (auto status = w6b_split_container(path, segments); !status.ok()) {
        return status;
    }
    W6bEventSegment* resource = nullptr;
    W6bEventSegment* program = nullptr;
    for (W6bEventSegment& segment : segments) {
        if (segment.type() == model::kResourceSegmentTypeTag) resource = &segment;
        if (segment.type() == model::kProgramSegmentTypeTag) program = &segment;
    }
    if (resource == nullptr || program == nullptr) {
        return fail("w6b_module_menu_event: 模块缺少 0x400/0x300");
    }
    auto program_model = model::ProgramSegment::parse(program->data);
    if (!program_model.ok()) return program_model.status();
    auto ast = codec::parse_e(program_model.value(), nullptr);
    if (!ast.ok()) return ast.status();
    std::uint32_t menu_method_tag = 0;
    for (const ast::Method& method : ast.value().methods) {
        if (ast::string_at(ast.value(), method.name) == "_菜单_打开_被选择") {
            menu_method_tag = method.tag;
        }
    }
    if (menu_method_tag == 0) {
        return fail("w6b_module_menu_event: 模块缺少菜单事件方法");
    }
    auto resource_model = model::ResourceSegment::parse(resource->data);
    if (!resource_model.ok()) return resource_model.status();
    auto windows = model::WindowSet::from_resource(resource_model.value(),
                                                   resource->data);
    if (!windows.ok()) return windows.status();
    const model::Menu* menu = nullptr;
    for (const model::WindowModel& window : windows.value().windows) {
        for (const model::Menu& item : window.menus) {
            if (item.name == "菜单_打开") menu = &item;
        }
    }
    if (menu == nullptr || menu->mid_raw.size() < 4) {
        return fail("w6b_module_menu_event: 未找到菜单条目或 mid_raw 过短");
    }
    // mid_offset 是条目在资源段内的绝对偏移（model::decode_menu）。
    w6b_write_u32_at(resource->data, menu->mid_offset, menu_method_tag);
    // 模拟真实模块：0x0A 段为空，事件只在菜单条目 mid_raw。
    std::vector<W6bEventSegment> filtered;
    filtered.reserve(segments.size());
    for (W6bEventSegment& segment : segments) {
        if (segment.type() == 0x0A007319u) continue;
        filtered.push_back(std::move(segment));
    }
    return w6b_join_container(filtered, path);
}
}  // namespace

// 统计 windows --objects 输出中以 0x26（菜单）为目标 TAG 的事件行。
namespace {
Status w6b_expect_menu_events(const std::string& path, std::size_t expected,
                              std::string_view label) {
    const CliResult objects =
        run_cli({"windows", "--objects", "--verbose", path});
    if (objects.code != 0) {
        return fail("w6b_module_menu_event " + std::string(label) +
                    ": windows --objects 失败: " + objects.err);
    }
    std::size_t count = 0;
    std::size_t start = 0;
    while (start < objects.out.size()) {
        std::size_t end = objects.out.find('\n', start);
        if (end == std::string::npos) end = objects.out.size();
        const std::string_view line(objects.out.data() + start, end - start);
        if (line.rfind("event\t", 0) == 0 &&
            line.find("\t0x26") != std::string_view::npos) {
            ++count;
        }
        start = end + 1;
    }
    if (count != expected) {
        return fail("w6b_module_menu_event " + std::string(label) +
                    ": 菜单事件数 " + std::to_string(count) + "（期望 " +
                    std::to_string(expected) + "）: " + objects.out);
    }
    return {};
}
}  // namespace

namespace {
const char* const kW6bMenuModuleForm =
    "{\n"
    "    \"备注\": \"\",\n"
    "    \"鼠标指针\": \"00000000\",\n"
    "    \"组件类型\": \"窗口\",\n"
    "    \"禁止\": false,\n"
    "    \"属性\": {},\n"
    "    \"高度\": 250,\n"
    "    \"宽度\": 380,\n"
    "    \"左边\": 50,\n"
    "    \"名称\": \"窗口1\",\n"
    "    \"标记\": \"\",\n"
    "    \"顶边\": 50,\n"
    "    \"可视\": true,\n"
    "    \"可获焦点\": false,\n"
    "    \"类名\": \"窗口程序集_窗口1\",\n"
    "    \"菜单\": [\n"
    "        {\"组件类型\": \"菜单\", \"禁止\": false, \"热键\": 0, "
    "\"级别\": 0, \"名称\": \"菜单_文件\", \"选中\": false, "
    "\"文本\": \"文件\", \"可视\": true},\n"
    "        {\"组件类型\": \"菜单\", \"禁止\": false, \"热键\": 0, "
    "\"级别\": 1, \"名称\": \"菜单_打开\", \"选中\": false, "
    "\"文本\": \"打开\", \"可视\": true}\n"
    "    ],\n"
    "    \"子控件\": []\n"
    "}";
}  // namespace


Status test_w6b_module_menu_event() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w6b_module_menu_event: 临时目录失败");
    }
    const std::string menu_marker =
        common::path_join(directory, "mm_menu.txt");
    const std::string module_project = common::path_join(directory, "modsrc");
    const std::string module_ec = common::path_join(directory, "mod.ec");
    const std::string module_window_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 窗口程序集_窗口1\n"
        ".子程序 _窗口1_创建完毕\n"
        "    标准输出 (, \"mm_create\" ＋ 字符 (10))\n"
        ".子程序 _菜单_打开_被选择\n"
        "    写到文件 (\"" +
        menu_marker +
        "\", 到字节集 (“m”))\n"
        ".子程序 弹出, , 公开\n"
        "    载入 (窗口1, , 假)\n";
    Status status = w13b_write_project(
        module_project,
        {{"配置.config.json", kW6bMwConfig},
         {"代码/mod.static.e.txt", kW6bMwCode},
         {"代码/窗口程序集_窗口1.form.e.txt", module_window_code},
         {"窗口/窗口1.form.json", kW6bMenuModuleForm}});
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", module_project, module_ec});
        if (t2e.code != 0) {
            status = fail("w6b_module_menu_event: 模块 t2e 失败: " + t2e.err);
        }
    }
    if (status.ok()) status = w6b_move_menu_event_into_entry(module_ec);
    if (status.ok()) status = w6b_expect_events(module_ec, 0, "模块 0x0A 清理");
    // 消费者：只调用模块公开的“弹出”，由它载入模块窗口。
    const std::string consumer_project = common::path_join(directory, "cons");
    const std::string consumer_config =
        "{\n"
        "    \"程序类型\": 0,\n"
        "    \"名称\": \"cons\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W6b module menu consumer\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": [\"mod.ec\"]\n"
        "}";
    const std::string consumer_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main\n"
        ".子程序 _启动子程序, 整数型\n"
        "    弹出 ()\n"
        "    返回 (0)\n";
    if (status.ok()) {
        status = w13b_write_project(
            consumer_project,
            {{"配置.config.json", consumer_config},
             {"代码/main.static.e.txt", consumer_code}});
    }
    if (status.ok()) {
        status = w6b_copy_ec(module_ec,
                             common::path_join(consumer_project, "mod.ec"));
    }
    const std::string consumer_e = common::path_join(directory, "cons.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", consumer_project, consumer_e});
        if (t2e.code != 0) {
            status = fail("w6b_module_menu_event: 消费工程 t2e 失败: " +
                          t2e.err);
        }
    }
    // 核心断言：菜单条目 mid_raw 的事件方法 TAG 被还原成 0x0A 记录。
    if (status.ok()) status = w6b_expect_events(consumer_e, 1, "消费者事件");
    if (status.ok()) status = w6b_expect_menu_events(consumer_e, 1, "消费者");
    const std::string exe_path = common::path_join(directory, "cons.exe");
    if (status.ok()) {
        const CliResult build = run_cli({"exe", consumer_e, exe_path});
        if (build.code != 0) {
            status = fail("w6b_module_menu_event: exe 失败 code=" +
                          std::to_string(build.code) + " err=" + build.err);
        } else if (build.out.find("exe: window=") == std::string::npos) {
            status = fail("w6b_module_menu_event: 未发射窗口: " + build.out);
        }
    }
    if (status.ok()) {
        W24ProcessGuard guard;
        if (!w24_start_process(exe_path, guard.process)) {
            status = fail("w6b_module_menu_event: CreateProcess 失败");
        } else {
            guard.hwnd = w24_find_main_window(guard.process.dwProcessId, 60,
                                              100);
            if (guard.hwnd == nullptr) {
                status = fail("w6b_module_menu_event: 未找到模块窗口");
            } else if (!w24_click_first_menu(guard.hwnd)) {
                status = fail("w6b_module_menu_event: 窗口没有可点击菜单项");
            } else if (!w24_wait_file(menu_marker, 40, 100)) {
                status = fail(
                    "w6b_module_menu_event: WM_COMMAND 未触发模块菜单方法");
            }
        }
    }
    // 真实模块对照（可选）：0x0A 为空、菜单事件只在条目 mid_raw。
    const std::string real_module = "D:\\e\\ecom\\内存画板 v1.1.ec";
    if (status.ok() && common::path_exists(real_module)) {
        const std::string real_project =
            common::path_join(directory, "realcons");
        const std::string real_config =
            "{\n"
            "    \"程序类型\": 1,\n"
            "    \"名称\": \"realcons\",\n"
            "    \"作者\": \"\",\n"
            "    \"描述\": \"W6b real module menu events\",\n"
            "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
            "    \"支持库\": [\"krnln\"],\n"
            "    \"模块\": [\"D:/e/ecom/内存画板 v1.1.ec\"]\n"
            "}";
        const std::string real_code =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main\n"
            ".子程序 _启动子程序, 整数型\n"
            "    返回 (0)\n";
        Status real_status = w13b_write_project(
            real_project,
            {{"配置.config.json", real_config},
             {"代码/main.static.e.txt", real_code}});
        const std::string real_e = common::path_join(directory, "realcons.e");
        if (real_status.ok()) {
            const CliResult t2e = run_cli({"t2e", real_project, real_e});
            if (t2e.code != 0) {
                real_status = fail(
                    "w6b_module_menu_event: 真实模块 t2e 失败: " + t2e.err);
            }
        }
        // 该模块窗口名称为空（`.ec` 内部临时窗口）：按 t2e 口径不写进
        // 消费者 `.e`，因此产物 0 条菜单事件；编译期从 `.ec` 重新导入时
        // 连同菜单事件一起还原（1 个按钮 + 4 个菜单「被选择」等共 10 条）。
        if (real_status.ok()) {
            real_status = w6b_expect_menu_events(real_e, 0, "真实模块无名窗口");
        }
        if (real_status.ok()) {
            const CliResult check = run_cli({"check", real_e});
            if (check.code != 0 ||
                (check.out + check.err).find("还原 10 条事件绑定") ==
                    std::string::npos) {
                real_status = fail(
                    "w6b_module_menu_event: 真实模块菜单事件未在编译期还原: " +
                    check.out + check.err);
            }
        }
        if (status.ok() && !real_status.ok()) status = real_status;
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- W6b：模块窗口事件全链路（自身/控件/菜单 + 直接 .e） ----------
//
// 模块窗口同时带窗口自身事件（创建完毕/将被销毁）、按钮事件和菜单事件，
// 覆盖此前直连只验证创建/按钮的缺口：直接 `.e` 消费者与 t2e 消费者都必须
// 由 import_modules 还原四条 0x0A 事件，并在运行期全部触发。

namespace {
struct W6bAllProbe {
    bool window = false;
    bool create = false;
    bool click = false;
    bool menu = false;
    bool destroy = false;
    bool exited = false;
};
}  // namespace

namespace {
Status w6b_run_all_events_probe(const std::string& exe_path,
                                const std::string& markers,
                                W6bAllProbe& out) {
    const std::string create_marker = common::path_join(markers, "create.txt");
    const std::string click_marker = common::path_join(markers, "click.txt");
    const std::string menu_marker = common::path_join(markers, "menu.txt");
    const std::string destroy_marker = common::path_join(markers, "destroy.txt");
    W24ProcessGuard guard;
    if (!w24_start_process(exe_path, guard.process)) {
        return fail("w6b_module_window_events_all: CreateProcess 失败: " +
                    exe_path);
    }
    guard.hwnd = w24_find_main_window(guard.process.dwProcessId, 60, 100);
    if (guard.hwnd == nullptr) {
        return fail("w6b_module_window_events_all: 未找到模块窗口");
    }
    out.window = true;
    out.create = w24_wait_file(create_marker, 40, 100);
    if (!out.create) {
        return fail("w6b_module_window_events_all: 创建事件未触发");
    }
    const std::vector<HWND> buttons = w24_child_buttons(guard.hwnd);
    if (buttons.empty()) {
        return fail("w6b_module_window_events_all: 未找到按钮控件");
    }
    SendMessageA(buttons.front(), BM_CLICK, 0, 0);
    out.click = w24_wait_file(click_marker, 40, 100);
    if (!out.click) {
        return fail("w6b_module_window_events_all: 按钮单击事件未触发");
    }
    if (!w24_click_first_menu(guard.hwnd)) {
        return fail("w6b_module_window_events_all: 窗口没有可点击菜单项");
    }
    out.menu = w24_wait_file(menu_marker, 40, 100);
    if (!out.menu) {
        return fail("w6b_module_window_events_all: 菜单被选择事件未触发");
    }
    PostMessageA(guard.hwnd, WM_CLOSE, 0, 0);
    out.destroy = w24_wait_file(destroy_marker, 50, 100);
    if (!out.destroy) {
        return fail("w6b_module_window_events_all: 将被销毁事件未触发");
    }
    // 非模态窗口关闭后 krnln 可能还有隐藏窗口/消息循环，单次 WM_CLOSE 不保证
    // 进程退出；沿用 W6b 现有的轮询关闭（只关 WTWindow，超时由 guard 强杀）。
    out.exited = w6b_close_process_windows(guard.process);
    if (!out.exited) {
        return fail("w6b_module_window_events_all: 关闭窗口后进程未退出");
    }
    return {};
}
}  // namespace

namespace {
const char* const kW6bAllForm =
    "{\n"
    "    \"备注\": \"\",\n"
    "    \"鼠标指针\": \"00000000\",\n"
    "    \"组件类型\": \"窗口\",\n"
    "    \"禁止\": false,\n"
    "    \"属性\": {},\n"
    "    \"高度\": 250,\n"
    "    \"宽度\": 380,\n"
    "    \"左边\": 50,\n"
    "    \"名称\": \"窗口1\",\n"
    "    \"标记\": \"\",\n"
    "    \"顶边\": 50,\n"
    "    \"可视\": true,\n"
    "    \"可获焦点\": false,\n"
    "    \"类名\": \"窗口程序集_窗口1\",\n"
    "    \"菜单\": [\n"
    "        {\"组件类型\": \"菜单\", \"禁止\": false, \"热键\": 0, "
    "\"级别\": 0, \"名称\": \"菜单_文件\", \"选中\": false, "
    "\"文本\": \"文件\", \"可视\": true},\n"
    "        {\"组件类型\": \"菜单\", \"禁止\": false, \"热键\": 0, "
    "\"级别\": 1, \"名称\": \"菜单_打开\", \"选中\": false, "
    "\"文本\": \"打开\", \"可视\": true}\n"
    "    ],\n"
    "    \"子控件\": [\n"
    "        {\n"
    "            \"备注\": \"\",\n"
    "            \"鼠标指针\": \"00000000\",\n"
    "            \"组件类型\": \"按钮\",\n"
    "            \"禁止\": false,\n"
    "            \"属性\": {},\n"
    "            \"高度\": 40,\n"
    "            \"宽度\": 88,\n"
    "            \"左边\": 216,\n"
    "            \"名称\": \"按钮1\",\n"
    "            \"标记\": \"\",\n"
    "            \"顶边\": 96,\n"
    "            \"可视\": true,\n"
    "            \"可获焦点\": true,\n"
    "            \"子控件\": []\n"
    "        }\n"
    "    ]\n"
    "}";
}  // namespace


Status test_w6b_module_window_events_all() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w6b_module_window_events_all: 临时目录失败");
    }
    const std::string t2e_markers = common::path_join(directory, "t2e_m");
    const std::string direct_markers =
        common::path_join(directory, "direct_m");
    const std::string module_project = common::path_join(directory, "modsrc");
    const std::string module_ec = common::path_join(directory, "mod.ec");
    // 模块窗口代码把 marker 目录作为参数嵌入，t2e/直接 .e 两条链路各用
    // 一份目录；其余事件逻辑完全相同。
    const auto build_module = [&](const std::string& markers,
                                  const std::string& ec_path) -> Status {
        const std::string window_code =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 窗口程序集_窗口1\n"
            ".子程序 _窗口1_创建完毕\n"
            "    写到文件 (\"" +
            common::path_join(markers, "create.txt") +
            "\", 到字节集 (“c”))\n"
            ".子程序 _窗口1_将被销毁\n"
            "    写到文件 (\"" +
            common::path_join(markers, "destroy.txt") +
            "\", 到字节集 (“d”))\n"
            ".子程序 _按钮1_被单击\n"
            "    写到文件 (\"" +
            common::path_join(markers, "click.txt") +
            "\", 到字节集 (“b”))\n"
            ".子程序 _菜单_打开_被选择\n"
            "    写到文件 (\"" +
            common::path_join(markers, "menu.txt") +
            "\", 到字节集 (“m”))\n"
            ".子程序 弹出, , 公开\n"
            "    载入 (窗口1, , 假)\n";
        Status status = w13b_write_project(
            module_project,
            {{"配置.config.json", kW6bMwConfig},
             {"代码/mod.static.e.txt", kW6bMwCode},
             {"代码/窗口程序集_窗口1.form.e.txt", window_code},
             {"窗口/窗口1.form.json", kW6bAllForm}});
        if (!status.ok()) return status;
        const CliResult t2e = run_cli({"t2e", module_project, ec_path});
        if (t2e.code != 0) {
            return fail("w6b_module_window_events_all: 模块 t2e 失败: " +
                        t2e.err);
        }
        return {};
    };
    if (auto status = std::filesystem::create_directories(
            std::filesystem::path(t2e_markers));
        !status) {
        return fail("w6b_module_window_events_all: 无法创建 markers 目录");
    }
    if (auto status = std::filesystem::create_directories(
            std::filesystem::path(direct_markers));
        !status) {
        return fail("w6b_module_window_events_all: 无法创建 markers 目录");
    }
    // 模块 .ec：两条链路各生成一份（marker 路径不同），事件数均为 4。
    Status status = build_module(t2e_markers, module_ec);
    if (status.ok()) {
        status = w6b_expect_events(module_ec, 4, "模块");
    }
    W6bWindowModule parsed;
    if (status.ok()) status = w6b_parse_window_module(module_ec, parsed);
    if (status.ok() && parsed.popup_tag == 0) {
        status = fail("w6b_module_window_events_all: 模块缺少公开方法「弹出」");
    }
    // 链路 1：t2e 消费者（模块窗口/事件写进同一份 .e）。
    const std::string consumer_project =
        common::path_join(directory, "cons");
    if (status.ok()) {
        status = w13b_write_project(
            consumer_project,
            {{"配置.config.json",
              "{\n"
              "    \"程序类型\": 0,\n"
              "    \"名称\": \"cons\",\n"
              "    \"作者\": \"\",\n"
              "    \"描述\": \"W6b module window events consumer\",\n"
              "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
              "    \"支持库\": [\"krnln\"],\n"
              "    \"模块\": [\"mod.ec\"]\n"
              "}"},
             {"代码/main.static.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 main\n"
              ".子程序 _启动子程序, 整数型\n"
              "    弹出 ()\n"
              "    返回 (0)\n"}});
    }
    if (status.ok()) {
        status = w6b_copy_ec(module_ec,
                             common::path_join(consumer_project, "mod.ec"));
    }
    const std::string consumer_e = common::path_join(directory, "cons.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", consumer_project, consumer_e});
        if (t2e.code != 0) {
            status = fail("w6b_module_window_events_all: 消费工程 t2e 失败: " +
                          t2e.err);
        }
    }
    if (status.ok()) status = w6b_expect_events(consumer_e, 4, "t2e 消费者");
    const std::string t2e_exe = common::path_join(directory, "cons_t2e.exe");
    if (status.ok()) {
        const CliResult build = run_cli({"exe", consumer_e, t2e_exe});
        if (build.code != 0 ||
            build.out.find("events=4") == std::string::npos ||
            build.out.find("controls=1") == std::string::npos) {
            status = fail("w6b_module_window_events_all: t2e exe 失败: " +
                          build.out + build.err);
        }
    }
    W6bAllProbe t2e_probe;
    if (status.ok()) {
        status = w6b_run_all_events_probe(t2e_exe, t2e_markers, t2e_probe);
    }
    // 链路 2：直接 `.e` 消费者（只有 0x0C 模块记录，窗口/事件由导入补出）。
    const std::string direct_ec =
        common::path_join(directory, "mod_direct.ec");
    if (status.ok()) status = build_module(direct_markers, direct_ec);
    W6bWindowModule direct_module;
    if (status.ok()) {
        status = w6b_parse_window_module(direct_ec, direct_module);
    }
    const std::string direct_e =
        common::path_join(directory, "cons_direct.e");
    if (status.ok()) {
        status = w6b_write_consumer_e(direct_e, direct_module.popup_tag, "弹出");
    }
    if (status.ok()) {
        status = w6b_copy_ec(direct_ec, common::path_join(directory, "mod.ec"));
    }
    if (status.ok()) status = w6b_expect_events(direct_e, 0, "直接 .e");
    const std::string direct_exe =
        common::path_join(directory, "cons_direct.exe");
    if (status.ok()) {
        const CliResult build = run_cli({"exe", direct_e, direct_exe});
        if (build.code != 0 ||
            build.out.find("window=窗口1") == std::string::npos ||
            build.out.find("events=4") == std::string::npos) {
            status = fail("w6b_module_window_events_all: 直接 .e exe 失败: " +
                          build.out + build.err);
        }
    }
    W6bAllProbe direct_probe;
    if (status.ok()) {
        status =
            w6b_run_all_events_probe(direct_exe, direct_markers, direct_probe);
    }
    if (status.ok()) {
        if (!t2e_probe.window || !t2e_probe.create || !t2e_probe.click ||
            !t2e_probe.menu || !t2e_probe.destroy || !t2e_probe.exited) {
            status = fail("w6b_module_window_events_all: t2e 链路事件不全");
        } else if (!direct_probe.window || !direct_probe.create ||
                   !direct_probe.click || !direct_probe.menu ||
                   !direct_probe.destroy || !direct_probe.exited) {
            status = fail(
                "w6b_module_window_events_all: 直接 .e 链路事件不全");
        }
    }
    remove_directory_tree(directory);
    return status;
}

// W6b 回归（test2/test3.e 精易模块 外部编辑框_置左右边距）：
// `.e` 段 5 的数值常量统一写成 0x17 double，位运算不能因操作数是
// Double 而报错；ECL 实测接受任意数值操作数并按向零截断转 32 位整数
// （位或(-1.9, 2) = -1、位与(5.9, 3.2) = 1）。这里经 t2e 生成 .e 走
// 段 5 解析通路，再编译运行对拍。
Status test_w6b_test3_bitwise() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w6b_test3_bitwise: 临时目录失败");
    const std::string project = common::path_join(directory, "bw");
    Status status = w13b_write_project(
        project,
        {{"配置.config.json",
          "{\n"
          "    \"程序类型\": 1,\n"
          "    \"名称\": \"bw\",\n"
          "    \"作者\": \"\",\n"
          "    \"描述\": \"W6b bitwise regression\",\n"
          "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
          "    \"支持库\": [\"krnln\"],\n"
          "    \"模块\": []\n"
          "}"},
         {"代码/main.static.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 main, , bw\n"
          ".子程序 _启动子程序, 整数型\n"
          "    .局部变量 a, 整数型\n"
          "    .局部变量 b, 整数型\n"
          "    .局部变量 c, 整数型\n"
          "    a ＝ 位或 (1, 2)\n"
          "    b ＝ 位或 (-1.9, 2)\n"
          "    c ＝ 位与 (5.9, 3.2)\n"
          "    标准输出 (, 到文本 (a) ＋ 字符 (10))\n"
          "    标准输出 (, 到文本 (b) ＋ 字符 (10))\n"
          "    标准输出 (, 到文本 (c) ＋ 字符 (10))\n"
          "    返回 (0)\n"}});
    const std::string e_path = common::path_join(directory, "bw.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("w6b_test3_bitwise: t2e 失败: " + t2e.err);
        }
    }
    const std::string exe_path = common::path_join(directory, "bw.exe");
    if (status.ok()) {
        const CliResult exe = run_cli({"exe", e_path, exe_path});
        if (exe.code != 0) {
            status = fail("w6b_test3_bitwise: exe 失败 code=" +
                          std::to_string(exe.code) + " err=" + exe.err);
        }
    }
    if (status.ok()) {
        int code = 0;
        std::string output;
        status = run_executable_capture(exe_path, code, output);
        if (status.ok() && code != 0) {
            status = fail("w6b_test3_bitwise: 退出码 " +
                          std::to_string(code));
        }
        if (status.ok() && output != "3\n-1\n1\n" &&
            output != "3\r\n-1\r\n1\r\n") {
            status = fail("w6b_test3_bitwise: stdout " + w18_escape(output));
        }
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- B106：模块导入重复声明/方法体独立门禁 ----------
// fixture：tests/fixtures/b106-module-dup（generate.ps1 由合法模块 + 等长
// 名字字节 patch 生成；ECL 侧 rc/码见 docs/reference/b106-module-dup.md）。
namespace {

std::string b106_fixture_root() {
    return common::path_join(w13b_repo_root(),
                             "tests/fixtures/b106-module-dup");
}

bool b106_has_code(std::string_view text, std::string_view code) {
    return text.find(code) != std::string_view::npos;
}

}  // namespace

// ECL 导入同模块内两个同名同签名子程序 rc=1 接受，调用取第一个；模块体
// callB 内部引用第二个同名实现时 ECL 也按名重绑到第一个（运行 1|1）。
Status test_b106_imported_dup_method_first() {
    const std::string fixture = b106_fixture_root();
    const std::string consumer =
        common::path_join(fixture, "cons_dup_sub");
    if (!common::path_exists(consumer)) return {};  // 缺 fixture：跳过

    const CliResult txt =
        run_cli({"check", consumer, "--module-dir", fixture});
    if (txt.code != 0) {
        return fail("b106 dup method: txt check rc=" +
                    std::to_string(txt.code) + " 诊断=" + txt.out + txt.err);
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b106 dup method: 临时目录失败");
    const std::string e_path = common::path_join(directory, "cons.e");
    const CliResult t2e =
        run_cli({"t2e", consumer, e_path, "--module-dir", fixture});
    if (t2e.code != 0) {
        remove_directory_tree(directory);
        return fail("b106 dup method: t2e rc=" + std::to_string(t2e.code) +
                    " 诊断=" + t2e.out + t2e.err);
    }
    const CliResult e_check =
        run_cli({"check", e_path, "--module-dir", fixture});
    if (e_check.code != 0) {
        remove_directory_tree(directory);
        return fail("b106 dup method: .e check rc=" +
                    std::to_string(e_check.code) + " 诊断=" + e_check.out +
                    e_check.err);
    }
    const std::string exe_path = common::path_join(directory, "cons.exe");
    const CliResult exe =
        run_cli({"exe", e_path, exe_path, "--module-dir", fixture});
    if (exe.code != 0 || !common::path_exists(exe_path)) {
        remove_directory_tree(directory);
        return fail("b106 dup method: exe rc=" + std::to_string(exe.code) +
                    " 诊断=" + exe.out + exe.err);
    }
    int code = 0;
    std::string output;
    const Status run = run_executable_capture(exe_path, code, output);
    remove_directory_tree(directory);
    if (!run.ok()) return run;
    if (code != 0) {
        return fail("b106 dup method: 退出码 " + std::to_string(code));
    }
    if (output != "1|1\n" && output != "1|1\r\n") {
        return fail("b106 dup method: stdout " + w18_escape(output));
    }
    return {};
}

// ECL 接受模块内重复公开常量（模块内重复常量无消费者声明表判重）。
Status test_b106_imported_dup_const_ok() {
    const std::string fixture = b106_fixture_root();
    const std::string consumer =
        common::path_join(fixture, "cons_dup_const");
    if (!common::path_exists(consumer)) return {};
    const CliResult txt =
        run_cli({"check", consumer, "--module-dir", fixture});
    if (txt.code != 0) {
        return fail("b106 dup const: txt check rc=" +
                    std::to_string(txt.code) + " 诊断=" + txt.out + txt.err);
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b106 dup const: 临时目录失败");
    const std::string e_path = common::path_join(directory, "cons.e");
    const CliResult t2e =
        run_cli({"t2e", consumer, e_path, "--module-dir", fixture});
    CliResult e_check;
    if (t2e.code == 0) {
        e_check = run_cli({"check", e_path, "--module-dir", fixture});
    }
    remove_directory_tree(directory);
    if (t2e.code != 0 || e_check.code != 0) {
        return fail("b106 dup const: t2e rc=" + std::to_string(t2e.code) +
                    " .e check rc=" + std::to_string(e_check.code) +
                    " 诊断=" + t2e.err + e_check.err);
    }
    return {};
}

// ECL 实测：重复公开全局/数据类型随默认 t2e 声明表进入消费者 → 10134 /
// 10129；`t2e --module-decls` 裸模块记录不带声明 → rc=1 接受。
Status test_b106_imported_dup_global_type_scope() {
    const std::string fixture = b106_fixture_root();
    struct Case {
        const char* consumer;
        const char* code;
    };
    const Case cases[] = {
        {"cons_dup_global", "ECL_10134"},
        {"cons_dup_type", "ECL_10129"},
    };
    for (const Case& item : cases) {
        const std::string consumer = common::path_join(fixture, item.consumer);
        if (!common::path_exists(consumer)) return {};  // 缺 fixture：跳过
        const CliResult txt =
            run_cli({"check", consumer, "--module-dir", fixture});
        if (txt.code != 1 || !b106_has_code(txt.out + txt.err, item.code)) {
            return fail(std::string("b106 ") + item.consumer +
                        ": txt check rc=" + std::to_string(txt.code) +
                        " 诊断=" + txt.out + txt.err);
        }
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) return fail("b106 global/type: 临时目录失败");
        const std::string e_path = common::path_join(directory, "cons.e");
        const std::string md_path = common::path_join(directory, "cons_md.e");
        const CliResult t2e =
            run_cli({"t2e", consumer, e_path, "--module-dir", fixture});
        CliResult e_check;
        if (t2e.code == 0) {
            e_check = run_cli({"check", e_path, "--module-dir", fixture});
        }
        const CliResult t2e_md = run_cli(
            {"t2e", consumer, md_path, "--module-dir", fixture,
             "--module-decls"});
        CliResult md_check;
        if (t2e_md.code == 0) {
            md_check = run_cli({"check", md_path, "--module-dir", fixture});
        }
        remove_directory_tree(directory);
        if (t2e.code != 0 || e_check.code != 1 ||
            !b106_has_code(e_check.out + e_check.err, item.code)) {
            return fail(std::string("b106 ") + item.consumer +
                        ": .e check rc=" + std::to_string(e_check.code) +
                        " t2e rc=" + std::to_string(t2e.code) +
                        " 诊断=" + e_check.out + e_check.err + t2e.err);
        }
        if (t2e_md.code != 0 || md_check.code != 0) {
            return fail(std::string("b106 ") + item.consumer +
                        ": 裸模块记录 rc=" + std::to_string(md_check.code) +
                        " t2e rc=" + std::to_string(t2e_md.code) +
                        " 诊断=" + md_check.out + md_check.err + t2e_md.err);
        }
    }
    return {};
}

// 模块公开 `.DLL命令` 返回字节集：ECL 消费者编译导入模块时即 10016（默认
// 声明表与裸模块记录两种形态）；ecxx 不得跳过导入声明。
Status test_b106_imported_dll_bad_return_10016() {
    const std::string fixture = b106_fixture_root();
    const std::string consumer = common::path_join(fixture, "cons_dll_ret");
    if (!common::path_exists(consumer)) return {};
    const CliResult txt =
        run_cli({"check", consumer, "--module-dir", fixture});
    if (txt.code != 1 || !b106_has_code(txt.out + txt.err, "ECL_10016")) {
        return fail("b106 dll ret: txt check rc=" +
                    std::to_string(txt.code) + " 诊断=" + txt.out + txt.err);
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b106 dll ret: 临时目录失败");
    const std::string e_path = common::path_join(directory, "cons.e");
    const std::string md_path = common::path_join(directory, "cons_md.e");
    const std::string exe_path = common::path_join(directory, "cons.exe");
    const CliResult t2e =
        run_cli({"t2e", consumer, e_path, "--module-dir", fixture});
    CliResult e_check;
    CliResult exe;
    if (t2e.code == 0) {
        e_check = run_cli({"check", e_path, "--module-dir", fixture});
        exe = run_cli({"exe", e_path, exe_path, "--module-dir", fixture});
    }
    const bool produced = common::path_exists(exe_path);
    const CliResult t2e_md = run_cli(
        {"t2e", consumer, md_path, "--module-dir", fixture,
         "--module-decls"});
    CliResult md_check;
    if (t2e_md.code == 0) {
        md_check = run_cli({"check", md_path, "--module-dir", fixture});
    }
    remove_directory_tree(directory);
    if (t2e.code != 0 || e_check.code != 1 ||
        !b106_has_code(e_check.out + e_check.err, "ECL_10016")) {
        return fail("b106 dll ret: .e check rc=" +
                    std::to_string(e_check.code) + " t2e rc=" +
                    std::to_string(t2e.code) + " 诊断=" + e_check.out +
                    e_check.err + t2e.err);
    }
    if (exe.code != 3 || produced ||
        !b106_has_code(exe.out + exe.err, "ECL_10016")) {
        return fail("b106 dll ret: exe rc=" + std::to_string(exe.code) +
                    " produced=" + (produced ? "yes" : "no") + " 诊断=" +
                    exe.out + exe.err);
    }
    if (t2e_md.code != 0 || md_check.code != 1 ||
        !b106_has_code(md_check.out + md_check.err, "ECL_10016")) {
        return fail("b106 dll ret: 裸模块记录 rc=" +
                    std::to_string(md_check.code) + " t2e rc=" +
                    std::to_string(t2e_md.code) + " 诊断=" + md_check.out +
                    md_check.err + t2e_md.err);
    }
    return {};
}

// B110：模块内两个同名**公开** `.DLL命令`（fixture `mod_dup_dll.ec`，由
// `generate.ps1` 把合法模块的第二条 `dupDLLB` 等长 patch 成 `dupDLLA`）。
// 用户决策（2026-12-03 最终口径）：模块导入/导出的 DLL 声明一律视为
// “已有绑定”，不参与消费者全局判重。因此消费者 check/exe 与裸模块记录
// 都不再报 ECL_10131（旧 B110 的 rc=1/rc=3 口径作废）。
Status test_b106_module_dup_dll_not_global_duplicate() {
    const std::string fixture = b106_fixture_root();
    const std::string consumer = common::path_join(fixture, "cons_dup_dll");
    if (!common::path_exists(consumer)) return {};  // 缺 fixture：跳过
    const CliResult txt =
        run_cli({"check", consumer, "--module-dir", fixture});
    if (txt.code != 0) {
        return fail("b106 dup dll: txt check rc=" +
                    std::to_string(txt.code) + " 诊断=" + txt.out + txt.err);
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b106 dup dll: 临时目录失败");
    const std::string e_path = common::path_join(directory, "cons.e");
    const std::string md_path = common::path_join(directory, "cons_md.e");
    const std::string exe_path = common::path_join(directory, "cons.exe");
    const CliResult t2e =
        run_cli({"t2e", consumer, e_path, "--module-dir", fixture});
    CliResult e_check;
    CliResult exe;
    if (t2e.code == 0) {
        e_check = run_cli({"check", e_path, "--module-dir", fixture});
        exe = run_cli({"exe", e_path, exe_path, "--module-dir", fixture});
    }
    const bool produced = common::path_exists(exe_path);
    const CliResult t2e_md = run_cli(
        {"t2e", consumer, md_path, "--module-dir", fixture,
         "--module-decls"});
    CliResult md_check;
    if (t2e_md.code == 0) {
        md_check = run_cli({"check", md_path, "--module-dir", fixture});
    }
    remove_directory_tree(directory);
    if (t2e.code != 0 || e_check.code != 0) {
        return fail("b106 dup dll: .e check rc=" +
                    std::to_string(e_check.code) + " t2e rc=" +
                    std::to_string(t2e.code) + " 诊断=" + e_check.out +
                    e_check.err + t2e.err);
    }
    if (exe.code != 0 || !produced) {
        return fail("b106 dup dll: exe rc=" + std::to_string(exe.code) +
                    " produced=" + (produced ? "yes" : "no") + " 诊断=" +
                    exe.out + exe.err);
    }
    if (t2e_md.code != 0 || md_check.code != 0) {
        return fail("b106 dup dll: 裸模块记录 rc=" +
                    std::to_string(md_check.code) + " t2e rc=" +
                    std::to_string(t2e_md.code) + " 诊断=" + md_check.out +
                    md_check.err + t2e_md.err);
    }
    return {};
}

// ---------- B106：--independent ⇒ eager 模块导入（资产扫描含死方法引用） ----------
// 证据 docs/reference/b106-module-prune-libs.md：模块私有、从未调用的
// dead() 引用 rocket_support，消费者只调公开 pub()。ECL `-d` 与 ecxx
// `--independent` 都打包 rocket_support；对照模块的 dead() 不引用第三方库，
// 不打包。若未来去掉 `dynamic_mode != kIndependent` 条件而误开惰性导入，
// prune_dead_module_methods 会先裁掉 dead()，资产扫描漏掉该库——本用例锁住。
namespace {

bool b106prune_ascii_starts_with_ci(std::string_view text,
                                    std::string_view prefix) {
    if (text.size() < prefix.size()) return false;
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        char a = text[i];
        char b = prefix[i];
        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}

BOOL CALLBACK b106prune_collect_resource_proc(HMODULE, LPCWSTR, LPWSTR name,
                                              LONG_PTR param) {
    auto* names = reinterpret_cast<std::vector<std::string>*>(param);
    // 命名资源（MAKEINTRESOURCE 整数 id 的高 16 位为 0）。
    if (reinterpret_cast<std::uintptr_t>(name) > 0xFFFF) {
        auto utf8 = common::wide_to_utf8(name);
        if (utf8.ok()) names->push_back(utf8.value());
    }
    return TRUE;
}

Status b106prune_rcdata_names(const std::string& exe_path,
                              std::vector<std::string>& names) {
    auto wide = common::utf8_to_wide(exe_path);
    if (!wide.ok()) return fail("b106 prune: exe 路径编码失败");
    HMODULE module = LoadLibraryExW(
        wide.value().c_str(), nullptr,
        LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (module == nullptr) {
        return fail("b106 prune: 无法以资源模式加载 exe");
    }
    EnumResourceNamesW(module, MAKEINTRESOURCEW(10),
                       &b106prune_collect_resource_proc,
                       reinterpret_cast<LONG_PTR>(&names));
    FreeLibrary(module);
    return {};
}

bool b106prune_has_asset(const std::vector<std::string>& names,
                         std::string_view prefix) {
    for (const std::string& name : names) {
        if (b106prune_ascii_starts_with_ci(name, prefix)) return true;
    }
    return false;
}

}  // namespace

Status test_b106_independent_eager_module_libs() {
    const std::string fixture = common::path_join(
        w13b_repo_root(), "tests/fixtures/b106-prune-libs");
    const std::string cons = common::path_join(fixture, "cons");
    const std::string cons_ctrl = common::path_join(fixture, "cons_ctrl");
    if (!common::path_exists(cons) || !common::path_exists(cons_ctrl) ||
        !common::path_exists(common::path_join(fixture, "prunelib.ec")) ||
        !common::path_exists(common::path_join(fixture, "prunectrl.ec"))) {
        return {};  // 缺 fixture：跳过
    }
    // 本机缺支持库时跳过而非失败（模块 .ec 已提交，但独立编译需打包 .fne）。
    if (!common::path_exists("D:\\e\\lib\\rocket_support.fne") ||
        !common::path_exists("D:\\e\\lib\\spec.fne") ||
        !common::path_exists("D:\\e\\lib\\krnln.fnr")) {
        return {};
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b106 prune: 临时目录失败");
    auto cleanup = [&]() { remove_directory_tree(directory); };
    struct Sample {
        const char* project;
        const char* name;
        bool expect_rocket;
    };
    const Sample samples[] = {
        {"cons", "prune_cons", true},
        {"cons_ctrl", "prune_ctrl", false},
    };
    for (const Sample& sample : samples) {
        const std::string project = common::path_join(fixture, sample.project);
        // 必须走 `.e` 通路：文本工程通路固定 eager
        // （text_commands_common.cpp），无法观察 exe_commands.cpp 中
        // `dynamic_mode != kIndependent` 这条约束。先 t2e 再独立编译。
        const std::string e_path =
            common::path_join(directory, std::string(sample.name) + ".e");
        const CliResult t2e = run_cli(
            {"t2e", project, e_path, "--module-dir", fixture});
        if (t2e.code != 0 || !common::path_exists(e_path)) {
            cleanup();
            return fail(std::string("b106 prune ") + sample.name +
                        ": t2e 失败 code=" + std::to_string(t2e.code) +
                        " out=" + t2e.out + " err=" + t2e.err);
        }
        const std::string exe_path =
            common::path_join(directory, std::string(sample.name) + ".exe");
        const CliResult build =
            run_cli({"exe", "--independent", e_path, exe_path,
                     "--module-dir", fixture});
        if (build.code != 0 || !common::path_exists(exe_path)) {
            cleanup();
            return fail(std::string("b106 prune ") + sample.name +
                        ": 独立编译失败 code=" +
                        std::to_string(build.code) + " out=" + build.out +
                        " err=" + build.err);
        }
        std::vector<std::string> names;
        if (auto status = b106prune_rcdata_names(exe_path, names);
            !status.ok()) {
            cleanup();
            return status;
        }
        // 两个模块的 pub() 都调用 spec.延迟，必须打包；rocket_support 只在
        // 死方法引用的样本里出现。
        const bool has_spec =
            b106prune_has_asset(names, "ecxx_fne_spec_");
        const bool has_rocket =
            b106prune_has_asset(names, "ecxx_fne_rocket_support_");
        if (!has_spec) {
            cleanup();
            return fail(std::string("b106 prune ") + sample.name +
                        ": RT_RCDATA 缺少 spec 资产");
        }
        if (has_rocket != sample.expect_rocket) {
            cleanup();
            return fail(std::string("b106 prune ") + sample.name +
                        ": rocket_support 资产=" +
                        (has_rocket ? "present" : "absent") + "，期望 " +
                        (sample.expect_rocket ? "present" : "absent"));
        }
    }
    cleanup();
    return {};
}

// W43（批 104）：模块 `.ec` 私有库只被库常量引用（无 RefKind::Lib 命令
// 引用）时，独立编译仍须把它打包。`const` 支持库没有命令/类型，模块体
// `返回 (#AA_A_ALL)` 只产生 LibConst；旧实现按 referenced_library_names
// 裁剪会漏掉它。这里用最小 txt 模块 + 消费者 `.e` 验证 RT_RCDATA 含
// `ecxx_fne_const_`。
Status test_w43_module_private_constant_lib_asset() {
    if (!common::path_exists("D:\\e\\lib\\const.fne")) {
        return {};  // 本机缺支持库：跳过
    }
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w43 const asset: 临时目录失败");
    }
    auto cleanup = [&]() { remove_directory_tree(directory); };
    const std::string module_project = common::path_join(directory, "modsrc");
    const std::string module_ec =
        common::path_join(directory, "constmod.ec");
    Status status = w13b_write_project(
        module_project,
        {{"配置.config.json",
          "{\n"
          "    \"程序类型\": 1000,\n"
          "    \"名称\": \"constmod\",\n"
          "    \"作者\": \"\",\n"
          "    \"描述\": \"w43 const-only module library\",\n"
          "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
          "    \"支持库\": [\"krnln\", \"const\"],\n"
          "    \"模块\": []\n"
          "}"},
         {"代码/mod.static.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".支持库 const\n"
          "\n"
          ".程序集 mod, , 模块平坦程序集\n"
          "\n"
          ".子程序 取值, 整数型, 公开\n"
          "    返回 (#AA_A_ALL)\n"}});
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", module_project, module_ec});
        if (t2e.code != 0) {
            status = fail("w43 const asset: 模块 t2e 失败: " + t2e.err);
        }
    }
    const std::string consumer_project =
        common::path_join(directory, "cons");
    const std::string consumer_e = common::path_join(directory, "cons.e");
    if (status.ok()) {
        status = w13b_write_project(
            consumer_project,
            {{"配置.config.json",
              "{\n"
              "    \"程序类型\": 1,\n"
              "    \"名称\": \"consconst\",\n"
              "    \"作者\": \"\",\n"
              "    \"描述\": \"w43 const-only consumer\",\n"
              "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
              "    \"支持库\": [\"krnln\"],\n"
              "    \"模块\": [\"constmod.ec\"]\n"
              "}"},
             {"代码/main.static.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              "\n"
              ".程序集 程序集1\n"
              "\n"
              ".子程序 _启动子程序, 整数型\n"
              "    标准输出 (, 到文本 (取值 ()) ＋ 字符 (10))\n"
              "    返回 (0)\n"}});
    }
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", consumer_project, consumer_e,
                                       "--module-dir", directory});
        if (t2e.code != 0) {
            status = fail("w43 const asset: 消费者 t2e 失败: " + t2e.err);
        }
    }
    if (status.ok()) {
        const std::string exe_path =
            common::path_join(directory, "cons.exe");
        const CliResult build =
            run_cli({"exe", "--independent", consumer_e, exe_path});
        if (build.code != 0 || !common::path_exists(exe_path)) {
            status = fail("w43 const asset: 独立编译失败 code=" +
                          std::to_string(build.code) + " err=" + build.err);
        } else {
            std::vector<std::string> names;
            if (auto read = b106prune_rcdata_names(exe_path, names);
                !read.ok()) {
                status = read;
            } else if (!b106prune_has_asset(names, "ecxx_fne_const_")) {
                status = fail(
                    "w43 const asset: RT_RCDATA 缺少 const 私有库资产");
            }
        }
    }
    cleanup();
    return status;
}

// ---------- B126：模块导入 A/B/G 误报回归 ----------
namespace {
// 写一个最小易模块文本工程并 t2e 出 .ec。
Status b126_build_module_ec(const std::string& dir, std::string_view code,
                            std::string& module_ec) {
    const std::string project = common::path_join(dir, "modsrc");
    module_ec = common::path_join(dir, "b126mod.ec");
    Status status = w13b_write_project(
        project,
        {{"配置.config.json",
          "{\n"
          "    \"程序类型\": 1000,\n"
          "    \"名称\": \"b126mod\",\n"
          "    \"作者\": \"\",\n"
          "    \"描述\": \"b126\",\n"
          "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
          "    \"支持库\": [\"krnln\"],\n"
          "    \"模块\": []\n"
          "}"},
         {"代码/mod.static.e.txt", std::string(code)}});
    if (!status.ok()) return status;
    const CliResult t2e = run_cli({"t2e", project, module_ec});
    if (t2e.code != 0) {
        return fail("b126 module t2e 失败: " + t2e.err);
    }
    return {};
}

// 在 consumer 里放一个 0x80 声明桩方法（触发 declarations.ide_format）。
void b126_add_stub_method(ast::Program& consumer) {
    ast::AstBuilder builder(consumer.arena);
    ast::Stmt empty;
    empty.kind = ast::StmtKind::Empty;
    consumer.arena.stmts.push_back(empty);
    ast::Stmt root;
    root.kind = ast::StmtKind::Block;
    const ast::StmtId empty_id =
        static_cast<ast::StmtId>(consumer.arena.stmts.size()) - 1;
    const ast::StmtId kids[] = {empty_id};
    root.kids = builder.add_stmt_children(kids);
    consumer.arena.stmts.push_back(root);
    ast::Method stub;
    stub.name = builder.intern("__b126_stub");
    stub.tag = 0x0402F001u;
    stub.owner = 0x0902F000u;
    stub.attr = 0x80u;
    stub.ret_type = 0x80000301u;
    stub.body = static_cast<ast::StmtId>(consumer.arena.stmts.size());
    consumer.methods.push_back(stub);
}
}  // namespace

// B：IDE 消费者只有一条同名类型声明、且 TAG 不在模块 0x0C 区间时，公开
// 模块类型按名复用该声明（不克隆 `__ecmod..._t_`）；私有模块类型仍克隆。
Status test_b126_import_public_type_name_reuse() {
    const std::string dir = unique_w16a_directory();
    if (dir.empty()) return fail("b126 type reuse: 临时目录失败");
    // 公开模块类型 + 消费者唯一同名声明 → 复用，types 仍 1 条。
    {
        std::string module_ec;
        Status status = b126_build_module_ec(
            common::path_join(dir, "pub"),
            ".版本 2\n.支持库 krnln\n\n"
            ".数据类型 数据类型_模块类型, 公开\n"
            ".成员 a, 整数型\n.成员 b, 文本型\n",
            module_ec);
        if (!status.ok()) return status;
        ast::Program consumer;
        consumer.libraries.push_back(
            ast::AstBuilder(consumer.arena).intern("krnln"));
        b126_add_stub_method(consumer);
        ast::AstBuilder builder(consumer.arena);
        ast::TypeDecl local;
        local.name = builder.intern("数据类型_模块类型");
        local.tag = 0x41020001u;
        local.flag = 1;  // 公开、非模块声明位
        consumer.types.push_back(local);
        auto imported =
            bind::import_modules(consumer, {module_ec}, dir);
        if (!imported.ok()) return imported.status();
        std::size_t named = 0;
        std::size_t hidden = 0;
        for (const ast::TypeDecl& type : consumer.types) {
            const std::string name(
                ast::string_at(consumer, type.name));
            if (name == "数据类型_模块类型") ++named;
            if (name.rfind("__ecmod", 0) == 0) ++hidden;
        }
        if (named != 1 || hidden != 0) {
            return fail("b126 public type reuse: named=" +
                        std::to_string(named) + " hidden=" +
                        std::to_string(hidden));
        }
    }
    // 私有模块类型 + 消费者同名声明 → 不合并，模块类型克隆隐藏名。
    {
        std::string module_ec;
        Status status = b126_build_module_ec(
            common::path_join(dir, "priv"),
            ".版本 2\n.支持库 krnln\n\n"
            ".数据类型 数据类型_模块类型\n"
            ".成员 a, 整数型\n.成员 b, 文本型\n",
            module_ec);
        if (!status.ok()) return status;
        ast::Program consumer;
        consumer.libraries.push_back(
            ast::AstBuilder(consumer.arena).intern("krnln"));
        b126_add_stub_method(consumer);
        ast::AstBuilder builder(consumer.arena);
        ast::TypeDecl local;
        local.name = builder.intern("数据类型_模块类型");
        local.tag = 0x41020001u;
        local.flag = 1;
        consumer.types.push_back(local);
        auto imported =
            bind::import_modules(consumer, {module_ec}, dir);
        if (!imported.ok()) return imported.status();
        std::size_t hidden = 0;
        for (const ast::TypeDecl& type : consumer.types) {
            if (std::string(ast::string_at(consumer, type.name))
                    .rfind("__ecmod", 0) == 0) {
                ++hidden;
            }
        }
        if (hidden != 1) {
            return fail("b126 private type not merged: hidden=" +
                        std::to_string(hidden));
        }
    }
    return {};
}

// A：IDE 形态下非复用模块公开类型的成员 TAG 不得导出 consumer-facing
// Member 映射（否则消费者无关类型的同号成员引用被改指）。
Status test_b126_import_member_mapping_gated() {
    const std::string dir = unique_w16a_directory();
    if (dir.empty()) return fail("b126 member gate: 临时目录失败");
    std::string module_ec;
    Status status = b126_build_module_ec(
        dir,
        ".版本 2\n.支持库 krnln\n\n"
        ".数据类型 数据类型_模块类型, 公开\n"
        ".成员 a, 整数型\n.成员 b, 文本型\n",
        module_ec);
    if (!status.ok()) return status;
    ast::Program consumer;
    consumer.libraries.push_back(
        ast::AstBuilder(consumer.arena).intern("krnln"));
    b126_add_stub_method(consumer);
    ast::AstBuilder builder(consumer.arena);
    ast::TypeDecl local;
    local.name = builder.intern("数据类型_本地类型");  // 不同名 → 非复用
    local.tag = 0x41020002u;
    local.flag = 1;
    consumer.types.push_back(local);
    auto imported = bind::import_modules(consumer, {module_ec}, dir);
    if (!imported.ok()) return imported.status();
    std::size_t member_mappings = 0;
    for (const bind::ModuleTagMapping& mapping :
         imported.value().tag_map) {
        if (mapping.apply_to_consumer &&
            mapping.kind == ast::RefKind::Member) {
            ++member_mappings;
        }
    }
    if (member_mappings != 0) {
        return fail("b126 member gate: 非复用类型成员映射 " +
                    std::to_string(member_mappings) + " 条（应为 0）");
    }
    return {};
}

// G：复用消费者类时复制成员 VarDecl 不得留下同 TAG 旧副本。
Status test_b126_reuse_class_member_no_duplicate() {
    const std::string dir = unique_w16a_directory();
    if (dir.empty()) return fail("b126 reuse class: 临时目录失败");
    std::string module_ec;
    Status status;
    {
        const std::string project = common::path_join(dir, "modsrc");
        module_ec = common::path_join(dir, "b126mod.ec");
        status = w13b_write_project(
            project,
            {{"配置.config.json",
              "{\n"
              "    \"程序类型\": 1000,\n"
              "    \"名称\": \"b126mod\",\n"
              "    \"作者\": \"\",\n"
              "    \"描述\": \"b126\",\n"
              "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
              "    \"支持库\": [\"krnln\"],\n"
              "    \"模块\": []\n"
              "}"},
             {"代码/mod.static.e.txt", ".版本 2\n.支持库 krnln\n"},
             {"代码/C.class.e.txt",
              ".版本 2\n"
              ".支持库 krnln\n"
              ".程序集 C, 公开, 模块公开类\n"
              ".程序集变量 值, 整数型\n\n"
              ".子程序 取数, 整数型, 公开\n"
              "    返回 (值)\n"}});
        if (status.ok()) {
            const CliResult t2e = run_cli({"t2e", project, module_ec});
            if (t2e.code != 0) {
                status = fail("b126 class module t2e 失败: " + t2e.err);
            }
        }
    }
    if (!status.ok()) return status;
    ast::Program consumer;
    consumer.libraries.push_back(
        ast::AstBuilder(consumer.arena).intern("krnln"));
    b126_add_stub_method(consumer);
    ast::AstBuilder builder(consumer.arena);
    // 消费者类 C（TAG 落在 0x0C 类区间），带一个成员 a。
    ast::VarDecl member;
    member.name = builder.intern("a");
    member.tag = 0x15E00001u;
    member.type = 0x00000002u;  // 整数型
    consumer.vars.push_back(member);
    ast::Assembly cls;
    cls.name = builder.intern("C");
    cls.tag = 0x49E00002u;
    cls.members = ast::Range{0, 1};
    consumer.assemblies.push_back(cls);
    ast::Assembly flat;
    flat.name = builder.intern("main");
    flat.tag = 0x0902F000u;
    consumer.assemblies.push_back(flat);

    model::ModuleInfo info;
    model::ModuleRecord record;
    record.name = "b126mod";
    record.path = module_ec;
    record.spaces.push_back(model::ModuleSpace{0x49E00002u, 1u});
    info.modules.modules.push_back(record);
    model::ModuleInfoScope scope(&info);

    auto imported = bind::import_modules(consumer, {module_ec}, dir);
    if (!imported.ok()) return imported.status();
    // 类成员区间含消费者成员 a（副本）+ 模块私有成员 值（克隆）。
    const ast::Assembly* target = nullptr;
    for (const ast::Assembly& assembly : consumer.assemblies) {
        if (assembly.tag == 0x49E00002u) target = &assembly;
    }
    if (target == nullptr) return fail("b126 reuse class: 类被丢弃");
    if (target->members.count < 2) {
        return fail("b126 reuse class: 成员数=" +
                    std::to_string(target->members.count) + "（期望 >=2）");
    }
    bind::BindOptions options;
    options.source_name = "b126_reuse_class.e";
    auto checked = bind::check_bound_program(consumer, options);
    if (!checked.ok()) return checked.status();
    if (checked.value().count("BIND_TAG_DUPLICATE") != 0) {
        return fail("b126 reuse class: 仍有 BIND_TAG_DUPLICATE");
    }
    return {};
}

}  // namespace detail
}  // namespace ecxx::cli
