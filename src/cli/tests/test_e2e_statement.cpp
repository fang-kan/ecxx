// ecxx — 批 90：语句型（条件语句型）内部 8B 与 DLL/EPK 导出端到端
//
// 覆盖：
//   * 布局：ValueType::Statement 槽宽/数组元素步长/成员槽宽 8B；
//   * console 运行：局部/全局/结构成员/定长+动态数组/形参/返回/参考
//     读写、复制、完整 64 位比较（高 dword 参与）、`&方法` thunk 生成；
//   * 不复刻 ECL 缺陷：`t = 0` 清零两个 dword（ECL 只写低 dword）；
//   * C88/C94：语句型库命令实参按实际表达式类型分派——简单值
//     （逻辑/整数/文本等）放行（check/exe rc=0）；实参确为语句型时
//     bind 仍 rc=3，但 codegen 已能按 12B MDATA {lo=code, hi=env,
//     dt=0x80000008} 透传（DLL 公开方法字节断言）；
//   * C90-1b：DLL（静态 COFF/默认动态 LinkImage）与 EPK 语句型导出，
//     C 消费者/ecxx 消费者 8B 往返（b90_statement_export_e2e）。
//
// 证据：docs/reference/b83-statement-type.md §2/§4/§5。
#include "cli/tests/test_internal.h"

#include "common/encoding.h"
#include "common/file_io.h"
#include "common/hash.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <vector>

namespace ecxx::cli {
namespace detail {
namespace {

const char* const kStatementConfig =
    "{\n"
    "    \"程序类型\": 1,\n"
    "    \"名称\": \"c90_statement\",\n"
    "    \"作者\": \"\",\n"
    "    \"描述\": \"语句型内部 8B 探针\",\n"
    "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
    "    \"支持库\": [\"krnln\", \"spec\"],\n"
    "    \"模块\": []\n"
    "}";

const char* const kStatementCode =
    ".版本 2\n"
    ".支持库 krnln\n"
    ".支持库 spec\n"
    "\n"
    ".DLL命令 RtlMoveMemory_, , \"kernel32\", \"RtlMoveMemory\"\n"
    ".参数 目的, 整数型\n"
    ".参数 源, 整数型\n"
    ".参数 长度, 整数型\n"
    "\n"
    ".数据类型 双字\n"
    ".成员 低, 整数型\n"
    ".成员 高, 整数型\n"
    "\n"
    ".数据类型 容器\n"
    ".成员 值, 语句型\n"
    ".成员 标记, 整数型\n"
    "\n"
    ".程序集 main, , 语句型探针\n"
    ".程序集变量 G, 语句型\n"
    "\n"
    ".子程序 辅助, 语句型\n"
    ".参数 a, 语句型\n"
    "    返回 (a)\n"
    "\n"
    ".子程序 转发, 语句型\n"
    ".参数 a, 语句型\n"
    "    返回 (辅助 (a))\n"
    "\n"
    ".子程序 参考读, 语句型\n"
    ".参数 r, 语句型, 参考\n"
    "    返回 (r)\n"
    "\n"
    ".子程序 参考写回\n"
    ".参数 r, 语句型, 参考\n"
    ".参数 v, 语句型\n"
    "    r ＝ v\n"
    "\n"
    ".子程序 比较相等, 整数型\n"
    ".参数 a, 语句型\n"
    ".参数 b, 语句型\n"
    "    .如果 (a ＝ b)\n"
    "        返回 (1)\n"
    "    .否则\n"
    "        返回 (0)\n"
    "    .如果结束\n"
    "\n"
    ".子程序 比较大于, 整数型\n"
    ".参数 a, 语句型\n"
    ".参数 b, 语句型\n"
    "    .如果 (a ＞ b)\n"
    "        返回 (1)\n"
    "    .否则\n"
    "        返回 (0)\n"
    "    .如果结束\n"
    "\n"
    ".子程序 输出值\n"
    ".参数 标题, 文本型\n"
    ".参数 a, 语句型\n"
    ".局部变量 p, 双字\n"
    "    RtlMoveMemory_ (取变量数据地址 (p.低), 取变量数据地址 (a), 8)\n"
    "    标准输出 (, 标题 ＋ “,” ＋ 到文本 (p.低) ＋ “,” ＋ "
    "到文本 (p.高) ＋ 字符 (10))\n"
    "\n"
    ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
    ".局部变量 a, 语句型\n"
    ".局部变量 b, 语句型\n"
    ".局部变量 t, 语句型\n"
    ".局部变量 d, 语句型\n"
    ".局部变量 e, 语句型\n"
    ".局部变量 arr, 语句型, , \"2\"\n"
    ".局部变量 dyn, 语句型, , \"0\"\n"
    ".局部变量 c, 容器\n"
    ".局部变量 p, 双字\n"
    ".局部变量 q, 双字\n"
    ".局部变量 sp, 子程序指针\n"
    ".局部变量 n, 整数型\n"
    "\n"
    "    p.低 ＝ 11223344\n"
    "    p.高 ＝ 55667788\n"
    "    RtlMoveMemory_ (取变量数据地址 (a), 取变量数据地址 (p.低), 8)\n"
    "    输出值 (“DIRECT”, a)\n"
    "\n"
    "    t ＝ a\n"
    "    输出值 (“LOCAL”, t)\n"
    "\n"
    "    G ＝ a\n"
    "    输出值 (“GLOBAL”, G)\n"
    "\n"
    "    c.值 ＝ a\n"
    "    c.标记 ＝ 777\n"
    "    输出值 (“MEMBER”, c.值)\n"
    "    标准输出 (, “MARK,” ＋ 到文本 (c.标记) ＋ 字符 (10))\n"
    "\n"
    "    arr [1] ＝ a\n"
    "    输出值 (“ARR”, arr [1])\n"
    "    标准输出 (, “CMP_ARR,” ＋ 到文本 (比较相等 (arr [1], a)) ＋ "
    "字符 (10))\n"
    "\n"
    "    重定义数组 (dyn, 假, 2)\n"
    "    dyn [2] ＝ a\n"
    "    输出值 (“DYN”, dyn [2])\n"
    "    加入成员 (dyn, a)\n"
    "    输出值 (“APPEND”, dyn [3])\n"
    "    插入成员 (dyn, 1, a)\n"
    "    输出值 (“INSERT”, dyn [1])\n"
    "\n"
    "    b ＝ 辅助 (a)\n"
    "    输出值 (“FWD1”, b)\n"
    "    b ＝ 转发 (a)\n"
    "    输出值 (“FWD2”, b)\n"
    "    b ＝ 参考读 (a)\n"
    "    输出值 (“REFREAD”, b)\n"
    "\n"
    "    t ＝ a\n"
    "    t ＝ 0\n"
    "    输出值 (“ZERO”, t)\n"
    "\n"
    "    t ＝ 0\n"
    "    参考写回 (t, b)\n"
    "    输出值 (“REFWRITE”, t)\n"
    "\n"
    "    q.低 ＝ 11223344\n"
    "    q.高 ＝ 55667788\n"
    "    RtlMoveMemory_ (取变量数据地址 (e), 取变量数据地址 (q.低), 8)\n"
    "    标准输出 (, “CMP_EQ,” ＋ 到文本 (比较相等 (a, e)) ＋ 字符 (10))\n"
    "\n"
    "    q.高 ＝ 55667789\n"
    "    RtlMoveMemory_ (取变量数据地址 (d), 取变量数据地址 (q.低), 8)\n"
    "    标准输出 (, “CMP_HI_EQ,” ＋ 到文本 (比较相等 (a, d)) ＋ 字符 (10))\n"
    "    标准输出 (, “CMP_HI_GT,” ＋ 到文本 (比较大于 (d, a)) ＋ 字符 (10))\n"
    "\n"
    "    q.低 ＝ 11223345\n"
    "    q.高 ＝ 55667788\n"
    "    RtlMoveMemory_ (取变量数据地址 (d), 取变量数据地址 (q.低), 8)\n"
    "    标准输出 (, “CMP_LO_EQ,” ＋ 到文本 (比较相等 (a, d)) ＋ 字符 (10))\n"
    "    标准输出 (, “CMP_LO_GT,” ＋ 到文本 (比较大于 (d, a)) ＋ 字符 (10))\n"
    "\n"
    // B100-R6 Q4e：ECL 1.2.5.7 对 `sp ＝ 0` 报 10044（子程序指针→
    // 整数型），子程序指针只能与同类型比较；改用 `&辅助` 验证取值。
    "    sp ＝ &辅助\n"
    "    .如果 (sp ＝ &辅助)\n"
    "        n ＝ 1\n"
    "    .否则\n"
    "        n ＝ 0\n"
    "    .如果结束\n"
    "    标准输出 (, “SUBPTR1,” ＋ 到文本 (n) ＋ 字符 (10))\n"
    "    sp ＝ &转发\n"
    "    .如果 (sp ＝ &转发)\n"
    "        n ＝ 1\n"
    "    .否则\n"
    "        n ＝ 0\n"
    "    .如果结束\n"
    "    标准输出 (, “SUBPTR2,” ＋ 到文本 (n) ＋ 字符 (10))\n"
    "    返回 (0)\n";

// 标准输出按 Windows 控制台约定写 CRLF。
const char* const kStatementExpected =
    "DIRECT,11223344,55667788\r\n"
    "LOCAL,11223344,55667788\r\n"
    "GLOBAL,11223344,55667788\r\n"
    "MEMBER,11223344,55667788\r\n"
    "MARK,777\r\n"
    "ARR,11223344,55667788\r\n"
    "CMP_ARR,1\r\n"
    "DYN,11223344,55667788\r\n"
    "APPEND,11223344,55667788\r\n"
    "INSERT,11223344,55667788\r\n"
    "FWD1,11223344,55667788\r\n"
    "FWD2,11223344,55667788\r\n"
    "REFREAD,11223344,55667788\r\n"
    "ZERO,0,0\r\n"
    "REFWRITE,11223344,55667788\r\n"
    "CMP_EQ,1\r\n"
    "CMP_HI_EQ,0\r\n"
    "CMP_HI_GT,1\r\n"
    "CMP_LO_EQ,0\r\n"
    "CMP_LO_GT,1\r\n"
    "SUBPTR1,1\r\n"
    "SUBPTR2,1\r\n";

// 写一个最小文本工程（配置 + 代码/main.static.e.txt）。
Status write_project(const std::string& directory, const char* config,
                     const char* code) {
    Status status = w19_write_file(
        common::path_join(directory, "配置.config.json"), config);
    if (!status.ok()) return status;
    return w19_write_file(
        common::path_join(common::path_join(directory, "代码"),
                          "main.static.e.txt"),
        code);
}

}  // namespace

Status test_b90_statement_internal_e2e() {
    // ---- 1) 内部类型/布局口径（C90-1a 阶段 1）----
    using codegen::ValueType;
    if (codegen::value_type_from_code(0x80000008u) != ValueType::Statement) {
        return fail("b90_statement: value_type_from_code(0x80000008) 不是 "
                    "Statement");
    }
    if (codegen::value_type_size(ValueType::Statement) != 8) {
        return fail("b90_statement: Statement 槽宽不是 8B");
    }
    if (codegen::scalar_type_size(0x80000008u) != 8) {
        return fail("b90_statement: Statement 数组元素步长不是 8B");
    }
    if (codegen::member_slot_size(0x80000008u) != 8) {
        return fail("b90_statement: Statement 成员槽宽不是 8B");
    }
    if (codegen::member_slot_size(0x80000001u) != 4 ||
        codegen::scalar_type_size(0x80000401u) != 8) {
        return fail("b90_statement: Long/Int 布局被误改");
    }

    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b90_statement: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };

