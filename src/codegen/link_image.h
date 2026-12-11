// ecxx — LinkImage 发射器（W35）
//
// LinkImage 是 ECL 普通/独立 exe 内嵌映像与 EPK 共用的可加载二进制布局：
//
//   0x00..0x57  文件头（记录链首、入口桩、五节记录指针、导入计数…）
//   0x58        导入表 n×[u32 dll_name_const_off, u32 func_name_const_off]
//   随后        库描述串 "短名\rGUID\rmajor\rminor\r显示名\0"（GBK）
//   记录链      const → form → help → code → var → export → @reloc1
//
// 每条记录 0x38 字节头 + 4×n 表 + 数据块；var 无数据块。
// code 表是 fixup：u32 = (code_data_off << 3) | kind，
// kind 0/1/2/3 分别把 help/const/var/code 数据基址加到该 u32 操作数上。
// @reloc1 = [u32 n1][n1×code_off][u32 n2][n2×code_off]。
//
// 依据：docs/reference/epk-generation-plan.md §2、docs/reference/loader-plan.md §3。
//
// W35 CallAbi：方法码以 MethodCodegenOptions::CallAbi::kLinkImage 生成时，
//   * 核心命令 `mov ebx,<命令表字节偏移>; call <help+0x0c thunk>`；
//   * DLL 命令 `mov eax,<导入 index>; call <help+0x04 thunk>`，立即数进
//     @reloc1 表 2；
//   * helper（MFree/MMalloc/MReportError…）全部走 help 向量。
// 本发射器负责：追加去重排序后的 `FF 25 <help_off>` thunk、回填 REL32 调用、
// 生成 code fixup（kind0/1/2/3）与 @reloc1 两表。COFF ABI 的方法码仍按
// 原有 COFF 重定位映射处理（`ecxx exe` 路径不变）。
// Window form 段暂按原 eform 拷贝或 4B 缺省。
#pragma once

#include "ast/ast.h"
#include "codegen/program_object.h"
#include "codegen/static_libs.h"
#include "common/result.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace ecxx::codegen {

// 批 98（R4 实测，docs/reference/b98-remaining-gold.md §A）：已合并（保留符号）
// 的 0x0C 模块记录 + 实际 `.ec` 路径。ECL LinkImage 头 +0x34 的模块 ID 种子：
//   全部 fresh → head0 + 2*Σ((Σ space.count + 1))
//   fresh 判定  = 实际 size == 记录 file_size 且实际 LastWriteTime FILETIME ==
//                 记录 file_time（100ns tick；CreationTime 不参与）
// 任一模块陈旧时 ECL 会额外加入 `.e` 记录之外的实现体权重（真实工程实测），
// 无法由 `.e` 复现；此时调用方应保持 head0 并输出诊断。
struct LinkImageModuleFeature {
    std::string name;               // 诊断用（UTF-8）
    std::string file_path;          // 实际加载的 .ec 路径（UTF-8）
    std::uint32_t space_count = 0;  // Σ 0x0C record.spaces[i].count
    std::uint32_t record_file_size = 0;
    std::uint64_t record_file_time = 0;  // FILETIME（100ns since 1601）
};

struct LinkImageOptions {
    // 模块（EPK/易模块）输出：为公开非类方法生成 export 记录。
    bool module = false;
    // 库描述串；为空时只写 krnln。krnln 恒排第一。
    std::vector<StaticLibraryInfo> libraries;
    // G3：0x0C 模块导入的方法 TAG。模块工程 .e 自带模块声明桩，导入后
    // 会被填充/克隆；这些方法不属于本工程公开接口，不得写入 export /
    // 声明 `.ec`（ECL `-p` 只导出本工程公开方法）。
    const std::vector<std::uint32_t>* imported_method_tags = nullptr;
    // 批 80（C80-1）：ECL 默认动态 DLL 的 LinkImage 变体。
    //   * 头 +0x30 = 1（DLL 标记），+0x34 仍是 object.head0；
    //   * 启动桩 `cld; fninit; call C3; [init]; call _启动子程序;
    //     mov eax,<second_c3>; ret`（无 MOtherHelp(3)/MMessageLoop）；
    //   * 为 `dll_exports` 追加 stdcall 适配 thunk（批 79 语义），并在
    //     summary.dll_exports 暴露 {GBK 名, 映像内 code 偏移}。
    bool dll = false;
    std::vector<DllExportSpec> dll_exports;  // 已按 GBK 名升序
    // 批 81（C81-1b）：独立 exe 的启动桩按 ECL `-d` 以
    // `push 0; call help+0x24 (MExitProcess); add esp,4` 收尾（有序退出/
    // 库 cleanup）。默认 false 保持 link-image 既有产物字节不变。
    bool exit_process = false;
    // 批 82（C82-1）：消费者外部 EPK 方法的 import 键（UTF-8，index 顺序）。
    // nullptr = 使用 ProgramObject::epk_import_keys（独立 exe 正常通路）；
    // 工具通路可显式传入覆盖。
    const std::vector<std::string>* epk_import_keys = nullptr;
    // 批 86（C86-0b）：调试版（非模块）。在启动桩 MOtherHelp(3) 之后
    // （DLL 为 init 片段之后、`_启动子程序` 之前）自动安装 krnln 642
    // `置错误提示管理`，回调经 197 `输出调试文本` 输出后返回 1，由 krnln
    // 非模态退出（-1）。默认 false，保持既有产物逐字节不变。
    // 批 98（T18-A）：独立/动态 DLL 同样适用（help 向量在 DllMain 前已由
    // 加载器初始化）；`--static` DLL 仍走 COFF debug_runtime 桩。
    bool debug_build = false;
    // 批 98：已合并的 0x0C 模块（0x0C 顺序）。空 = 不启用 +0x34 公式
    // （无模块工程 / 不支持模块记录的调试通路保持 object.head0）。
    std::vector<LinkImageModuleFeature> modules;
};

