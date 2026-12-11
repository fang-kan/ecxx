// ecxx — `ecxx env` 报告模型与渲染（B104）
//
// 数据收集在 env_command.cpp（复用 common::library_env 的 E 根解析与派生
// 目录），这里只定义稳定输出结构，便于自测直接构造“未找到”报告验证提示。
// JSON schema: ecxx-env/1。文本/JSON 都只含稳定字段（无运行时时间/耗时）。
#pragma once

#include "common/json.h"

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <string>
#include <vector>

namespace ecxx::cli {

struct EnvOptions {
    bool json = false;
    bool libs = false;
    bool modules = false;
    bool unlimited = false;
    std::size_t limit = 50;
    std::string search;
};

struct EnvRootInfo {
    std::string path;
    std::string source;  // cli / env / registry / exe
    bool exists = false;
};

struct EnvDirInfo {
    std::string kind;    // lib / ecom / static_lib / linker / linker_lib / linker_mfc_lib
    std::string path;
    std::string source;  // 与 root source 或 legacy / et_lib_dir / profile
    bool exists = false;
};

struct EnvFileInfo {
    std::string name;         // krnln.fne / krnln.fnr / krnln_static.lib / link.exe
    std::string kind;         // support_lib / static_lib / linker
    std::string path;         // 空 = 未找到
    bool exists = false;
    std::string version;      // PE 文件版本（能取则取）
    std::string lib_version;  // 支持库语义版本（仅关键 .fne/.fnr 尝试，能取则取）
};

struct EnvLibInfo {
    std::string short_name;
    std::string file;
    std::string path;
    std::string kind;  // fne / fnr
    std::string version;
    bool static_lib = false;
    std::string static_lib_path;
};

struct EnvModuleInfo {
    std::string name;  // 去扩展名
    std::string file;
    std::string path;
    std::string dir;
    std::string dir_source;
    std::uint64_t size = 0;
    std::string modified_utc;  // YYYY-MM-DDTHH:MM:SSZ
};

struct EnvPage {
    std::size_t limit = 0;  // 0 = 不限
    std::size_t total = 0;
    std::size_t returned = 0;
    bool truncated = false;
    std::string next_limit_hint;  // 截断时：还有 N 项；用 --limit 或 --search 收窄
};

struct EnvReport {
    // 是否找到可用的易语言安装布局（任一 lib/ecom/static_lib 目录或关键
    // 文件存在）。false 时文本/JSON 给出 --e-home / ECXX_E_HOME 提示。
    bool found = false;
    std::vector<EnvRootInfo> roots;
    std::vector<EnvDirInfo> dirs;
    std::vector<EnvFileInfo> files;
    bool libs_requested = false;
    std::vector<EnvLibInfo> libs;
    EnvPage libs_page;
    bool modules_requested = false;
    std::vector<EnvModuleInfo> modules;
    EnvPage modules_page;
    std::string search;
    std::vector<std::string> warnings;
};

// 人类可读输出（UTF-8，稳定字段顺序；默认摘要 <5KB）。
void render_env_text(const EnvReport& report, std::ostream& out);

// `ecxx-env/1` 根对象（未请求的 libs/modules 不出现）。
common::json::Value render_env_json(const EnvReport& report);

}  // namespace ecxx::cli