    // ---- 2) console e2e：8B 存储/传参/返回/参考/数组/比较/SubPtr ----
    const std::string project = common::path_join(directory, "statement");
    Status status = write_project(project, kStatementConfig, kStatementCode);
    if (!status.ok()) {
        cleanup();
        return status;
    }
    const std::string e_path = common::path_join(directory, "statement.e");
    const std::string exe_path = common::path_join(directory, "statement.exe");
    auto t2e = run_cli({"t2e", project, e_path});
    if (t2e.code != 0) {
        cleanup();
        return fail("b90_statement: t2e rc=" + std::to_string(t2e.code) +
                    " err=" + t2e.err);
    }
    auto build = run_cli({"exe", "--static", e_path, exe_path});
    if (build.code != 0 || !exe_build_ok(build.out)) {
        cleanup();
        return fail("b90_statement: exe rc=" + std::to_string(build.code) +
                    " out=" + build.out + " err=" + build.err);
    }
    int exit_code = -1;
    std::string stdout_bytes;
    status = run_executable_capture(exe_path, exit_code, stdout_bytes);
    if (!status.ok()) {
        cleanup();
        return status;
    }
    if (exit_code != 0) {
        cleanup();
        return fail("b90_statement: 运行 rc=" + std::to_string(exit_code));
    }
    if (stdout_bytes != kStatementExpected) {
        cleanup();
        return fail("b90_statement: stdout 不符:\n实际:\n" + stdout_bytes +
                    "\n期望:\n" + kStatementExpected);
    }

    // `&方法` stdout 只证明能编译；这里再直接断言 SubPtr thunk 帧宽：
    // 语句型值参 / 参考和长整数同构（值 8B、参考 4B 槽地址）。
    {
        ast::Program parsed;
        double parse_ms = 0.0;
        std::size_t file_size = 0;
        Status parsed_status =
            w9_parse_path(e_path, parsed, parse_ms, file_size, nullptr);
        if (!parsed_status.ok()) {
            cleanup();
            return parsed_status;
        }
        auto layout = codegen::build_program_data_layout(parsed);
        if (!layout.ok()) {
            cleanup();
            return layout.status();
        }
        bool seen_value = false;
        bool seen_ref = false;
        for (const ast::Method& method : parsed.methods) {
            const std::string_view name = ast::string_at(parsed, method.name);
            if (name == "辅助" || name == "转发") {
                const codegen::SubPtrThunkInfo info =
                    codegen::subptr_thunk_info(parsed, layout.value(), method);
                if (!info.supported || info.internal_bytes != 8 ||
                    info.external_bytes != 8) {
                    cleanup();
                    return fail("b90_statement: SubPtr \"" +
                                std::string(name) + "\" 帧不是 8B (supported=" +
                                std::to_string(info.supported) + " int=" +
                                std::to_string(info.internal_bytes) + " ext=" +
                                std::to_string(info.external_bytes) + ")");
                }
                seen_value = true;
            } else if (name == "参考读") {
                const codegen::SubPtrThunkInfo info =
                    codegen::subptr_thunk_info(parsed, layout.value(), method);
                if (!info.supported || info.internal_bytes != 4 ||
                    info.external_bytes != 4) {
                    cleanup();
                    return fail("b90_statement: SubPtr \"参考读\"（参考 "
                                "语句型）帧不是 4B 槽地址");
                }
                seen_ref = true;
            }
        }
        if (!seen_value || !seen_ref) {
            cleanup();
            return fail("b90_statement: 未找到 SubPtr 目标方法");
        }
    }

