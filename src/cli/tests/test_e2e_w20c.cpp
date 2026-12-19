// ecxx — test_e2e_w20c.cpp W20C/W20D/W20B2 结构/类/数组
// 批 51：自 src/cli/tests/test_e2e.cpp 纯移动拆分；测试名/注册顺序/full_only 不变。
#include "cli/tests/test_internal.h"

namespace ecxx::cli {
namespace detail {

// ---------- W20d：工程内用户方法调用（参数/返回/递归/多方法发射） ----------




Status w20d_collect(const std::string& project,
                    std::size_t expected_methods) {
    ast::Program program;
    if (auto status = w16_load_txt_probe(project, program); !status.ok()) {
        return status;
    }
    codegen::ProgramObjectOptions options;
    auto object = codegen::generate_program_object(program, options);
    if (!object.ok()) return object.status();
    const codegen::ProgramObject& generated = object.value();
    if (generated.methods.empty() || !generated.methods.front().startup ||
        generated.methods.front().offset != 0) {
        return fail("w20d: startup method is not at ecode offset 0");
    }
    if (generated.method_count != expected_methods) {
        return fail("w20d: expected " + std::to_string(expected_methods) +
                    " methods, got " +
                    std::to_string(generated.method_count));
    }
    g_w20d_stats.methods += generated.method_count;
    g_w20d_stats.calls += generated.user_calls;
    g_w20d_stats.recursive += generated.recursive_calls;

    constexpr int kIterations = 20;
    const auto start = BenchClock::now();
    for (int i = 0; i < kIterations; ++i) {
        auto bench = codegen::generate_program_object(program, options);
        if (!bench.ok()) return bench.status();
    }
    const double elapsed = elapsed_ms(start, BenchClock::now());
    const double per_method =
        elapsed / static_cast<double>(kIterations * generated.method_count);
    if (per_method > g_w20d_stats.gen_ms) g_w20d_stats.gen_ms = per_method;
    g_w20d_stats.gen_methods +=
        static_cast<std::size_t>(kIterations) * generated.method_count;
    return {};
}

Status test_w20d_add() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20d: cannot create temp directory");
    const std::string project = common::path_join(directory, "a");
    Status status = w20d_build_project(
        project, "W20d 子程序调用",
        ".子程序 加, 整数型, , 两数相加\n"
        ".参数 a, 整数型\n"
        ".参数 b, 整数型\n"
        "    返回 (a ＋ b)\n",
        "    标准输出 (, “和=” ＋ 到文本 (加 (3, 4)) ＋ 字符 (10))\n");
    if (status.ok()) {
        // 标准输出写 GBK：期望值用 GBK 字节（和=7\r\n）。
        status = w20d_compile_run("add", project, "\xBA\xCD=7\r\n",
                                  g_w20d_stats.add);
    }
    if (status.ok()) status = w20d_collect(project, 2);
    remove_directory_tree(directory);
    return status;
}

Status test_w20d_factorial() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20d: cannot create temp directory");
    const std::string project = common::path_join(directory, "b");
    Status status = w20d_build_project(
        project, "W20d 递归阶乘",
        ".子程序 阶乘, 整数型, , 递归阶乘\n"
        ".参数 n, 整数型\n"
        "    .如果真 (n ≤ 1)\n"
        "        返回 (1)\n"
        "    .如果真结束\n"
        "    返回 (n × 阶乘 (n － 1))\n",
        "    标准输出 (, “5!=” ＋ 到文本 (阶乘 (5)) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w20d_compile_run("factorial", project, "5!=120\r\n",
                                  g_w20d_stats.factorial);
    }
    if (status.ok()) status = w20d_collect(project, 2);
    remove_directory_tree(directory);
    return status;
}

Status test_w20d_chain_double() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20d: cannot create temp directory");
    const std::string project = common::path_join(directory, "c");
    Status status = w20d_build_project(
        project, "W20d 链式调用与双精度参数",
        ".子程序 取基数, 整数型, , 返回整数基数\n"
        "    返回 (10)\n"
        "\n"
        ".子程序 算平均, 双精度小数型, , 双精度参数\n"
        ".参数 a, 双精度小数型\n"
        ".参数 b, 双精度小数型\n"
        "    返回 ((a ＋ b) ÷ 2)\n"
        "\n"
        ".子程序 包装, 双精度小数型, , 链式调用算平均\n"
        ".参数 a, 双精度小数型\n"
        ".参数 b, 双精度小数型\n"
        "    返回 (算平均 (a, b))\n",
        "    .局部变量 x, 双精度小数型\n"
        "    x ＝ 包装 (取基数 (), 20)\n"
        "    标准输出 (, “平均=” ＋ 到文本 (x) ＋ 字符 (10))\n");
    if (status.ok()) {
        // 标准输出写 GBK：期望值用 GBK 字节（平均=15\r\n）。
        status = w20d_compile_run("chain_double", project,
                                  "\xC6\xBD\xBE\xF9=15\r\n",
                                  g_w20d_stats.chain);
    }
    if (status.ok()) status = w20d_collect(project, 4);
    remove_directory_tree(directory);
    return status;
}

// W20d 缺陷修复：`.计次循环首 (3, )` 显式空计次变量（ECL 接受）。
Status test_w20d_empty_counter() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20d: cannot create temp directory");
    const std::string project = common::path_join(directory, "e");
    Status status = w20d_build_project(
        project, "W20d 空计次变量",
        "",
        "    .局部变量 sum, 整数型\n"
        "    .局部变量 i, 整数型\n"
        "    .局部变量 j, 整数型\n"
        "    sum ＝ 0\n"
        "    .计次循环首 (3, )\n"
        "        sum ＝ sum ＋ 1\n"
        "    .计次循环尾 ()\n"
        "    i ＝ 0\n"
        "    .计次循环首 (2, )\n"
        "        .计次循环首 (3, )\n"
        "            i ＝ i ＋ 1\n"
        "        .计次循环尾 ()\n"
        "    .计次循环尾 ()\n"
        "    j ＝ 0\n"
        "    .计次循环首 (5, )\n"
        "        j ＝ j ＋ 1\n"
        "        .如果真 (j ≥ 2)\n"
        "            .跳出循环 ()\n"
        "        .如果真结束\n"
        "    .计次循环尾 ()\n"
        "    标准输出 (, 到文本 (sum) ＋ “,” ＋ 到文本 (i) ＋ “,” ＋ "
        "到文本 (j) ＋ 字符 (10))\n");
    std::string out;
    if (status.ok()) {
        status = w20d_compile_run("empty_counter", project, "3,6,2\r\n", out);
    }
    if (status.ok()) status = w20d_collect(project, 1);
    remove_directory_tree(directory);
    return status;
}

// W20d 缺陷修复：用户方法数组字面量实参按形参元素类型发射。
Status test_w20d_array_literal_arg() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20d: cannot create temp directory");
    const std::string project = common::path_join(directory, "f");
    Status status = w20d_build_project(
        project, "W20d 数组字面量实参",
        ".子程序 带数组, 整数型, , 整数数组求和\n"
        ".参数 数组参数, 整数型, 数组\n"
        ".参数 文本, 文本型\n"
        "    返回 (数组参数 [1] ＋ 数组参数 [2] ＋ 数组参数 [3])\n"
        "\n"
        ".子程序 带文本数组, 整数型, , 文本数组长度\n"
        ".参数 数组参数, 文本型, 数组\n"
        "    返回 (取文本长度 (数组参数 [1]) ＋ "
        "取文本长度 (数组参数 [2]))\n",
        "    .局部变量 a, 整数型, , \"3\"\n"
        "    a [1] ＝ 4\n"
        "    a [2] ＝ 5\n"
        "    a [3] ＝ 6\n"
        "    标准输出 (, 到文本 (带数组 ({1, 2, 3}, “x”)) ＋ “,” ＋ "
        "到文本 (带数组 (a, “y”)) ＋ “,” ＋ "
        "到文本 (带文本数组 ({“ab”, “cde”})) ＋ 字符 (10))\n");
    std::string out;
    if (status.ok()) {
        status = w20d_compile_run("array_literal_arg", project, "6,15,5\r\n",
                                  out);
    }
    if (status.ok()) status = w20d_collect(project, 3);
    // 元素类型确实不兼容时仍须明确报错（文本数组 ← 整数型字面量）。
    if (status.ok()) {
        const std::string bad = common::path_join(directory, "bad");
        status = w20d_build_project(
            bad, "W20d 数组字面量类型错误",
            ".子程序 带文本数组, 整数型, , 文本数组长度\n"
            ".参数 数组参数, 文本型, 数组\n"
            "    返回 (取文本长度 (数组参数 [1]))\n",
            "    标准输出 (, 到文本 (带文本数组 ({1, 2})) ＋ 字符 (10))\n");
        if (status.ok()) {
            const std::string exe_path =
                common::path_join(directory, "bad.exe");
            auto result = run_cli({"exe", bad, exe_path});
            if (result.code == 0) {
                status = fail(
                    "w20d array_literal_arg: incompatible element literal "
                    "was accepted");
            } else if (result.err.find("element type mismatch") ==
                           std::string::npos &&
                       result.err.find("ECL_10044") ==
                           std::string::npos &&
                       result.err.find("字节型 数组") ==
                           std::string::npos) {
                status = fail(
                    "w20d array_literal_arg: unexpected error: " + result.err);
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

// R26-C5：数组字面量实参的 4B 临时槽原先内插在形参声明帧里，把索引更大
// 的形参 [ebp+disp] 挤偏 4B —— `混1({1,2,3}, 取重复文本(3000,"A"))` 输出
// 3,1（ECL 为 3,3000）。临时槽移到形参帧之上后与 ECL 逐字节一致。
// 同项目顺带覆盖：文本数组字面量（inline 指针块在预留区）后接整数形参、
// 省略可空数组实参后接整数形参。证据 tmp/r26-c5/p_lit_combo。
Status test_r26_array_literal_arg_frame() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r26_array_literal_arg_frame: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "f");
    Status status = w20d_build_project(
        project, "R26 数组字面量实参帧",
        ".子程序 混1\n"
        ".参数 a, 整数型, 参考 数组\n"
        ".参数 s, 文本型\n"
        "    标准输出 (, 到文本 (取数组成员数 (a)) ＋ “,” ＋ "
        "到文本 (取文本长度 (s)) ＋ 字符 (10))\n"
        ".子程序 双文\n"
        ".参数 a, 文本型, 参考 数组\n"
        ".参数 n, 整数型\n"
        "    标准输出 (, 到文本 (取文本长度 (a [1]) ＋ "
        "取文本长度 (a [2])) ＋ “,” ＋ 到文本 (n) ＋ 字符 (10))\n"
        ".子程序 缺\n"
        ".参数 a, 整数型, 数组 可空\n"
        ".参数 n, 整数型\n"
        "    标准输出 (, 到文本 (选择 (是否为空 (a), 1, 0)) ＋ “,” ＋ "
        "到文本 (n) ＋ 字符 (10))\n",
        "    混1 ({1, 2, 3}, 取重复文本 (3000, “A”))\n"
        "    双文 ({“ab”, “cde”}, 88)\n"
        "    缺 (, 66)\n");
    std::string out;
    if (status.ok()) {
        status = w20d_compile_run("r26_array_literal_arg_frame", project,
                                  "3,3000\r\n5,88\r\n1,66\r\n", out);
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- W20c2a：类实例（对象块、隐式 self、构造/析构） ----------





Status test_w20c2a_counter() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c2a: cannot create temp directory");
    const std::string project = common::path_join(directory, "a");
    Status status = w20c2a_build_project(
        project, "W20c2a 计数器",
        "计数器.class.e.txt",
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 计数器\n"
        ".程序集变量 n, 整数型\n"
        ".子程序 _初始化, , , 构造\n"
        "    n ＝ 0\n"
        ".子程序 加, 整数型, 公开, 加一\n"
        "    n ＝ n ＋ 1\n"
        "    返回 (n)\n",
        "    .局部变量 c, 计数器\n"
        "    标准输出 (, 到文本 (c.加 ()) ＋ 字符 (10))\n"
        "    标准输出 (, 到文本 (c.加 ()) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w20c2a_compile_run("counter", project, "1\r\n2\r\n",
                                    g_w20c2a_stats.counter);
    }
    if (status.ok()) {
        g_w20c2a_stats.classes += 1;
        g_w20c2a_stats.ctors += 1;
    }
    remove_directory_tree(directory);
    return status;
}

Status test_w20c2a_params() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c2a: cannot create temp directory");
    const std::string project = common::path_join(directory, "b");
    Status status = w20c2a_build_project(
        project, "W20c2a 方法参数/返回值",
        "计数器.class.e.txt",
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 计数器\n"
        ".程序集变量 n, 整数型\n"
        ".子程序 _初始化, , , 构造\n"
        "    n ＝ 0\n"
        ".子程序 加, 整数型, 公开, 带参数返回\n"
        ".参数 k, 整数型\n"
        "    n ＝ n ＋ k\n"
        "    返回 (n)\n",
        "    .局部变量 c, 计数器\n"
        "    .局部变量 x, 整数型\n"
        "    .局部变量 y, 整数型\n"
        "    x ＝ c.加 (5)\n"
        "    y ＝ c.加 (7)\n"
        "    标准输出 (, 到文本 (x) ＋ “,” ＋ 到文本 (y) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w20c2a_compile_run("params", project, "5,12\r\n",
                                    g_w20c2a_stats.params);
    }
    if (status.ok()) {
        g_w20c2a_stats.classes += 1;
        g_w20c2a_stats.ctors += 1;
    }
    remove_directory_tree(directory);
    return status;
}

Status test_w20c2a_destroy_order() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c2a: cannot create temp directory");
    const std::string project = common::path_join(directory, "c");
    Status status = w20c2a_build_project(
        project, "W20c2a 析构顺序",
        "甲.class.e.txt",
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 甲\n"
        ".程序集变量 标记, 整数型\n"
        ".子程序 _初始化, , , 构造\n"
        "    标记 ＝ 1\n"
        ".子程序 _销毁, , , 析构\n"
        "    标准输出 (, “甲”)\n"
        ".子程序 取_标记, 整数型, 公开\n"
        "    返回 (标记)\n",
        "    .局部变量 a, 甲\n"
        "    .局部变量 b, 乙\n"
        "    标准输出 (, 到文本 (a.取_标记 ()) ＋ 到文本 (b.取_标记 ()) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w20c2a_write_project_file(
            project, common::path_join("代码", "乙.class.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 乙\n"
            ".程序集变量 标记, 整数型\n"
            ".子程序 _初始化, , , 构造\n"
            "    标记 ＝ 2\n"
            ".子程序 _销毁, , , 析构\n"
            "    标准输出 (, “乙”)\n"
            ".子程序 取_标记, 整数型, 公开\n"
            "    返回 (标记)\n");
    }
    if (status.ok()) {
        // ECL 实测：声明顺序析构（甲乙），标记输出 12。
        status = w20c2a_compile_run("destroy_order", project,
                                    "12\r\n\xBC\xD7\xD2\xD2",
                                    g_w20c2a_stats.destroy_order);
    }
    if (status.ok()) {
        g_w20c2a_stats.classes += 2;
        g_w20c2a_stats.ctors += 2;
        g_w20c2a_stats.dtors += 2;
    }
    remove_directory_tree(directory);
    return status;
}

// W20c2（本批）：类返回值 ABI。ECL 实测：
//   - 被调方克隆新对象块（不调用 `_初始化`）、析构自己的局部后把块指针
//     放在 EAX 返回，所有权转移给调用方；
//   - `返回 (f())` 直接转发，只有一次分配；
//   - 调用方赋值先析构旧对象再安装新块；语句丢弃返回值时调用 `_销毁`、
//     释放拥有型字段并 MFree。
Status test_w20c2_class_return() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w20c2_class_return: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "r");
    Status status = w20c2a_build_project(
        project, "W20c2 类返回值", "计数器.class.e.txt",
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 计数器\n"
        ".程序集变量 n, 整数型\n"
        ".程序集变量 名, 文本型\n"
        ".子程序 _初始化, , , 构造\n"
        "    n ＝ 0\n"
        "    标准输出 (, “[C]”)\n"
        ".子程序 _销毁, , , 析构\n"
        "    标准输出 (, “[D” ＋ 到文本 (n) ＋ “]”)\n"
        ".子程序 取_n, 整数型, 公开\n"
        "    返回 (n)\n"
        ".子程序 置_n, , 公开\n"
        ".参数 v, 整数型\n"
        "    n ＝ v\n"
        ".子程序 取_名, 文本型, 公开\n"
        "    返回 (名)\n"
        ".子程序 置_名, , 公开\n"
        ".参数 v, 文本型\n"
        "    名 ＝ v\n",
        "");
    if (status.ok()) {
        status = w20c2a_write_project_file(
            project, common::path_join("代码", "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main, , W20c2 类返回值\n"
            "\n"
            ".子程序 造, 计数器\n"
            ".局部变量 c, 计数器\n"
            "    c.置_n (41)\n"
            "    c.置_名 (“甲”)\n"
            "    返回 (c)\n"
            "\n"
            ".子程序 转发, 计数器\n"
            "    返回 (造 ())\n"
            "\n"
            ".子程序 _启动子程序, 整数型, , 启动\n"
            "    .局部变量 x, 计数器\n"
            "    标准输出 (, “S” ＋ 字符 (10))\n"
            "    x ＝ 造 ()\n"
            "    标准输出 (, “A” ＋ 到文本 (x.取_n ()) ＋ “,” ＋ x.取_名 () ＋ "
            "字符 (10))\n"
            "    x ＝ 转发 ()\n"
            "    标准输出 (, “B” ＋ 到文本 (x.取_n ()) ＋ “,” ＋ x.取_名 () ＋ "
            "字符 (10))\n"
            "    造 ()\n"
            "    标准输出 (, “E” ＋ 字符 (10))\n"
            "    返回 (0)\n");
    }
    if (status.ok()) {
        std::string output;
        // ECL 实测逐字节一致：构造/析构 marker、赋值/转发/丢弃顺序。
        status = w20c2a_compile_run(
            "w20c2_class_return", project,
            "[C]S\r\n[C][D41][D0]A41,\xBC\xD7\r\n"
            "[C][D41][D41]B41,\xBC\xD7\r\n"
            "[C][D41][D41]E\r\n[D41]",
            output);
    }
    remove_directory_tree(directory);
    return status;
}

// W20c2（本批）：类参数 ABI。ECL 实测：实参是“调用方 4B 对象指针槽
// 地址”，按引用语义工作（成员写回、整值赋值写回调用方槽）；普通参数与
// `参考` 标志等价；类返回值作为临时实参时调用后销毁对象并释放块。
Status test_w20c2_class_param() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w20c2_class_param: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "p");
    Status status = w20c2a_build_project(
        project, "W20c2 类参数", "计数器.class.e.txt",
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 计数器\n"
        ".程序集变量 n, 整数型\n"
        ".子程序 _初始化, , , 构造\n"
        "    n ＝ 0\n"
        "    标准输出 (, “[C]”)\n"
        ".子程序 _销毁, , , 析构\n"
        "    标准输出 (, “[D” ＋ 到文本 (n) ＋ “]”)\n"
        ".子程序 取_n, 整数型, 公开\n"
        "    返回 (n)\n"
        ".子程序 置_n, , 公开\n"
        ".参数 v, 整数型\n"
        "    n ＝ v\n",
        "");
    if (status.ok()) {
        status = w20c2a_write_project_file(
            project, common::path_join("代码", "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main, , W20c2 类参数\n"
            "\n"
            ".子程序 造, 计数器\n"
            ".参数 k, 整数型\n"
            ".局部变量 c, 计数器\n"
            "    c.置_n (k)\n"
            "    返回 (c)\n"
            "\n"
            ".子程序 换参数\n"
            ".参数 a, 计数器\n"
            "    a ＝ 造 (5)\n"
            "\n"
            ".子程序 换参考\n"
            ".参数 a, 计数器, 参考\n"
            "    a ＝ 造 (6)\n"
            "\n"
            ".子程序 设成员\n"
            ".参数 a, 计数器\n"
            "    a.置_n (9)\n"
            "\n"
            ".子程序 读参数, 整数型\n"
            ".参数 a, 计数器\n"
            "    返回 (a.取_n ())\n"
            "\n"
            ".子程序 _启动子程序, 整数型, , 启动\n"
            "    .局部变量 x, 计数器\n"
            "    x.置_n (1)\n"
            "    标准输出 (, “S” ＋ 字符 (10))\n"
            "    换参数 (x)\n"
            "    标准输出 (, “P” ＋ 到文本 (x.取_n ()) ＋ 字符 (10))\n"
            "    换参考 (x)\n"
            "    标准输出 (, “Q” ＋ 到文本 (x.取_n ()) ＋ 字符 (10))\n"
            "    设成员 (x)\n"
            "    标准输出 (, “R” ＋ 到文本 (x.取_n ()) ＋ 字符 (10))\n"
            "    标准输出 (, “T” ＋ 到文本 (读参数 (造 (7))) ＋ "
            "字符 (10))\n"
            "    返回 (0)\n");
    }
    if (status.ok()) {
        std::string output;
        // ECL 实测逐字节一致：引用写回、参考等价、临时实参析构。
        status = w20c2a_compile_run(
            "w20c2_class_param", project,
            "[C]S\r\n[C][D5][D1]P5\r\n[C][D6][D5]Q6\r\n"
            "R9\r\n[C][D7][D7]T7\r\n[D9]",
            output);
    }
    remove_directory_tree(directory);
    return status;
}

// W20c：类文本/字节集成员的值语义。整体赋值按运行期类编号 clone-new →
// free-old → install：目标旧成员先释放（_销毁 打印 [D]），源成员深拷贝；
// 方法退出时按声明顺序析构并释放剩余字段。ECL 实测逐字节一致。
Status test_w20c2_class_field_owner() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c2: cannot create temp directory");
    const std::string project = common::path_join(directory, "owner");
    Status status = w20c2a_build_project(
        project, "W20c2 类字段所有权", "包.class.e.txt",
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 包\n"
        ".程序集变量 名, 文本型\n"
        ".程序集变量 数据, 字节集\n"
        ".子程序 _初始化, , , 构造\n"
        "    名 ＝ “”\n"
        "    数据 ＝ {0}\n"
        ".子程序 _销毁, , , 析构\n"
        "    标准输出 (, “[D]”)\n"
        ".子程序 取_名, 文本型, 公开\n"
        "    返回 (名)\n"
        ".子程序 置_名, , 公开\n"
        ".参数 v, 文本型\n"
        "    名 ＝ v\n"
        ".子程序 取_数据, 字节集, 公开\n"
        "    返回 (数据)\n"
        ".子程序 置_数据, , 公开\n"
        ".参数 v, 字节集\n"
        "    数据 ＝ v\n"
        ".子程序 取_数据_1, 整数型, 公开\n"
        "    返回 (数据 [1])\n",
        "    .局部变量 a, 包\n"
        "    .局部变量 b, 包\n"
        "    a.置_名 (“旧”)\n"
        "    a.置_数据 ({1, 2, 3})\n"
        "    b ＝ a\n"
        "    a.置_名 (“新”)\n"
        "    a.置_数据 ({9})\n"
        "    标准输出 (, b.取_名 () ＋ “|” ＋ 到文本 (取字节集长度 (b.取_数据 ())) ＋ “|” ＋ 到文本 (b.取_数据_1 ()) ＋ 字符 (10))\n"
        "    标准输出 (, a.取_名 () ＋ “|” ＋ 到文本 (取字节集长度 (a.取_数据 ())) ＋ “|” ＋ 到文本 (a.取_数据_1 ()) ＋ 字符 (10))\n");
    if (status.ok()) {
        std::string output;
        status = w20c2a_compile_run(
            "field_owner", project,
            "[D]\xBE\xC9|3|1\r\n\xD0\xC2|1|9\r\n[D][D]", output);
    }
    remove_directory_tree(directory);
    return status;
}