struct LinkImageFixup {
    std::uint32_t code_offset = 0;
    std::uint8_t kind = 0;
};

struct LinkImageRecordInfo {
    std::string name;
    std::uint32_t offset = 0;
    std::uint32_t header_size = 0;
    std::uint32_t data_offset = 0;
    std::uint32_t data_size = 0;
    std::uint32_t table_count = 0;
    std::uint32_t flag = 0;
};

struct LinkImageExport {
    std::string name;
    std::string guid;
    std::uint32_t entry = 0;
};

// 批 80：动态 DLL 导出 shim 目标。`code_offset` 是 stdcall thunk 在
// LinkImage 映像内的偏移（loader 跳转地址 = 映像基址 + code_offset）。
struct LinkImageDllExport {
    std::string name_gbk;
    std::uint32_t code_offset = 0;
};

struct LinkImageSummary {
    std::uint32_t size = 0;
    std::uint32_t flags = 0;       // 头 +0x34（程序特性字）
    std::uint32_t import_count = 0;  // 头 +0x38
    std::uint32_t entry = 0;       // 头 +0x3C
    std::uint32_t first_record = 0;
    std::uint32_t const_record = 0xFFFFFFFFu;
    std::uint32_t form_record = 0xFFFFFFFFu;
    std::uint32_t help_record = 0xFFFFFFFFu;
    std::uint32_t code_record = 0xFFFFFFFFu;
    std::uint32_t var_record = 0xFFFFFFFFu;
    std::uint32_t export_record = 0xFFFFFFFFu;
    // 批 82（C82-1）：EPK import 记录（flag 9，位于 var 之后）。
    std::uint32_t import_record = 0xFFFFFFFFu;
    std::uint32_t epk_import_count = 0;          // 调用点数
    std::vector<std::uint32_t> epk_import_sites;  // 映像内 imm 偏移（升序）
    std::vector<std::string> epk_import_keys;     // GBK 键（index 顺序）
    std::uint32_t reloc1_record = 0xFFFFFFFFu;
    std::uint32_t startup_offset = 0;  // code 数据内启动桩偏移
    // EPK/模块独立全局初始化片段在 code 数据内的偏移/字节数
    // （0xFFFFFFFF = 无片段，启动桩不生成片段调用）。
    std::uint32_t init_fragment_offset = 0xFFFFFFFFu;
    std::uint32_t init_fragment_size = 0;
    // C90-2：模块全局清理片段（紧跟 init 之后），偏移同 code 数据口径。
    std::uint32_t cleanup_fragment_offset = 0xFFFFFFFFu;
    std::uint32_t cleanup_fragment_size = 0;
    std::uint32_t var_size = 0;
    std::vector<LinkImageRecordInfo> records;
    std::vector<LinkImageFixup> fixups;
    // CLASS-MODEL 2b-4：const 记录表项（vtable 槽 kind3）。只含非 0 槽。
    std::vector<LinkImageFixup> const_fixups;
    std::vector<LinkImageExport> exports;
    // 批 80：动态 DLL 导出 thunk（GBK 名 → 映像内 code 偏移），顺序即
    // PE 导出序号（GBK 升序）。
    std::vector<LinkImageDllExport> dll_exports;
    std::vector<std::string> libraries;
    std::vector<std::string> unresolved_symbols;
    std::vector<std::string> warnings;
};

struct LinkImage {
    std::vector<std::uint8_t> bytes;
    LinkImageSummary summary;
};

// 由 AST + ProgramObject 生成 LinkImage 字节。
common::Result<LinkImage> emit_link_image(
    const ast::Program& program, const ProgramObject& object,
    const LinkImageOptions& options = {});

// EPK export 键（UTF-8 文本）= "<方法名>@<32 位大写 GUID>"。
// 该键按 GBK 编码后与 EPK export 记录中的键逐字节一致；消费端派发时
// 写入 const 池作为运行期查找键。无返回类型用 ASCII "void"。
// name_override 非空时用它代替 method.name（真实 IDE 工程的模块声明桩
// 是匿名 `__ecmodN_m_<TAG>`，签名键必须取模块实现的公开方法名）。
common::Result<std::string> epk_export_key_utf8(
    const ast::Program& program, const ast::Method& method,
    std::string_view name_override = {});

// 解析已有 LinkImage（自测/--dump 使用）；不依赖 AST。
common::Result<LinkImageSummary> parse_link_image(
    std::span<const std::uint8_t> bytes);

// 多行字段摘要。
std::string format_link_image_dump(const LinkImageSummary& summary);

}  // namespace ecxx::codegen