    // ---- 3) C88/C94：简单实参放行；语句型实参仍拒绝；8B 透传 ----
    // R93-2：ECL 对声明为“条件语句型”的实参按实参表达式的实际类型编组
    // 12B MDATA。逻辑/整数/文本/字节集直接按实际 dt 传入；只有实参本身
    // 是语句型（8B {code, env}）时才按 dt=0x80000008 透传。
    {
        const std::string ok_dir = common::path_join(directory, "libarg_ok");
        const char* ok_code =
            ".版本 2\n"
            ".支持库 krnln\n"
            "\n"
            ".程序集 main, , 库实参简单值\n"
            "\n"
            ".子程序 _启动子程序, 整数型\n"
            ".局部变量 x, 整数型\n"
            "    x ＝ 1\n"
            "    查找 (真)\n"
            "    求和 (x)\n"
            "    返回 (0)\n";
        const char* ok_config =
            "{\n"
            "    \"程序类型\": 1,\n"
            "    \"名称\": \"c94_libarg_ok\",\n"
            "    \"作者\": \"\",\n"
            "    \"描述\": \"库命令简单实参放行\",\n"
            "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
            "    \"支持库\": [\"krnln\"],\n"
            "    \"模块\": []\n"
            "}";
        Status written = write_project(ok_dir, ok_config, ok_code);
        if (!written.ok()) {
            cleanup();
            return written;
        }
        auto checked = run_cli({"check", ok_dir});
        if (checked.code != 0 ||
            checked.out.find("BIND_STATEMENT_LIB_ARG") != std::string::npos) {
            cleanup();
            return fail("c94_libarg: 简单实参未 rc=0/仍报 "
                        "BIND_STATEMENT_LIB_ARG (rc=" +
                        std::to_string(checked.code) + " out=" + checked.out +
                        ")");
        }
        const std::string ok_exe =
            common::path_join(directory, "libarg_ok.exe");
        auto static_build = run_cli({"exe", "--static", ok_dir, ok_exe});
        if (static_build.code != 0 || !exe_build_ok(static_build.out)) {
            cleanup();
            return fail("c94_libarg: exe --static rc=" +
                        std::to_string(static_build.code) + " out=" +
                        static_build.out + " err=" + static_build.err);
        }
        const std::string ok_dyn =
            common::path_join(directory, "libarg_ok_dyn.exe");
        auto link_image_build = run_cli({"exe", ok_dir, ok_dyn});
        if (link_image_build.code != 0 || !exe_build_ok(link_image_build.out)) {
            cleanup();
            return fail("c94_libarg: 默认 LinkImage rc=" +
                        std::to_string(link_image_build.code) + " out=" +
                        link_image_build.out + " err=" + link_image_build.err);
        }
    }
    // B98 方案 A：实参确为语句型（局部/数组元素/形参）→ bind 放行
    // （check rc=0），`exe --static`（COFF）与默认动态（LinkImage）都
    // rc=0；三处语句型实参各生成一条 12B MDATA：
    //   mov [esp],eax / mov [esp+4],edx / mov dword [esp+8],0x80000008
    // b98 §4.1 的 ECL 对应形态是 `push 0x80000008; push hi; push lo`，
    // 工件 tmp/b98/out/ctx_ecl.dll 的 `f_param`（RVA 0x100013d4）即此。
    {
        const std::string arg_dir = common::path_join(directory, "libarg");
        const char* arg_code =
            ".版本 2\n"
            ".支持库 krnln\n"
            "\n"
            ".程序集 main, , 库实参语句型\n"
            "\n"
            ".子程序 检查, 整数型\n"
            ".参数 条件, 语句型\n"
            "    查找 (条件)\n"
            "    返回 (0)\n"
            "\n"
            ".子程序 _启动子程序, 整数型\n"
            ".局部变量 s, 语句型\n"
            ".局部变量 arr, 语句型, , \"2\"\n"
            "    查找 (s)\n"
            "    查找 (arr [1])\n"
            "    检查 (s)\n"
            "    返回 (0)\n";
        const char* arg_config =
            "{\n"
            "    \"程序类型\": 1,\n"
            "    \"名称\": \"c90_libarg\",\n"
            "    \"作者\": \"\",\n"
            "    \"描述\": \"库命令语句型实参放行\",\n"
            "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
            "    \"支持库\": [\"krnln\"],\n"
            "    \"模块\": []\n"
            "}";
        Status written = write_project(arg_dir, arg_config, arg_code);
        if (!written.ok()) {
            cleanup();
            return written;
        }
        auto checked = run_cli({"check", arg_dir});
        if (checked.code != 0 ||
            checked.out.find("BIND_STATEMENT_LIB_ARG") != std::string::npos) {
            cleanup();
            return fail("b98_libarg: 语句型实参未 rc=0/仍报 "
                        "BIND_STATEMENT_LIB_ARG (rc=" +
                        std::to_string(checked.code) + " out=" + checked.out +
                        ")");
        }
        const std::string static_exe =
            common::path_join(directory, "libarg_stmt_static.exe");
        auto static_build = run_cli({"exe", "--static", arg_dir, static_exe});
        if (static_build.code != 0 || !exe_build_ok(static_build.out)) {
            cleanup();
            return fail("b98_libarg: exe --static rc=" +
                        std::to_string(static_build.code) + " out=" +
                        static_build.out + " err=" + static_build.err);
        }
        const std::string dyn_exe =
            common::path_join(directory, "libarg_stmt_dyn.exe");
        auto link_image_build = run_cli({"exe", arg_dir, dyn_exe});
        if (link_image_build.code != 0 || !exe_build_ok(link_image_build.out)) {
            cleanup();
            return fail("b98_libarg: 默认 LinkImage rc=" +
                        std::to_string(link_image_build.code) + " out=" +
                        link_image_build.out + " err=" +
                        link_image_build.err);
        }
        // 12B 形状：lo=code(eax)、hi=env(edx)、dt=0x80000008。
        const std::vector<std::uint8_t> mdata = {
            0x89, 0x04, 0x24,              // mov [esp], eax      (lo=code)
            0x89, 0x54, 0x24, 0x04,        // mov [esp+4], edx    (hi=env)
            0xc7, 0x44, 0x24, 0x08,        // mov dword [esp+8],
            0x08, 0x00, 0x00, 0x80};       //   0x80000008
        // 形参转发：`mov eax,[ebp+8]; mov edx,[ebp+0xc]` 后接 12B。
        const std::vector<std::uint8_t> param_mdata = {
            0x8b, 0x45, 0x08,              // mov eax, [ebp+8]
            0x8b, 0x55, 0x0c,              // mov edx, [ebp+0xc]
            0x89, 0x04, 0x24,
            0x89, 0x54, 0x24, 0x04,
            0xc7, 0x44, 0x24, 0x08,
            0x08, 0x00, 0x00, 0x80};
        const auto count_pattern =
            [](const std::vector<std::uint8_t>& data,
               const std::vector<std::uint8_t>& pattern) {
                std::size_t count = 0;
                auto it = data.begin();
                while ((it = std::search(it, data.end(), pattern.begin(),
                                         pattern.end())) != data.end()) {
                    ++count;
                    it += pattern.size();
                }
                return count;
            };
        for (const std::string& image : {static_exe, dyn_exe}) {
            auto bytes = common::read_all(image);
            if (!bytes.ok()) {
                cleanup();
                return bytes.status();
            }
            const std::size_t count = count_pattern(bytes.value(), mdata);
            if (count != 3) {
                cleanup();
                return fail("b98_libarg: " + image + " 语句型 12B MDATA 出现 " +
                            std::to_string(count) + " 次（期望 3：局部/数组元素/"
                            "形参）");
            }
            if (count_pattern(bytes.value(), param_mdata) != 1) {
                cleanup();
                return fail("b98_libarg: " + image +
                            " 形参转发不是 {lo=[ebp+8], hi=[ebp+0xc], "
                            "dt=0x80000008}");
            }
        }
        // EPK 模块路径（LinkImage + MCallKrnlnLibCmd）共用同一实参编组：
        // 公开方法内 `查找(语句型形参)` 与 `查找(语句型局部)` 各一处 12B。
        const std::string epk_dir = common::path_join(directory, "libarg_epk");
        const char* epk_code =
            ".版本 2\n"
            ".支持库 krnln\n"
            "\n"
            ".程序集 程序集1\n"
            "\n"
            ".子程序 _启动子程序, 整数型\n"
            "    返回 (0)\n"
            "\n"
            ".子程序 语句查找, 整数型, 公开\n"
            ".参数 条件, 语句型\n"
            ".局部变量 s, 语句型\n"
            "    查找 (条件)\n"
            "    查找 (s)\n"
            "    返回 (0)\n";
        const char* epk_config =
            "{\n"
            "    \"程序类型\": 1000,\n"
            "    \"名称\": \"b98_libarg_epk\",\n"
            "    \"作者\": \"\",\n"
            "    \"描述\": \"EPK 语句型实参\",\n"
            "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
            "    \"支持库\": [\"krnln\"],\n"
            "    \"模块\": []\n"
            "}";
        Status epk_written = write_project(epk_dir, epk_config, epk_code);
        if (!epk_written.ok()) {
            cleanup();
            return epk_written;
        }
        const std::string epk_path =
            common::path_join(directory, "libarg_epk.epk");
        auto epk_build = run_cli({"epk", epk_dir, epk_path});
        if (epk_build.code != 0 || !common::path_exists(epk_path)) {
            cleanup();
            return fail("b98_libarg: EPK rc=" +
                        std::to_string(epk_build.code) + " err=" +
                        epk_build.err);
        }
        auto epk_bytes = common::read_all(epk_path);
        if (!epk_bytes.ok()) {
            cleanup();
            return epk_bytes.status();
        }
        if (count_pattern(epk_bytes.value(), mdata) != 2) {
            cleanup();
            return fail("b98_libarg: EPK 语句型 12B MDATA 数量不是 2（形参/"
                        "局部）");
        }
    }
    // B99 Q3：语句型形参传整个数组/结构 → check 与 exe 都在 bind 期报
    // ECL 10024（ECL 1.2.5.7 实测，docs/reference/b99-diag-probes.md §4），
    // 不再由 codegen 兜底。数组元素/结构成员/字节集局部仍放行。
    {
        const std::string neg_dir = common::path_join(directory, "libarg_array");
        const char* neg_code =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".数据类型 点, , 测试\n"
            ".成员 x, 整数型\n"
            "\n"
            ".程序集 main, , 负例\n"
            "\n"
            ".子程序 _启动子程序, 整数型\n"
            ".局部变量 arr, 语句型, , \"2\"\n"
            ".局部变量 ints, 整数型, , \"3\"\n"
            ".局部变量 texts, 文本型, , \"2\"\n"
            ".局部变量 p, 点\n"
            "    查找 (arr)\n"
            "    查找 (ints)\n"
            "    查找 (texts)\n"
            "    查找 (p)\n"
            "    查找 ({\"a\", \"b\"})\n"
            "    返回 (0)\n";
        const char* neg_config =
            "{\n"
            "    \"程序类型\": 1,\n"
            "    \"名称\": \"b98_libarg_array\",\n"
            "    \"作者\": \"\",\n"
            "    \"描述\": \"语句型数组/结构实参负例\",\n"
            "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
            "    \"支持库\": [\"krnln\"],\n"
            "    \"模块\": []\n"
            "}";
        const std::string ecl_message =
            "子语句参数未返回数据或返回了非系统基本类型或数组型数据。";
        Status written = write_project(neg_dir, neg_config, neg_code);
        if (!written.ok()) {
            cleanup();
            return written;
        }
        const auto count_code = [](const std::string& text,
                                   const std::string& code) {
            std::size_t count = 0;
            std::size_t at = 0;
            while ((at = text.find(code, at)) != std::string::npos) {
                ++count;
                at += code.size();
            }
            return count;
        };
        auto checked = run_cli({"check", neg_dir});
        if (checked.code != 3 ||
            count_code(checked.out, "ECL_10024") != 5 ||
            checked.out.find(ecl_message) == std::string::npos) {
            cleanup();
            return fail("b99_libarg_array: check 未 rc=3/5×10024 (rc=" +
                        std::to_string(checked.code) + " n=" +
                        std::to_string(count_code(checked.out, "ECL_10024")) +
                        " out=" + checked.out + ")");
        }
        auto build = run_cli({"exe", "--static", neg_dir,
                              common::path_join(directory, "libarg_array.exe")});
        if (build.code != 3 ||
            build.err.find("ECL_10024") == std::string::npos ||
            build.err.find(ecl_message) == std::string::npos) {
            cleanup();
            return fail("b99_libarg_array: exe --static 未 rc=3/10024 (rc=" +
                        std::to_string(build.code) + " err=" + build.err + ")");
        }
    }
    // B99 Q3 正例：数组元素/结构成员/字节集局部/语句型标量进入语句型形参
    // 编译通过（ECL 实测同）；数值字面量数组 `{1,2}`/`{}` 在 ECL 中按
    // 字节集常量编组（OBJ 实测 dt=0x80000005），转 txt/exe 同样放行。
    {
        const std::string pos_dir = common::path_join(directory, "libarg_elem");
        const char* pos_code =
            ".版本 2\n"
            ".支持库 krnln\n"
            ".数据类型 点, , 测试\n"
            ".成员 x, 整数型\n"
            "\n"
            ".程序集 main, , 正例\n"
            "\n"
            ".子程序 _启动子程序, 整数型\n"
            ".局部变量 arr, 语句型, , \"2\"\n"
            ".局部变量 ints, 整数型, , \"3\"\n"
            ".局部变量 p, 点\n"
            ".局部变量 d, 字节集\n"
            ".局部变量 s, 语句型\n"
            "    查找 (arr [1])\n"
            "    查找 (ints [1])\n"
            "    查找 (p.x)\n"
            "    查找 (d)\n"
            "    查找 (s)\n"
            "    查找 ({1, 2})\n"
            "    查找 ({})\n"
            "    返回 (0)\n";
        const char* pos_config =
            "{\n"
            "    \"程序类型\": 1,\n"
            "    \"名称\": \"b99_libarg_elem\",\n"
            "    \"作者\": \"\",\n"
            "    \"描述\": \"语句型实参数组元素/成员/字节集正例\",\n"
            "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
            "    \"支持库\": [\"krnln\"],\n"
            "    \"模块\": []\n"
            "}";
        Status written = write_project(pos_dir, pos_config, pos_code);
        if (!written.ok()) {
            cleanup();
            return written;
        }
        auto checked = run_cli({"check", pos_dir});
        if (checked.code != 0 ||
            checked.out.find("ECL_10024") != std::string::npos) {
            cleanup();
            return fail("b99_libarg_elem: 正例 rc=" +
                        std::to_string(checked.code) + " out=" + checked.out);
        }
    }
    // C94 正向：语句型实参在 check 可达集外（DLL 公开方法）可编译，
    // 生成的 12B MDATA 必须是 {lo=code, hi=env, dt=0x80000008}。
    // 字节断言（argc=1，slot 0）：89 04 24 / 89 54 24 04 /
    // c7 44 24 08 08 00 00 80。
    {
        const std::string stmt_dir =
            common::path_join(directory, "libarg_stmt");
        const char* stmt_code =
            ".版本 2\n"
            ".支持库 krnln\n"
            "\n"
            ".程序集 main, , 语句型转发\n"
            "\n"
            ".子程序 _启动子程序, 整数型\n"
            "    返回 (0)\n"
            "\n"
            ".子程序 转发, , 公开\n"
            ".参数 s, 语句型\n"
            "    查找 (s)\n";
        const char* stmt_config =
            "{\n"
            "    \"程序类型\": 2,\n"
            "    \"名称\": \"c94_libarg_stmt\",\n"
            "    \"作者\": \"\",\n"
            "    \"描述\": \"语句型实参 8B 透传\",\n"
            "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
            "    \"支持库\": [\"krnln\"],\n"
            "    \"模块\": []\n"
            "}";
        Status written = write_project(stmt_dir, stmt_config, stmt_code);
        if (!written.ok()) {
            cleanup();
            return written;
        }
        const std::string dll_path =
            common::path_join(directory, "libarg_stmt.dll");
        auto build = run_cli({"exe", "--static", stmt_dir, dll_path});
        if (build.code != 0 || !exe_build_ok(build.out)) {
            cleanup();
            return fail("c94_libarg_stmt: exe --static rc=" +
                        std::to_string(build.code) + " out=" + build.out +
                        " err=" + build.err);
        }
        auto bytes = common::read_all(dll_path);
        if (!bytes.ok()) {
            cleanup();
            return bytes.status();
        }
        const std::uint8_t pattern[] = {
            0x89, 0x04, 0x24,              // mov [esp], eax      (lo=code)
            0x89, 0x54, 0x24, 0x04,        // mov [esp+4], edx    (hi=env)
            0xc7, 0x44, 0x24, 0x08,        // mov dword [esp+8],
            0x08, 0x00, 0x00, 0x80};       //   0x80000008
        const auto& data = bytes.value();
        const bool found =
            std::search(data.begin(), data.end(), std::begin(pattern),
                        std::end(pattern)) != data.end();
        if (!found) {
            cleanup();
            return fail("c94_libarg_stmt: 生成代码缺少语句型 8B MDATA "
                        "{lo=code, hi=env, dt=0x80000008}");
        }
    }