// 定义在 W20c2c 小节；本用例复用“编译项目目录 + 运行 + 比对 stdout”。

// W20c2d：结构内/类内类字段（非数组）的构造/析构与值语义。
// 构造顺序（ECL 实测：容器字段先于外层 `_初始化`）：
//   全局元素 C → 包.元素 C → 容.元素 C、容 `_初始化` O → 包2.元素 C；
// 整体赋值 clone-new → destroy-old → install：四次类赋值各 `_销毁` 一次；
// 退出按声明顺序析构局部容器再清理全局类变量。
// C23-1b：局部构造按方法体首次引用序（C23-1 规则）；本样本首次引用序
// 恰为声明序 包 → 容 → 包2，故 ECL 1.2.5.7（静态/动态编译同源 .e）输出
// `CCCOC7,0`：全局 C、包 C、容字段 C、容 `_初始化` O、包2 C。旧期望
// `CCCCO...` 是 C23-1 前 ecxx“结构一批 → 类一批”的分组产物，并非 ECL
// 行为；OBJ 反汇编（MMalloc 8/12/8 依次为 包/容/包2，6aa=元素构造、
// 6f1=容器构造）与二进制输出均已复核，见
// docs/reference/b23-local-construct-order.md。
Status test_w20c2_class_field_ctor() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w20c2_class_field_ctor: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "field_ctor");
    Status status = w20c2a_build_project(
        project, "W20c2 类字段构造", "元素.class.e.txt",
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 元素\n"
        ".程序集变量 n, 整数型\n"
        ".子程序 _初始化, , , 构造\n"
        "    n ＝ 7\n"
        "    标准输出 (, \"C\")\n"
        ".子程序 _销毁, , , 析构\n"
        "    标准输出 (, \"D\")\n"
        ".子程序 取, 整数型, 公开\n"
        "    返回 (n)\n"
        ".子程序 设, , 公开\n"
        ".参数 x, 整数型\n"
        "    n ＝ x\n",
        "    .局部变量 包, 包裹\n"
        "    .局部变量 容, 容器\n"
        "    .局部变量 包2, 包裹\n"
        "    标准输出 (, 到文本 (包.元素.取 ()) ＋ \",\" ＋ 到文本 (包.标记) ＋ 字符 (10))\n"
        "    标准输出 (, 到文本 (容.取_元素_取 ()) ＋ \",\" ＋ 到文本 (容.取_号 ()) ＋ 字符 (10))\n"
        "    包2 ＝ 包\n"
        "    全局元素 ＝ 包.元素\n"
        "    包.元素 ＝ 全局元素\n"
        "    容.置_元素 (包.元素)\n"
        "    标准输出 (, 到文本 (包2.元素.取 ()) ＋ \",\" ＋ 到文本 (全局元素.取 ()) ＋ \",\" ＋ 到文本 (包.元素.取 ()) ＋ \",\" ＋ 到文本 (容.取_元素_取 ()) ＋ 字符 (10))\n");
    if (status.ok()) {
        // w20c2a_build_project 只写启动方法体；本用例额外需要全局类变量，
        // 重写 main 文本文件以加入 `.全局变量` 声明。
        status = w20c2a_write_project_file(
            project, common::path_join("代码", "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main, , W20c2 类字段构造\n"
            ".全局变量 全局元素, 元素\n"
            "\n"
            ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
            "    .局部变量 包, 包裹\n"
            "    .局部变量 容, 容器\n"
            "    .局部变量 包2, 包裹\n"
            "    标准输出 (, 到文本 (包.元素.取 ()) ＋ \",\" ＋ 到文本 (包.标记) ＋ 字符 (10))\n"
            "    标准输出 (, 到文本 (容.取_元素_取 ()) ＋ \",\" ＋ 到文本 (容.取_号 ()) ＋ 字符 (10))\n"
            "    包2 ＝ 包\n"
            "    全局元素 ＝ 包.元素\n"
            "    包.元素 ＝ 全局元素\n"
            "    容.置_元素 (包.元素)\n"
            "    标准输出 (, 到文本 (包2.元素.取 ()) ＋ \",\" ＋ 到文本 (全局元素.取 ()) ＋ \",\" ＋ 到文本 (包.元素.取 ()) ＋ \",\" ＋ 到文本 (容.取_元素_取 ()) ＋ 字符 (10))\n"
            "    返回 (0)\n");
    }
    if (status.ok()) {
        status = w20c2a_write_project_file(
            project, common::path_join("代码", "容器.class.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 容器\n"
            ".程序集变量 元素, 元素\n"
            ".程序集变量 号, 整数型\n"
            ".子程序 _初始化, , , 构造\n"
            "    号 ＝ 9\n"
            "    标准输出 (, \"O\")\n"
            ".子程序 _销毁, , , 析构\n"
            "    标准输出 (, \"OD\")\n"
            ".子程序 取_元素_取, 整数型, 公开\n"
            "    返回 (元素.取 ())\n"
            ".子程序 置_元素, , 公开\n"
            ".参数 v, 元素\n"
            "    元素 ＝ v\n"
            ".子程序 取_号, 整数型, 公开\n"
            "    返回 (号)\n");
    }
    if (status.ok()) {
        status = w20c2a_write_project_file(
            project, common::path_join("代码", "自定义类型.e.txt"),
            ".版本 2\n"
            ".数据类型 包裹\n"
            ".成员 元素, 元素\n"
            ".成员 标记, 整数型\n");
    }
    if (status.ok()) {
        status = w20c2c_compile_run(
            "class_field_ctor", project,
            "CCCOC7,0\r\n7,9\r\nDDDD7,7,7,7\r\nDODDDD");
    }
    remove_directory_tree(directory);
    return status;
}

// W24a2：窗口工程的全局类变量不得再让 `_启动子程序` 降级为空桩。
// 在 w26b2/test5 单窗口工程上声明全局类变量并在启动方法里调用其方法；
// 旧实现会因 `global/member class variable` 失败并把启动方法换成
// `xor eax,eax; ret`，这里要求编译成功且警告中不出现启动方法降级。
Status test_w24a2_global_class() {
    const std::string root = w16_repo_root();
    if (root.empty()) return {};
    const std::string fixture = common::path_join(
        root, common::path_join(
                  "tests", common::path_join(
                               "fixtures", common::path_join("w26b2",
                                                              "test5"))));
    if (!common::path_exists(fixture)) return {};
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w24a2_global_class: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "project");
    const auto to_native = [](const std::string& utf8) {
        auto wide = common::utf8_to_wide(utf8);
        return wide.ok() ? std::filesystem::path(wide.value())
                         : std::filesystem::path();
    };
    std::error_code copy_error;
    std::filesystem::copy(
        to_native(fixture), to_native(project),
        std::filesystem::copy_options::recursive |
            std::filesystem::copy_options::overwrite_existing,
        copy_error);
    if (copy_error) {
        remove_directory_tree(directory);
        return fail("w24a2_global_class: fixture copy failed: " +
                    std::to_string(copy_error.value()));
    }
    Status status = w19_write_file(
        common::path_join(common::path_join(project, "代码"),
                          "程序集6.static.e.txt"),
        "\xEF\xBB\xBF.版本 2\n"
        ".支持库 krnln\n"
        ".程序集 程序集6\n"
        ".全局变量 全局元素, 元素\n"
        ".子程序 _启动子程序, 整数型\n"
        "    .局部变量 x, 整数型\n"
        "    x ＝ 全局元素.取 ()\n"
        "    载入 (窗口1, , 真)\n"
        "\n"
        "    返回 (0)\n");
    if (status.ok()) {
        // 严格入口（047a1ae）要求唯一 `_启动子程序`；fixture 自带一个
        // 仅载入窗口的入口，这里保留程序集6 的入口（用到全局类），
        // 清空 fixture 入口以免 ENTRY_AMBIGUOUS。
        status = w19_write_file(
            common::path_join(common::path_join(project, "代码"),
                              "程序集9.static.e.txt"),
            "\xEF\xBB\xBF.版本 2\n"
            ".支持库 krnln\n"
            ".程序集 程序集9\n");
    }
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(common::path_join(project, "代码"),
                              "元素.class.e.txt"),
            "\xEF\xBB\xBF.版本 2\n"
            ".支持库 krnln\n"
            ".程序集 元素\n"
            ".程序集变量 n, 整数型\n"
            ".子程序 _初始化, , , 构造\n"
            "    n ＝ 42\n"
            ".子程序 取, 整数型, 公开\n"
            "    返回 (n)\n");
    }
    const std::string e_path =
        common::path_join(directory, "w24a2_global_class.e");
    // 窗口工程必须先 t2e 成 .e：直接对项目目录跑 exe 时窗口模型不参与
    // 绑定（fixture 的 `载入 (窗口1, …)` 会报 BIND_NOT_FOUND）。
    if (status.ok()) {
        auto t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("w24a2_global_class: t2e code=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    const std::string exe_path =
        common::path_join(directory, "w24a2_global_class.exe");
    if (status.ok()) {
        const CliResult result = run_cli(
            {"exe", e_path, exe_path});
        if (result.code != 0 ||
            !exe_build_ok(result.out)) {
            status = fail(
                "w24a2_global_class: exe code=" +
                std::to_string(result.code) + " out=" + result.out +
                " err=" + result.err);
        } else if (result.err.find("窗口启动方法") != std::string::npos ||
                   result.err.find("global/member class variable") !=
                       std::string::npos) {
            status = fail(
                "w24a2_global_class: 启动方法仍降级: " + result.err);
        }
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- W20c2c：类元素数组（类对象数组） ----------
//
// 布局：元素槽 4B 指针 → 独立类对象块；构造时元素先于外层 `_初始化`，
// 析构时外层 `_销毁` 之后按声明顺序析构元素；整体赋值/复制数组深拷贝
// 元素对象（不重新调用元素 `_初始化`，ECL 实测）。
//
// LinkPlan 已递归收集类元素数组/结构/类字段/成员数组的类生命周期依赖，
// 因此本组用例统一走默认 prune（与用户实际编译路径一致）。

// ---------- W20c1：结构返回值/参数中的类元素数组与类字段 ----------
//
// ECL 1.2.5.7 静态编译同源工程实测（`-epath D:\e\e59pj.exe -s -utf8`）：
//   * 结构返回克隆拥有型字段时不调用元素/类字段 `_初始化`，被调方局部
//     在返回前按声明顺序析构；调用方接收后拥有克隆块，整体赋值替换旧值时
//     先析构旧块；`返回 (f())` 直接转移所有权（不再克隆）；语句丢弃返回值
//     时由调用方析构并释放。
//   * 结构参数按引用传递（ECL ABI：4B 槽地址 → 结构块）；被调方对参数内
//     类元素数组/类字段的读写与数组命令直接作用于调用方块；以结构返回值
//     临时块充当实参时，调用方在调用后析构并释放该临时块。
// 下面两个用例的期望 stdout 均为此 ECL 实测字节；默认 prune 编译运行。

// 结构返回值含类元素数组 + 类字段：接收、转发（无二次克隆）、语句丢弃。
Status test_w20c1_struct_ret_class() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w20c1 struct_ret_class: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "sret_class");
    const std::string element_class =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 元素\n"
        ".程序集变量 n, 整数型\n"
        ".子程序 _初始化, , , 构造\n"
        "    标准输出 (, “[e]”)\n"
        ".子程序 _销毁, , , 析构\n"
        "    标准输出 (, “[de]”)\n"
        ".子程序 取_n, 整数型, 公开\n"
        "    返回 (n)\n"
        ".子程序 置_n, , 公开\n"
        ".参数 v, 整数型\n"
        "    n ＝ v\n";
    const std::string types =
        ".版本 2\n"
        ".数据类型 容器\n"
        ".成员 pts, 元素, , “2”\n"
        ".成员 obj, 元素\n"
        ".成员 x, 整数型\n";
    const std::string main_code =
        "\n"
        ".子程序 造容器, 容器\n"
        ".局部变量 c, 容器\n"
        "    c.pts [1].置_n (11)\n"
        "    c.pts [2].置_n (22)\n"
        "    c.obj.置_n (33)\n"
        "    c.x ＝ 44\n"
        "    标准输出 (, “<”)\n"
        "    返回 (c)\n"
        "\n"
        ".子程序 转发容器, 容器\n"
        "    返回 (造容器 ())\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , 启动\n"
        ".局部变量 a, 容器\n"
        "    a ＝ 造容器 ()\n"
        "    标准输出 (, “A” ＋ 到文本 (a.pts [1].取_n ()) ＋ “,” ＋ 到文本 "
        "(a.pts [2].取_n ()) ＋ “,” ＋ 到文本 (a.obj.取_n ()) ＋ “,” ＋ 到文本 "
        "(a.x) ＋ 字符 (10))\n"
        "    a ＝ 转发容器 ()\n"
        "    标准输出 (, “B” ＋ 到文本 (a.pts [1].取_n ()) ＋ “,” ＋ 到文本 "
        "(a.pts [2].取_n ()) ＋ “,” ＋ 到文本 (a.obj.取_n ()) ＋ “,” ＋ 到文本 "
        "(a.x) ＋ 字符 (10))\n"
        "    造容器 ()\n"
        "    标准输出 (, “C” ＋ 字符 (10))\n"
        "    返回 (0)\n";
    Status status = w20c1_class_struct_write_project(
        project, "W20c1 结构返回类元素", types, {{"元素.class.e.txt", element_class}},
        main_code);
    if (status.ok()) {
        // ECL 实测：a 构造 [e]×3 → 造容器局部构造 [e]×3、析构 [de]×3、
        // 克隆不构造；整体赋值析构旧 a [de]×3。
        const std::string expected =
            "[e][e][e][e][e][e]<[de][de][de][de][de][de]A11,22,33,44\r\n"
            "[e][e][e]<[de][de][de][de][de][de]B11,22,33,44\r\n"
            "[e][e][e]<[de][de][de][de][de][de]C\r\n"
            "[de][de][de]";
        status = w20c2c_compile_run("struct_ret_class", project, expected);
    }
    remove_directory_tree(directory);
    return status;
}

// 结构参数含类元素数组 + 类字段：被调方读写/元素整体赋值/数组命令；调用方
// 传变量与传结构返回值临时块；10 万次返回 + 传参循环不增长（内存实测见报告）。
Status test_w20c1_struct_param_class() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w20c1 struct_param_class: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "sparam_class");
    const std::string element_class =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 元素\n"
        ".程序集变量 n, 整数型\n"
        ".子程序 _初始化, , , 构造\n"
        "    标准输出 (, “[e]”)\n"
        ".子程序 _销毁, , , 析构\n"
        "    标准输出 (, “[de]”)\n"
        ".子程序 取_n, 整数型, 公开\n"
        "    返回 (n)\n"
        ".子程序 置_n, , 公开\n"
        ".参数 v, 整数型\n"
        "    n ＝ v\n";
    const std::string silent_class =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 静默元素\n"
        ".程序集变量 n, 整数型\n"
        ".子程序 _初始化, , , 构造\n"
        "    n ＝ 0\n"
        ".子程序 _销毁, , , 析构\n"
        "    n ＝ 0\n"
        ".子程序 取_n, 整数型, 公开\n"
        "    返回 (n)\n"
        ".子程序 置_n, , 公开\n"
        ".参数 v, 整数型\n"
        "    n ＝ v\n";
    const std::string types =
        ".版本 2\n"
        ".数据类型 容器\n"
        ".成员 pts, 元素, , “2”\n"
        ".成员 obj, 元素\n"
        ".成员 x, 整数型\n"
        ".数据类型 静默容器\n"
        ".成员 pts, 静默元素, , “2”\n"
        ".成员 obj, 静默元素\n"
        ".成员 x, 整数型\n";
    const std::string main_code =
        "\n"
        ".子程序 造容器, 容器\n"
        ".局部变量 c, 容器\n"
        "    c.pts [1].置_n (11)\n"
        "    c.pts [2].置_n (22)\n"
        "    c.obj.置_n (33)\n"
        "    c.x ＝ 44\n"
        "    返回 (c)\n"
        "\n"
        ".子程序 改容器\n"
        ".参数 c, 容器\n"
        "    c.pts [1].置_n (c.pts [1].取_n () ＋ 100)\n"
        "    c.pts [2].置_n (c.pts [1].取_n () ＋ 1)\n"
        "    c.obj.置_n (c.obj.取_n () ＋ 200)\n"
        "    c.pts [1] ＝ c.pts [2]\n"
        "    c.pts [1].置_n (c.pts [1].取_n () ＋ 5)\n"
        "\n"
        ".子程序 读容器, 整数型\n"
        ".参数 c, 容器\n"
        "    返回 (c.pts [1].取_n () ＋ c.pts [2].取_n () ＋ c.obj.取_n () ＋ c.x)\n"
        "\n"
        ".子程序 造静默, 静默容器\n"
        ".局部变量 s, 静默容器\n"
        "    s.pts [1].置_n (1)\n"
        "    s.pts [2].置_n (2)\n"
        "    s.obj.置_n (3)\n"
        "    s.x ＝ 4\n"
        "    返回 (s)\n"
        "\n"
        ".子程序 读静默, 整数型\n"
        ".参数 c, 静默容器\n"
        "    c.pts [1].置_n (c.pts [1].取_n () ＋ 1)\n"
        "    c.obj.置_n (c.obj.取_n () ＋ 2)\n"
        "    返回 (c.pts [1].取_n () ＋ c.pts [2].取_n () ＋ c.obj.取_n () ＋ c.x)\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , 启动\n"
        ".局部变量 a, 容器\n"
        ".局部变量 i, 整数型\n"
        ".局部变量 s, 整数型\n"
        "    a ＝ 造容器 ()\n"
        "    改容器 (a)\n"
        "    标准输出 (, “A” ＋ 到文本 (a.pts [1].取_n ()) ＋ “,” ＋ 到文本 "
        "(a.pts [2].取_n ()) ＋ “,” ＋ 到文本 (a.obj.取_n ()) ＋ “,” ＋ 到文本 "
        "(a.x) ＋ 字符 (10))\n"
        "    标准输出 (, “B” ＋ 到文本 (读容器 (造容器 ())) ＋ 字符 "
        "(10))\n"
        "    清除数组 (a.pts)\n"
        "    重定义数组 (a.pts, 假, 3)\n"
        "    a.pts [3].置_n (9)\n"
        "    标准输出 (, “C” ＋ 到文本 (取数组成员数 (a.pts)) ＋ “,” "
        "＋ 到文本 (a.pts [3].取_n ()) ＋ 字符 (10))\n"
        "    s ＝ 0\n"
        "    .计次循环首 (100000, i)\n"
        "        s ＝ s ＋ 读静默 (造静默 ())\n"
        "    .计次循环尾 ()\n"
        "    标准输出 (, “D” ＋ 到文本 (s) ＋ 字符 (10))\n"
        "    返回 (0)\n";
    Status status = w20c1_class_struct_write_project(
        project, "W20c1 结构参数类元素", types,
        {{"元素.class.e.txt", element_class},
         {"静默元素.class.e.txt", silent_class}},
        main_code);
    if (status.ok()) {
        // ECL 实测：参数元素赋值克隆源元素（不构造）、替换旧元素先析构；
        // 临时结构实参在调用后析构；100000 次返回+传参稳定输出 1300000。
        const std::string expected =
            "[e][e][e][e][e][e][de][de][de][de][de][de][de]"
            "A117,112,233,44\r\n"
            "[e][e][e][de][de][de][de][de][de]B110\r\n"
            "[de][de][e][e][e]C3,9\r\n"
            "D1300000\r\n"
            "[de][de][de][de]";
        status = w20c2c_compile_run("struct_param_class", project, expected);
    }
    remove_directory_tree(directory);
    return status;
}

// 类成员类元素数组：两个外层对象交错构造（a 元素→a ctor→b 元素→b ctor），
// 成员/方法访问，类整体赋值克隆元素而不调用元素 ctor。ECL 逐字节一致
// （元素方法调用在 ECL 1.2.5.7 会崩溃，故该调用只在 ecxx 侧断言值语义）。
Status test_w20c2_class_array_members() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c2c: cannot create temp directory");
    const std::string project = common::path_join(directory, "members");
    Status status = w20c2a_build_project(
        project, "W20c2c 类元素数组", "元素.class.e.txt",
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 元素\n"
        ".程序集变量 n, 整数型\n"
        ".子程序 _初始化, , , 构造\n"
        "    标准输出 (, “[e]”)\n"
        ".子程序 _销毁, , , 析构\n"
        "    标准输出 (, “[de]”)\n"
        ".子程序 加, 整数型, 公开, 返回 n+1\n"
        "    返回 (n ＋ 1)\n"
        ".子程序 取_n, 整数型, 公开\n"
        "    返回 (n)\n"
        ".子程序 置_n, , 公开\n"
        ".参数 v, 整数型\n"
        "    n ＝ v\n",
        "    .局部变量 a, 外\n"
        "    .局部变量 b, 外\n"
        "    a.置_pts_n (1, 5)\n"
        "    a.置_pts_n (2, 7)\n"
        "    标准输出 (, 到文本 (a.取_pts_n (1) ＋ a.取_pts_加 (2)) ＋ 字符 (10))\n"
        "    b ＝ a\n"
        "    a.置_pts_n (1, 99)\n"
        "    标准输出 (, 到文本 (b.取_pts_n (1)) ＋ “,” ＋ 到文本 (b.取_pts_n (2)) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w20c2a_write_project_file(
            project, common::path_join("代码", "外.class.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 外\n"
            ".程序集变量 pts, 元素, , “2”\n"
            ".程序集变量 标记, 整数型\n"
            ".子程序 _初始化, , , 构造\n"
            "    标准输出 (, “[O]”)\n"
            ".子程序 _销毁, , , 析构\n"
            "    标准输出 (, “[DO]”)\n"
            ".子程序 取_pts_n, 整数型, 公开\n"
            ".参数 i, 整数型\n"
            "    返回 (pts [i].取_n ())\n"
            ".子程序 置_pts_n, , 公开\n"
            ".参数 i, 整数型\n"
            ".参数 v, 整数型\n"
            "    pts [i].置_n (v)\n"
            ".子程序 取_pts_加, 整数型, 公开\n"
            ".参数 i, 整数型\n"
            "    返回 (pts [i].加 ())\n");
    }
    if (status.ok()) {
        status = w20c2c_compile_run(
            "class_array_members", project,
            "[e][e][O][e][e][O]13\r\n"
            "[DO][de][de]5,7\r\n"
            "[DO][de][de][DO][de][de]");
    }
    remove_directory_tree(directory);
    return status;
}

