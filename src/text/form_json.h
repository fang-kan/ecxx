// ecxx — `窗口/*.form.json` → model::WindowSet（W26b1）
//
// 与 W26a 的 FormRenderer 互为逆过程：
//   - 窗口根字段（备注/鼠标指针/组件类型/禁止/扩展数据/高度/宽度/左边/
//     名称/标记/顶边/可视/可获焦点/类名/菜单/子控件/结构保留）；
//   - 控件树递归；菜单是扁平数组（物理顺序）；
//   - 属性/扩展数据 hex ↔ bytes；结构保留的 未知28/尾/中段 原样保留；
//   - 组件类型名按支持库元数据反查类型码，支持 `短名:索引` 回退。
//
// 解析是容错的：未知/缺失键取默认值，类型错误、非法 hex、结构长度不符
// 产生带 文件 + JSON 路径 的诊断，不中断整批解析。
#pragma once

#include "model/window_model.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::text {

struct FormJsonInput {
    std::string file;  // 相对工程根，如 `窗口/窗口_主.form.json`
    std::string json;  // UTF-8（可带 BOM）；CRLF/LF 均可
};

struct FormJsonOptions {
    std::string project_dir;              // 支持库查找目录（可空）
    std::vector<std::string> support_libs;  // 0 基；[0] 通常是 krnln
};

struct FormJsonDiagnostic {
    std::string file;   // 相对工程根
    std::string path;   // JSON 路径，如 `子控件[0].高度`
    std::string message;
    // true（默认）= 结构/语法类硬错误（t2e 视为工程级失败）；
    // false = `属性` 动态重建失败等可回退诊断（t2e 继续并回退空扩展）。
    bool fatal = true;
    // true = 窗口图片引用类硬错误（非法 id / 缺文件 / 同 stem 歧义）。
    // parse_txt 据此把整个工程判为 rc=3（t2e/check/exe 一致）。
    bool image_error = false;
};

struct FormJsonResult {
    model::WindowSet windows;
    std::vector<FormJsonDiagnostic> diagnostics;
    std::size_t files = 0;        // 输入文件数
    std::size_t failed_files = 0; // JSON 根解析失败的文件数
};

// 批量解析；单个文件失败只产生诊断并保留一个以文件主名命名的空窗口。
FormJsonResult parse_form_jsons(std::span<const FormJsonInput> inputs,
                                const FormJsonOptions& options = {});

// 单文件便捷入口。
FormJsonResult parse_form_json(std::string_view json, std::string_view file,
                               const FormJsonOptions& options = {});

}  // namespace ecxx::text