    // ---- 4) DLL 导出拒绝顺序不变（语句型同样先查数组/可空）----
    {
        const char* neg_config =
            "{\n"
            "    \"程序类型\": 2,\n"
            "    \"名称\": \"c90_dllneg\",\n"
            "    \"作者\": \"\",\n"
            "    \"描述\": \"语句型导出负例\",\n"
            "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
            "    \"支持库\": [\"krnln\"],\n"
            "    \"模块\": []\n"
            "}";
        const auto expect_reject = [&](const char* name, const char* param,
                                       const char* modifier,
                                       const char* needle) {
            const std::string dir =
                common::path_join(directory, std::string("neg_") + name);
            std::string param_line = std::string(".参数 值, ") + param;
            if (modifier[0] != '\0') {
                param_line += ", ";
                param_line += modifier;
            }
            std::string code =
                ".版本 2\n"
                ".支持库 krnln\n"
                "\n"
                ".程序集 main, , 负例\n"
                "\n"
                ".子程序 _启动子程序, 整数型\n"
                "    返回 (0)\n"
                "\n"
                ".子程序 公开方法, , 公开\n" +
                param_line + "\n" +
                "    返回 ()\n";
            Status written = write_project(dir, neg_config, code.c_str());
            if (!written.ok()) return written.to_string();
            auto result = run_cli({"exe", dir,
                                   common::path_join(
                                       directory,
                                       std::string("neg_") + name + ".dll")});
            if (result.code != 3) {
                return std::string(name) + ": 未 rc=3 (rc=" +
                       std::to_string(result.code) + ")";
            }
            if (result.err.find(needle) == std::string::npos) {
                return std::string(name) + ": 缺少诊断 " + needle +
                       " err=" + result.err;
            }
            return std::string();
        };
        const std::string array_err =
            expect_reject("array", "语句型", "数组", "错误(10060)");
        if (!array_err.empty()) {
            cleanup();
            return fail("b90_statement: " + array_err);
        }
        const std::string nullable_err =
            expect_reject("nullable", "语句型", "可空", "错误(10061)");
        if (!nullable_err.empty()) {
            cleanup();
            return fail("b90_statement: " + nullable_err);
        }
        const std::string generic_err =
            expect_reject("generic", "通用型", "", "ECL 1.2.5.7");
        if (!generic_err.empty()) {
            cleanup();
            return fail("b90_statement: " + generic_err);
        }
    }

    cleanup();
    return {};
}

// C90-1b：DLL（静态 COFF + 默认动态 LinkImage）与 EPK 语句型导出。
//   * DLL 值参/返回 8B（thunk `ret 8`、EDX:EAX）；`参考 语句型` 4B 槽地址；
//     C 消费者 `long long` 调用高/低 dword 全保留，参考写回两个 dword；
//   * EPK export 键 = MD5(GBK("方法@条件语句型[/条件语句型]"))，与 ECL
//     逐字节一致（b83 §5；语句转发@条件语句型/条件语句型 = 7A3789…）；
//   * ecxx 消费者经 .ec 声明派发调用，语句型值参/返回/参考 8B 正确。
Status test_b90_statement_export_e2e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b90_export: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };

    const std::string dll_config =
        "{\n"
        "    \"程序类型\": 2,\n"
        "    \"名称\": \"c90_dllexp\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"语句型导出\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string dll_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main, , 语句型导出\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        "\n"
        ".子程序 语句回显, 语句型, 公开\n"
        ".参数 值, 语句型\n"
        "    返回 (值)\n"
        "\n"
        ".子程序 参考读, 语句型, 公开\n"
        ".参数 r, 语句型, 参考\n"
        "    返回 (r)\n"
        "\n"
        ".子程序 参考写回, , 公开\n"
        ".参数 r, 语句型, 参考\n"
        ".参数 v, 语句型\n"
        "    r ＝ v\n";
    const std::string dll_dir = common::path_join(directory, "dllproj");
    if (Status written = write_project(dll_dir, dll_config.c_str(),
                                       dll_code.c_str());
        !written.ok()) {
        cleanup();
        return written;
    }

    // ---- A) DLL 编译（默认动态 + --static），导出集合 3 个 ----
    std::vector<std::string> dll_paths;
    for (const bool static_mode : {false, true}) {
        const std::string out = common::path_join(
            directory, static_mode ? "stmt_static.dll" : "stmt_dyn.dll");
        const CliResult built =
            static_mode
                ? run_cli({"exe", "--static", dll_dir, out})
                : run_cli({"exe", dll_dir, out});
        if (built.code != 0 ||
            built.out.find("exports=3") == std::string::npos) {
            cleanup();
            return fail(std::string("b90_export: DLL ") +
                        (static_mode ? "--static" : "默认动态") +
                        " 编译失败 code=" + std::to_string(built.code) +
                        " out=" + built.out + " err=" + built.err);
        }
        dll_paths.push_back(out);
    }

    // ---- B) C 消费者：8B 值参/返回、4B 参考写回 8B ----
    std::string gxx;
    if (const char* env = std::getenv("ECXX_GXX");
        env != nullptr && *env != '\0' && common::path_exists(env)) {
        gxx = env;
    }
    if (gxx.empty() &&
        common::path_exists("D:\\soft\\mingw32\\bin\\g++.exe")) {
        gxx = "D:\\soft\\mingw32\\bin\\g++.exe";
    }
    if (!gxx.empty()) {
        const std::string consumer_c =
            common::path_join(directory, "stmt_consumer.c");
        const std::string consumer_exe =
            common::path_join(directory, "stmt_consumer.exe");
        const std::string source =
            "#include <windows.h>\n"
            "#include <stdio.h>\n"
            "#include <stdint.h>\n"
            "typedef int64_t (__stdcall *echo_fn)(int64_t);\n"
            "typedef int64_t (__stdcall *refread_fn)(int64_t*);\n"
            "typedef void (__stdcall *refwrite_fn)(int64_t*, int64_t);\n"
            "int main(int argc, char** argv) {\n"
            "    (void)argc;\n"
            "    if (argv[1] == NULL) return 2;\n"
            "    HMODULE h = LoadLibraryA(argv[1]);\n"
            "    if (!h) { printf(\"load failed %lu\\n\", GetLastError());"
            " return 3; }\n"
            "    echo_fn e = (echo_fn)GetProcAddress(h,"
            " \"\\xD3\\xEF\\xBE\\xE4\\xBB\\xD8\\xCF\\xD4\");\n"
            "    refread_fn r = (refread_fn)GetProcAddress(h,"
            " \"\\xB2\\xCE\\xBF\\xBC\\xB6\\xC1\");\n"
            "    refwrite_fn w = (refwrite_fn)GetProcAddress(h,"
            " \"\\xB2\\xCE\\xBF\\xBC\\xD0\\xB4\\xBB\\xD8\");\n"
            "    if (!e || !r || !w) { printf(\"gpa failed\\n\");"
            " return 4; }\n"
            "    int64_t v = (int64_t)0x1122334455667788ULL;\n"
            "    int64_t out = e(v);\n"
            "    int64_t slot = (int64_t)0xA1B2C3D40F1E2D3CULL;\n"
            "    int64_t rout = r(&slot);\n"
            "    int64_t dst = 0;\n"
            "    w(&dst, v);\n"
            "    printf(\"DIRECT %016llx\\n\", (unsigned long long)out);\n"
            "    printf(\"REFREAD %016llx\\n\", (unsigned long long)rout);\n"
            "    printf(\"REFWRITE %016llx\\n\", (unsigned long long)dst);\n"
            "    FreeLibrary(h);\n"
            "    return (out == v && rout == slot && dst == v) ? 0 : 5;\n"
            "}\n";
        if (Status written = w19_write_file(consumer_c, source);
            !written.ok()) {
            cleanup();
            return written;
        }
        int compile_code = -1;
        std::string compile_out;
        if (Status status = run_process_capture(
                gxx,
                {"-m32", "-O2", "-static", "-static-libgcc", "-o",
                 consumer_exe, consumer_c},
                compile_code, compile_out);
            !status.ok()) {
            cleanup();
            return status;
        }
        if (compile_code != 0) {
            cleanup();
            return fail("b90_export: C 消费者编译失败: " + compile_out);
        }
        for (const std::string& dll_path : dll_paths) {
            int run_code = -1;
            std::string output;
            if (Status status = run_process_capture(
                    consumer_exe, {dll_path}, run_code, output);
                !status.ok()) {
                cleanup();
                return status;
            }
            static constexpr const char* kExpect[] = {
                "DIRECT 1122334455667788",
                "REFREAD a1b2c3d40f1e2d3c",
                "REFWRITE 1122334455667788"};
            for (const char* item : kExpect) {
                if (output.find(item) == std::string::npos) {
                    cleanup();
                    return fail("b90_export: C 消费者缺少 " +
                                std::string(item) + " out=" +
                                w18_escape(output) + " dll=" + dll_path);
                }
            }
            if (run_code != 0) {
                cleanup();
                return fail("b90_export: C 消费者退出码 " +
                            std::to_string(run_code) + " out=" +
                            w18_escape(output));
            }
        }
    }

    // ---- C) EPK：签名键 `条件语句型` + ecxx 消费者 8B 派发 ----
    const std::string module_config =
        "{\n"
        "    \"程序类型\": 1000,\n"
        "    \"名称\": \"c90mod\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"语句型模块\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const std::string module_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 程序集1\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        "    返回 (0)\n"
        "\n"
        ".子程序 语句转发, 语句型, 公开\n"
        ".参数 值, 语句型\n"
        "    返回 (值)\n"
        "\n"
        ".子程序 语句参考读, 语句型, 公开\n"
        ".参数 r, 语句型, 参考\n"
        "    返回 (r)\n"
        "\n"
        ".子程序 语句参考写回, , 公开\n"
        ".参数 r, 语句型, 参考\n"
        ".参数 v, 语句型\n"
        "    r ＝ v\n";
    const std::string module_dir = common::path_join(directory, "modproj");
    if (Status written = write_project(module_dir, module_config.c_str(),
                                       module_code.c_str());
        !written.ok()) {
        cleanup();
        return written;
    }
    const std::string epk_path = common::path_join(directory, "c90mod.epk");
    const std::string decl_path = common::path_join(directory, "c90mod.ec");
    const CliResult epk_built = run_cli({"epk", module_dir, epk_path});
    if (epk_built.code != 0 || !common::path_exists(epk_path) ||
        !common::path_exists(decl_path)) {
        cleanup();
        return fail("b90_export: EPK 编译失败 code=" +
                    std::to_string(epk_built.code) + " err=" + epk_built.err);
    }
    auto epk_bytes = common::read_all(epk_path);
    if (!epk_bytes.ok()) {
        cleanup();
        return epk_bytes.status();
    }
    const std::string epk_image(epk_bytes.value().begin(),
                                epk_bytes.value().end());
    const auto gbk = [](std::string_view text) {
        auto converted = common::utf8_to_gbk(text);
        return converted.ok() ? converted.value() : std::string(text);
    };
    const auto signature_hash = [&](std::string_view method,
                                    std::string_view ret,
                                    std::initializer_list<std::string_view>
                                        params) {
        std::string signature = gbk(method);
        signature += '@';
        signature += gbk(ret);
        for (std::string_view param : params) {
            signature += '/';
            signature += gbk(param);
        }
        return common::md5_upper_hex(signature);
    };
    // ECL 实测值（b83 §5）：同签名签名键必须逐字节一致。
    if (signature_hash("语句转发", "条件语句型", {"条件语句型"}) !=
        "7A3789D7291A3FA9DA284B8E079C15FB") {
        cleanup();
        return fail("b90_export: 签名 MD5 计算与 ECL 基准不符");
    }
    const std::string forward_hash =
        signature_hash("语句转发", "条件语句型", {"条件语句型"});
    const std::string refread_hash =
        signature_hash("语句参考读", "条件语句型", {"条件语句型"});
    const std::string refwrite_hash = signature_hash(
        "语句参考写回", "void", {"条件语句型", "条件语句型"});
    if (epk_image.find(forward_hash) == std::string::npos ||
        epk_image.find(refread_hash) == std::string::npos ||
        epk_image.find(refwrite_hash) == std::string::npos) {
        cleanup();
        return fail("b90_export: EPK export 键缺少 条件语句型 签名 MD5");
    }

    std::string decl_in_json = decl_path;
    for (char& ch : decl_in_json) {
        if (ch == '\\') ch = '/';
    }
    std::string epk_in_code = epk_path;
    for (char& ch : epk_in_code) {
        if (ch == '\\') ch = '/';
    }
    const std::string consumer_config =
        "{\n"
        "    \"程序类型\": 0,\n"
        "    \"名称\": \"c90cons\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"语句型 EPK 消费者\",\n"
        "    \"版本\": {\"主版本\": 1, \"次版本\": 0},\n"
        "    \"支持库\": [\"krnln\", \"spec\"],\n"
        "    \"模块\": [\"" + decl_in_json + "\"]\n"
        "}";
    const std::string consumer_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".支持库 spec\n"
        "\n"
        ".DLL命令 RtlMoveMemory_, , \"kernel32\", \"RtlMoveMemory\"\n"
        ".参数 目的, 整数型\n"
        ".参数 源, 整数型\n"
        ".参数 长度, 整数型\n"
        "\n"
        ".数据类型 双字\n"
        ".成员 低, 整数型\n"
        ".成员 高, 整数型\n"
        "\n"
        ".程序集 程序集1\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 a, 语句型\n"
        ".局部变量 b, 语句型\n"
        ".局部变量 t, 语句型\n"
        ".局部变量 p, 双字\n"
        ".局部变量 q, 双字\n"
        ".局部变量 ok, 逻辑型\n"
        "\n"
        "    ok ＝ 载入易包文件 (“" + epk_in_code + "”, “c90mod”)\n"
        "    标准输出 (1, “LOAD=” ＋ 到文本 (ok) ＋ 字符 (10))\n"
        "    p.低 ＝ 11223344\n"
        "    p.高 ＝ 55667788\n"
        "    RtlMoveMemory_ (取变量数据地址 (a), 取变量数据地址 (p.低), 8)\n"
        "    b ＝ 语句转发 (a)\n"
        "    RtlMoveMemory_ (取变量数据地址 (q.低), 取变量数据地址 (b), 8)\n"
        "    标准输出 (1, “FWD=” ＋ 到文本 (q.低) ＋ “,” ＋ "
        "到文本 (q.高) ＋ 字符 (10))\n"
        "    b ＝ 语句参考读 (a)\n"
        "    RtlMoveMemory_ (取变量数据地址 (q.低), 取变量数据地址 (b), 8)\n"
        "    标准输出 (1, “REFREAD=” ＋ 到文本 (q.低) ＋ “,” ＋ "
        "到文本 (q.高) ＋ 字符 (10))\n"
        "    t ＝ 0\n"
        "    语句参考写回 (t, a)\n"
        "    RtlMoveMemory_ (取变量数据地址 (q.低), 取变量数据地址 (t), 8)\n"
        "    标准输出 (1, “REFWRITE=” ＋ 到文本 (q.低) ＋ “,” ＋ "
        "到文本 (q.高) ＋ 字符 (10))\n"
        "    返回 (0)\n";
    const std::string consumer_dir =
        common::path_join(directory, "consproj");
    if (Status written = write_project(
            consumer_dir, consumer_config.c_str(), consumer_code.c_str());
        !written.ok()) {
        cleanup();
        return written;
    }
    const std::string consumer_exe =
        common::path_join(consumer_dir, "epk_consumer.exe");
    const CliResult consumer_built =
        run_cli({"exe", "--epk-dispatch", consumer_dir, consumer_exe});
    if (consumer_built.code != 0 ||
        consumer_built.out.find("epk-dispatch=on") == std::string::npos) {
        cleanup();
        return fail("b90_export: EPK 消费者编译失败 code=" +
                    std::to_string(consumer_built.code) + " out=" +
                    consumer_built.out + " err=" + consumer_built.err);
    }
    int exit_code = -1;
    std::string output;
    if (Status status =
            run_executable_capture(consumer_exe, exit_code, output);
        !status.ok()) {
        cleanup();
        return status;
    }
    static constexpr const char* kEpkExpect[] = {
        "FWD=11223344,55667788",
        "REFREAD=11223344,55667788",
        "REFWRITE=11223344,55667788"};
    for (const char* item : kEpkExpect) {
        if (output.find(item) == std::string::npos) {
            cleanup();
            return fail("b90_export: EPK 消费者缺少 " + std::string(item) +
                        " out=" + w18_escape(output));
        }
    }
    if (exit_code != 0) {
        cleanup();
        return fail("b90_export: EPK 消费者退出码 " +
                    std::to_string(exit_code) + " out=" +
                    w18_escape(output));
    }

    cleanup();
    return {};
}