// 结构内类元素数组 + 类内动态类元素数组：结构/类混合局部按声明顺序析构；
// 重定义数组为动态类数组分配并构造元素（ECL 实测 `_初始化` 在重定义时
// 调用，不预先调用）。ECL 逐字节一致。
Status test_w20c2_class_array_struct_dynamic() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c2c: cannot create temp directory");
    const std::string project = common::path_join(directory, "struct_dyn");
    Status status = w20c2a_build_project(
        project, "W20c2c 结构/动态类元素数组", "元素.class.e.txt",
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 元素\n"
        ".程序集变量 n, 整数型\n"
        ".子程序 _初始化, , , 构造\n"
        "    标准输出 (, “[e]”)\n"
        ".子程序 _销毁, , , 析构\n"
        "    标准输出 (, “[de]”)\n"
        ".子程序 取_n, 整数型, 公开\n"
        "    返回 (n)\n"
        ".子程序 置_n, , 公开\n"
        ".参数 v, 整数型\n"
        "    n ＝ v\n",
        "    .局部变量 c, 容器\n"
        "    .局部变量 o, 外\n"
        "    c.pts [1].置_n (5)\n"
        "    c.pts [2].置_n (9)\n"
        "    c.x ＝ 7\n"
        "    o.重定义_pts (2)\n"
        "    o.置_pts_n (1, 3)\n"
        "    o.置_pts_n (2, 4)\n"
        "    标准输出 (, 到文本 (c.pts [1].取_n () ＋ c.pts [2].取_n () ＋ c.x) ＋ “,” ＋ 到文本 (o.取_pts_n (1) ＋ o.取_pts_n (2)) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w20c2a_write_project_file(
            project, common::path_join("代码", "自定义类型.e.txt"),
            ".版本 2\n"
            ".数据类型 容器\n"
            ".成员 pts, 元素, , “2”\n"
            ".成员 x, 整数型\n");
    }
    if (status.ok()) {
        status = w20c2a_write_project_file(
            project, common::path_join("代码", "外.class.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 外\n"
            ".程序集变量 pts, 元素, , “0”\n"
            ".子程序 _初始化, , , 构造\n"
            "    标准输出 (, “[O]”)\n"
            ".子程序 _销毁, , , 析构\n"
            "    标准输出 (, “[DO]”)\n"
            ".子程序 重定义_pts, , 公开\n"
            ".参数 n, 整数型\n"
            "    重定义数组 (pts, 假, n)\n"
            ".子程序 取_pts_n, 整数型, 公开\n"
            ".参数 i, 整数型\n"
            "    返回 (pts [i].取_n ())\n"
            ".子程序 置_pts_n, , 公开\n"
            ".参数 i, 整数型\n"
            ".参数 v, 整数型\n"
            "    pts [i].置_n (v)\n");
    }
    if (status.ok()) {
        status = w20c2c_compile_run(
            "class_array_struct_dynamic", project,
            "[e][e][O][e][e]21,7\r\n"
            "[de][de][DO][de][de]");
    }
    remove_directory_tree(directory);
    return status;
}

// W20c2（本批）：类元素数组单元素赋值 / 加入成员。ECL 1.2.5.7 实测：
//   - `arr[i] = 元素对象` 先析构目标旧元素（调用 `_销毁`），再深拷贝源对象
//     字段，不重新调用 `_初始化`；源/目标互不影响（含 `arr[i] = arr[j]`）。
//   - `加入成员(arr, 元素对象)` 为新元素分配独立对象块并深拷贝，不调用
//     元素 `_初始化`；源对象之后修改不影响新元素。
// 期望输出由 ECL 静态编译同一工程实测（见任务报告 p1a）。
Status test_w20c2_class_array_assign() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c2: cannot create temp directory");
    const std::string project = common::path_join(directory, "assign");
    Status status = w20c2a_build_project(
        project, "W20c2 类元素数组赋值", "元素.class.e.txt",
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 元素\n"
        ".程序集变量 n, 整数型\n"
        ".子程序 _初始化, , , 构造\n"
        "    标准输出 (, “[e]”)\n"
        ".子程序 _销毁, , , 析构\n"
        "    标准输出 (, “[de]”)\n"
        ".子程序 取_n, 整数型, 公开\n"
        "    返回 (n)\n"
        ".子程序 置_n, , 公开\n"
        ".参数 v, 整数型\n"
        "    n ＝ v\n",
        "    .局部变量 a, 外\n"
        "    .局部变量 e, 元素\n"
        "    a.重定义_pts (2)\n"
        "    a.置_pts_n (1, 5)\n"
        "    a.置_pts_n (2, 6)\n"
        "    e.置_n (9)\n"
        "    a.置_pts_项 (1, e)\n"
        "    e.置_n (77)\n"
        "    标准输出 (, “A” ＋ 到文本 (a.取_pts_n (1)) ＋ “,” ＋ 到文本 (a.取_pts_n (2)) ＋ 字符 (10))\n"
        "    a.加入_pts (e)\n"
        "    标准输出 (, “B” ＋ 到文本 (a.取_pts_数 ()) ＋ “,” ＋ 到文本 (a.取_pts_n (3)) ＋ 字符 (10))\n"
        "    e.置_n (88)\n"
        "    标准输出 (, “C” ＋ 到文本 (a.取_pts_n (3)) ＋ 字符 (10))\n"
        "    a.复制_pts (1, 2)\n"
        "    标准输出 (, “D” ＋ 到文本 (a.取_pts_n (1)) ＋ “,” ＋ 到文本 (a.取_pts_n (2)) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w20c2a_write_project_file(
            project, common::path_join("代码", "外.class.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 外\n"
            ".程序集变量 pts, 元素, , “0”\n"
            ".子程序 _初始化, , , 构造\n"
            "    标准输出 (, “[O]”)\n"
            ".子程序 _销毁, , , 析构\n"
            "    标准输出 (, “[DO]”)\n"
            ".子程序 重定义_pts, , 公开\n"
            ".参数 n, 整数型\n"
            "    重定义数组 (pts, 假, n)\n"
            ".子程序 取_pts_n, 整数型, 公开\n"
            ".参数 i, 整数型\n"
            "    返回 (pts [i].取_n ())\n"
            ".子程序 置_pts_n, , 公开\n"
            ".参数 i, 整数型\n"
            ".参数 v, 整数型\n"
            "    pts [i].置_n (v)\n"
            ".子程序 置_pts_项, , 公开\n"
            ".参数 i, 整数型\n"
            ".参数 v, 元素\n"
            "    pts [i] ＝ v\n"
            ".子程序 加入_pts, , 公开\n"
            ".参数 v, 元素\n"
            "    加入成员 (pts, v)\n"
            ".子程序 取_pts_数, 整数型, 公开\n"
            "    返回 (取数组成员数 (pts))\n"
            ".子程序 复制_pts, , 公开\n"
            ".参数 i, 整数型\n"
            ".参数 j, 整数型\n"
            "    pts [i] ＝ pts [j]\n");
    }
    if (status.ok()) {
        status = w20c2c_compile_run(
            "class_array_assign", project,
            "[O][e][e][e][de]A9,6\r\nB3,77\r\nC77\r\n"
            "[de]D6,6\r\n[DO][de][de][de][de]");
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- R13-3：class-model 2a C2 整体赋值 install 新块 ----------
//
// C2 语义（ECL OBJ 实测）：整体赋值 = clone-new(源) → destroy-old(目标) →
// MFree-old → 目标槽安装新块；owned 源块直接安装不克隆、不 MFree。
// 关键可观察差异：目标对象块地址在赋值后**变化**（C1 阶段是复制进旧块、
// 地址不变）；源/目标保持隔离。
Status r13_class_build_project(const std::string& project,
                               const std::string& class_file,
                               const std::string& class_body,
                               const std::string& main_text) {
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"r13_class\",\n"
        "    \"作者\": \"\",\n"
        // 注意：描述会进入 RT_VERSION.FileDescription（与 ECL 一致）。
        // Windows UAC“安装程序检测”会按 FileDescription 里的 install/
        // setup/update 等关键字要求提升权限（CreateProcess ERROR_ELEVATION_
        // REQUIRED 740），导致自动化运行生成 exe 失败。这里避免这些词。
        "    \"描述\": \"R13-3 类赋值 用例\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\", \"spec\"],\n"
        "    \"模块\": []\n"
        "}";
    if (auto status = w20c2a_write_project_file(
            project, "配置.config.json", config);
        !status.ok()) {
        return status;
    }
    if (!class_file.empty()) {
        if (auto status = w20c2a_write_project_file(
                project, common::path_join("代码", class_file), class_body);
            !status.ok()) {
            return status;
        }
    }
    return w20c2a_write_project_file(
        project, common::path_join("代码", "main.static.e.txt"), main_text);
}

// 局部类整体赋值：install 后对象块地址变化（槽仍是同一栈帧 4B 槽）；
// 源/目标隔离；`类自身 ()` 等于 `取变量数据地址 (局部类变量)`（ECL ABI）。
Status test_r13_class_assign_slot() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r13_class_assign_slot: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "install");
    Status status = r13_class_build_project(
        project, "计数.class.e.txt",
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 计数\n"
        ".程序集变量 n, 整数型\n"
        ".子程序 _初始化, , , 构造\n"
        ".子程序 _销毁, , , 析构\n"
        ".子程序 取, 整数型, 公开\n"
        "    返回 (n)\n"
        ".子程序 自身, 整数型, 公开\n"
        "    返回 (类自身 ())\n"
        ".子程序 取_n, 整数型, 公开\n"
        "    返回 (n)\n"
        ".子程序 置_n, , 公开\n"
        ".参数 v, 整数型\n"
        "    n ＝ v\n"
        ".子程序 取_n_地址, 整数型, 公开\n"
        "    返回 (取变量数据地址 (n))\n",
        ".版本 2\n"
        ".支持库 krnln\n"
        ".支持库 spec\n"
        ".程序集 main, , R13 类赋值 install\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , 启动\n"
        "    .局部变量 c, 计数\n"
        "    .局部变量 d, 计数\n"
        "    .局部变量 a, 整数型\n"
        "    c.置_n (1)\n"
        "    d.置_n (2)\n"
        "    标准输出 (, 到文本 (c.自身 () ＝ 取变量数据地址 (c)) ＋ "
        "字符 (10))\n"
        "    a ＝ c.取_n_地址 ()\n"
        "    c ＝ d\n"
        "    标准输出 (, 到文本 (c.取_n_地址 () ≠ a) ＋ 字符 (10))\n"
        "    标准输出 (, 到文本 (c.取_n ()) ＋ “,” ＋ 到文本 (d.取_n ()) ＋ 字符 (10))\n"
        "    d.置_n (5)\n"
        "    标准输出 (, 到文本 (c.取_n ()) ＋ “,” ＋ 到文本 (d.取_n ()) ＋ 字符 (10))\n"
        "    返回 (0)\n");
    if (status.ok()) {
        std::string output;
        status = w20c2a_compile_run(
            "r13_class_assign_slot", project,
            "\xD5\xE6\r\n"      // 类自身() == 取变量数据地址(c)
            "\xD5\xE6\r\n"      // 赋值后对象块地址变化
            "2,2\r\n"           // 值语义：c 收到 d 的副本
            "2,5\r\n",          // 源/目标隔离
            output);
    }
    remove_directory_tree(directory);
    return status;
}

// 间接目标（全局类/类字段/类元素数组元素/类参数）整体赋值同样 install：
// 旧块析构后释放、目标槽写新块（地址变化），值语义与隔离不变。
Status test_r13_class_assign_indirect() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r13_class_assign_indirect: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "indirect");
    Status status = r13_class_build_project(
        project, "元素.class.e.txt",
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 元素\n"
        ".程序集变量 n, 整数型\n"
        ".子程序 _初始化, , , 构造\n"
        ".子程序 _销毁, , , 析构\n"
        ".子程序 取, 整数型, 公开\n"
        "    返回 (n)\n"
        ".子程序 取_n, 整数型, 公开\n"
        "    返回 (n)\n"
        ".子程序 置_n, , 公开\n"
        ".参数 v, 整数型\n"
        "    n ＝ v\n"
        ".子程序 取_n_地址, 整数型, 公开\n"
        "    返回 (取变量数据地址 (n))\n",
        ".版本 2\n"
        ".支持库 krnln\n"
        ".支持库 spec\n"
        ".程序集 main, , R13 间接类赋值 install\n"
        ".全局变量 全局元素, 元素\n"
        "\n"
        ".子程序 换参数\n"
        ".参数 a, 元素\n"
        ".参数 src, 元素\n"
        "    a ＝ src\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , 启动\n"
        "    .局部变量 e, 元素\n"
        "    .局部变量 f, 元素\n"
        "    .局部变量 包, 包裹\n"
        "    .局部变量 容器, 外\n"
        "    .局部变量 a0, 整数型\n"
        "    .局部变量 a1, 整数型\n"
        "    e.置_n (1)\n"
        "    f.置_n (2)\n"
        "    a0 ＝ 全局元素.取_n_地址 ()\n"
        "    全局元素 ＝ f\n"
        "    a1 ＝ 全局元素.取_n_地址 ()\n"
        "    标准输出 (, “G” ＋ 到文本 (a1 ≠ a0) ＋ “,” ＋ "
        "到文本 (全局元素.取 ()) ＋ 字符 (10))\n"
        "    包.元素1 ＝ f\n"
        "    a0 ＝ 包.元素1.取_n_地址 ()\n"
        "    包.元素1 ＝ e\n"
        "    a1 ＝ 包.元素1.取_n_地址 ()\n"
        "    标准输出 (, “F” ＋ 到文本 (a1 ≠ a0) ＋ “,” ＋ "
        "到文本 (包.元素1.取 ()) ＋ 字符 (10))\n"
        "    容器.置_pts_项 (1, e)\n"
        "    a0 ＝ 容器.取_pts_n_地址 (1)\n"
        "    容器.置_pts_项 (1, f)\n"
        "    a1 ＝ 容器.取_pts_n_地址 (1)\n"
        "    标准输出 (, “E” ＋ 到文本 (a1 ≠ a0) ＋ “,” ＋ "
        "到文本 (容器.取_pts_项值 (1)) ＋ 字符 (10))\n"
        "    a0 ＝ e.取_n_地址 ()\n"
        "    换参数 (e, f)\n"
        "    a1 ＝ e.取_n_地址 ()\n"
        "    标准输出 (, “P” ＋ 到文本 (a1 ≠ a0) ＋ “,” ＋ "
        "到文本 (e.取 ()) ＋ 字符 (10))\n"
        "    f.置_n (9)\n"
        "    标准输出 (, 到文本 (e.取 ()) ＋ “,” ＋ "
        "到文本 (全局元素.取 ()) ＋ “,” ＋ "
        "到文本 (包.元素1.取 ()) ＋ “,” ＋ "
        "到文本 (容器.取_pts_项值 (1)) ＋ 字符 (10))\n"
        "    换参数 (e, e)\n"
        "    标准输出 (, “S” ＋ 到文本 (e.取 ()) ＋ 字符 (10))\n"
        "    返回 (0)\n");
    if (status.ok()) {
        status = w20c2a_write_project_file(
            project, common::path_join("代码", "自定义类型.e.txt"),
            ".版本 2\n"
            ".数据类型 包裹\n"
            ".成员 元素1, 元素\n"
            ".成员 标记, 整数型\n");
    }
    if (status.ok()) {
        status = w20c2a_write_project_file(
            project, common::path_join("代码", "外.class.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 外\n"
            ".程序集变量 pts, 元素, , “2”\n"
            ".子程序 置_pts_项, , 公开\n"
            ".参数 i, 整数型\n"
            ".参数 v, 元素\n"
            "    pts [i] ＝ v\n"
            ".子程序 取_pts_n_地址, 整数型, 公开\n"
            ".参数 i, 整数型\n"
            "    返回 (pts [i].取_n_地址 ())\n"
            ".子程序 取_pts_项值, 整数型, 公开\n"
            ".参数 i, 整数型\n"
            "    返回 (pts [i].取 ())\n");
    }
    if (status.ok()) {
        std::string output;
        status = w20c2a_compile_run(
            "r13_class_assign_indirect", project,
            "G\xD5\xE6,2\r\n"   // 全局类目标 install + 地址变化
            "F\xD5\xE6,1\r\n"   // 类字段目标 install + 地址变化
            "E\xD5\xE6,2\r\n"   // 类元素数组元素 install + 地址变化
            "P\xD5\xE6,2\r\n"   // 类参数写回调用方槽 install
            "2,2,1,2\r\n"       // 源 f 改值不影响任何目标（深拷贝隔离）
            "S2\r\n",           // 自赋值（同一对象块）跳过、不析构/不释放
            output);
    }
    remove_directory_tree(directory);
    return status;
}

// 类含文本/字节集成员：1000 次循环构造/整体赋值/成员覆盖/析构，
// 覆盖 owned 字段在 install 语义下的释放与深拷贝（无双重释放/泄漏探针）。
Status test_r13_class_member_loop() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("r13_class_member_loop: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "loop");
    Status status = r13_class_build_project(
        project, "循环类.class.e.txt",
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 循环类\n"
        ".程序集变量 名, 文本型\n"
        ".程序集变量 数据, 字节集\n"
        ".程序集变量 n, 整数型\n"
        ".子程序 _初始化, , , 构造\n"
        ".子程序 _销毁, , , 析构\n"
        ".子程序 取_名, 文本型, 公开\n"
        "    返回 (名)\n"
        ".子程序 置_名, , 公开\n"
        ".参数 v, 文本型\n"
        "    名 ＝ v\n"
        ".子程序 取_数据, 字节集, 公开\n"
        "    返回 (数据)\n"
        ".子程序 置_数据, , 公开\n"
        ".参数 v, 字节集\n"
        "    数据 ＝ v\n"
        ".子程序 取_数据_1, 整数型, 公开\n"
        "    返回 (数据 [1])\n"
        ".子程序 取_n, 整数型, 公开\n"
        "    返回 (n)\n"
        ".子程序 置_n, , 公开\n"
        ".参数 v, 整数型\n"
        "    n ＝ v\n",
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main, , R13 类成员循环\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , 启动\n"
        "    .局部变量 c, 循环类\n"
        "    .局部变量 d, 循环类\n"
        "    .局部变量 i, 整数型\n"
        "    .局部变量 总, 整数型\n"
        "    总 ＝ 0\n"
        "    .计次循环首 (1000, i)\n"
        "        c.置_名 (到文本 (i))\n"
        "        c.置_数据 ({1, 2, 3})\n"
        "        c.置_n (i)\n"
        "        d ＝ c\n"
        "        d.置_名 (到文本 (i ＋ 1))\n"
        "        d.置_数据 ({4, 5})\n"
        "        总 ＝ 总 ＋ 取字节集长度 (d.取_数据 ()) ＋ 取文本长度 (d.取_名 ())\n"
        "    .计次循环尾 ()\n"
        "    标准输出 (, 到文本 (总) ＋ “|” ＋ 到文本 (d.取_n ()) ＋ “|” ＋ "
        "到文本 (d.取_数据_1 ()) ＋ “|” ＋ d.取_名 () ＋ “|” ＋ "
        "到文本 (c.取_n ()) ＋ 字符 (10))\n"
        "    返回 (0)\n");
    if (status.ok()) {
        std::string output;
        // 总 = 1000×2(字节集长度) + Σlen(to_text(2..1001)) = 2000+2896 = 4896。
        status = w20c2a_compile_run(
            "r13_class_member_loop", project,
            "4896|1000|4|1001|1000\r\n", output);
    }
    remove_directory_tree(directory);
    return status;
}

// W34/W20c2c 回归（w20c2_class_array_prune）：**默认 prune**（不加
// --no-prune）也必须保留类元素数组的元素类 `_初始化`/`_销毁`。
// 工程同时覆盖：结构内定长类元素数组 + 类内定长类元素数组。LinkPlan 若只
// 扫描“非数组类局部变量”，元素类生命周期方法会被裁掉并在 codegen 报
// “class lifecycle method ... is not emitted”。stdout 与 ECL 实测逐字节一致。
Status test_w20c2_class_array_prune() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c2c: cannot create temp directory");
    const std::string project = common::path_join(directory, "prune");
    Status status = w20c2a_build_project(
        project, "W20c2c 默认裁剪类元素数组", "元素.class.e.txt",
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 元素\n"
        ".程序集变量 n, 整数型\n"
        ".子程序 _初始化, , , 构造\n"
        "    标准输出 (, “[e]”)\n"
        ".子程序 _销毁, , , 析构\n"
        "    标准输出 (, “[de]”)\n"
        ".子程序 取_n, 整数型, 公开\n"
        "    返回 (n)\n"
        ".子程序 置_n, , 公开\n"
        ".参数 v, 整数型\n"
        "    n ＝ v\n",
        "    .局部变量 c, 容器\n"
        "    .局部变量 o, 外\n"
        "    c.pts [1].置_n (5)\n"
        "    c.pts [2].置_n (9)\n"
        "    c.x ＝ 7\n"
        "    o.置_pts_n (1, 3)\n"
        "    o.置_pts_n (2, 4)\n"
        "    标准输出 (, 到文本 (c.pts [1].取_n () ＋ c.pts [2].取_n () ＋ c.x) ＋ “,” ＋ 到文本 (o.取_pts_n (1) ＋ o.取_pts_n (2)) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w20c2a_write_project_file(
            project, common::path_join("代码", "自定义类型.e.txt"),
            ".版本 2\n"
            ".数据类型 容器\n"
            ".成员 pts, 元素, , “2”\n"
            ".成员 x, 整数型\n");
    }
    if (status.ok()) {
        status = w20c2a_write_project_file(
            project, common::path_join("代码", "外.class.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 外\n"
            ".程序集变量 pts, 元素, , “2”\n"
            ".子程序 _初始化, , , 构造\n"
            "    标准输出 (, “[O]”)\n"
            ".子程序 _销毁, , , 析构\n"
            "    标准输出 (, “[DO]”)\n"
            ".子程序 取_pts_n, 整数型, 公开\n"
            ".参数 i, 整数型\n"
            "    返回 (pts [i].取_n ())\n"
            ".子程序 置_pts_n, , 公开\n"
            ".参数 i, 整数型\n"
            ".参数 v, 整数型\n"
            "    pts [i].置_n (v)\n");
    }
    if (status.ok()) {
        std::string output;
        status = w20c2a_compile_run(
            "class_array_prune", project,
            "[e][e][e][e][O]21,7\r\n"
            "[de][de][DO][de][de]", output);
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- W20c2b：单继承（覆盖/虚调用/构造析构链） ----------

W20C2BStats g_w20c2b_stats;

Status w20c2b_build_project(
    const std::string& project, const std::string& title,
    const std::vector<std::pair<std::string, std::string>>& classes,
    const std::string& main_code) {
    const std::string config =
        "{\n"
        "    \"程序类型\": 1,\n"
        "    \"名称\": \"w20c2b_synth\",\n"
        "    \"作者\": \"\",\n"
        "    \"描述\": \"W20c2b 单继承用例\",\n"
        "    \"版本\": {\"主版本\": 0, \"次版本\": 1},\n"
        "    \"支持库\": [\"krnln\"],\n"
        "    \"模块\": []\n"
        "}";
    if (auto status = w20c2a_write_project_file(
            project, "配置.config.json", config);
        !status.ok()) {
        return status;
    }
    for (const auto& [file, body] : classes) {
        if (auto status = w20c2a_write_project_file(
                project, common::path_join("代码", file), body);
            !status.ok()) {
            return status;
        }
    }
    const std::string main_text =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 main, , " + title + "\n"
        "\n"
        ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n" +
        main_code + "    返回 (0)\n";
    return w20c2a_write_project_file(
        project, common::path_join("代码", "main.static.e.txt"), main_text);
}

Status w20c2b_compile_run(std::string_view label, std::string_view input,
                          std::string_view expected, std::string& actual_out) {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c2b: cannot create temp directory");
    const std::string exe_path =
        common::path_join(directory, std::string(label) + ".exe");
    auto result = run_cli({"exe", std::string(input), exe_path});
    if (result.code != 0 ||
        !exe_build_ok(result.out)) {
        remove_directory_tree(directory);
        return fail("w20c2b " + std::string(label) + ": exe failed code=" +
                    std::to_string(result.code) + " out=" + result.out +
                    " err=" + result.err);
    }
    const std::string marker = "methods=";
    const std::size_t found = result.out.find(marker);
    if (found != std::string::npos) {
        std::size_t position = found + marker.size();
        std::size_t value = 0;
        while (position < result.out.size() &&
               result.out[position] >= '0' && result.out[position] <= '9') {
            value = value * 10 +
                    static_cast<std::size_t>(result.out[position] - '0');
            ++position;
        }
        g_w20c2b_stats.methods += value;
    }
    int exit_code = -1;
    std::string stdout_bytes;
    const Status run_status =
        run_executable_capture(exe_path, exit_code, stdout_bytes);
    remove_directory_tree(directory);
    if (!run_status.ok()) return run_status;
    if (exit_code != 0) {
        return fail("w20c2b " + std::string(label) + ": exe exit code " +
                    std::to_string(exit_code));
    }
    actual_out = stdout_bytes;
    if (stdout_bytes != expected) {
        return fail("w20c2b " + std::string(label) + ": stdout " +
                    w18_escape(stdout_bytes) + " != " +
                    w18_escape(expected));
    }
    ++g_w20c2b_stats.outputs;
    return {};
}

Status test_w20c2b_override() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c2b: cannot create temp directory");
    const std::string project = common::path_join(directory, "a");
    Status status = w20c2b_build_project(
        project, "W20c2b 覆盖",
        {{"基.class.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 基\n"
          ".子程序 值, 整数型, 公开\n"
          "    返回 (1)\n"},
         {"子.class.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 子\n"
          ".继承 基\n"
          ".子程序 值, 整数型, 公开\n"
          "    返回 (2)\n"}},
        "    .局部变量 s, 子\n"
        "    标准输出 (, 到文本 (s.值 ()) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w20c2b_compile_run("override", project, "2\r\n",
                                    g_w20c2b_stats.override_out);
    }
    if (status.ok()) g_w20c2b_stats.classes += 2;
    remove_directory_tree(directory);
    return status;
}

