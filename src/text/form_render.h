// ecxx — 窗口模型 → `窗口/*.form.json`（W26a，G1b 从 emit_txt 抽出）
//
// 键序/字段与真实 etecmd e2t 产物一致：
//   属性/扩展数据二选一；结构保留仅在有非零未知字节时写。
//
// 本层只依赖平台无关的 model 与 name provider；不绑定 krnln。
#pragma once

#include "common/json.h"
#include "model/window_model.h"
#include "text/window_property_probe_client.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace ecxx::model {
struct EventRecord;
struct ProgramSegment;
struct WindowSet;
}  // namespace ecxx::model

namespace ecxx::text {

// 渲染 form 时反查类型/程序集显示名（由 emit_txt 的 Renderer 适配）。
struct FormRenderNames {
    virtual ~FormRenderNames() = default;
    virtual std::string type_name(std::uint32_t type_code) const = 0;
    virtual std::string assembly_name(std::uint32_t tag) const = 0;
    // 事件号 → 支持库 EVENT_INFO2 事件名；不可用时返回空（调用方回退数字）。
    virtual std::string event_name(std::uint32_t type_code,
                                   std::uint32_t event_id) const {
        (void)type_code;
        (void)event_id;
        return {};
    }
    // 类型码 + libmeta 属性表下标 → 属性中文名（LIB_PROPERTY_INFO）。
    // 不可用时返回空；非严格 e2t 会用空结果判定整个属性块回退 `扩展数据`。
    virtual std::string property_name(std::uint32_t type_code,
                                      std::uint32_t libmeta_index) const {
        (void)type_code;
        (void)libmeta_index;
        return {};
    }
    // 支持库运行时探测结果：类型码 + 原始扩展块 → 属性值。不可用时返回
    // nullptr（调用方只写 `扩展数据`）。默认实现无探测（严格回环/测试）。
    virtual const ProbeBlock* probe_block(
        std::uint32_t type_code, std::span<const std::uint8_t> block) const {
        (void)type_code;
        (void)block;
        return nullptr;
    }
    // 同类型空块（默认值）探测结果，用于省略默认值。
    virtual const ProbeBlock* probe_default(std::uint32_t type_code) const {
        (void)type_code;
        return nullptr;
    }
    // 真实扩展块是否与支持库当前版本的默认属性块逐字节相同。为 true 时
    // e2t 写 `"属性默认": true`（全部属性等于库默认值），不写 hex。
    virtual bool block_equals_default(
        std::uint32_t type_code, std::span<const std::uint8_t> block) const {
        (void)type_code;
        (void)block;
        return false;
    }
    // 非严格 minimal form.json：该对象 TAG 在代码中以显式 `[TAG:xxxxxxxx]`
    // 引用（e2t 无法还原唯一名字），必须保留 `原始标识.TAG` 供 t2e 绑定
    // 接收者。默认 false（测试/严格回环不触发）。
    virtual bool needs_explicit_tag(std::uint32_t tag) const {
        (void)tag;
        return false;
    }
    // 图片类属性（UD1009 图片 / UD1010 图标 / UD1023 图片组）外置：
    // 成功时 reference 写 `<id>`（不含 `@`），调用方把 JSON 值写成 `@<id>`；
    // 返回 false（默认/无 sink）时回退 hex。只对非空字节调用。
    virtual bool externalize_property_image(
        std::span<const std::uint8_t> bytes, std::uint32_t ud,
        std::string& reference) const {
        (void)bytes;
        (void)ud;
        (void)reference;
        return false;
    }
    // 可选：模型方法 TAG→名（仅非空名）共享表。非空时多个窗口复用同一张表；
    // 默认 nullptr 时各窗口自行从 program_model 构建（原有语义）。
    virtual const std::unordered_map<std::uint32_t, std::string>*
    method_names_map() const {
        return nullptr;
    }
};

// e2t 窗口图片外置登记（P0，见 docs/reference/form-image-externalization.md）：
//   - id = `img_` + SHA-256 原始字节前 16 位小写 hex；64 位碰撞时扩到
//     24/32 位，仍冲突写 error 并回退 hex；
//   - 同内容去重（同一字节只登记一份文件）；
//   - UD1023 图片组强制 `.bin`；其余按魔数选扩展名，未知 `.bin`。
class FormImageExternalizer {
public:
    struct Image {
        std::string id;         // img_xxxxxxxxxxxxxxxx
        std::string extension;  // .png/.gif/.jpg/.bmp/.ico/.bin
        std::vector<std::uint8_t> bytes;
    };

    bool externalize(std::span<const std::uint8_t> bytes, std::uint32_t ud,
                     std::string& reference);
    const std::vector<Image>& images() const { return images_; }
    const std::string& error() const { return error_; }

private:
    std::vector<Image> images_;
    // 完整 SHA-256 小写 hex → images_ 下标（同内容去重）。
    std::unordered_map<std::string, std::size_t> by_digest_;
    // 已分配的 id → 完整 digest（检测 64 位截断碰撞并扩展）。
    std::unordered_map<std::string, std::string> id_digest_;
    std::string error_;
};

// e2t 条目在 form.json 中的完整 `扩展数据`：最后一条物理控件条目的 tail 4B
// 属于属性块，必须并入（与 render_control 的写出/探测共用同一规则）。
std::vector<std::uint8_t> form_entry_extension(
    const model::WindowModel& window, const model::Control& control);

// 单个窗口 → form.json 的 JSON 对象。
// source_size 用于区分条目尾 4B 是文件偏移还是运行期指针。
// windows/window_index 提供资源头地址槽（slots[i]/slots[N]）；
// events 为 0x0A 事件表，可为空。
// minimal=true（非严格 e2t）：只写语义最小集——省略 原始标识/结构保留/
// 方法TAG/条目序号/空字段，事件号改为支持库事件名；t2e 解析端按数组
// 顺序与默认值重建。例外：代码中以 `[TAG:xxxxxxxx]` 引用（名字不唯一）的
// 窗口/控件/菜单由 needs_explicit_tag 命中，仅保留最小 `原始标识` TAG。
// minimal=false（严格回环）保持完整字段逐字节不变。
common::json::Value render_window_form(
    const model::WindowModel& window, const model::WindowSet& windows,
    std::size_t window_index, const model::ProgramSegment& program_model,
    const FormRenderNames& names, std::uint64_t source_size,
    const std::vector<model::EventRecord>* events, bool minimal = false);

}  // namespace ecxx::text