// B98 T2：动态库命令行（`_ecxx_dyn_call`）的语句型实参白名单与 12B 编组。
// 动态与静态路径共用同一 MDATA 槽序列；`ecxx_dyn_call` 原样转发 args 数组
// （scripts/stub/dynamic_runtime_stub.c），所以语句型实参必须同样生成
// {lo=code, hi=env, dt=0x80000008}，不能被白名单拒绝。
Status test_b98_statement_dynamic_call() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机无 krnln 元数据：跳过。
    }
    constexpr std::uint32_t kStatement = 0x80000008u;
    constexpr std::uint32_t kLocalTag = 0x0B98B001u;
    constexpr std::uint32_t kMethodTag = 0x0B98B002u;
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    program.vars.push_back(
        w17_var_decl(builder, kLocalTag, kStatement, "s"));
    // 调用 krnln `查找`(index 399)：arg0 声明 0x80000008。
    ast::Ref call_ref;
    call_ref.kind = ast::RefKind::Lib;
    call_ref.lib = 0;
    call_ref.tag = 399;
    call_ref.name = builder.intern("查找");
    call_ref.bound = 1;
    ast::Stmt call_stmt;
    call_stmt.kind = ast::StmtKind::CallStmt;
    call_stmt.ref = builder.add_ref(call_ref);
    call_stmt.kids = builder.add_expr_children(
        std::vector<ast::ExprId>{w17_variable(builder, kLocalTag)});
    ast::Method method;
    method.name = builder.intern("动态语句");
    method.tag = kMethodTag;
    method.ret_type = 0x80000001u;
    method.locals = ast::Range{0, 1};
    method.body = w17_block(builder, {builder.add_stmt(call_stmt)});
    program.methods.push_back(method);

    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    std::vector<codegen::DynamicCallLibrary> dynamic_libraries;
    codegen::DynamicCallLibrary krnln_dynamic;
    krnln_dynamic.short_name = "krnln";
    krnln_dynamic.lib_id = 0;
    dynamic_libraries.push_back(krnln_dynamic);
    codegen::MethodCodegenOptions options;
    options.dynamic_libraries = &dynamic_libraries;
    auto generated = codegen::generate_method_ex(
        program, program.methods[0], layout.value(), options);
    if (!generated.ok()) {
        return fail("b98_dynamic_call: 动态语句型实参编译失败: " +
                    generated.status().to_string());
    }
    if (!w25_has_fixup(generated.value(), "_ecxx_dyn_call")) {
        return fail("b98_dynamic_call: 未走 _ecxx_dyn_call 动态路径");
    }
    const std::vector<std::uint8_t> mdata = {
        0x89, 0x04, 0x24, 0x89, 0x54, 0x24, 0x04,
        0xc7, 0x44, 0x24, 0x08, 0x08, 0x00, 0x00, 0x80};
    const auto& code = generated.value().code;
    if (std::search(code.begin(), code.end(), mdata.begin(), mdata.end()) ==
        code.end()) {
        return fail("b98_dynamic_call: 动态路径缺少语句型 12B MDATA "
                    "{lo=code, hi=env, dt=0x80000008}");
    }
    return {};
}

// ---------- B98 方案 B：语句型实参惰性闭包 ----------