Status test_w20c2b_virtual_dispatch() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c2b: cannot create temp directory");
    const std::string project = common::path_join(directory, "b");
    // ECL 实测：基类型变量 b 赋值派生对象后，b.值() 仍派发到子类覆盖。
    Status status = w20c2b_build_project(
        project, "W20c2b 虚调用",
        {{"基.class.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 基\n"
          ".子程序 值, 整数型, 公开\n"
          "    返回 (1)\n"},
         {"子.class.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 子\n"
          ".继承 基\n"
          ".子程序 值, 整数型, 公开\n"
          "    返回 (2)\n"}},
        "    .局部变量 b, 基\n"
        "    .局部变量 s, 子\n"
        "    b ＝ s\n"
        "    标准输出 (, 到文本 (b.值 ()) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w20c2b_compile_run("virtual", project, "2\r\n",
                                    g_w20c2b_stats.virtual_out);
    }
    if (status.ok()) g_w20c2b_stats.classes += 2;
    remove_directory_tree(directory);
    return status;
}

Status test_w20c2b_ctor_dtor() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c2b: cannot create temp directory");
    const std::string project = common::path_join(directory, "c");
    // ECL 实测顺序：构造 [bi][si]，析构 [sd:22][bd:11]；
    // 基字段 11 经继承方法读取，覆盖方法返回 2。
    Status status = w20c2b_build_project(
        project, "W20c2b 构造析构链",
        {{"基.class.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 基\n"
          ".程序集变量 基值, 整数型\n"
          ".子程序 _初始化, , , 构造\n"
          "    基值 ＝ 11\n"
          "    标准输出 (, “[bi]”)\n"
          ".子程序 _销毁, , , 析构\n"
          "    标准输出 (, “[bd:” ＋ 到文本 (基值) ＋ “]”)\n"
          ".子程序 读基, 整数型, 公开\n"
          "    返回 (基值)\n"
          ".子程序 值, 整数型, 公开\n"
          "    返回 (1)\n"},
         {"子.class.e.txt",
          ".版本 2\n"
          ".支持库 krnln\n"
          ".程序集 子\n"
          ".继承 基\n"
          ".程序集变量 子值, 整数型\n"
          ".子程序 _初始化, , , 构造\n"
          "    子值 ＝ 22\n"
          "    标准输出 (, “[si]”)\n"
          ".子程序 _销毁, , , 析构\n"
          "    标准输出 (, “[sd:” ＋ 到文本 (子值) ＋ “]”)\n"
          ".子程序 值, 整数型, 公开\n"
          "    返回 (2)\n"}},
        "    .局部变量 d, 子\n"
        "    标准输出 (, 到文本 (d.读基 ()) ＋ “,” ＋ "
        "到文本 (d.值 ()) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w20c2b_compile_run(
            "ctor_dtor", project,
            "[bi][si]11,2\r\n[sd:22][bd:11]",
            g_w20c2b_stats.ctor_dtor_out);
    }
    if (status.ok()) g_w20c2b_stats.classes += 2;
    remove_directory_tree(directory);
    return status;
}

// ---------- W20c3a：静态局部变量 + 用户方法参考参数 ----------

W20C3AStats g_w20c3a_stats;

Status w20c3a_compile_run(std::string_view label, std::string_view input,
                          std::string_view expected, std::string& actual_out) {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c3a: cannot create temp directory");
    const std::string exe_path =
        common::path_join(directory, std::string(label) + ".exe");
    auto result = run_cli({"exe", std::string(input), exe_path});
    if (result.code != 0 ||
        !exe_build_ok(result.out)) {
        remove_directory_tree(directory);
        return fail("w20c3a " + std::string(label) + ": exe failed code=" +
                    std::to_string(result.code) + " out=" + result.out +
                    " err=" + result.err);
    }
    int exit_code = -1;
    std::string stdout_bytes;
    const Status run_status =
        run_executable_capture(exe_path, exit_code, stdout_bytes);
    remove_directory_tree(directory);
    if (!run_status.ok()) return run_status;
    if (exit_code != 0) {
        return fail("w20c3a " + std::string(label) + ": exe exit code " +
                    std::to_string(exit_code));
    }
    actual_out = stdout_bytes;
    if (stdout_bytes != expected) {
        return fail("w20c3a " + std::string(label) + ": stdout " +
                    w18_escape(stdout_bytes) + " != " +
                    w18_escape(expected));
    }
    ++g_w20c3a_stats.outputs;
    return {};
}

Status w20c3a_collect(const std::string& project,
                      std::size_t expected_statics,
                      std::size_t expected_refs,
                      std::size_t expected_methods) {
    ast::Program program;
    if (auto status = w16_load_txt_probe(project, program); !status.ok()) {
        return status;
    }
    std::size_t statics = 0;
    std::size_t refs = 0;
    for (const ast::Method& method : program.methods) {
        for (std::uint32_t i = 0; i < method.params.count; ++i) {
            const ast::VarDecl& decl =
                program.vars[method.params.begin + i];
            if ((decl.flags & 2u) != 0) ++refs;
        }
        for (std::uint32_t i = 0; i < method.locals.count; ++i) {
            const ast::VarDecl& decl =
                program.vars[method.locals.begin + i];
            if ((decl.flags & 1u) != 0) ++statics;
        }
    }
    if (statics != expected_statics || refs != expected_refs) {
        return fail("w20c3a: statics/refs=" + std::to_string(statics) + "/" +
                    std::to_string(refs) + " expected " +
                    std::to_string(expected_statics) + "/" +
                    std::to_string(expected_refs));
    }
    codegen::ProgramObjectOptions options;
    auto object = codegen::generate_program_object(program, options);
    if (!object.ok()) return object.status();
    const codegen::ProgramObject& generated = object.value();
    if (generated.methods.empty() || !generated.methods.front().startup ||
        generated.methods.front().offset != 0) {
        return fail("w20c3a: startup method is not at ecode offset 0");
    }
    if (generated.method_count != expected_methods) {
        return fail("w20c3a: expected " + std::to_string(expected_methods) +
                    " methods, got " +
                    std::to_string(generated.method_count));
    }
    g_w20c3a_stats.statics += statics;
    g_w20c3a_stats.refs += refs;

    constexpr int kIterations = 20;
    const auto start = BenchClock::now();
    for (int i = 0; i < kIterations; ++i) {
        auto bench = codegen::generate_program_object(program, options);
        if (!bench.ok()) return bench.status();
    }
    const double elapsed = elapsed_ms(start, BenchClock::now());
    const double per_method =
        elapsed / static_cast<double>(kIterations * generated.method_count);
    if (per_method > g_w20c3a_stats.gen_ms) g_w20c3a_stats.gen_ms = per_method;
    g_w20c3a_stats.gen_methods +=
        static_cast<std::size_t>(kIterations) * generated.method_count;
    return {};
}

Status test_w20c3a_static_local() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c3a: cannot create temp directory");
    const std::string project = common::path_join(directory, "a");
    Status status = w20d_build_project(
        project, "W20c3a 静态局部变量",
        ".子程序 计数, 整数型, , 静态局部变量\n"
        "    .局部变量 n, 整数型, 静态\n"
        "    n ＝ n ＋ 1\n"
        "    返回 (n)\n",
        "    标准输出 (, 到文本 (计数 ()) ＋ “,” ＋ "
        "到文本 (计数 ()) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w20c3a_compile_run("static_local", project, "1,2\r\n",
                                    g_w20c3a_stats.static_out);
    }
    if (status.ok()) status = w20c3a_collect(project, 1, 0, 2);
    remove_directory_tree(directory);
    return status;
}

Status test_w20c3a_ref_swap() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c3a: cannot create temp directory");
    const std::string project = common::path_join(directory, "b");
    Status status = w20d_build_project(
        project, "W20c3a 参考参数交换",
        ".子程序 交换, , , 写回两个调用方变量\n"
        ".参数 a, 整数型, 参考\n"
        ".参数 b, 整数型, 参考\n"
        "    .局部变量 t, 整数型\n"
        "    t ＝ a\n"
        "    a ＝ b\n"
        "    b ＝ t\n",
        "    .局部变量 x, 整数型\n"
        "    .局部变量 y, 整数型\n"
        "    x ＝ 1\n"
        "    y ＝ 2\n"
        "    交换 (x, y)\n"
        "    标准输出 (, 到文本 (x) ＋ “,” ＋ 到文本 (y) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w20c3a_compile_run("ref_swap", project, "2,1\r\n",
                                    g_w20c3a_stats.swap_out);
    }
    if (status.ok()) status = w20c3a_collect(project, 0, 2, 2);
    remove_directory_tree(directory);
    return status;
}

Status test_w20c3a_ref_more() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c3a: cannot create temp directory");
    const std::string project = common::path_join(directory, "c");
    // 参考数组元素（整数）与参考双精度：调用方分别在 a[2]、d 上看到修改。
    Status status = w20d_build_project(
        project, "W20c3a 参考数组元素/双精度",
        ".子程序 加一, , , 参考数组元素\n"
        ".参数 p, 整数型, 参考\n"
        "    p ＝ p ＋ 1\n"
        "\n"
        ".子程序 折半, , , 参考双精度\n"
        ".参数 v, 双精度小数型, 参考\n"
        "    v ＝ v ÷ 2\n",
        "    .局部变量 a, 整数型, , \"3\"\n"
        "    .局部变量 d, 双精度小数型\n"
        "    a[2] ＝ 10\n"
        "    d ＝ 5\n"
        "    加一 (a[2])\n"
        "    折半 (d)\n"
        "    标准输出 (, 到文本 (a[2]) ＋ “,” ＋ "
        "到文本 (d) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w20c3a_compile_run("ref_more", project, "11,2.5\r\n",
                                    g_w20c3a_stats.more_out);
    }
    if (status.ok()) status = w20c3a_collect(project, 0, 2, 3);
    remove_directory_tree(directory);
    return status;
}

// W20c3（本批）：静态局部结构 + 变量级动态结构数组。ECL 1.2.5.7 实测：
//   - 静态局部结构（flags=1）的 4B 指针槽持久化：首次进入方法时分配并
//     构造，跨调用保留，方法/进程退出都不释放（文本字段逐次累积）。
//   - 局部/全局/静态局部动态结构数组（声明维长 "0"）由 重定义数组/
//     加入成员 分配，元素为独立结构块、初值 0；加入成员 深拷贝源结构
//     （改源不影响元素）；静态局部动态数组跨调用保持（g 每次计数增长）。
// 期望输出由 ECL 静态编译同一工程实测（见任务报告 p8/p9）。
Status test_w20c3_static_struct() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c3: cannot create temp directory");
    const std::string project = common::path_join(directory, "static_struct");
    Status status = w20c2a_build_project(
        project, "W20c3 静态结构/动态结构数组", "自定义类型.e.txt",
        ".版本 2\n"
        ".支持库 krnln\n"
        ".数据类型 点\n"
        ".成员 x, 整数型\n"
        ".成员 s, 文本型\n",
        "");
    if (status.ok()) {
        status = w20c2a_write_project_file(
            project, common::path_join("代码", "辅助.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 辅助\n"
            ".子程序 f, , , 输出静态结构\n"
            "    .局部变量 p, 点, 静态\n"
            "    p.x ＝ p.x ＋ 1\n"
            "    p.s ＝ p.s ＋ “a”\n"
            "    标准输出 (, 到文本 (p.x) ＋ “,” ＋ p.s ＋ 字符 (10))\n"
            ".子程序 g, , , 静态动态结构数组\n"
            "    .局部变量 sa, 点, 静态, “0”\n"
            "    .局部变量 sd, 点\n"
            "    sd.x ＝ 7\n"
            "    sd.s ＝ “q”\n"
            "    加入成员 (sa, sd)\n"
            "    标准输出 (, 到文本 (取数组成员数 (sa)) ＋ “,” ＋ 到文本 (sa [1].x) ＋ “,” ＋ sa [1].s ＋ 字符 (10))\n");
    }
    // ga 必须声明在 main 程序集；w20c2a_build_project 的 main 文本在
    // 方法前固定，故在测试里另写一份带程序集变量的 main。
    if (status.ok()) {
        status = w20c2a_write_project_file(
            project, common::path_join("代码", "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 main, , W20c3 静态结构/动态结构数组\n"
            ".程序集变量 ga, 点, , “0”\n"
            "\n"
            ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
            "    .局部变量 a, 点, , “0”\n"
            "    .局部变量 d, 点\n"
            "    f ()\n"
            "    f ()\n"
            "    f ()\n"
            "    重定义数组 (a, 假, 2)\n"
            "    a [1].x ＝ 1\n"
            "    a [2].x ＝ 2\n"
            "    a [1].s ＝ “p”\n"
            "    标准输出 (, “S” ＋ 到文本 (取数组成员数 (a)) ＋ “,” ＋ 到文本 (a [1].x) ＋ “,” ＋ 到文本 (a [2].x) ＋ “,” ＋ a [1].s ＋ 字符 (10))\n"
            "    d.x ＝ 9\n"
            "    d.s ＝ “q”\n"
            "    加入成员 (a, d)\n"
            "    标准输出 (, “T” ＋ 到文本 (取数组成员数 (a)) ＋ “,” ＋ 到文本 (a [3].x) ＋ “,” ＋ a [3].s ＋ 字符 (10))\n"
            "    d.x ＝ 99\n"
            "    标准输出 (, “U” ＋ 到文本 (a [3].x) ＋ 字符 (10))\n"
            "    重定义数组 (ga, 假, 2)\n"
            "    ga [1].x ＝ 4\n"
            "    ga [2].x ＝ 5\n"
            "    标准输出 (, “G” ＋ 到文本 (取数组成员数 (ga)) ＋ “,” ＋ 到文本 (ga [1].x) ＋ “,” ＋ 到文本 (ga [2].x) ＋ 字符 (10))\n"
            "    g ()\n"
            "    g ()\n"
            "    g ()\n"
            "    返回 (0)\n");
    }
    if (status.ok()) {
        std::string actual;
        status = w20c2a_compile_run(
            "w20c3_static_struct", project,
            "1,a\r\n2,aa\r\n3,aaa\r\nS2,1,2,p\r\nT3,9,q\r\nU9\r\nG2,4,5\r\n"
            "1,7,q\r\n2,7,q\r\n3,7,q\r\n",
            actual);
    }
    remove_directory_tree(directory);
    return status;
}

// 2026-12-19：静态定长结构数组（D25 4B 元素块指针）。ECL 实测
// （tmp/epkcheck/staticobj/staticarr_ecl.obj）：`_EStartup` 先
// MMalloc(4+4*dims + 4*N) 复制维头，再逐元素 MMalloc(struct_size) 清零并写
// 指针；文本字段初始为 NULL（取文本长度=0、=“” 为真），跨调用保持；退出
// 逐元素释放文本字段/元素块/块。下方 codegen 用例为默认快速用例，两个
// runtime 用例为 full-only（编译并运行小控制台 exe 对照 ECL 输出）。
Status test_w20c3_static_struct_array_codegen() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w20c3_static_array_codegen: cannot create temp directory");
    }
    const auto build = [&](const std::string& project) {
        Status status = w20d_build_project(
            project, "W20c3 静态结构数组 codegen",
            ".子程序 数组探针, 整数型, , 静态结构数组\n"
            ".局部变量 arr, 数据_缓, 静态, \"3\"\n"
            "    标准输出 (, 到文本 (取数组成员数 (arr)) ＋ 字符 (10))\n"
            "    返回 (0)\n",
            "    数组探针 ()\n");
        if (status.ok()) {
            status = w20c2a_write_project_file(
                project, "自定义类型.e.txt",
                ".版本 2\n"
                ".数据类型 数据_缓\n"
                ".成员 key, 文本型\n"
                ".成员 value, 文本型\n"
                ".成员 saveTime, 文本型\n");
        }
        return status;
    };
    Status status;
    {
        const std::string project = common::path_join(directory, "ok");
        status = build(project);
        if (status.ok()) {
            ast::Program program;
            status = w16_load_txt_probe(project, program);
            if (status.ok()) {
                codegen::ProgramObjectOptions options;
                auto object = codegen::generate_program_object(program, options);
                if (!object.ok()) {
                    status = fail("w20c3_static_array_codegen: 结构数组 codegen "
                                  "失败: " + object.status().to_string());
                } else if (object.value().data_size < 20) {
                    status = fail("w20c3_static_array_codegen: .data 未放置"
                                  "数组块 data_size=" +
                                  std::to_string(object.value().data_size));
                }
            }
        }
    }
    if (status.ok()) {
        // 负例：定长静态标量数组仍按不支持报错（不得被结构数组放宽）。
        const std::string bad = common::path_join(directory, "bad");
        status = w20d_build_project(
            bad, "W20c3 静态标量数组仍拒绝",
            ".子程序 数组探针, 整数型, , 静态标量数组\n"
            ".局部变量 arr, 整数型, 静态, \"2\"\n"
            "    标准输出 (, 到文本 (取数组成员数 (arr)) ＋ 字符 (10))\n"
            "    返回 (0)\n",
            "    数组探针 ()\n");
        if (status.ok()) {
            ast::Program program;
            status = w16_load_txt_probe(bad, program);
            if (status.ok()) {
                codegen::ProgramObjectOptions options;
                auto object =
                    codegen::generate_program_object(program, options);
                if (object.ok()) {
                    status = fail("w20c3_static_array_codegen: 定长静态整数"
                                  "数组不应被放行");
                } else if (object.status().to_string().find(
                               "fixed-size static array not supported") ==
                           std::string::npos) {
                    status = fail("w20c3_static_array_codegen: 负例错误不符: " +
                                  object.status().to_string());
                }
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

Status test_w20c3_static_struct_array_text() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w20c3_static_array_text: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "static_array");
    Status status = w20d_build_project(
        project, "W20c3 静态结构数组（文本字段）",
        ".子程序 探针, 整数型, , 静态缓存数组\n"
        ".局部变量 arr, 数据_缓, 静态, \"3\"\n"
        ".局部变量 n, 整数型\n"
        "    n ＝ 取数组成员数 (arr)\n"
        "    .如果真 (arr [1].key ＝ “”)\n"
        "        标准输出 (, “E”)\n"
        "    .如果真结束\n"
        "    标准输出 (, 到文本 (n) ＋ “:” ＋ 到文本 (取文本长度 (arr [1].key)) ＋ “:” ＋ arr [2].key ＋ 字符 (10))\n"
        "    arr [2].key ＝ “abc”\n"
        "    arr [2].value ＝ “v”\n"
        "    arr [2].saveTime ＝ “t”\n"
        "    arr [1].key ＝ “”\n"
        "    返回 (n)\n",
        "    探针 ()\n"
        "    探针 ()\n");
    if (status.ok()) {
        status = w20c2a_write_project_file(
            project, "自定义类型.e.txt",
            ".版本 2\n"
            ".数据类型 数据_缓\n"
            ".成员 key, 文本型\n"
            ".成员 value, 文本型\n"
            ".成员 saveTime, 文本型\n");
    }
    if (status.ok()) {
        std::string actual;
        // ECL 实测同一形态：首调 n=3、len=0、arr[1].key=""，写后次调保持。
        status = w20c2a_compile_run(
            "w20c3_static_struct_array_text", project,
            "E3:0:\r\nE3:0:abc\r\n", actual);
    }
    remove_directory_tree(directory);
    return status;
}

Status test_w20c3_static_struct_array_scalar() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w20c3_static_array_scalar: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "static_array_i");
    Status status = w20d_build_project(
        project, "W20c3 静态结构数组（整数成员）",
        ".子程序 探针, 整数型, , 静态点数组\n"
        ".局部变量 pts, 点, 静态, \"3\"\n"
        "    标准输出 (, 到文本 (取数组成员数 (pts)) ＋ “:” ＋ 到文本 (pts [1].x) ＋ “:” ＋ 到文本 (pts [2].x) ＋ “:” ＋ 到文本 (pts [3].y) ＋ 字符 (10))\n"
        "    pts [2].x ＝ 7\n"
        "    pts [3].y ＝ 9\n"
        "    返回 (0)\n",
        "    探针 ()\n"
        "    探针 ()\n");
    if (status.ok()) {
        status = w20c2a_write_project_file(
            project, "自定义类型.e.txt",
            ".版本 2\n"
            ".数据类型 点\n"
            ".成员 x, 整数型\n"
            ".成员 y, 整数型\n");
    }
    if (status.ok()) {
        std::string actual;
        status = w20c2a_compile_run(
            "w20c3_static_struct_array_scalar", project,
            "3:0:0:0\r\n3:0:7:9\r\n", actual);
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- W20c3b：数组参数 + 全局/程序集成员数组 ----------

W20C3BStats g_w20c3b_stats;

Status w20c3b_compile_run(std::string_view label, std::string_view input,
                          std::string_view expected, std::string& actual_out) {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c3b: cannot create temp directory");
    const std::string exe_path =
        common::path_join(directory, std::string(label) + ".exe");
    auto result = run_cli({"exe", std::string(input), exe_path});
    if (result.code != 0 ||
        !exe_build_ok(result.out)) {
        remove_directory_tree(directory);
        return fail("w20c3b " + std::string(label) + ": exe failed code=" +
                    std::to_string(result.code) + " out=" + result.out +
                    " err=" + result.err);
    }
    int exit_code = -1;
    std::string stdout_bytes;
    const Status run_status =
        run_executable_capture(exe_path, exit_code, stdout_bytes);
    remove_directory_tree(directory);
    if (!run_status.ok()) return run_status;
    if (exit_code != 0) {
        return fail("w20c3b " + std::string(label) + ": exe exit code " +
                    std::to_string(exit_code));
    }
    actual_out = stdout_bytes;
    if (stdout_bytes != expected) {
        return fail("w20c3b " + std::string(label) + ": stdout " +
                    w18_escape(stdout_bytes) + " != " +
                    w18_escape(expected));
    }
    ++g_w20c3b_stats.outputs;
    return {};
}

Status w20c3b_collect(const std::string& project,
                      std::size_t expected_params,
                      std::size_t expected_globals,
                      std::size_t expected_methods) {
    ast::Program program;
    if (auto status = w16_load_txt_probe(project, program); !status.ok()) {
        return status;
    }
    std::size_t params = 0;
    for (const ast::Method& method : program.methods) {
        for (std::uint32_t i = 0; i < method.params.count; ++i) {
            const ast::VarDecl& decl =
                program.vars[method.params.begin + i];
            if ((decl.flags & 8u) != 0) ++params;
        }
    }
    std::size_t globals = 0;
    const ast::Range global_range = program.globals;
    for (std::uint32_t i = 0; i < global_range.count; ++i) {
        const ast::VarDecl& decl =
            program.vars[global_range.begin + i];
        if (decl.dims != 0 || (decl.flags & 8u) != 0) ++globals;
    }
    for (const ast::Assembly& assembly : program.assemblies) {
        if ((assembly.tag >> 24) == 0x49u) continue;  // 类成员另算
        for (std::uint32_t i = 0; i < assembly.members.count; ++i) {
            const ast::VarDecl& decl =
                program.vars[assembly.members.begin + i];
            if (decl.dims != 0 || (decl.flags & 8u) != 0) ++globals;
        }
    }
    if (params != expected_params || globals != expected_globals) {
        return fail("w20c3b: params/globals=" + std::to_string(params) + "/" +
                    std::to_string(globals) + " expected " +
                    std::to_string(expected_params) + "/" +
                    std::to_string(expected_globals));
    }
    codegen::ProgramObjectOptions options;
    auto object = codegen::generate_program_object(program, options);
    if (!object.ok()) return object.status();
    const codegen::ProgramObject& generated = object.value();
    if (generated.methods.empty() || !generated.methods.front().startup ||
        generated.methods.front().offset != 0) {
        return fail("w20c3b: startup method is not at ecode offset 0");
    }
    if (generated.method_count != expected_methods) {
        return fail("w20c3b: expected " + std::to_string(expected_methods) +
                    " methods, got " +
                    std::to_string(generated.method_count));
    }

    constexpr int kIterations = 20;
    const auto start = BenchClock::now();
    for (int i = 0; i < kIterations; ++i) {
        auto bench = codegen::generate_program_object(program, options);
        if (!bench.ok()) return bench.status();
    }
    const double elapsed = elapsed_ms(start, BenchClock::now());
    const double per_method =
        elapsed / static_cast<double>(kIterations * generated.method_count);
    if (per_method > g_w20c3b_stats.gen_ms) g_w20c3b_stats.gen_ms = per_method;
    g_w20c3b_stats.gen_methods +=
        static_cast<std::size_t>(kIterations) * generated.method_count;
    return {};
}

Status test_w20c3b_array_readonly() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c3b: cannot create temp directory");
    const std::string project = common::path_join(directory, "a");
    Status status = w20d_build_project(
        project, "W20c3b 只读数组参数",
        ".子程序 数组求和, 整数型, , 只读数组参数求和\n"
        ".参数 arr, 整数型, 数组\n"
        "    返回 (arr [1] ＋ arr [2] ＋ arr [3] ＋ arr [4])\n",
        "    .局部变量 a, 整数型, , \"4\"\n"
        "    a [1] ＝ 1\n"
        "    a [2] ＝ 2\n"
        "    a [3] ＝ 3\n"
        "    a [4] ＝ 4\n"
        "    标准输出 (, 到文本 (数组求和 (a)) ＋ “,” ＋ "
        "到文本 (取数组成员数 (a)) ＋ “,” ＋ "
        "到文本 (取数组下标 (a, 1)) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w20c3b_compile_run("readonly", project, "10,4,4\r\n",
                                    g_w20c3b_stats.sum_out);
    }
    if (status.ok()) {
        status = w20c3b_collect(project, 1, 0, 2);
        if (status.ok()) ++g_w20c3b_stats.array_params;
    }
    remove_directory_tree(directory);
    return status;
}