namespace {

// 闭包 code 地址构造：call $+5 / pop eax / add eax,imm32。
// 返回 body（闭包体入口）与 pop 指令在方法缓冲中的偏移。
bool find_statement_closure(const std::vector<std::uint8_t>& code,
                            std::size_t from, std::size_t& body_offset,
                            std::size_t& pop_offset) {
    static const std::uint8_t kPrologue[] = {0x55, 0x53, 0x56,
                                             0x57, 0x8b, 0xe8};
    for (std::size_t i = from; i + 12 <= code.size(); ++i) {
        if (code[i] != 0xE8 || code[i + 1] != 0 || code[i + 2] != 0 ||
            code[i + 3] != 0 || code[i + 4] != 0) {
            continue;
        }
        if (code[i + 5] != 0x58 || code[i + 6] != 0x81 ||
            code[i + 7] != 0xC0) {
            continue;
        }
        std::int32_t delta = 0;
        std::memcpy(&delta, code.data() + i + 8, 4);
        const std::int64_t target =
            static_cast<std::int64_t>(i + 5) + delta;
        if (target < 0 ||
            static_cast<std::size_t>(target) + sizeof(kPrologue) >
                code.size()) {
            continue;
        }
        const auto at = code.begin() + static_cast<std::size_t>(target);
        if (!std::equal(std::begin(kPrologue), std::end(kPrologue), at)) {
            continue;
        }
        body_offset = static_cast<std::size_t>(target);
        pop_offset = i + 5;
        return true;
    }
    return false;
}

struct ClosureCaseResult {
    std::uint32_t out[3] = {0, 0, 0};
};

// 探针局部：类型用于布局，value 写入伪父帧（4B，float 传位模式）。
struct ClosureLocal {
    std::uint32_t tag = 0;
    std::uint32_t type = 0;
    std::int32_t value = 0;
};

// 把方法码搬进可执行内存，按 EAX=env（伪父帧）直接调用闭包体并回收
// EAX/EDX/ECX 三元组。只用于无外部 fixup 的标量闭包。
Status jit_invoke_statement_closure_locals(
    const codegen::GeneratedMethod& method,
    const std::vector<ClosureLocal>& locals, ClosureCaseResult& result) {
    std::size_t body_offset = 0;
    std::size_t pop_offset = 0;
    if (!find_statement_closure(method.code, 0, body_offset, pop_offset)) {
        return fail("b98_closure_jit: 未找到 `call $+5; pop; add` 闭包构造");
    }
    void* memory = VirtualAlloc(nullptr, method.code.size(),
                                MEM_COMMIT | MEM_RESERVE,
                                PAGE_EXECUTE_READWRITE);
    if (memory == nullptr) {
        return fail("b98_closure_jit: VirtualAlloc 失败");
    }
    std::memcpy(memory, method.code.data(), method.code.size());
    FlushInstructionCache(GetCurrentProcess(), memory, method.code.size());
    alignas(16) std::uint8_t frame[256] = {};
    auto* env = frame + 128;
    for (const ClosureLocal& local : locals) {
        const codegen::VariableSlot* slot = method.layout.find(local.tag);
        if (slot == nullptr) {
            VirtualFree(memory, 0, MEM_RELEASE);
            return fail("b98_closure_jit: 方法布局缺少探针局部变量");
        }
        std::memcpy(env + slot->disp, &local.value, sizeof(local.value));
    }
    auto* entry = static_cast<std::uint8_t*>(memory) + body_offset;
    ecxx_jit_invoke_closure(entry, env, result.out);
    VirtualFree(memory, 0, MEM_RELEASE);
    return {};
}

Status jit_invoke_statement_closure(const codegen::GeneratedMethod& method,
                                    std::uint32_t local_tag,
                                    std::int32_t local_value,
                                    ClosureCaseResult& result) {
    return jit_invoke_statement_closure_locals(
        method, {ClosureLocal{local_tag, 0, local_value}}, result);
}

// 构造 `查找(<expr>)` 方法（krnln 命令 399，arg0 = 0x80000008）。
template <typename MakeExpr>
common::Result<codegen::GeneratedMethod> build_statement_closure_method_multi(
    const std::vector<ClosureLocal>& locals, MakeExpr make_expr,
    std::uint32_t method_tag) {
    ast::Program program;
    ast::AstBuilder builder(program.arena);
    program.libraries.push_back(builder.intern("krnln"));
    for (const ClosureLocal& local : locals) {
        program.vars.push_back(
            w17_var_decl(builder, local.tag, local.type, "v"));
    }
    const ast::ExprId expr = make_expr(builder);
    ast::Ref call_ref;
    call_ref.kind = ast::RefKind::Lib;
    call_ref.lib = 0;
    call_ref.tag = 399;
    call_ref.name = builder.intern("查找");
    call_ref.bound = 1;
    ast::Stmt call_stmt;
    call_stmt.kind = ast::StmtKind::CallStmt;
    call_stmt.ref = builder.add_ref(call_ref);
    const ast::ExprId args[] = {expr};
    call_stmt.kids = builder.add_expr_children(args);
    ast::Method method;
    method.name = builder.intern("闭包探针");
    method.tag = method_tag;
    method.ret_type = 0x80000001u;
    method.locals = ast::Range{0, static_cast<std::uint32_t>(locals.size())};
    const std::vector<ast::StmtId> body = {builder.add_stmt(call_stmt)};
    method.body = w17_block(builder, body);
    program.methods.push_back(method);
    auto layout = codegen::build_program_data_layout(program);
    if (!layout.ok()) return layout.status();
    codegen::MethodCodegenOptions options;
    return codegen::generate_method_ex(program, program.methods[0],
                                       layout.value(), options);
}

template <typename MakeExpr>
common::Result<codegen::GeneratedMethod> build_statement_closure_method(
    MakeExpr make_expr, std::uint32_t local_type, std::uint32_t local_tag,
    std::uint32_t method_tag) {
    return build_statement_closure_method_multi(
        {ClosureLocal{local_tag, local_type, 0}}, make_expr, method_tag);
}

}  // namespace

// B98 方案 B：复合表达式实参生成内联惰性闭包；直接 JIT 调用闭包体验证
// EAX=lo/EDX=hi/ECX=dt 三元组（逻辑/整数/小数/双精度/文本形状）。
Status test_b98_statement_closure_jit() {
    if (auto loaded = libmeta::load_library("krnln"); !loaded.ok()) {
        return {};  // 本机无 krnln 元数据：跳过。
    }
    constexpr std::uint32_t kIntType = 0x80000301u;
    constexpr std::uint32_t kBoolType = 0x80000002u;
    constexpr std::uint32_t kLocal = 0x0B98C001u;

    // 1) 逻辑：`x ＞ 5` → 比较闭包，返回 dt=0x80000002。
    {
        auto generated = build_statement_closure_method(
            [&](ast::AstBuilder& builder) {
                return w17_binary(builder, codegen::detail::kOpGt,
                                  w17_variable(builder, kLocal),
                                  w17_int_literal(builder, 5));
            },
            kIntType, kLocal, 0x0B98C011u);
        if (!generated.ok()) {
            return fail("b98_closure_jit: 逻辑闭包编译失败: " +
                        generated.status().to_string());
        }
        ClosureCaseResult result;
        if (auto status = jit_invoke_statement_closure(
                generated.value(), kLocal, 7, result);
            !status.ok()) {
            return status;
        }
        if (result.out[0] != 1 || result.out[1] != 0 ||
            result.out[2] != kBoolType) {
            return fail("b98_closure_jit: `x ＞ 5`(x=7) 返回 {" +
                        std::to_string(result.out[0]) + "," +
                        std::to_string(result.out[1]) + ",0x" +
                        std::to_string(result.out[2]) +
                        "}，期望 {1,0,0x80000002}");
        }
        if (auto status = jit_invoke_statement_closure(
                generated.value(), kLocal, 3, result);
            !status.ok()) {
            return status;
        }
        if (result.out[0] != 0 || result.out[2] != kBoolType) {
            return fail("b98_closure_jit: `x ＞ 5`(x=3) 未返回逻辑假");
        }
    }

    // 2) 整数：`选择(b, 1, 2)`（纯具体分支的 ALL 元数据特例）→ 闭包，
    //    返回 dt=0x80000301。
    {
        auto generated = build_statement_closure_method(
            [&](ast::AstBuilder& builder) {
                return w50e_call_expr(
                    builder, ast::RefKind::Core, codegen::detail::kCommandSelect,
                    {w17_variable(builder, kLocal),
                     w17_int_literal(builder, 1),
                     w17_int_literal(builder, 2)});
            },
            kBoolType, kLocal, 0x0B98C012u);
        if (!generated.ok()) {
            return fail("b98_closure_jit: 选择闭包编译失败: " +
                        generated.status().to_string());
        }
        ClosureCaseResult result;
        if (auto status = jit_invoke_statement_closure(
                generated.value(), kLocal, 1, result);
            !status.ok()) {
            return status;
        }
        if (result.out[0] != 1 || result.out[1] != 0 ||
            result.out[2] != kIntType) {
            return fail("b98_closure_jit: `选择(真,1,2)` 返回 {" +
                        std::to_string(result.out[0]) + ",...,0x" +
                        std::to_string(result.out[2]) +
                        "}，期望 {1,0,0x80000301}");
        }
        if (auto status = jit_invoke_statement_closure(
                generated.value(), kLocal, 0, result);
            !status.ok()) {
            return status;
        }
        if (result.out[0] != 2 || result.out[2] != kIntType) {
            return fail("b98_closure_jit: `选择(假,1,2)` 未返回 2");
        }
    }

    // 3) 双精度：`x ＋ 2` → 闭包返回 EDX:EAX 位模式 + dt=0x80000601。
    {
        auto generated = build_statement_closure_method(
            [&](ast::AstBuilder& builder) {
                return w17_binary(builder, codegen::detail::kOpAdd,
                                  w17_variable(builder, kLocal),
                                  w17_int_literal(builder, 2));
            },
            kIntType, kLocal, 0x0B98C013u);
        if (!generated.ok()) {
            return fail("b98_closure_jit: 双精度闭包编译失败: " +
                        generated.status().to_string());
        }
        ClosureCaseResult result;
        if (auto status = jit_invoke_statement_closure(
                generated.value(), kLocal, 3, result);
            !status.ok()) {
            return status;
        }
        const std::uint64_t bits =
            (static_cast<std::uint64_t>(result.out[1]) << 32) |
            result.out[0];
        double value = 0.0;
        std::memcpy(&value, &bits, sizeof(value));
        if (result.out[2] != 0x80000601u || value != 5.0) {
            return fail("b98_closure_jit: `x ＋ 2`(x=3) 返回 dt=0x" +
                        std::to_string(result.out[2]) + " value=" +
                        std::to_string(value) + "，期望 dt=0x80000601 value=5");
        }
    }

    // 3b) 小数：`选择(b, 小数变量, 小数变量)` → 闭包。小数型结果在 EAX
    //     是 IEEE-754 4B 位模式（x87 约定不适用），dt=0x80000501。
    {
        constexpr std::uint32_t kFloatType = 0x80000501u;
        constexpr std::uint32_t kCondTag = 0x0B98C021u;
        constexpr std::uint32_t kTrueTag = 0x0B98C022u;
        constexpr std::uint32_t kFalseTag = 0x0B98C023u;
        float true_value = 1.5f;
        float false_value = 2.5f;
        std::int32_t true_bits = 0;
        std::int32_t false_bits = 0;
        std::memcpy(&true_bits, &true_value, sizeof(true_bits));
        std::memcpy(&false_bits, &false_value, sizeof(false_bits));
        const std::vector<ClosureLocal> locals = {
            {kCondTag, kBoolType, 1},
            {kTrueTag, kFloatType, true_bits},
            {kFalseTag, kFloatType, false_bits}};
        auto generated = build_statement_closure_method_multi(
            locals,
            [&](ast::AstBuilder& builder) {
                return w50e_call_expr(
                    builder, ast::RefKind::Core,
                    codegen::detail::kCommandSelect,
                    {w17_variable(builder, kCondTag),
                     w17_variable(builder, kTrueTag),
                     w17_variable(builder, kFalseTag)});
            },
            0x0B98C024u);
        if (!generated.ok()) {
            return fail("b98_closure_jit: 小数选择闭包编译失败: " +
                        generated.status().to_string());
        }
        ClosureCaseResult result;
        if (auto status = jit_invoke_statement_closure_locals(
                generated.value(), locals, result);
            !status.ok()) {
            return status;
        }
        if (result.out[0] != static_cast<std::uint32_t>(true_bits) ||
            result.out[1] != 0 || result.out[2] != kFloatType) {
            return fail("b98_closure_jit: `选择(真,1.5,2.5)` 未返回 float 位"
                        "模式+dt=0x80000501");
        }
        std::vector<ClosureLocal> false_locals = locals;
        false_locals[0].value = 0;
        if (auto status = jit_invoke_statement_closure_locals(
                generated.value(), false_locals, result);
            !status.ok()) {
            return status;
        }
        if (result.out[0] != static_cast<std::uint32_t>(false_bits) ||
            result.out[2] != kFloatType) {
            return fail("b98_closure_jit: `选择(假,1.5,2.5)` 未返回 2.5");
        }
    }

    // 4) 文本：闭包返回 dt=0x80000004（不执行：文本 helper 依赖链接期
    //    `_krnl_MMalloc` 地址，JIT 映像无法承载；此处只断言字节形状）。
    {
        auto generated = build_statement_closure_method(
            [&](ast::AstBuilder& builder) {
                ast::Expr literal;
                literal.kind = ast::ExprKind::Literal;
                literal.lit_kind =
                    static_cast<std::uint8_t>(ast::LitKind::Text);
                literal.text = builder.intern("x");
                return w17_binary(builder, codegen::detail::kOpAdd,
                                  w17_variable(builder, kLocal),
                                  builder.add_expr(literal));
            },
            0x80000004u, kLocal, 0x0B98C014u);
        if (!generated.ok()) {
            return fail("b98_closure_jit: 文本闭包编译失败: " +
                        generated.status().to_string());
        }
        std::size_t body_offset = 0;
        std::size_t pop_offset = 0;
        if (!find_statement_closure(generated.value().code, 0, body_offset,
                                    pop_offset)) {
            return fail("b98_closure_jit: 文本连接未生成闭包");
        }
        const std::vector<std::uint8_t> text_dt = {0xB9, 0x04, 0x00,
                                                   0x00, 0x80};
        const auto& code = generated.value().code;
        if (std::search(code.begin() + static_cast<std::ptrdiff_t>(body_offset),
                        code.end(), text_dt.begin(),
                        text_dt.end()) == code.end()) {
            return fail("b98_closure_jit: 文本闭包未返回 "
                        "ECX=0x80000004");
        }
    }
    return {};
}

// B98 方案 B 端到端：复合表达式实参在 COFF 与 LinkImage 都生成闭包；
// `计算排序` 两个语句型实参各自独立闭包槽。默认无数据库运行时
// Locate/Sum 不调用闭包，进程正常退出。
Status test_b98_statement_closure_e2e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b98_closure: 无法创建临时目录");
    auto cleanup = [&]() { remove_directory_tree(directory); };
    const char* config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b98_closure\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"语句型实参惰性闭包\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const char* code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main, , 语句型闭包\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 x, 整数型\n"
        ".局部变量 t, 文本型\n"
        "    x ＝ 1\n"
        "    t ＝ \"y\"\n"
        "    查找 (x ＞ 5)\n"
        "    求和 (x ＋ 1)\n"
        "    查找 (t ＋ \"x\")\n"
        "    查找 (辅助 (x))\n"
        "    返回 (0)\n"
        "\n"
        ".子程序 辅助, 逻辑型\n"
        ".参数 n, 整数型\n"
        "    返回 (n ＞ 0)\n";
    const std::string project = common::path_join(directory, "closure");
    Status written = write_project(project, config, code);
    if (!written.ok()) {
        cleanup();
        return written;
    }
    auto checked = run_cli({"check", project});
    if (checked.code != 0) {
        cleanup();
        return fail("b98_closure: check rc=" +
                    std::to_string(checked.code) + " err=" + checked.err);
    }
    const std::vector<std::uint8_t> ctor = {0xE8, 0x00, 0x00, 0x00,
                                            0x00, 0x58, 0x81, 0xC0};
    const std::vector<std::uint8_t> prologue = {0x55, 0x53, 0x56,
                                                0x57, 0x8B, 0xE8};
    const std::vector<std::uint8_t> mdtest = {
        0xC7, 0x44, 0x24, 0x08, 0x08, 0x00, 0x00, 0x80};
    const std::vector<std::uint8_t> bool_dt = {0xB9, 0x02, 0x00, 0x00, 0x80};
    const std::vector<std::uint8_t> double_dt = {0xB9, 0x01, 0x06, 0x00, 0x80};
    const std::vector<std::uint8_t> text_dt = {0xB9, 0x04, 0x00, 0x00, 0x80};
    const auto count = [](const std::vector<std::uint8_t>& data,
                          const std::vector<std::uint8_t>& pattern) {
        std::size_t n = 0;
        auto it = data.begin();
        while ((it = std::search(it, data.end(), pattern.begin(),
                                 pattern.end())) != data.end()) {
            ++n;
            it += pattern.size();
        }
        return n;
    };
    // `计算排序` 两个语句型实参：arg1/arg3 各一个独立闭包。
    const std::string csort_dir = common::path_join(directory, "csort");
    const char* csort_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        "\n"
        ".程序集 main, , 多语句型\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 x, 整数型\n"
        ".局部变量 y, 整数型\n"
        "    x ＝ 1\n"
        "    y ＝ 2\n"
        "    计算排序 (\"d.edb\", x ＞ 5, 真, y ＜ 3, \"\")\n"
        "    返回 (0)\n";
    Status csort_written = write_project(csort_dir, config, csort_code);
    if (!csort_written.ok()) {
        cleanup();
        return csort_written;
    }
    for (int mode = 0; mode < 2; ++mode) {
        const bool static_mode = mode == 0;
        std::vector<std::uint8_t> exe_bytes;
        const std::string exe_path = common::path_join(
            directory, static_mode ? "closure_static.exe"
                                   : "closure_dyn.exe");
        std::vector<std::string> args = {"exe"};
        if (static_mode) args.push_back("--static");
        args.push_back(project);
        args.push_back(exe_path);
        auto build = run_cli(args);
        if (build.code != 0 || !exe_build_ok(build.out)) {
            cleanup();
            return fail("b98_closure: " + std::string(static_mode
                                                          ? "COFF"
                                                          : "LinkImage") +
                        " rc=" + std::to_string(build.code) +
                        " err=" + build.err);
        }
        auto bytes = common::read_all(exe_path);
        if (!bytes.ok()) {
            cleanup();
            return bytes.status();
        }
        const auto& data = bytes.value();
        const std::size_t ctors = count(data, ctor);
        const std::size_t bodies = count(data, prologue);
        const std::size_t mdatas = count(data, mdtest);
        if (ctors != 4 || bodies < 4 || mdatas != 4) {
            cleanup();
            return fail("b98_closure: " +
                        std::string(static_mode ? "COFF" : "LinkImage") +
                        " 闭包构造=" + std::to_string(ctors) + " 闭包体=" +
                        std::to_string(bodies) + " 12B=" +
                        std::to_string(mdatas) + "（期望 4/≥4/4）");
        }
        if (count(data, bool_dt) < 2 || count(data, double_dt) < 1 ||
            count(data, text_dt) < 1) {
            cleanup();
            return fail("b98_closure: " +
                        std::string(static_mode ? "COFF" : "LinkImage") +
                        " 闭包返回 dt 形状缺失");
        }
        if (static_mode) {
            int exit_code = -1;
            if (auto run_status =
                    run_executable_checked(exe_path, exit_code);
                !run_status.ok()) {
                cleanup();
                return run_status;
            }
            if (exit_code != 0) {
                cleanup();
                return fail("b98_closure: 静态 exe 运行 rc=" +
                            std::to_string(exit_code));
            }
        }
        // 多语句型：`计算排序` arg1/arg3 两个独立闭包。
        const std::string csort_exe = common::path_join(
            directory, static_mode ? "csort_static.exe" : "csort_dyn.exe");
        std::vector<std::string> csort_args = {"exe"};
        if (static_mode) csort_args.push_back("--static");
        csort_args.push_back(csort_dir);
        csort_args.push_back(csort_exe);
        auto csort_build = run_cli(csort_args);
        if (csort_build.code != 0) {
            cleanup();
            return fail("b98_closure: csort " +
                        std::string(static_mode ? "COFF" : "LinkImage") +
                        " rc=" + std::to_string(csort_build.code) +
                        " err=" + csort_build.err);
        }
        auto csort_bytes = common::read_all(csort_exe);
        if (!csort_bytes.ok()) {
            cleanup();
            return csort_bytes.status();
        }
        const std::size_t csort_ctors = count(csort_bytes.value(), ctor);
        // csort 的语句型实参是槽 1/槽 3，dt 写入偏移分别为 0x14/0x2c；
        // 按 dt 立即数 0x80000008 计数（4B 小端）。
        const std::vector<std::uint8_t> statement_dt = {0x08, 0x00, 0x00,
                                                        0x80};
        const std::size_t csort_mdatas =
            count(csort_bytes.value(), statement_dt);
        if (csort_ctors != 2 || csort_mdatas < 2) {
            cleanup();
            return fail("b98_closure: csort " +
                        std::string(static_mode ? "COFF" : "LinkImage") +
                        " 两个语句型实参闭包数=" +
                        std::to_string(csort_ctors) + " dt=" +
                        std::to_string(csort_mdatas) + "（期望 2/≥2）");
        }
    }
    cleanup();
    return {};
}

// B99 Q3 fast：语句型形参（0x80000008）的实参类别编译期检查。
// ECL 1.2.5.7 实测（docs/reference/b99-diag-probes.md §4）：
//   整个数组（整数/文本/语句型）与结构整体 → 10024；
//   数组元素 `a[1]`、结构成员 `p.x`、字节集局部、语句型标量 → 通过。
// 只跑 check（不链接），保证默认自测在数秒内覆盖该规则。
Status test_b99_statement_arg_kind_check() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("b99_statement_arg: 临时目录失败");
    auto cleanup = [&]() { remove_directory_tree(directory); };
    const char* config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"b99_statement_arg\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"语句型实参 10024\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    const char* neg_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".数据类型 点, , 测试\n"
        ".成员 x, 整数型\n"
        "\n"
        ".程序集 main, , 负例\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 arr, 语句型, , \"2\"\n"
        ".局部变量 ints, 整数型, , \"3\"\n"
        ".局部变量 texts, 文本型, , \"2\"\n"
        ".局部变量 p, 点\n"
        "    查找 (arr)\n"
        "    查找 (ints)\n"
        "    查找 (texts)\n"
        "    查找 (p)\n"
        "    查找 ({\"a\", \"b\"})\n"
        "    返回 (0)\n";
    const std::string neg_dir = common::path_join(directory, "neg");
    Status status = write_project(neg_dir, config, neg_code);
    if (!status.ok()) {
        cleanup();
        return status;
    }
    const std::string ecl_message =
        "子语句参数未返回数据或返回了非系统基本类型或数组型数据。";
    const auto count_code = [](const std::string& text, const std::string& code) {
        std::size_t count = 0;
        std::size_t at = 0;
        while ((at = text.find(code, at)) != std::string::npos) {
            ++count;
            at += code.size();
        }
        return count;
    };
    auto checked = run_cli({"check", neg_dir});
    if (checked.code != 3 || count_code(checked.out, "ECL_10024") != 5 ||
        checked.out.find(ecl_message) == std::string::npos) {
        cleanup();
        return fail("b99_statement_arg: 负例 rc=" +
                    std::to_string(checked.code) + " n=" +
                    std::to_string(count_code(checked.out, "ECL_10024")) +
                    " out=" + checked.out);
    }
    const char* pos_code =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".数据类型 点, , 测试\n"
        ".成员 x, 整数型\n"
        "\n"
        ".程序集 main, , 正例\n"
        "\n"
        ".子程序 _启动子程序, 整数型\n"
        ".局部变量 arr, 语句型, , \"2\"\n"
        ".局部变量 ints, 整数型, , \"3\"\n"
        ".局部变量 p, 点\n"
        ".局部变量 d, 字节集\n"
        ".局部变量 s, 语句型\n"
        "    查找 (arr [1])\n"
        "    查找 (ints [1])\n"
        "    查找 (p.x)\n"
        "    查找 (d)\n"
        "    查找 (s)\n"
        "    查找 ({1, 2})\n"
        "    查找 ({})\n"
        "    返回 (0)\n";
    const std::string pos_dir = common::path_join(directory, "pos");
    status = write_project(pos_dir, config, pos_code);
    if (!status.ok()) {
        cleanup();
        return status;
    }
    checked = run_cli({"check", pos_dir});
    if (checked.code != 0 ||
        checked.out.find("ECL_10024") != std::string::npos) {
        cleanup();
        return fail("b99_statement_arg: 正例 rc=" +
                    std::to_string(checked.code) + " out=" + checked.out);
    }
    cleanup();
    return {};
}