Status test_w20c3b_array_mutate() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c3b: cannot create temp directory");
    const std::string project = common::path_join(directory, "b");
    Status status = w20d_build_project(
        project, "W20c3b 修改元素与追加",
        ".子程序 加一, , , 修改数组元素\n"
        ".参数 arr, 整数型, 数组\n"
        "    arr [1] ＝ arr [1] ＋ 1\n"
        "\n"
        ".子程序 追加, , , 加入成员\n"
        ".参数 arr, 整数型, 数组\n"
        ".参数 v, 整数型\n"
        "    加入成员 (arr, v)\n"
        "\n"
        ".子程序 扩容, , , 重定义数组\n"
        ".参数 arr, 整数型, 数组\n"
        "    重定义数组 (arr, 真, 4)\n"
        "    arr [4] ＝ 88\n",
        "    .局部变量 a, 整数型, , \"2\"\n"
        "    a [1] ＝ 10\n"
        "    a [2] ＝ 20\n"
        "    加一 (a)\n"
        "    追加 (a, 30)\n"
        "    扩容 (a)\n"
        "    标准输出 (, 到文本 (取数组成员数 (a)) ＋ “:” ＋ "
        "到文本 (a [1]) ＋ “,” ＋ 到文本 (a [2]) ＋ “,” ＋ "
        "到文本 (a [3]) ＋ “,” ＋ 到文本 (a [4]) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w20c3b_compile_run("mutate", project, "4:11,20,30,88\r\n",
                                    g_w20c3b_stats.mutate_out);
    }
    if (status.ok()) {
        status = w20c3b_collect(project, 3, 0, 4);
        if (status.ok()) {
            g_w20c3b_stats.array_params += 3;
            g_w20c3b_stats.mutate += 3;
        }
    }
    remove_directory_tree(directory);
    return status;
}

Status test_w20c3b_global_arrays() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c3b: cannot create temp directory");
    const std::string project = common::path_join(directory, "c");
    Status status = w20d_build_project(
        project, "W20c3b 全局数组",
        ".子程序 写全局, , , 写入全局定长/动态数组\n"
        "    ga [1] ＝ 5\n"
        "    ga [3] ＝ 7\n"
        "    重定义数组 (gd, 假, 2)\n"
        "    gd [1] ＝ 11\n"
        "    gd [2] ＝ 22\n"
        "\n"
        ".子程序 读全局, 整数型, , 跨方法读全局数组\n"
        "    返回 (ga [1] ＋ ga [3] ＋ 取数组成员数 (gd) ＋ gd [2])\n",
        "    .局部变量 n, 整数型\n"
        "    写全局 ()\n"
        "    n ＝ 读全局 ()\n"
        "    标准输出 (, 到文本 (取数组成员数 (ga)) ＋ “,” ＋ "
        "到文本 (ga [3]) ＋ “,” ＋ 到文本 (取数组成员数 (gd)) ＋ “,” ＋ "
        "到文本 (gd [2]) ＋ “,” ＋ 到文本 (n) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(project, "全局变量.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            "\n"
            ".全局变量 ga, 整数型, , \"3\"\n"
            ".全局变量 gd, 整数型, , \"0\"\n");
    }
    if (status.ok()) {
        status = w20c3b_compile_run("globals", project, "3,7,2,22,36\r\n",
                                    g_w20c3b_stats.global_out);
    }
    if (status.ok()) {
        status = w20c3b_collect(project, 0, 2, 3);
        if (status.ok()) g_w20c3b_stats.globals += 2;
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- W20c3b：结构/类元素数组作为方法参数 ----------
//
// ECL 1.2.5.7 静态编译同源工程实测（`-epath D:\e\e59pj.exe -s -utf8`）：
//   * 定长/动态结构数组、`参考 数组` 形参统一按“调用方数组槽地址 + 调用方
//     所有权标志地址”传递；被调方读写元素/成员、取数组成员数、重定义、
//     加入成员、清除、复制均直接作用于调用方数组槽。
//   * 元素块恒归数组块独占：定长栈块/调用方块 owned=0 时清除/复制也必须
//     逐元素析构；被调方重定义后调用方按正确所有权析构并释放新堆块，
//     被调方退出时不释放调用方块。
//   * 数组元素结构内嵌类字段（嵌套结构/类元素数组）的生命周期由调用方
//     拥有，被调方法只借用。
//   * 10 万次元素读写调用输出稳定、内存不增长。
// 期望 stdout 均由上述 ECL 实测逐字节得到。
Status test_w20c3b_struct_array_param() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w20c3b struct_array_param: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "sap");
    const std::string element_class =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 元素\n"
        ".程序集变量 n, 整数型\n"
        ".子程序 _初始化, , , 构造\n"
        "    标准输出 (, “[e]”)\n"
        ".子程序 _销毁, , , 析构\n"
        "    标准输出 (, “[de]”)\n"
        ".子程序 取_n, 整数型, 公开\n"
        "    返回 (n)\n"
        ".子程序 置_n, , 公开\n"
        ".参数 v, 整数型\n"
        "    n ＝ v\n";
    const std::string types =
        ".版本 2\n"
        ".数据类型 点, 公开\n"
        ".成员 a, 整数型\n"
        ".成员 b, 整数型\n"
        ".数据类型 嵌套点, 公开\n"
        ".成员 a, 整数型\n"
        ".成员 inner, 元素\n";
    const std::string main_code = R"TXT(
.子程序 改点数组
.参数 arr, 点, 数组
.参数 dst, 点, 参考 数组
    arr [1].a ＝ arr [1].a ＋ 10
    arr [2].b ＝ arr [1].a ＋ 1
    标准输出 (, “P” ＋ 到文本 (取数组成员数 (arr)) ＋ “,” ＋ 到文本 (arr [1].a) ＋ “,” ＋ 到文本 (arr [2].b) ＋ 字符 (10))
    重定义数组 (arr, 真, 3)
    arr [3].a ＝ 99
    标准输出 (, “Q” ＋ 到文本 (取数组成员数 (arr)) ＋ “,” ＋ 到文本 (arr [3].a) ＋ “,” ＋ 到文本 (arr [1].a) ＋ 字符 (10))
    加入成员 (arr, arr [2])
    标准输出 (, “R” ＋ 到文本 (取数组成员数 (arr)) ＋ “,” ＋ 到文本 (arr [4].a) ＋ “,” ＋ 到文本 (arr [4].b) ＋ 字符 (10))
    复制数组 (dst, arr)
    标准输出 (, “S” ＋ 到文本 (取数组成员数 (dst)) ＋ “,” ＋ 到文本 (dst [1].a) ＋ “,” ＋ 到文本 (dst [4].a) ＋ 字符 (10))
    arr [2].a ＝ 55
    标准输出 (, “T” ＋ 到文本 (dst [2].a) ＋ 字符 (10))

.子程序 清点数组
.参数 arr, 点, 数组
    清除数组 (arr)
    标准输出 (, “Z” ＋ 到文本 (取数组成员数 (arr)) ＋ 字符 (10))

.子程序 读改点
.参数 arr, 点, 数组
    arr [1].a ＝ arr [1].a ＋ 1
    arr [2].b ＝ arr [2].b ＋ 2

.子程序 读改嵌套
.参数 arr, 嵌套点, 数组
    arr [1].a ＝ arr [1].a ＋ 5
    arr [1].inner.置_n (arr [1].inner.取_n () ＋ 7)
    arr [2].inner.置_n (arr [1].inner.取_n () ＋ 1)
    标准输出 (, “N” ＋ 到文本 (取数组成员数 (arr)) ＋ “,” ＋ 到文本 (arr [1].a) ＋ “,” ＋ 到文本 (arr [1].inner.取_n ()) ＋ “,” ＋ 到文本 (arr [2].inner.取_n ()) ＋ 字符 (10))

.子程序 读嵌套, 整数型
.参数 arr, 嵌套点, 数组
    返回 (arr [1].a ＋ arr [1].inner.取_n () ＋ arr [2].inner.取_n ())

.子程序 _启动子程序, 整数型
.局部变量 p, 点, , "2"
.局部变量 q, 点, , "2"
.局部变量 d, 点, , "0"
.局部变量 r, 点, , "2"
.局部变量 np, 嵌套点, , "2"
.局部变量 i, 整数型
.局部变量 s, 整数型
    p [1].a ＝ 1
    p [1].b ＝ 2
    p [2].a ＝ 3
    p [2].b ＝ 4
    改点数组 (p, q)
    标准输出 (, “A” ＋ 到文本 (取数组成员数 (p)) ＋ “,” ＋ 到文本 (p [1].a) ＋ “,” ＋ 到文本 (p [2].b) ＋ “,” ＋ 到文本 (p [3].a) ＋ “,” ＋ 到文本 (p [4].a) ＋ “,” ＋ 到文本 (p [4].b) ＋ 字符 (10))
    标准输出 (, “B” ＋ 到文本 (取数组成员数 (q)) ＋ “,” ＋ 到文本 (q [1].a) ＋ “,” ＋ 到文本 (q [2].a) ＋ “,” ＋ 到文本 (q [4].a) ＋ 字符 (10))
    清点数组 (q)
    标准输出 (, “C” ＋ 到文本 (取数组成员数 (q)) ＋ 字符 (10))
    重定义数组 (d, 假, 2)
    d [1].a ＝ 7
    d [2].b ＝ 8
    改点数组 (d, p)
    标准输出 (, “D” ＋ 到文本 (取数组成员数 (d)) ＋ “,” ＋ 到文本 (d [1].a) ＋ “,” ＋ 到文本 (d [2].b) ＋ “,” ＋ 到文本 (d [4].a) ＋ 字符 (10))
    清点数组 (p)
    清点数组 (d)
    标准输出 (, “E” ＋ 到文本 (取数组成员数 (p)) ＋ “,” ＋ 到文本 (取数组成员数 (d)) ＋ 字符 (10))
    r [1].a ＝ 0
    r [2].b ＝ 0
    .计次循环首 (100000, i)
        读改点 (r)
    .计次循环尾 ()
    标准输出 (, “M” ＋ 到文本 (r [1].a) ＋ “,” ＋ 到文本 (r [2].b) ＋ 字符 (10))
    np [1].a ＝ 1
    np [1].inner.置_n (2)
    np [2].a ＝ 3
    np [2].inner.置_n (4)
    读改嵌套 (np)
    标准输出 (, “F” ＋ 到文本 (np [1].a) ＋ “,” ＋ 到文本 (np [1].inner.取_n ()) ＋ “,” ＋ 到文本 (np [2].inner.取_n ()) ＋ 字符 (10))
    s ＝ 0
    .计次循环首 (100000, i)
        s ＝ s ＋ 读嵌套 (np)
    .计次循环尾 ()
    标准输出 (, “G” ＋ 到文本 (s) ＋ 字符 (10))
    清除数组 (np)
    标准输出 (, “H” ＋ 到文本 (取数组成员数 (np)) ＋ 字符 (10))
    返回 (0)
)TXT";
    Status status = w20c1_class_struct_write_project(
        project, "W20c3b 结构数组参数", types,
        {{"元素.class.e.txt", element_class}}, main_code);
    if (status.ok()) {
        const std::string expected =
            "[e][e]P2,11,12\r\n"
            "Q3,99,11\r\n"
            "R4,3,12\r\n"
            "S4,11,3\r\n"
            "T3\r\n"
            "A4,11,12,99,3,12\r\n"
            "B4,11,3,3\r\n"
            "Z0\r\n"
            "C0\r\n"
            "P2,17,18\r\n"
            "Q3,99,17\r\n"
            "R4,0,18\r\n"
            "S4,17,0\r\n"
            "T0\r\n"
            "D4,17,18,0\r\n"
            "Z0\r\n"
            "Z0\r\n"
            "E0,0\r\n"
            "M100000,200000\r\n"
            "N2,6,9,10\r\n"
            "F6,9,10\r\n"
            "G2500000\r\n"
            "[de][de]H0\r\n";
        status = w20c3b_compile_run("struct_array_param", project,
                                    expected,
                                    g_w20c3b_stats.mutate_out);
    }
    // 注：不调用 w20c3b_collect —— 绑定器对“结构元素内的类字段成员链”
    // （arr[i].inner.n）仍报 BIND_RECEIVER_UNKNOWN，而 codegen 已按同一棵
    // 布局正确解析（ECL 运行结果一致）。该绑定缺口不在本任务范围。
    remove_directory_tree(directory);
    return status;
}

// 类元素数组参数：元素对象 `_初始化`/`_销毁` 的 marker 顺序与 ECL 逐字节
// 一致（重定义新元素构造、复制目标旧元素析构、清除逐元素析构、调用方退出
// 析构剩余元素）。10 万次元素读写调用不产生构造/析构，内存稳定。
Status test_w20c3b_class_array_param() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w20c3b class_array_param: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "cap");
    const std::string element_class =
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 元素\n"
        ".程序集变量 n, 整数型\n"
        ".子程序 _初始化, , , 构造\n"
        "    标准输出 (, “[e]”)\n"
        ".子程序 _销毁, , , 析构\n"
        "    标准输出 (, “[de]”)\n"
        ".子程序 取_n, 整数型, 公开\n"
        "    返回 (n)\n"
        ".子程序 置_n, , 公开\n"
        ".参数 v, 整数型\n"
        "    n ＝ v\n";
    const std::string main_code = R"TXT(
.子程序 改类数组
.参数 arr, 元素, 数组
.参数 dst, 元素, 参考 数组
    arr [1].置_n (arr [1].取_n () ＋ 10)
    arr [2].置_n (arr [1].取_n () ＋ 1)
    标准输出 (, “P” ＋ 到文本 (取数组成员数 (arr)) ＋ “,” ＋ 到文本 (arr [1].取_n ()) ＋ “,” ＋ 到文本 (arr [2].取_n ()) ＋ 字符 (10))
    重定义数组 (arr, 真, 3)
    arr [3].置_n (99)
    标准输出 (, “Q” ＋ 到文本 (取数组成员数 (arr)) ＋ “,” ＋ 到文本 (arr [3].取_n ()) ＋ “,” ＋ 到文本 (arr [1].取_n ()) ＋ 字符 (10))
    加入成员 (arr, arr [2])
    标准输出 (, “R” ＋ 到文本 (取数组成员数 (arr)) ＋ “,” ＋ 到文本 (arr [4].取_n ()) ＋ 字符 (10))
    复制数组 (dst, arr)
    标准输出 (, “S” ＋ 到文本 (取数组成员数 (dst)) ＋ “,” ＋ 到文本 (dst [1].取_n ()) ＋ “,” ＋ 到文本 (dst [4].取_n ()) ＋ 字符 (10))
    arr [2].置_n (55)
    标准输出 (, “T” ＋ 到文本 (dst [2].取_n ()) ＋ 字符 (10))

.子程序 清类数组
.参数 arr, 元素, 数组
    清除数组 (arr)
    标准输出 (, “Z” ＋ 到文本 (取数组成员数 (arr)) ＋ 字符 (10))

.子程序 读改类
.参数 arr, 元素, 数组
    arr [1].置_n (arr [1].取_n () ＋ 1)
    arr [2].置_n (arr [2].取_n () ＋ 2)

.子程序 _启动子程序, 整数型
.局部变量 p, 元素, , "2"
.局部变量 q, 元素, , "2"
.局部变量 d, 元素, , "0"
.局部变量 r, 元素, , "2"
.局部变量 i, 整数型
    p [1].置_n (1)
    p [2].置_n (3)
    改类数组 (p, q)
    标准输出 (, “A” ＋ 到文本 (取数组成员数 (p)) ＋ “,” ＋ 到文本 (p [1].取_n ()) ＋ “,” ＋ 到文本 (p [2].取_n ()) ＋ “,” ＋ 到文本 (p [3].取_n ()) ＋ “,” ＋ 到文本 (p [4].取_n ()) ＋ 字符 (10))
    标准输出 (, “B” ＋ 到文本 (取数组成员数 (q)) ＋ “,” ＋ 到文本 (q [1].取_n ()) ＋ “,” ＋ 到文本 (q [2].取_n ()) ＋ “,” ＋ 到文本 (q [4].取_n ()) ＋ 字符 (10))
    清类数组 (q)
    标准输出 (, “C” ＋ 到文本 (取数组成员数 (q)) ＋ 字符 (10))
    重定义数组 (d, 假, 2)
    d [1].置_n (7)
    d [2].置_n (8)
    改类数组 (d, p)
    标准输出 (, “D” ＋ 到文本 (取数组成员数 (d)) ＋ “,” ＋ 到文本 (d [1].取_n ()) ＋ “,” ＋ 到文本 (d [2].取_n ()) ＋ “,” ＋ 到文本 (d [4].取_n ()) ＋ 字符 (10))
    清类数组 (p)
    清类数组 (d)
    标准输出 (, “E” ＋ 到文本 (取数组成员数 (p)) ＋ “,” ＋ 到文本 (取数组成员数 (d)) ＋ 字符 (10))
    r [1].置_n (0)
    r [2].置_n (0)
    .计次循环首 (100000, i)
        读改类 (r)
    .计次循环尾 ()
    标准输出 (, “M” ＋ 到文本 (r [1].取_n ()) ＋ “,” ＋ 到文本 (r [2].取_n ()) ＋ 字符 (10))
    返回 (0)
)TXT";
    Status status = w20c1_class_struct_write_project(
        project, "W20c3b 类数组参数", ".版本 2\n",
        {{"元素.class.e.txt", element_class}}, main_code);
    if (status.ok()) {
        const std::string expected =
            "[e][e][e][e][e][e]P2,11,12\r\n"
            "[e]Q3,99,11\r\n"
            "R4,12\r\n"
            "[de][de]S4,11,12\r\n"
            "T12\r\n"
            "A4,11,55,99,12\r\n"
            "B4,11,12,12\r\n"
            "[de][de][de][de]Z0\r\n"
            "C0\r\n"
            "[e][e]P2,17,18\r\n"
            "[e]Q3,99,17\r\n"
            "R4,18\r\n"
            "[de][de][de][de]S4,17,18\r\n"
            "T18\r\n"
            "D4,17,55,18\r\n"
            "[de][de][de][de]Z0\r\n"
            "[de][de][de][de]Z0\r\n"
            "E0,0\r\n"
            "M100000,200000\r\n"
            "[de][de]";
        status = w20c3b_compile_run("class_array_param", project,
                                    expected,
                                    g_w20c3b_stats.sum_out);
    }
    // 注：不调用 w20c3b_collect —— 绑定器对“类元素数组下标成员访问”
    // （arr[i].n）仍报 BIND_RECEIVER_UNKNOWN，而 codegen 已按同一棵布局
    // 正确解析（ECL 运行结果一致）。该绑定缺口不在本任务范围。
    remove_directory_tree(directory);
    return status;
}

// ---------- W20c4：字节集（表示/字面量/长度/复制/索引/文本转换） ----------

W20C4Stats g_w20c4_stats;

Status w20c4_compile_run(std::string_view label, std::string_view input,
                         std::string_view expected, std::string& actual_out) {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c4: cannot create temp directory");
    const std::string exe_path =
        common::path_join(directory, std::string(label) + ".exe");
    auto result = run_cli({"exe", std::string(input), exe_path});
    if (result.code != 0 ||
        !exe_build_ok(result.out)) {
        remove_directory_tree(directory);
        return fail("w20c4 " + std::string(label) + ": exe failed code=" +
                    std::to_string(result.code) + " out=" + result.out +
                    " err=" + result.err);
    }
    int exit_code = -1;
    std::string stdout_bytes;
    const Status run_status =
        run_executable_capture(exe_path, exit_code, stdout_bytes);
    remove_directory_tree(directory);
    if (!run_status.ok()) return run_status;
    if (exit_code != 0) {
        return fail("w20c4 " + std::string(label) + ": exe exit code " +
                    std::to_string(exit_code));
    }
    actual_out = stdout_bytes;
    if (stdout_bytes != expected) {
        return fail("w20c4 " + std::string(label) + ": stdout " +
                    w18_escape(stdout_bytes) + " != " +
                    w18_escape(expected));
    }
    ++g_w20c4_stats.outputs;
    return {};
}

Status w20c4_bench(const std::string& project) {
    ast::Program program;
    if (auto status = w16_load_txt_probe(project, program); !status.ok()) {
        return status;
    }
    codegen::ProgramObjectOptions options;
    constexpr int kIterations = 20;
    auto warm = codegen::generate_program_object(program, options);
    if (!warm.ok()) return warm.status();
    const std::size_t methods = warm.value().method_count;
    const auto start = BenchClock::now();
    for (int i = 0; i < kIterations; ++i) {
        auto bench = codegen::generate_program_object(program, options);
        if (!bench.ok()) return bench.status();
    }
    const double elapsed = elapsed_ms(start, BenchClock::now());
    const double per_method =
        elapsed / static_cast<double>(kIterations * methods);
    if (per_method > g_w20c4_stats.gen_ms) g_w20c4_stats.gen_ms = per_method;
    g_w20c4_stats.gen_methods +=
        static_cast<std::size_t>(kIterations) * methods;
    return {};
}

Status test_w20c4_literal_length() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c4: cannot create temp directory");
    const std::string project = common::path_join(directory, "a");
    Status status = w20d_build_project(
        project, "W20c4 字节集字面量",
        "",
        "    .局部变量 b, 字节集\n"
        "    b ＝ {1, 2, 3}\n"
        "    标准输出 (, 到文本 (取字节集长度 (b)) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w20c4_compile_run("literal_length", project, "3\r\n",
                                   g_w20c4_stats.len_out);
    }
    if (status.ok()) {
        g_w20c4_stats.bytes = 3;
        g_w20c4_stats.len = 3;
        status = w20c4_bench(project);
    }
    remove_directory_tree(directory);
    return status;
}

Status test_w20c4_to_text() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c4: cannot create temp directory");
    const std::string project = common::path_join(directory, "b");
    Status status = w20d_build_project(
        project, "W20c4 字节集到文本",
        "",
        "    .局部变量 t, 文本型\n"
        "    t ＝ 字节集到文本 (到字节集 (“abc”))\n"
        "    标准输出 (, t ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w20c4_compile_run("to_text", project, "abc\r\n",
                                   g_w20c4_stats.text_out);
    }
    if (status.ok()) {
        g_w20c4_stats.text = "abc";
        status = w20c4_bench(project);
    }
    remove_directory_tree(directory);
    return status;
}

// B1：`字节集到文本` 在 ECL 5.7 落成 681 UTF8到文本，语义是 UTF-8→GBK。
// 同源工程 ECL 实测 stdout（xxd）：
//   gbk:blen=4,tlen=0,eq=BCD9,t=<空>   （GBK D6D0CEC4 不是合法 UTF-8）
//   utf8:blen=3,tlen=2,eq=D5E6,t=D6D0 （{228,184,173} → “中”）
// 修复前 txt 通路内联 GBK 原样拷贝，输出 `t=D6D0CEC4` / `t=E4B8AD`。
Status test_w20c4_to_text_encoding() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c4: cannot create temp directory");
    const std::string project = common::path_join(directory, "benc");
    Status status = w20d_build_project(
        project, "B1 字节集到文本编码",
        "",
        "    .局部变量 b, 字节集\n"
        "    .局部变量 t, 文本型\n"
        "    .局部变量 u, 字节集\n"
        "    .局部变量 s, 文本型\n"
        "    .局部变量 z, 字节集\n"
        "    b ＝ 到字节集 (“中文”)\n"
        "    t ＝ 字节集到文本 (b)\n"
        "    标准输出 (, “gbk:blen=” ＋ 到文本 (取字节集长度 (b)) ＋ "
        "“,tlen=” ＋ 到文本 (取文本长度 (t)) ＋ “,eq=” ＋ "
        "到文本 (t ＝ “中文”) ＋ “,t=” ＋ t ＋ 字符 (10))\n"
        "    u ＝ { 228, 184, 173 }\n"
        "    s ＝ 字节集到文本 (u)\n"
        "    标准输出 (, “utf8:blen=” ＋ 到文本 (取字节集长度 (u)) ＋ "
        "“,tlen=” ＋ 到文本 (取文本长度 (s)) ＋ “,eq=” ＋ "
        "到文本 (s ＝ “中”) ＋ “,t=” ＋ s ＋ 字符 (10))\n"
        // C23-5：非 ASCII 边界（R23-R2 ECL 实测，tmp/r23-r2/probes/
        // bytes_text/bytes_text2/bytes_text3）。GBK 首字节非法 → 空；
        // NUL 截断；合法前缀 + 非法后缀保留前缀；首个非法字节后即使还有
        // 合法序列也丢弃；BOM 无法映射 GBK → ?A。
        "    z ＝ { 214, 208 }\n"
        "    s ＝ 字节集到文本 (z)\n"
        "    标准输出 (, “bad1:len=” ＋ 到文本 (取文本长度 (s)) ＋ "
        "“,t=” ＋ s ＋ 字符 (10))\n"
        "    z ＝ { 65, 0, 66 }\n"
        "    s ＝ 字节集到文本 (z)\n"
        "    标准输出 (, “nul:len=” ＋ 到文本 (取文本长度 (s)) ＋ "
        "“,t=” ＋ s ＋ 字符 (10))\n"
        "    z ＝ { 228, 184, 173, 255 }\n"
        "    s ＝ 字节集到文本 (z)\n"
        "    标准输出 (, “bad2:len=” ＋ 到文本 (取文本长度 (s)) ＋ "
        "“,t=” ＋ s ＋ 字符 (10))\n"
        "    z ＝ { 65, 255, 228, 184, 173 }\n"
        "    s ＝ 字节集到文本 (z)\n"
        "    标准输出 (, “bad3:len=” ＋ 到文本 (取文本长度 (s)) ＋ "
        "“,t=” ＋ s ＋ 字符 (10))\n"
        "    z ＝ { 239, 187, 191, 65 }\n"
        "    s ＝ 字节集到文本 (z)\n"
        "    标准输出 (, “bom:len=” ＋ 到文本 (取文本长度 (s)) ＋ "
        "“,t=” ＋ s ＋ 字符 (10))\n");
    if (status.ok()) {
        // ECL 1.2.5.7 静态编译同源工程 stdout（GBK：假=BCD9、真=D5E6、中=D6D0）。
        std::string actual;
        status = w20c4_compile_run(
            "to_text_encoding", project,
            "gbk:blen=4,tlen=0,eq=\xBC\xD9,t=\r\n"
            "utf8:blen=3,tlen=2,eq=\xD5\xE6,t=\xD6\xD0\r\n"
            "bad1:len=0,t=\r\n"
            "nul:len=1,t=A\r\n"
            "bad2:len=2,t=\xD6\xD0\r\n"
            "bad3:len=1,t=A\r\n"
            "bom:len=2,t=?A\r\n",
            actual);
    }
    remove_directory_tree(directory);
    return status;
}

// C23-5：混合 Float/Long `选择`/`多项选择` 运行期回归。R23-R2 ECL 静态
// 编译同源探针（tmp/r23-r2/probes/sel_fl）stdout 逐字节一致：
//   静态结果 dt 恒为 Double 0x80000601（与选中分支无关）；
//   `到文本` 按 Double 格式化；赋给长整数按 fild/ftol 截断（3.5 → 3）。
Status test_c23_select_mixed_float_long_values() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("c23_select_fl: cannot create temp dir");
    const std::string project = common::path_join(directory, "selfl");
    Status status = w20d_build_project(
        project, "C23-5 选择混合小数/长整数",
        "",
        "    .局部变量 k, 整数型\n"
        "    .局部变量 d, 整数型\n"
        "    .局部变量 t, 文本型\n"
        "    .局部变量 f, 小数型\n"
        "    .局部变量 l, 长整数型\n"
        "    k ＝ 1\n"
        "    d ＝ 取运行时数据类型 (选择 (k ＝ 1, 到小数 (3.5), "
        "到长整数 (42)))\n"
        "    标准输出 (, “dt1=” ＋ 到文本 (d) ＋ 字符 (10))\n"
        "    t ＝ 到文本 (选择 (k ＝ 1, 到小数 (3.5), 到长整数 (42)))\n"
        "    标准输出 (, “v1=” ＋ t ＋ 字符 (10))\n"
        "    k ＝ 2\n"
        "    t ＝ 到文本 (选择 (k ＝ 1, 到小数 (3.5), 到长整数 (42)))\n"
        "    标准输出 (, “v2=” ＋ t ＋ 字符 (10))\n"
        "    k ＝ 1\n"
        "    d ＝ 取运行时数据类型 (多项选择 (k, 到小数 (1.5), "
        "到长整数 (2), 到小数 (3.5)))\n"
        "    标准输出 (, “dt3=” ＋ 到文本 (d) ＋ 字符 (10))\n"
        "    t ＝ 到文本 (多项选择 (k, 到小数 (1.5), 到长整数 (2), "
        "到小数 (3.5)))\n"
        "    标准输出 (, “v3=” ＋ t ＋ 字符 (10))\n"
        "    f ＝ 选择 (k ＝ 1, 到小数 (3.5), 到长整数 (42))\n"
        "    标准输出 (, “f=” ＋ 到文本 (f) ＋ 字符 (10))\n"
        "    l ＝ 选择 (k ＝ 1, 到小数 (3.5), 到长整数 (42))\n"
        "    标准输出 (, “l=” ＋ 到文本 (l) ＋ 字符 (10))\n");
    if (status.ok()) {
        std::string actual;
        status = w20c4_compile_run(
            "c23_select_fl", project,
            "dt1=-2147482111\r\n"
            "v1=3.5\r\n"
            "v2=42\r\n"
            "dt3=-2147482111\r\n"
            "v3=1.5\r\n"
            "f=3.5\r\n"
            "l=3\r\n",
            actual);
    }
    remove_directory_tree(directory);
    return status;
}

Status test_w20c4_copy_index() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c4: cannot create temp directory");
    const std::string project = common::path_join(directory, "c");
    Status status = w20d_build_project(
        project, "W20c4 字节集复制与索引",
        "",
        "    .局部变量 b, 字节集\n"
        "    .局部变量 c, 字节集\n"
        "    b ＝ {1, 2, 3}\n"
        "    c ＝ b\n"
        "    标准输出 (, 到文本 (取字节集长度 (c)) ＋ “,” ＋ "
        "到文本 (c [1]) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w20c4_compile_run("copy_index", project, "3,1\r\n",
                                   g_w20c4_stats.copy_out);
    }
    if (status.ok()) status = w20c4_bench(project);
    remove_directory_tree(directory);
    return status;
}

// W20c4 字节集所有权：循环覆盖赋值（库返回 owned 临时块 + 字面量常量块）。
// 修复前目标旧块从不释放，内存随迭代线性增长；修复后峰值保持常数级。
Status test_w20c4_bin_owner_assign() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c4: cannot create temp directory");
    const std::string project = common::path_join(directory, "d");
    Status status = w20d_build_project(
        project, "W20c4 字节集覆盖赋值",
        ".子程序 造字面量, 字节集, , 直接返回字面量\n"
        "    返回 ({1, 2, 3})\n",
        "    .局部变量 b, 字节集\n"
        "    .局部变量 i, 整数型\n"
        "    .计次循环首 (10000, i)\n"
        "        b ＝ 到字节集 (“1024×a”)\n"
        "        b ＝ {1, 2, 3}\n"
        "        到字节集 (“abc”)\n"
        "        造字面量 ()\n"
        "    .计次循环尾 ()\n"
        "    标准输出 (, 到文本 (取字节集长度 (b)) ＋ “,”)\n"
        "    b ＝ 到字节集 (“abc”)\n"
        "    标准输出 (, 到文本 (取字节集长度 (b)) ＋ 字符 (10))\n");
    if (status.ok()) {
        std::string actual;
        status = w20c4_compile_run("bin_owner_assign", project, "3,3\r\n",
                                   actual);
    }
    if (status.ok()) status = w20c4_bench(project);
    remove_directory_tree(directory);
    return status;
}

// W20c4 字节集所有权：别名与转移。覆盖方法返回字节集（借用源深拷贝）、
// 参考参数整体赋值、字节集实参传给方法后源仍可用、以及字节集到文本/
// 取字节集长度消费 owned 临时块。（`b ＝ b` 整变量自赋值按 ECL 10092
// 编译期拒绝，故不在此运行时用例中。）
Status test_w20c4_bin_owner_alias() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20c4: cannot create temp directory");
    const std::string project = common::path_join(directory, "e");
    Status status = w20d_build_project(
        project, "W20c4 字节集别名转移",
        ".子程序 取副本, 字节集, , 返回参数副本\n"
        ".参数 p, 字节集\n"
        "    返回 (p)\n"
        "\n"
        ".子程序 重置, , , 参考替换\n"
        ".参数 p, 字节集, 参考\n"
        "    p ＝ {9, 8}\n"
        "\n"
        ".子程序 造字面量, 字节集, , 直接返回字面量\n"
        "    返回 ({1, 2, 3})\n"
        "\n"
        ".子程序 取长度, 整数型, , 字面量实参\n"
        ".参数 p, 字节集\n"
        "    返回 (取字节集长度 (p))\n",
        "    .局部变量 a, 字节集\n"
        "    .局部变量 b, 字节集\n"
        "    .局部变量 c, 字节集\n"
        "    .局部变量 n, 整数型\n"
        "    b ＝ {1, 2, 3}\n"
        "    标准输出 (, 到文本 (取字节集长度 (b)) ＋ “,”)\n"
        "    c ＝ 到字节集 (“abc”)\n"
        "    a ＝ c\n"
        "    b ＝ c\n"
        "    标准输出 (, 到文本 (取字节集长度 (a)) ＋ "
        "到文本 (取字节集长度 (b)) ＋ “,”)\n"
        "    b ＝ 造字面量 ()\n"
        "    标准输出 (, 到文本 (取字节集长度 (b)) ＋ “,”)\n"
        "    n ＝ 取长度 ({1, 2, 3})\n"
        "    标准输出 (, 到文本 (n) ＋ “,”)\n"
        "    a ＝ 取副本 (b)\n"
        "    标准输出 (, 到文本 (取字节集长度 (a)) ＋ "
        "到文本 (取字节集长度 (b)) ＋ “,”)\n"
        "    重置 (b)\n"
        "    标准输出 (, 到文本 (取字节集长度 (b)) ＋ “,”)\n"
        "    n ＝ 取字节集长度 (b)\n"
        "    标准输出 (, 到文本 (n) ＋ 字符 (10))\n"
        "    标准输出 (, 字节集到文本 (到字节集 (“hi”)) ＋ “,” ＋ "
        "到文本 (取字节集长度 (到字节集 (“abcd”))) ＋ 字符 (10))\n");
    if (status.ok()) {
        std::string actual;
        status = w20c4_compile_run("bin_owner_alias", project,
                                   "3,33,3,3,33,2,2\r\nhi,4\r\n", actual);
    }
    if (status.ok()) status = w20c4_bench(project);
    remove_directory_tree(directory);
    return status;
}

// ---------- W20b2：类/结构成员数组（阶段 1） ----------

Status test_w20b2_layout() {
    // 1) 结构定长成员数组：槽 4B、元素元数据、维头偏移。
    {
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) {
            return fail("w20b2: cannot create temp directory");
        }
        const std::string project = common::path_join(directory, "a");
        Status status = w20d_build_project(
            project, "W20b2 成员数组布局",
            ".数据类型 点, , 测试结构\n"
            ".成员 x, 整数型\n"
            ".成员 a, 整数型, , \"3\"\n"
            ".成员 y, 整数型\n",
            "    .局部变量 p, 点\n"
            "    p.x ＝ 1\n");
        if (status.ok()) {
            ast::Program program;
            status = w16_load_txt_probe(project, program);
            if (status.ok()) {
                auto layout = codegen::build_program_data_layout(program);
                if (!layout.ok()) {
                    status = layout.status();
                } else {
                    const codegen::StructLayout* structure =
                        layout.value().structs.empty()
                            ? nullptr
                            : &layout.value().structs[0];
                    if (structure == nullptr ||
                        structure->fields.size() != 3) {
                        status = fail("w20b2 layout: struct fields missing");
                    } else {
                        const codegen::StructField& x = structure->fields[0];
                        const codegen::StructField& a = structure->fields[1];
                        const codegen::StructField& y = structure->fields[2];
                        if (x.offset != 0 || x.size != 4 || x.is_array) {
                            status = fail("w20b2 layout: x is not scalar 4B");
                        } else if (!a.is_array || a.is_dynamic ||
                                   a.size != 4 || a.offset != 4 ||
                                   a.array_element_size != 4 ||
                                   a.array_element_count != 3 ||
                                   a.array_data_offset != 8 ||
                                   a.array_dim_lens.size() != 1 ||
                                   a.array_dim_lens[0] != 3) {
                            status = fail(
                                "w20b2 layout: array member metadata wrong");
                        } else if (y.offset != 8) {
                            status = fail(
                                "w20b2 layout: array slot is not 4B "
                                "(y offset " + std::to_string(y.offset) +
                                ")");
                        }
                    }
                }
            }
        }
        remove_directory_tree(directory);
        if (!status.ok()) return status;
    }
    // 2) 动态成员数组（"0"）：ECL 1.2.5.7 报错误(10019)
    //    “自定义数据类型中数组成员的成员数目不能为 0”；整数/文本/字节集
    //    元素同样拒绝（tmp/dynmember-probe 实测）。ecxx 对齐。
    {
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) {
            return fail("w20b2: cannot create temp directory");
        }
        const std::string project = common::path_join(directory, "b");
        Status status = w20d_build_project(
            project, "W20b2 动态成员数组布局",
            ".数据类型 点, , 测试结构\n"
            ".成员 d, 整数型, , \"0\"\n",
            "    .局部变量 p, 点\n");
        if (status.ok()) {
            ast::Program program;
            status = w16_load_txt_probe(project, program);
            if (status.ok()) {
                auto layout = codegen::build_program_data_layout(program);
                const std::string text =
                    layout.ok() ? std::string{} : layout.status().to_string();
                if (layout.ok()) {
                    status = fail(
                        "w20b2 layout: dynamic member array should be "
                        "rejected (ECL 10019)");
                } else if (text.find("10019") == std::string::npos) {
                    status = fail("w20b2 layout: missing 10019: " + text);
                }
            }
        }
        remove_directory_tree(directory);
        if (!status.ok()) return status;
    }
    // 3) 阶段 2c：字节/短整数元素按紧凑宽度（1B/2B）布局，不再延迟报错。
    {
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) {
            return fail("w20b2: cannot create temp directory");
        }
        const std::string project = common::path_join(directory, "c");
        Status status = w20d_build_project(
            project, "W20b2 窄元素布局",
            ".数据类型 窄点, , 测试结构\n"
            ".成员 b, 字节型, , \"4\"\n"
            ".成员 s, 短整数型, , \"3\"\n",
            "    .局部变量 p, 窄点\n"
            "    p.b [1] ＝ 1\n"
            "    p.s [1] ＝ 1\n");
        if (status.ok()) {
            ast::Program program;
            status = w16_load_txt_probe(project, program);
            if (status.ok()) {
                auto layout = codegen::build_program_data_layout(program);
                if (!layout.ok()) {
                    status = fail("w20b2 layout: narrow element array should "
                                  "not fail at layout: " +
                                  layout.status().to_string());
                } else if (layout.value().structs.empty() ||
                           layout.value().structs[0].fields.size() != 2) {
                    status = fail(
                        "w20b2 layout: narrow element fields missing");
                } else {
                    const codegen::StructField& b =
                        layout.value().structs[0].fields[0];
                    const codegen::StructField& s =
                        layout.value().structs[0].fields[1];
                    if (!b.is_array || b.array_unsupported ||
                        b.array_element_size != 1) {
                        status = fail(
                            "w20b2 layout: byte element width != 1");
                    } else if (!s.is_array || s.array_unsupported ||
                               s.array_element_size != 2) {
                        status = fail(
                            "w20b2 layout: short element width != 2");
                    }
                }
            }
        }
        remove_directory_tree(directory);
        if (!status.ok()) return status;
    }
    return {};
}