// B103：语句型实参传给普通 `通用型` 形参（backlog S8/S12）。
//
// ECL 1.2.5.7 接受 `f(s)`（`s` 语句型、`f` 形参 `通用型`），但调用方只压
// 8B（hi,lo，无 dt），被调方按 4B 帧 `ret 4`，两者不一致，运行期靠方法尾
// `mov esp,ebp` 掩盖（docs/reference/b103-language-probes.md §1）。ecxx
// 不复刻该帧失配，改按普通 `通用型` 的 12B MDATA 装箱 {lo, hi,
// dt=0x80000008 条件语句型}，被调方按 12B 读取。
//
// ECL 探针（f 内 `到文本(x)` / `取运行时数据类型(x)` / `标准输出(,x)`）：
// stdout `G / T| / D|0 / <空行> / F`，`到文本(x)` 为空串、dt 读到栈残留 0。
// ecxx 的 dt 是正确值 0x80000008（到文本为 -2147483640），`到文本(x)` 与
// `标准输出(,x)` 与 ECL 同为空。
const char* const kB103GenericConfig =
    "{\n"
    "    \"程序类型\": 1,\n"
    "    \"名称\": \"b103_statement_generic\",\n"
    "    \"作者\": \"\",\n"
    "    \"描述\": \"语句型实参→通用型形参\",\n"
    "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
    "    \"支持库\": [\"krnln\"],\n"
    "    \"模块\": []\n"
    "}";

// 运行级：`f`（通用型）+ `g`（语句型）各一次，外加 `到文本(s)` 回归。
const char* const kB103RunCode =
    ".版本 2\n"
    ".支持库 krnln\n"
    "\n"
    ".程序集 main\n"
    "\n"
    ".子程序 _启动子程序, 整数型\n"
    ".局部变量 s, 语句型\n"
    "    s ＝ 真\n"
    "    f (s)\n"
    "    g (s)\n"
    "    标准输出 (, “T|” ＋ 到文本 (s) ＋ 字符 (10))\n"
    "    标准输出 (, “F” ＋ 字符 (10))\n"
    "    返回 (0)\n"
    "\n"
    ".子程序 f\n"
    ".参数 x, 通用型\n"
    "    标准输出 (, “G” ＋ 字符 (10))\n"
    "\n"
    ".子程序 g\n"
    ".参数 y, 语句型\n"
    "    标准输出 (, “S” ＋ 字符 (10))\n";

// dt 探针：被调方读装箱后的运行期 dt，应为条件语句型 0x80000008
// （有符号整数 -2147483640）。
const char* const kB103DtCode =
    ".版本 2\n"
    ".支持库 krnln\n"
    "\n"
    ".程序集 main\n"
    "\n"
    ".子程序 _启动子程序, 整数型\n"
    ".局部变量 s, 语句型\n"
    "    s ＝ 真\n"
    "    f (s)\n"
    "    返回 (0)\n"
    "\n"
    ".子程序 f\n"
    ".参数 x, 通用型\n"
    "    标准输出 (, “D|” ＋ 到文本 (取运行时数据类型 (x)) ＋ 字符 (10))\n";

// 负例：语句型实参仍不得传给整数型形参（只放宽到普通 `通用型`）。
const char* const kB103NegCode =
    ".版本 2\n"
    ".支持库 krnln\n"
    "\n"
    ".程序集 main\n"
    "\n"
    ".子程序 _启动子程序, 整数型\n"
    ".局部变量 s, 语句型\n"
    "    s ＝ 真\n"
    "    h (s)\n"
    "    返回 (0)\n"
    "\n"
    ".子程序 h\n"
    ".参数 y, 整数型\n";

Status build_b103_project(const std::string& directory,
                          const std::string& name, const char* code,
                          const std::string& out_exe, bool static_link,
                          CliResult& build, std::string& e_path) {
    const std::string project = common::path_join(directory, name);
    Status status = write_project(project, kB103GenericConfig, code);
    if (!status.ok()) return status;
    e_path = common::path_join(directory, name + ".e");
    auto t2e = run_cli({"t2e", project, e_path});
    if (t2e.code != 0) {
        return common::Status::failure("b103_statement_generic: t2e rc=" +
                                       std::to_string(t2e.code) + " err=" +
                                       t2e.err);
    }
    if (static_link) {
        build = run_cli({"exe", "--static", e_path, out_exe});
    } else {
        build = run_cli({"exe", e_path, out_exe});
    }
    return {};
}

Status test_b103_statement_generic_param_compile() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b103_statement_generic: 无法创建临时目录");
    }
    auto cleanup = [&]() { remove_directory_tree(directory); };
    CliResult build;
    std::string e_path;
    struct Case {
        const char* name;
        const char* code;
    };
    const Case cases[] = {
        {"run", kB103RunCode},
        {"dt", kB103DtCode},
    };
    for (const Case& item : cases) {
        Status status = build_b103_project(
            directory, item.name, item.code,
            common::path_join(directory, std::string(item.name) + ".exe"),
            false, build, e_path);
        if (!status.ok()) {
            cleanup();
            return status;
        }
        const std::string text = build.out + build.err;
        if (build.code != 0 || !exe_build_ok(build.out) ||
            text.find("语句型实参只能传给语句型形参") != std::string::npos) {
            cleanup();
            return fail("b103_statement_generic: " + std::string(item.name) +
                        " 编译 rc=" + std::to_string(build.code) + " out=" +
                        build.out + " err=" + build.err);
        }
    }
    // 负例：语句型→整数型形参仍拒绝（ECL 同：10044 类型不匹配）。
    Status status = build_b103_project(
        directory, "neg", kB103NegCode,
        common::path_join(directory, "neg.exe"), false, build, e_path);
    if (!status.ok()) {
        cleanup();
        return status;
    }
    const std::string neg_text = build.out + build.err;
    // B117：该形态现在由 bind 按 ECL 口径提前报 10044（条件语句型→整数型），
    // codegen 的旧兜底文案不再必现；两者任一即为已拒绝。
    if (build.code == 0 ||
        (neg_text.find("语句型实参只能传给语句型形参") ==
             std::string::npos &&
         neg_text.find("错误(10044): 不能将“条件语句型”数据转换到"
                       "“整数型”") == std::string::npos)) {
        cleanup();
        return fail("b103_statement_generic: 负例未被拒绝 rc=" +
                    std::to_string(build.code) + " out=" + build.out +
                    " err=" + build.err);
    }
    cleanup();
    return {};
}

Status test_b103_statement_generic_param_e2e() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("b103_statement_generic_e2e: 无法创建临时目录");
    }
    auto cleanup = [&]() { remove_directory_tree(directory); };
    struct Case {
        const char* name;
        const char* code;
        const char* expected;
    };
    const Case cases[] = {
        {"run", kB103RunCode, "G\r\nS\r\nT|\r\nF\r\n"},
        {"dt", kB103DtCode, "D|-2147483640\r\n"},
    };
    for (const Case& item : cases) {
        CliResult build;
        std::string e_path;
        const std::string exe_path =
            common::path_join(directory, std::string(item.name) + ".exe");
        Status status = build_b103_project(directory, item.name, item.code,
                                           exe_path, true, build, e_path);
        if (!status.ok()) {
            cleanup();
            return status;
        }
        if (build.code != 0 || !exe_build_ok(build.out)) {
            cleanup();
            return fail("b103_statement_generic_e2e: " +
                        std::string(item.name) + " 编译 rc=" +
                        std::to_string(build.code) + " out=" + build.out);
        }
        int exit_code = -1;
        std::string stdout_bytes;
        status = run_executable_capture(exe_path, exit_code, stdout_bytes);
        if (!status.ok()) {
            cleanup();
            return status;
        }
        if (exit_code != 0 || stdout_bytes != item.expected) {
            cleanup();
            return fail("b103_statement_generic_e2e: " +
                        std::string(item.name) + " rc=" +
                        std::to_string(exit_code) + " stdout=" +
                        stdout_bytes + " 期望=" + item.expected);
        }
    }
    cleanup();
    return {};
}

constexpr TestCase kC90Tests[] = {
    {"b90_statement_internal_e2e", TestGroup::kCodegen,
     &test_b90_statement_internal_e2e, true},
    {"b99_statement_arg_kind_check", TestGroup::kCodegen,
     &test_b99_statement_arg_kind_check, false},
    {"b103_statement_generic_param_compile", TestGroup::kCodegen,
     &test_b103_statement_generic_param_compile, false},
    {"b103_statement_generic_param_e2e", TestGroup::kCodegen,
     &test_b103_statement_generic_param_e2e, true},
    {"b90_statement_export_e2e", TestGroup::kCodegen,
     &test_b90_statement_export_e2e, true},
    {"b98_statement_dynamic_call", TestGroup::kCodegen,
     &test_b98_statement_dynamic_call, true},
    {"b98_statement_closure_jit", TestGroup::kCodegen,
     &test_b98_statement_closure_jit, false},
    {"b98_statement_closure_e2e", TestGroup::kCodegen,
     &test_b98_statement_closure_e2e, true},
};

void RegisterStatementTests(TestRegistry& registry) {
    registry.add("C90", kC90Tests);
}

}  // namespace detail
}  // namespace ecxx::cli