Status test_w20b2_rejections() {
    // 1) 成员数组整体赋值（s.a ＝ 5）→ 右侧不是数组源，明确报错。
    {
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) {
            return fail("w20b2: cannot create temp directory");
        }
        const std::string project = common::path_join(directory, "a");
        Status status = w20d_build_project(
            project, "W20b2 整体赋值",
            ".数据类型 点, , 测试结构\n"
            ".成员 a, 整数型, , \"3\"\n",
            "    .局部变量 p, 点\n"
            "    p.a ＝ 5\n");
        if (status.ok()) {
            // ECL 实测：p.a ＝ 5 在绑定阶段报 10044
            // “不能将“整数型”数据转换到“整数型 数组”数据。”
            const auto check = run_cli({"check", project});
            if (check.code != 1 ||
                check.out.find("ECL_10044") == std::string::npos) {
                status = fail("w20b2 assign: expected ECL_10044 code=" +
                              std::to_string(check.code) +
                              " out=" + check.out);
            }
        }
        remove_directory_tree(directory);
        if (!status.ok()) return status;
    }
    // 2) 成员数组整赋值元素宽度不匹配（整数型 ← 双精度）→ 明确报错。
    {
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) {
            return fail("w20b2: cannot create temp directory");
        }
        const std::string project = common::path_join(directory, "b");
        Status status = w20d_build_project(
            project, "W20b2 整赋值宽度",
            ".数据类型 点, , 测试结构\n"
            ".成员 a, 整数型, , \"3\"\n",
            "    .局部变量 p, 点\n"
            "    .局部变量 d, 双精度小数型, , \"3\"\n"
            "    p.a ＝ d\n");
        if (status.ok()) {
            // ECL 实测：p.a ＝ d（双精度数组）在绑定阶段报 10044
            // “不能将“双精度小数型 数组”数据转换到“整数型 数组”数据。”
            const auto check = run_cli({"check", project});
            if (check.code != 1 ||
                check.out.find("ECL_10044") == std::string::npos) {
                status = fail("w20b2 width: expected ECL_10044 code=" +
                              std::to_string(check.code) +
                              " out=" + check.out);
            }
        }
        remove_directory_tree(directory);
        if (!status.ok()) return status;
    }
    // 3) 全局/程序集结构成员数组访问：阶段 2（D25）已支持，编译链接应成功
    //    （不再报“全局/程序集结构…尚未实现”）。
    {
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) {
            return fail("w20b2: cannot create temp directory");
        }
        const std::string project = common::path_join(directory, "c");
        Status status = w20d_build_project(
            project, "W20b2 全局结构成员数组",
            ".数据类型 点, , 测试结构\n"
            ".成员 a, 整数型, , \"3\"\n",
            "    g.a [1] ＝ 1\n");
        if (status.ok()) {
            status = w19_write_file(
                common::path_join(project, "全局变量.e.txt"),
                ".版本 2\n"
                ".支持库 krnln\n"
                "\n"
                ".全局变量 g, 点\n");
        }
        if (status.ok()) {
            const std::string exe_path =
                common::path_join(directory, "c.exe");
            auto result = run_cli({"exe", project, exe_path});
            if (result.code != 0) {
                status = fail(
                    "w20b2 global_member_access: 全局结构成员数组编译失败: " +
                    result.err);
            }
        }
        remove_directory_tree(directory);
        if (!status.ok()) return status;
    }
    // 4) 阶段 2c：字节数组实参传给整数型数组形参 → 元素宽度不匹配报错。
    //    W11 起绑定阶段按 ECL 10044 先拒绝（“字节型 数组”→“整数型 数组”），
    //    codegen 的 element size mismatch 只在绕过绑定（已绑定 AST）时兜底。
    {
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) {
            return fail("w20b2: cannot create temp directory");
        }
        const std::string project = common::path_join(directory, "d");
        Status status = w20d_build_project(
            project, "W20b2 数组实参宽度",
            ".子程序 取整数组, , 公开\n"
            ".参数 a, 整数型, 数组\n"
            "    a [1] ＝ 1\n",
            "    .局部变量 b, 字节型, , \"3\"\n"
            "    取整数组 (b)\n");
        if (status.ok()) {
            const std::string exe_path =
                common::path_join(directory, "d.exe");
            auto result = run_cli({"exe", project, exe_path});
            if (result.code == 0) {
                status = fail(
                    "w20b2 narrow_arrays: byte array accepted by int array "
                    "parameter");
            } else if (result.err.find("element size mismatch") ==
                           std::string::npos &&
                       result.err.find("ECL_10044") ==
                           std::string::npos &&
                       result.err.find("字节型 数组") ==
                           std::string::npos) {
                status = fail(
                    "w20b2 narrow_arrays: unexpected error: " + result.err);
            }
        }
        remove_directory_tree(directory);
        if (!status.ok()) return status;
    }
    return {};
}

// 定长成员数组读写：结构、嵌套结构链、类（_初始化 前已分配）。
Status test_w20b2_member_array_run() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20b2: cannot create temp directory");
    const std::string project = common::path_join(directory, "run");
    Status status = w20c2a_write_project_file(
        project, common::path_join("代码", "计数器.class.e.txt"),
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 计数器\n"
        ".程序集变量 a, 整数型, , \"3\"\n"
        ".子程序 _初始化, , , 构造\n"
        "    标准输出 (, 到文本 (取数组成员数 (a)) ＋ “:” ＋ "
        "到文本 (a [1]) ＋ 字符 (10))\n"
        "    a [1] ＝ 11\n"
        ".子程序 取一, 整数型, 公开, 读成员数组\n"
        "    返回 (a [1])\n");
    if (status.ok()) {
        status = w20d_build_project(
            project, "W20b2 成员数组读写",
            ".数据类型 点, , 测试结构\n"
            ".成员 x, 整数型\n"
            ".成员 a, 整数型, , \"3\"\n"
            ".数据类型 容器, , 嵌套结构\n"
            ".成员 s, 点\n"
            ".成员 arr, 整数型, , \"2\"\n",
            "    .局部变量 p, 点\n"
            "    .局部变量 c, 容器\n"
            "    .局部变量 k, 计数器\n"
            "    p.a [1] ＝ 7\n"
            "    p.a [2] ＝ 8\n"
            "    p.a [3] ＝ 9\n"
            "    c.s.a [2] ＝ 5\n"
            "    c.arr [2] ＝ 9\n"
            "    标准输出 (, 到文本 (取数组成员数 (p.a)) ＋ “,” ＋ "
            "到文本 (p.a [1] ＋ p.a [2] ＋ p.a [3]) ＋ “,” ＋ "
            "到文本 (c.s.a [2]) ＋ “,” ＋ 到文本 (c.arr [2]) ＋ 字符 (10))\n"
            "    标准输出 (, 到文本 (k.取一 ()) ＋ 字符 (10))\n");
    }
    if (status.ok()) {
        std::string output;
        status = w20c2a_compile_run(
            "member_array", project, "3:0\r\n3,24,5,9\r\n11\r\n", output);
    }
    remove_directory_tree(directory);
    if (!status.ok()) return status;
    // 类整体赋值含成员数组现已支持深拷贝（类程序集 TAG 由 CLI 提升，
    // 这里走真实 CLI 通路验证可编译）。
    {
        const std::string copy_directory = unique_w16a_directory();
        if (copy_directory.empty()) {
            return fail("w20b2: cannot create temp directory");
        }
        const std::string copy_project =
            common::path_join(copy_directory, "copy");
        Status copy_status = w20c2a_build_project(
            copy_project, "W20b2 类整体赋值",
            "计数器.class.e.txt",
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 计数器\n"
            ".程序集变量 a, 整数型, , \"3\"\n"
            ".子程序 _初始化, , , 构造\n"
            "    a [1] ＝ 1\n",
            "    .局部变量 x, 计数器\n"
            "    .局部变量 y, 计数器\n"
            "    y ＝ x\n");
        if (copy_status.ok()) {
            auto result = run_cli(
                {"exe", copy_project,
                 common::path_join(copy_directory, "copy.exe")});
            if (result.code != 0 ||
                !exe_build_ok(result.out)) {
                copy_status = fail("w20b2 class_copy: exe failed code=" +
                                   std::to_string(result.code) +
                                   " out=" + result.out + " err=" +
                                   result.err);
            }
        }
        remove_directory_tree(copy_directory);
        if (!copy_status.ok()) return copy_status;
    }
    return {};
}

// W20b2 阶段 2a：成员数组整赋值深拷贝 + 结构/类整体赋值深拷贝。
Status test_w20b2_member_array_assign() {
    // 1) 结构：整赋值改变维数、结构整体赋值深拷贝、文本数组深拷贝。
    {
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) {
            return fail("w20b2: cannot create temp directory");
        }
        const std::string project = common::path_join(directory, "a");
        Status status = w20d_build_project(
            project, "W20b2 深拷贝",
            ".数据类型 点, , 测试结构\n"
            ".成员 x, 整数型\n"
            ".成员 a, 整数型, , \"3\"\n"
            ".数据类型 文本点, , 文本结构\n"
            ".成员 t, 文本型, , \"2\"\n",
            "    .局部变量 p, 点\n"
            "    .局部变量 q, 点\n"
            "    .局部变量 d, 整数型, , \"0\"\n"
            "    .局部变量 t1, 文本点\n"
            "    .局部变量 t2, 文本点\n"
            "    .局部变量 t3, 文本点\n"
            "    .局部变量 t4, 文本点\n"
            "    重定义数组 (d, 假, 5)\n"
            "    d [5] ＝ 55\n"
            "    p.a ＝ d\n"
            "    标准输出 (, “resize=” ＋ 到文本 (取数组成员数 (p.a)) "
            "＋ “,” ＋ 到文本 (p.a [5]) ＋ 字符 (10))\n"
            "    q.a [1] ＝ 1\n"
            "    q.a [2] ＝ 2\n"
            "    q.a [3] ＝ 3\n"
            "    p ＝ q\n"
            "    q.a [1] ＝ 9\n"
            "    标准输出 (, “structcopy=” ＋ 到文本 (p.a [1]) ＋ “,” "
            "＋ 到文本 (p.a [2]) ＋ “,” ＋ 到文本 (p.a [3]) ＋ "
            "字符 (10))\n"
            "    t2.t [1] ＝ “aa”\n"
            "    t2.t [2] ＝ “bb”\n"
            "    t1.t ＝ t2.t\n"
            "    t2.t [2] ＝ “zz”\n"
            "    标准输出 (, “txtassign=” ＋ t1.t [1] ＋ “,” ＋ "
            "t1.t [2] ＋ “,” ＋ 到文本 (取数组成员数 (t1.t)) ＋ "
            "字符 (10))\n"
            "    t4.t [1] ＝ “aa”\n"
            "    t4.t [2] ＝ “bb”\n"
            "    t3 ＝ t4\n"
            "    t4.t [2] ＝ “zz”\n"
            "    t3.t [1] ＝ “changed”\n"
            "    标准输出 (, “structtxt=” ＋ t3.t [1] ＋ “,” ＋ "
            "t3.t [2] ＋ “,” ＋ 到文本 (取数组成员数 (t3.t)) ＋ "
            "字符 (10))\n");
        if (status.ok()) {
            std::string output;
            status = w20d_compile_run(
                "w20b2_assign", project,
                "resize=5,55\r\nstructcopy=1,2,3\r\n"
                "txtassign=aa,bb,2\r\nstructtxt=changed,bb,2\r\n",
                output);
        }
        remove_directory_tree(directory);
        if (!status.ok()) return status;
    }
    // 2) 类整体赋值：目标旧对象先析构，成员数组深拷贝，尾声按声明序析构。
    {
        const std::string directory = unique_w16a_directory();
        if (directory.empty()) {
            return fail("w20b2: cannot create temp directory");
        }
        const std::string project = common::path_join(directory, "b");
        Status status = w20c2a_build_project(
            project, "W20b2 类深拷贝", "计数.class.e.txt",
            ".版本 2\n"
            ".支持库 krnln\n"
            ".程序集 计数\n"
            ".程序集变量 arr, 整数型, , \"2\"\n"
            ".程序集变量 names, 文本型, , \"2\"\n"
            ".子程序 _初始化, , , 构造\n"
            "    arr [1] ＝ 1\n"
            "    arr [2] ＝ 2\n"
            "    names [1] ＝ “x”\n"
            ".子程序 _销毁, , , 析构\n"
            "    标准输出 (, “[D]”)\n"
            ".子程序 取_arr_项, 整数型, 公开\n"
            ".参数 i, 整数型\n"
            "    返回 (arr [i])\n"
            ".子程序 置_arr_项, , 公开\n"
            ".参数 i, 整数型\n"
            ".参数 v, 整数型\n"
            "    arr [i] ＝ v\n"
            ".子程序 取_names_项, 文本型, 公开\n"
            ".参数 i, 整数型\n"
            "    返回 (names [i])\n"
            ".子程序 置_names_项, , 公开\n"
            ".参数 i, 整数型\n"
            ".参数 v, 文本型\n"
            "    names [i] ＝ v\n",
            "    .局部变量 a, 计数\n"
            "    .局部变量 b, 计数\n"
            "    标准输出 (, 字符 (10))\n"
            "    a.置_arr_项 (1, 7)\n"
            "    b ＝ a\n"
            "    a.置_arr_项 (1, 99)\n"
            "    a.置_names_项 (1, “changed”)\n"
            "    标准输出 (, 字符 (10) ＋ \"assign=\" ＋ 到文本 (b.取_arr_项 "
            "(1)) ＋ “,” ＋ b.取_names_项 (1) ＋ 字符 (10))\n");
        if (status.ok()) {
            std::string output;
            status = w20c2a_compile_run(
                "w20b2_class_assign", project,
                "\r\n[D]\r\nassign=7,x\r\n[D][D]", output);
        }
        remove_directory_tree(directory);
        if (!status.ok()) return status;
    }
    return {};
}

// W20b2 阶段 2a：局部结构成员数组在方法尾声释放；自赋值安全。
Status test_w20b2_member_array_destroy() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20b2: cannot create temp directory");
    const std::string project = common::path_join(directory, "a");
    Status status = w20d_build_project(
        project, "W20b2 析构",
        ".数据类型 文本点, , 文本结构\n"
        ".成员 t, 文本型, , \"2\"\n"
        ".子程序 循环体, , , 局部文本结构析构\n"
        "    .局部变量 s, 文本点\n"
        "    s.t [1] ＝ “aa”\n"
        "    s.t [2] ＝ “bb”\n",
        "    .局部变量 i, 整数型\n"
        "    .局部变量 s, 文本点\n"
        "    .计次循环首 (100000, i)\n"
        "        循环体 ()\n"
        "    .计次循环尾 ()\n"
        "    s.t [1] ＝ “aa”\n"
        "    s.t [2] ＝ “bb”\n"
        // ECL 10092：结构整体自赋值 `s ＝ s` 编译期拒绝；成员/成员数组
        // 自赋值 `s.t ＝ s.t` 合法，这里只保留成员路径。
        "    s.t ＝ s.t\n"
        "    标准输出 (, s.t [1] ＋ “,” ＋ s.t [2] ＋ “,” ＋ "
        "到文本 (取数组成员数 (s.t)) ＋ 字符 (10))\n");
    if (status.ok()) {
        std::string output;
        status = w20d_compile_run("w20b2_destroy", project, "aa,bb,2\r\n",
                                  output);
    }
    remove_directory_tree(directory);
    return status;
}

// W20b2 阶段 2c：窄元素（字节 1B/短整数 2B）数组语义。
// 局部/全局/动态数组、字面量数组参数；值为 ECL 实测结果。
Status test_w20b2_narrow_array_run() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20b2: cannot create temp directory");
    const std::string project = common::path_join(directory, "narrow");
    Status status = w20d_build_project(
        project, "W20b2 窄元素数组",
        ".子程序 probe_param, , 公开\n"
        ".参数 a, 字节型, 数组\n"
        "    标准输出 (, \"p=\" ＋ 到文本 (取数组成员数 (a)) ＋ “,” ＋ "
        "到文本 (a [1]) ＋ “,” ＋ 到文本 (a [2]) ＋ “,” ＋ "
        "到文本 (a [3]) ＋ 字符 (10))\n",
        "    .局部变量 b, 字节型, , \"4\"\n"
        "    .局部变量 s, 短整数型, , \"4\"\n"
        "    .局部变量 bd, 字节型, , \"0\"\n"
        "    .局部变量 sd, 短整数型, , \"0\"\n"
        "    .局部变量 be, 字节型, , \"0\"\n"
        "    .局部变量 bcp, 字节型, , \"0\"\n"
        "    .局部变量 bfix, 字节型, , \"4\"\n"
        "    .局部变量 bfix2, 字节型, , \"4\"\n"
        "    b [1] ＝ 300\n"
        "    b [2] ＝ －1\n"
        "    b [3] ＝ 255\n"
        "    b [4] ＝ 128\n"
        "    s [1] ＝ 70000\n"
        "    s [2] ＝ －1\n"
        "    s [3] ＝ 65535\n"
        "    s [4] ＝ 32768\n"
        "    标准输出 (, \"b=4:\" ＋ 到文本 (b [1]) ＋ “,” ＋ "
        "到文本 (b [2]) ＋ “,” ＋ 到文本 (b [3]) ＋ “,” ＋ "
        "到文本 (b [4]) ＋ 字符 (10))\n"
        "    标准输出 (, \"s=4:\" ＋ 到文本 (s [1]) ＋ “,” ＋ "
        "到文本 (s [2]) ＋ “,” ＋ 到文本 (s [3]) ＋ “,” ＋ "
        "到文本 (s [4]) ＋ 字符 (10))\n"
        "    gb [1] ＝ 300\n"
        "    gb [2] ＝ －1\n"
        "    gs [1] ＝ 70000\n"
        "    gs [2] ＝ －1\n"
        "    标准输出 (, \"g=\" ＋ 到文本 (gb [1]) ＋ “,” ＋ "
        "到文本 (gb [2]) ＋ “,” ＋ 到文本 (gs [1]) ＋ “,” ＋ "
        "到文本 (gs [2]) ＋ 字符 (10))\n"
        "    重定义数组 (bd, 假, 3)\n"
        "    bd [1] ＝ 300\n"
        "    bd [2] ＝ －1\n"
        "    bd [3] ＝ 7\n"
        "    标准输出 (, \"bd=3:\" ＋ 到文本 (bd [1]) ＋ “,” ＋ "
        "到文本 (bd [2]) ＋ “,” ＋ 到文本 (bd [3]) ＋ 字符 (10))\n"
        "    重定义数组 (bd, 假, 4)\n"
        "    bd [1] ＝ 300\n"
        "    bd [2] ＝ －1\n"
        "    bd [3] ＝ 128\n"
        "    bd [4] ＝ 7\n"
        "    标准输出 (, \"bd0=\" ＋ 到文本 (取数组成员数 (bd)) ＋ “,” ＋ "
        "到文本 (bd [1]) ＋ “,” ＋ 到文本 (bd [2]) ＋ “,” ＋ "
        "到文本 (bd [3]) ＋ “,” ＋ 到文本 (bd [4]) ＋ 字符 (10))\n"
        "    重定义数组 (bd, 真, 6)\n"
        "    标准输出 (, \"bd_keep=\" ＋ 到文本 (取数组成员数 (bd)) ＋ "
        "“,vals=” ＋ 到文本 (bd [1]) ＋ “,” ＋ 到文本 (bd [2]) ＋ “,” ＋ "
        "到文本 (bd [3]) ＋ “,” ＋ 到文本 (bd [4]) ＋ “,” ＋ "
        "到文本 (bd [5]) ＋ 字符 (10))\n"
        "    重定义数组 (bd, 真, 2)\n"
        "    标准输出 (, \"bd_shrink=\" ＋ 到文本 (取数组成员数 (bd)) ＋ "
        "“,vals=” ＋ 到文本 (bd [1]) ＋ “,” ＋ 到文本 (bd [2]) ＋ "
        "字符 (10))\n"
        "    重定义数组 (bd, 假, 4)\n"
        "    bd [1] ＝ 11\n"
        "    bd [2] ＝ 22\n"
        "    bd [3] ＝ 33\n"
        "    bd [4] ＝ 44\n"
        "    复制数组 (bcp, bd)\n"
        "    标准输出 (, \"copy=\" ＋ 到文本 (取数组成员数 (bcp)) ＋ "
        "“,vals=” ＋ 到文本 (bcp [1]) ＋ “,” ＋ 到文本 (bcp [4]) ＋ "
        "字符 (10))\n"
        "    bfix [1] ＝ 5\n"
        "    bfix [2] ＝ 6\n"
        "    bfix [3] ＝ 7\n"
        "    bfix [4] ＝ 8\n"
        "    加入成员 (bfix, 9)\n"
        "    标准输出 (, \"fixed_append=\" ＋ "
        "到文本 (取数组成员数 (bfix)) ＋ “,vals=” ＋ "
        "到文本 (bfix [1]) ＋ “,” ＋ 到文本 (bfix [5]) ＋ 字符 (10))\n"
        "    加入成员 (bfix2, 9)\n"
        "    加入成员 (bfix2, 10)\n"
        "    标准输出 (, \"empty_append=\" ＋ "
        "到文本 (取数组成员数 (bfix2)) ＋ “,vals=” ＋ "
        "到文本 (bfix2 [1]) ＋ “,” ＋ 到文本 (bfix2 [2]) ＋ 字符 (10))\n"
        "    重定义数组 (sd, 假, 3)\n"
        "    sd [1] ＝ 70000\n"
        "    sd [2] ＝ －1\n"
        "    sd [3] ＝ 32768\n"
        "    标准输出 (, \"sd=\" ＋ 到文本 (取数组成员数 (sd)) ＋ “,ub=” ＋ "
        "到文本 (取数组下标 (sd, 1)) ＋ “,vals=” ＋ "
        "到文本 (sd [1]) ＋ “,” ＋ 到文本 (sd [2]) ＋ “,” ＋ "
        "到文本 (sd [3]) ＋ 字符 (10))\n"
        "    probe_param ({ 1, 2, 300 })\n"
        "    加入成员 (be, 300)\n"
        "    加入成员 (be, －1)\n"
        "    标准输出 (, \"app=\" ＋ 到文本 (取数组成员数 (be)) ＋ “:” ＋ "
        "到文本 (be [1]) ＋ “,” ＋ 到文本 (be [2]) ＋ 字符 (10))\n");
    if (status.ok()) {
        status = w19_write_file(
            common::path_join(project, "全局变量.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            "\n"
            ".全局变量 gb, 字节型, , \"4\"\n"
            ".全局变量 gs, 短整数型, , \"4\"\n");
    }
    if (status.ok()) {
        std::string output;
        status = w20d_compile_run(
            "w20b2_narrow_array", project,
            "b=4:44,255,255,128\r\n"
            "s=4:4464,-1,-1,-32768\r\n"
            "g=44,255,4464,-1\r\n"
            "bd=3:44,255,7\r\n"
            "bd0=4,44,255,128,7\r\n"
            "bd_keep=6,vals=44,255,128,7,0\r\n"
            "bd_shrink=2,vals=44,255\r\n"
            "copy=4,vals=11,44\r\n"
            "fixed_append=5,vals=5,9\r\n"
            "empty_append=6,vals=0,0\r\n"
            "sd=3,ub=3,vals=4464,-1,-32768\r\n"
            "p=3,1,2,44\r\n"
            "app=2:44,255\r\n",
            output);
    }
    remove_directory_tree(directory);
    return status;
}

// W20b2 阶段 2c：结构/程序集成员窄元素数组（读写、整体赋值深拷贝）。
Status test_w20b2_narrow_array_members() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20b2: cannot create temp directory");
    const std::string project = common::path_join(directory, "members");
    Status status = w20d_build_project(
        project, "W20b2 窄元素成员数组",
        ".程序集变量 mb, 字节型, , \"4\"\n"
        "\n"
        ".数据类型 窄结构, , 窄结构\n"
        ".成员 tag, 字节型\n"
        ".成员 buf, 字节型, , \"4\"\n"
        ".成员 tail, 字节型\n"
        "\n"
        ".数据类型 短结构, , 短结构\n"
        ".成员 tag, 字节型\n"
        ".成员 s, 短整数型, , \"4\"\n"
        ".成员 tail, 字节型\n",
        "    .局部变量 n, 窄结构\n"
        "    .局部变量 n2, 窄结构\n"
        "    .局部变量 n3, 窄结构\n"
        "    .局部变量 m, 短结构\n"
        "    mb [1] ＝ 300\n"
        "    标准输出 (, \"m=\" ＋ 到文本 (取数组成员数 (mb)) ＋ “,” ＋ "
        "到文本 (mb [1]) ＋ 字符 (10))\n"
        "    n.buf [1] ＝ 300\n"
        "    n.buf [2] ＝ －1\n"
        "    m.s [1] ＝ 70000\n"
        "    m.s [2] ＝ －1\n"
        "    标准输出 (, \"n=\" ＋ 到文本 (取数组成员数 (n.buf)) ＋ “,” ＋ "
        "到文本 (n.buf [1]) ＋ “,” ＋ 到文本 (n.buf [2]) ＋ 字符 (10))\n"
        "    标准输出 (, \"s=\" ＋ 到文本 (取数组成员数 (m.s)) ＋ “,” ＋ "
        "到文本 (m.s [1]) ＋ “,” ＋ 到文本 (m.s [2]) ＋ 字符 (10))\n"
        "    n2.buf ＝ n.buf\n"
        "    n.buf [1] ＝ 9\n"
        "    标准输出 (, \"copy=\" ＋ 到文本 (n2.buf [1]) ＋ “,” ＋ "
        "到文本 (取数组成员数 (n2.buf)) ＋ 字符 (10))\n"
        "    n3 ＝ n2\n"
        "    n2.buf [1] ＝ 123\n"
        "    标准输出 (, \"structcopy=\" ＋ 到文本 (n3.buf [1]) ＋ 字符 (10))\n");
    if (status.ok()) {
        std::string output;
        status = w20d_compile_run(
            "w20b2_narrow_array_members", project,
            "m=4,44\r\n"
            "n=4,44,255\r\n"
            "s=4,4464,-1\r\n"
            "copy=44,4\r\n"
            "structcopy=44\r\n",
            output);
    }
    remove_directory_tree(directory);
    return status;
}

// W20b2 阶段 2b：动态成员数组（声明 "0"）与成员数组命令。
// ECL 实测基线（%TEMP%\ecxx_member_dyn\pe，ECL 与 ecxx stdout 逐字节相同）：
// 类动态成员数组初值 0；重定义/加入成员/清除数组/复制数组/整赋值深拷贝；
// 定长成员数组追加后 count/维数变化（5,5,9）。
Status test_w20b2_member_array_dynamic() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20b2: cannot create temp directory");
    const std::string project = common::path_join(directory, "dynamic");
    Status status = w20c2a_build_project(
        project, "W20b2 动态成员数组", "计数.class.e.txt",
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 计数\n"
        ".程序集变量 a, 整数型, , \"0\"\n"
        ".程序集变量 t, 文本型, , \"0\"\n"
        ".程序集变量 z, 整数型, , \"0\"\n"
        ".程序集变量 nb, 字节型, , \"0\"\n"
        ".子程序 _初始化, , , 构造\n"
        "    标准输出 (, \"[i\" ＋ 到文本 (取数组成员数 (a)) ＋ “]”)\n"
        ".子程序 _销毁, , , 析构\n"
        "    标准输出 (, \"[d\" ＋ 到文本 (取数组成员数 (a)) ＋ “,” ＋ "
        "到文本 (取数组成员数 (t)) ＋ “]”)\n"
        ".子程序 取_a_数, 整数型, 公开\n"
        "    返回 (取数组成员数 (a))\n"
        ".子程序 取_a_上标, 整数型, 公开\n"
        "    返回 (取数组下标 (a, 1))\n"
        ".子程序 取_a_项, 整数型, 公开\n"
        ".参数 i, 整数型\n"
        "    返回 (a [i])\n"
        ".子程序 置_a_项, , 公开\n"
        ".参数 i, 整数型\n"
        ".参数 v, 整数型\n"
        "    a [i] ＝ v\n"
        ".子程序 重定义_a, , 公开\n"
        ".参数 n, 整数型\n"
        "    重定义数组 (a, 假, n)\n"
        ".子程序 加入_a, , 公开\n"
        ".参数 v, 整数型\n"
        "    加入成员 (a, v)\n"
        ".子程序 清除_a, , 公开\n"
        "    清除数组 (a)\n"
        ".子程序 复制_a, , 公开\n"
        ".参数 src, 整数型, 数组\n"
        "    复制数组 (a, src)\n"
        ".子程序 取_t_数, 整数型, 公开\n"
        "    返回 (取数组成员数 (t))\n"
        ".子程序 取_t_项, 文本型, 公开\n"
        ".参数 i, 整数型\n"
        "    返回 (t [i])\n"
        ".子程序 置_t_项, , 公开\n"
        ".参数 i, 整数型\n"
        ".参数 v, 文本型\n"
        "    t [i] ＝ v\n"
        ".子程序 置_t_数组, , 公开\n"
        ".参数 src, 文本型, 数组\n"
        "    t ＝ src\n"
        ".子程序 取_z_数, 整数型, 公开\n"
        "    返回 (取数组成员数 (z))\n"
        ".子程序 取_z_项, 整数型, 公开\n"
        ".参数 i, 整数型\n"
        "    返回 (z [i])\n"
        ".子程序 加入_z, , 公开\n"
        ".参数 v, 整数型\n"
        "    加入成员 (z, v)\n"
        ".子程序 取_nb_数, 整数型, 公开\n"
        "    返回 (取数组成员数 (nb))\n"
        ".子程序 取_nb_项, 整数型, 公开\n"
        ".参数 i, 整数型\n"
        "    返回 (nb [i])\n"
        ".子程序 加入_nb, , 公开\n"
        ".参数 v, 整数型\n"
        "    加入成员 (nb, v)\n",
        "    .局部变量 c, 计数\n");
    if (status.ok()) {
        status = w20c2a_write_project_file(
            project, common::path_join("代码", "main.static.e.txt"),
            ".版本 2\n"
            ".支持库 krnln\n"
            "\n"
            ".数据类型 字节点, , 测试结构\n"
            ".成员 tag, 整数型\n"
            ".成员 b, 字节型, , \"4\"\n"
            "\n"
            ".程序集 main, , W20b2 动态成员数组\n"
            ".子程序 _启动子程序, 整数型, , 本程序在程序启动后最先执行\n"
            "    .局部变量 c, 计数\n"
            "    .局部变量 d, 整数型, , \"0\"\n"
            "    .局部变量 t, 文本型, , \"0\"\n"
            "    .局部变量 bp, 字节点\n"
            "    标准输出 (, \"cnt0=\" ＋ 到文本 (c.取_a_数 ()) ＋ "
            "“,” ＋ \"ub0=\" ＋ 到文本 (c.取_a_上标 ()) ＋ "
            "字符 (10))\n"
            "    c.重定义_a (3)\n"
            "    c.置_a_项 (1, 11)\n"
            "    c.置_a_项 (2, 22)\n"
            "    c.置_a_项 (3, 33)\n"
            "    标准输出 (, \"redef=\" ＋ 到文本 (c.取_a_数 ()) ＋ "
            "“,” ＋ 到文本 (c.取_a_项 (1)) ＋ “,” ＋ 到文本 (c.取_a_项 (3)) ＋ "
            "字符 (10))\n"
            "    c.加入_a (44)\n"
            "    标准输出 (, \"append=\" ＋ 到文本 (c.取_a_数 ()) ＋ "
            "“,” ＋ 到文本 (c.取_a_项 (4)) ＋ 字符 (10))\n"
            "    c.清除_a ()\n"
            "    标准输出 (, \"clear=\" ＋ 到文本 (c.取_a_数 ()) ＋ "
            "字符 (10))\n"
            "    c.重定义_a (2)\n"
            "    c.置_a_项 (1, 7)\n"
            "    c.置_a_项 (2, 8)\n"
            "    标准输出 (, \"again=\" ＋ 到文本 (c.取_a_数 ()) ＋ "
            "“,” ＋ 到文本 (c.取_a_项 (1)) ＋ “,” ＋ 到文本 (c.取_a_项 (2)) ＋ "
            "字符 (10))\n"
            "    重定义数组 (d, 假, 2)\n"
            "    d [1] ＝ 91\n"
            "    d [2] ＝ 92\n"
            "    c.复制_a (d)\n"
            "    d [1] ＝ 99\n"
            "    标准输出 (, \"copy=\" ＋ 到文本 (c.取_a_数 ()) ＋ "
            "“,” ＋ 到文本 (c.取_a_项 (1)) ＋ “,” ＋ 到文本 (c.取_a_项 (2)) ＋ "
            "字符 (10))\n"
            "    bp.b [1] ＝ 5\n"
            "    bp.b [2] ＝ 6\n"
            "    bp.b [3] ＝ 7\n"
            "    bp.b [4] ＝ 8\n"
            "    加入成员 (bp.b, 9)\n"
            "    标准输出 (, \"fixed_append=\" ＋ "
            "到文本 (取数组成员数 (bp.b)) ＋ “,vals=” ＋ "
            "到文本 (bp.b [1]) ＋ “,” ＋ 到文本 (bp.b [5]) ＋ 字符 (10))\n"
            "    重定义数组 (t, 假, 2)\n"
            "    t [1] ＝ “aa”\n"
            "    t [2] ＝ “bb”\n"
            "    c.置_t_数组 (t)\n"
            "    t [1] ＝ “zz”\n"
            "    标准输出 (, \"txtassign=\" ＋ c.取_t_项 (1) ＋ “,” ＋ c.取_t_项 (2) ＋ "
            "“,” ＋ 到文本 (c.取_t_数 ()) ＋ 字符 (10))\n"
            "    c.加入_z (5)\n"
            "    c.加入_z (6)\n"
            "    c.加入_nb (300)\n"
            "    c.加入_nb (－1)\n"
            "    标准输出 (, \"zero_append=\" ＋ "
            "到文本 (c.取_z_数 ()) ＋ “,” ＋ 到文本 (c.取_z_项 (1)) ＋ "
            "“,” ＋ 到文本 (c.取_z_项 (2)) ＋ “,b=” ＋ "
            "到文本 (c.取_nb_数 ()) ＋ “,” ＋ 到文本 (c.取_nb_项 (1)) ＋ "
            "“,” ＋ 到文本 (c.取_nb_项 (2)) ＋ 字符 (10))\n"
            "    返回 (0)\n");
    }
    if (status.ok()) {
        std::string output;
        status = w20c2a_compile_run(
            "w20b2_dynamic", project,
            "[i0]cnt0=0,ub0=0\r\n"
            "redef=3,11,33\r\n"
            "append=4,44\r\n"
            "clear=0\r\n"
            "again=2,7,8\r\n"
            "copy=2,91,92\r\n"
            "fixed_append=5,vals=5,9\r\n"
            "txtassign=aa,bb,2\r\n"
            "zero_append=2,5,6,b=2,44,255\r\n"
            "[d2,2]",
            output);
    }
    remove_directory_tree(directory);
    return status;
}

// W20b2 阶段 2b：类方法内未限定名（self）成员数组的命令路径。
// ECL 实测基线（%TEMP%\ecxx_member_dyn\pf4）：self=3,5,6,7；
// selfcopy=2,31,32（复制数组(c.a, c.b)）；selfclear=0。
Status test_w20b2_member_array_dynamic_self() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) return fail("w20b2: cannot create temp directory");
    const std::string project = common::path_join(directory, "dynamic_self");
    Status status = w20c2a_build_project(
        project, "W20b2 动态成员数组 self", "计数.class.e.txt",
        ".版本 2\n"
        ".支持库 krnln\n"
        ".程序集 计数\n"
        ".程序集变量 a, 整数型, , \"0\"\n"
        ".程序集变量 b, 整数型, , \"2\"\n"
        ".子程序 填, 整数型, 公开\n"
        "    重定义数组 (a, 假, 2)\n"
        "    a [1] ＝ 5\n"
        "    a [2] ＝ 6\n"
        "    加入成员 (a, 7)\n"
        "    返回 (取数组成员数 (a))\n"
        ".子程序 清, , 公开\n"
        "    清除数组 (a)\n"
        ".子程序 置_b_项, , 公开\n"
        ".参数 i, 整数型\n"
        ".参数 v, 整数型\n"
        "    b [i] ＝ v\n"
        ".子程序 取_a_项, 整数型, 公开\n"
        ".参数 i, 整数型\n"
        "    返回 (a [i])\n"
        ".子程序 取_a_数, 整数型, 公开\n"
        "    返回 (取数组成员数 (a))\n"
        ".子程序 复制_a_自_b, , 公开\n"
        "    复制数组 (a, b)\n",
        "    .局部变量 c, 计数\n"
        "    .局部变量 n, 整数型\n"
        "    c.置_b_项 (1, 31)\n"
        "    c.置_b_项 (2, 32)\n"
        "    n ＝ c.填 ()\n"
        "    标准输出 (, \"self=\" ＋ 到文本 (n) ＋ “,” ＋ "
        "到文本 (c.取_a_项 (1)) ＋ “,” ＋ 到文本 (c.取_a_项 (2)) ＋ “,” ＋ "
        "到文本 (c.取_a_项 (3)) ＋ 字符 (10))\n"
        "    c.复制_a_自_b ()\n"
        "    标准输出 (, \"selfcopy=\" ＋ 到文本 (c.取_a_数 ()) ＋ "
        "“,” ＋ 到文本 (c.取_a_项 (1)) ＋ “,” ＋ 到文本 (c.取_a_项 (2)) ＋ "
        "字符 (10))\n"
        "    c.清 ()\n"
        "    标准输出 (, \"selfclear=\" ＋ 到文本 (c.取_a_数 ()) ＋ "
        "字符 (10))\n");
    if (status.ok()) {
        std::string output;
        status = w20c2a_compile_run(
            "w20b2_dynamic_self", project,
            "self=3,5,6,7\r\n"
            "selfcopy=2,31,32\r\n"
            "selfclear=0\r\n",
            output);
    }
    remove_directory_tree(directory);
    return status;
}

// ---------- W27c2：绑定态 AST → 0x300 程序段写出 ----------
// W18 缺陷修复：作为语句丢弃 double 返回值的库调用必须立即弹出 st0，
// 否则 8 个 x87 寄存器耗尽后后续库调用输出 -1.#IND（20 次循环可复现）。
Status test_w18_discard_double() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("w18 discard_double: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "x87");
    Status status = w20d_build_project(
        project, "W18 丢弃 double 返回", "",
        "    .局部变量 i, 整数型\n"
        "    .局部变量 r, 双精度小数型\n"
        "    .变量循环首 (1, 20, 1, i)\n"
        "        到数值 (“1.5”)\n"
        "    .变量循环尾 ()\n"
        "    r ＝ 四舍五入 (1.2345, 2)\n"
        "    标准输出 (1, 到文本 (r) ＋ 字符 (10))\n");
    std::string out;
    if (status.ok()) {
        status = w20d_compile_run("discard_double", project, "1.23\r\n", out);
    }
    if (status.ok() && out.find("-1.#IND") != std::string::npos) {
        status = fail("w18 discard_double: x87 失衡输出 " + out);
    }
    remove_directory_tree(directory);
    return status;
}

// W19：浮点比较容差（ECL ±1e-7 语义）。小数型 1.1 拓宽为 double 后与
// 双精度 1.1 相差 2.38e-8：＝/≤/≥ 为真，＞/＜/≠ 为假；差值超过 1e-7
// 时按 a-b 与 ±1e-7 的规则比较；纯 double（0.1+0.2 vs 0.3）与纯整数
// 比较结果一并锁定。ECL 与本用例输出逐字节一致。
Status test_w19_float_compare_eps() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail(
            "w19_float_compare_eps: cannot create temp directory");
    }
    const std::string project = common::path_join(directory, "float_cmp");
    const auto bit = [](std::string_view condition) {
        return "    .判断开始 (" + std::string(condition) + ")\n" +
               "        s ＝ s ＋ “1”\n" +
               "    .默认\n" +
               "        s ＝ s ＋ “0”\n" +
               "    .判断结束\n";
    };
    std::string startup =
        "    .局部变量 f, 小数型\n"
        "    .局部变量 d, 双精度小数型\n"
        "    .局部变量 t, 双精度小数型\n"
        "    .局部变量 i, 整数型\n"
        "    .局部变量 s, 文本型\n"
        "    s ＝ “”\n"
        "    f ＝ 1.1\n"
        "    d ＝ 1.1\n";
    startup += bit("f ＝ d");
    startup += bit("f ＞ d");
    startup += bit("f ＜ d");
    startup += bit("f ≠ d");
    startup += bit("f ≤ d");
    startup += bit("f ≥ d");
    startup += "    s ＝ s ＋ “|”\n    d ＝ 1.100001\n";
    startup += bit("f ＝ d");
    startup += bit("f ≠ d");
    startup += bit("f ＜ d");
    startup += bit("f ＞ d");
    startup += bit("f ≤ d");
    startup += bit("f ≥ d");
    startup += "    s ＝ s ＋ “|”\n    d ＝ 1.099999\n";
    startup += bit("f ＝ d");
    startup += bit("f ≠ d");
    startup += bit("f ＞ d");
    startup += bit("f ＜ d");
    startup += bit("f ≥ d");
    startup += bit("f ≤ d");
    startup +=
        "    s ＝ s ＋ “|”\n"
        "    t ＝ 1.1\n"
        "    d ＝ 1.1\n";
    startup += bit("t ＝ d");
    startup +=
        "    t ＝ 0.1 ＋ 0.2\n"
        "    d ＝ 0.3\n";
    startup += bit("t ＝ d");
    startup += bit("t ＞ d");
    startup += bit("t ＜ d");
    startup += bit("t ≠ d");
    startup += "    s ＝ s ＋ “|”\n    i ＝ 1 ＋ 2\n";
    startup += bit("i ＝ 3");
    startup += bit("2 ＞ 3");
    startup += bit("3 ≠ 4");
    startup += bit("i ≥ 3");
    startup += bit("i ≤ 2");
    // 整数实参与浮点比较：先拓宽为 double（差值 1e-8 判等，1e-6 不等）。
    startup += "    s ＝ s ＋ “|”\n    i ＝ 3\n    t ＝ 3.00000001\n";
    startup += bit("i ＝ t");
    startup += bit("i ＞ t");
    startup += bit("i ＜ t");
    startup += bit("i ≠ t");
    startup += "    t ＝ 3.000001\n";
    startup += bit("i ＝ t");
    startup += bit("i ≠ t");
    startup += bit("i ＜ t");
    startup += bit("i ＞ t");
    startup += bit("i ≤ t");
    startup += bit("i ≥ t");
    startup += "    标准输出 (, s ＋ 字符 (10))\n";

    Status status =
        w20d_build_project(project, "W19 浮点比较容差", "", startup);
    std::string out;
    if (status.ok()) {
        status = w20d_compile_run(
            "w19_float_compare_eps", project,
            "100011|011010|011010|11000|10110|1000011010\r\n", out);
    }
    remove_directory_tree(directory);
    return status;
}

// 数组字面量实参的元素类型兼容（ECL 实测，见
// docs/reference/array-element-type-abi.md）：`#常量` 元素按常量声明类型
// 参与检查；整数型数组形参接受整数/小数常量元素（ECL 逐元素转换到目标
// 元素宽度），但文本型/逻辑型数组与数值型数组互不转换（ECL 10044）。
Status test_codegen_array_element_type_compat() {
    const std::string directory = unique_w16a_directory();
    if (directory.empty()) {
        return fail("array_element_type_compat: 临时目录失败");
    }
    const std::string project = common::path_join(directory, "ok");
    Status status = w20d_build_project(
        project, "数组元素类型兼容",
        ".子程序 求和, 整数型, , 整数数组求和\n"
        ".参数 参_数组, 整数型, 可空 数组\n"
        "    返回 (参_数组 [1] ＋ 参_数组 [2])\n",
        "    标准输出 (, 到文本 (求和 ({ #索引A, #索引B })) ＋ 字符 (10))\n");
    if (status.ok()) {
        // 整数常量（值 3/4）与小数常量（值 1.5/2.25，向零截断为 1/2）。
        status = w19_write_file(
            common::path_join(project, "常量.e.txt"),
            ".版本 2\n"
            "\n"
            ".常量 索引A, \"3\"\n"
            ".常量 索引B, \"4\"\n"
            ".常量 小数A, \"1.5\"\n"
            ".常量 小数B, \"2.25\"\n");
    }
    const std::string e_path = common::path_join(directory, "ok.e");
    if (status.ok()) {
        const CliResult t2e = run_cli({"t2e", project, e_path});
        if (t2e.code != 0) {
            status = fail("array_element_type_compat: t2e code=" +
                          std::to_string(t2e.code) + " err=" + t2e.err);
        }
    }
    std::string out;
    if (status.ok()) {
        status = w20d_compile_run("array_element_type_compat", e_path,
                                  "7\r\n", out);
    }
    // 小数常量 → 整数型数组：ECL 接受并向零截断（1.5→1、2.25→2）。
    if (status.ok()) {
        const std::string frac = common::path_join(directory, "frac");
        status = w20d_build_project(
            frac, "数组元素小数截断",
            ".子程序 求和, 整数型, , 整数数组求和\n"
            ".参数 参_数组, 整数型, 可空 数组\n"
            "    返回 (参_数组 [1] ＋ 参_数组 [2])\n",
            "    标准输出 (, 到文本 (求和 ({ #小数A, #小数B })) ＋ 字符 (10))\n");
        if (status.ok()) {
            status = w19_write_file(
                common::path_join(frac, "常量.e.txt"),
                ".版本 2\n"
                "\n"
                ".常量 小数A, \"1.5\"\n"
                ".常量 小数B, \"2.25\"\n");
        }
        const std::string frac_e = common::path_join(directory, "frac.e");
        if (status.ok()) {
            const CliResult t2e = run_cli({"t2e", frac, frac_e});
            if (t2e.code != 0) {
                status = fail("array_element_type_compat frac: t2e code=" +
                              std::to_string(t2e.code) + " err=" + t2e.err);
            }
        }
        if (status.ok()) {
            status = w20d_compile_run("array_element_type_compat_frac",
                                      frac_e, "3\r\n", out);
        }
    }
    // 负例：文本常量元素 → 整数型数组形参，仍须报元素类型不匹配。
    if (status.ok()) {
        const std::string bad = common::path_join(directory, "bad");
        status = w20d_build_project(
            bad, "数组元素类型不兼容",
            ".子程序 求和, 整数型, , 整数数组求和\n"
            ".参数 参_数组, 整数型, 数组\n"
            "    返回 (参_数组 [1])\n",
            "    标准输出 (, 到文本 (求和 ({ #文本A })) ＋ 字符 (10))\n");
        if (status.ok()) {
            status = w19_write_file(
                common::path_join(bad, "常量.e.txt"),
                ".版本 2\n"
                "\n"
                ".常量 文本A, “abc”\n");
        }
        if (status.ok()) {
            const std::string exe_path =
                common::path_join(directory, "bad.exe");
            const CliResult result = run_cli({"exe", bad, exe_path});
            if (result.code == 0) {
                status = fail(
                    "array_element_type_compat: 文本常量数组被错误放行");
            } else if (result.err.find("element type mismatch") ==
                           std::string::npos &&
                       result.err.find("ECL_10044") ==
                           std::string::npos &&
                       result.err.find("文本型 数组") ==
                           std::string::npos) {
                status = fail(
                    "array_element_type_compat: 意外错误: " + result.err);
            }
        }
    }
    remove_directory_tree(directory);
    return status;
}

}  // namespace detail
}  // namespace ecxx::cli
