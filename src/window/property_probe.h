// ecxx — 支持库窗口单元「设计期属性动态读/写」探测层
//
// 依据（可行性验证）：docs/reference/window-property-probe.md。
// 本层在 **32 位进程**内按短名加载本机 `.fne`（复用 libmeta 的路径/加载/
// GetNewInf 结构结论），用 `GetNewInf → LIB_DATA_TYPE_INFO →
// m_pfnGetInterface` 取 `ITF_CREATE_UNIT(1)` / `ITF_NOTIFY_PROPERTY_CHANGED(4)`
// / `ITF_GET_ALL_PROPERTY_DATA(5)` / `ITF_GET_PROPERTY_DATA(6)`，创建隐藏
// 宿主窗口下的设计期单元，按类型专属属性逐项读写。
//
// 关键结论（探针实测）：
// - `GetPropertyData` / `NotifyPropertyChanged` 的 nPropertyIndex 是**类型专属
//   属性的 0 基下标**（不含 8 个基本属性）；libmeta 全表下标 = index + 8。
// - `NotifyPropertyChanged` 返回值恒为 0（不可作失败标志）；写入后必须用
//   `GetPropertyData` 读回校验。
// - `GetAllPropertyData` 返回真 HGLOBAL，调用方负责 GlobalFree。
//
// 风险：`CreateUnit` 对未验证的第三方库可能阻塞/弹窗（ExuiKrnln 反例）。
// 本层自身不做超时；危险库必须由父进程放到独立子进程（`ecxx __winprop`）
// 并用 Job Object + WaitForSingleObject 限制。**不要在 e2t/t2e 主进程内直接
// 对任意 .fne 调 CreateUnit。**
//
// 线程：单元/HWND 有线程亲和，单线程串行调用；内部用互斥量串行化，但宿主
// 窗口在首次调用的线程创建，不得跨线程并发。
#pragma once

#include "common/result.h"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::window {

// 探测值种类（按 UNIT_PROPERTY::m_shtType / UD_* 解释后的结果）。
enum class ProbedKind : std::uint8_t {
    kInt32,    // UD_INT/UD_PICK_INT/UD_PICK_SPEC_INT/UD_CURSOR：有符号 i32
    kUInt32,   // UD_COLOR/UD_COLOR_TRANS/UD_COLOR_BACK：无符号 u32 位模式
    kDouble,   // UD_DOUBLE：f64 + 精确 8 字节位模式
    kDate,     // UD_DATE_TIME：两个 u32（低 4B 在前）原样位模式
    kBool,     // UD_BOOL
    kText,     // UD_TEXT/UD_PICK_TEXT/UD_EDIT_PICK_TEXT/UD_FILE_NAME/ODBC 文本
    kBytes,    // UD_PIC/UD_ICON/UD_MUSIC/UD_FONT/UD_IMAGE_LIST/UD_CUSTOMIZE
};

// 单个属性的探测结果。标量同时保存原始 8 字节（raw8），保证双精度/日期
// 的位模式可无损往返。
struct ProbedValue {
    ProbedKind kind = ProbedKind::kInt32;
    std::uint32_t ud = 0;                       // 原始 UD_*（诊断/对照）
    std::int32_t i32 = 0;                       // kInt32
    std::uint32_t u32 = 0;                      // kUInt32
    double f64 = 0.0;                           // kDouble
    bool boolean = false;                       // kBool
    std::array<std::uint8_t, 8> raw8{};         // 4/8 字节字段的精确位模式
    std::string text;                           // kText：UTF-8（NULL → 空）
    std::vector<std::uint8_t> bytes;            // kBytes：原始字节
};

struct ProbedProperty {
    std::uint32_t property_index = 0;  // 类型专属 0 基下标（不含 8 基本属性）
    ProbedValue value;
};

// 写请求：以 kind 决定 UNIT_PROPERTY_VALUE 的编码方式。
// - kInt32/kBool：写 4 字节整数；
// - kUInt32：写 4 字节位模式；
// - kDouble/kDate：写 raw8（8 字节原样）；
// - kText：text 转 GBK 后以指针传入；
// - kBytes：bytes 以 {m_pData,m_nDataSize} 传入。
enum class PropertyUpdateKind : std::uint8_t {
    kInt32,
    kUInt32,
    kDouble,
    kDate,   // 8 字节原样（两个 u32，低 4B 在前），与 kDouble 同样写 raw8
    kBool,
    kText,
    kBytes,
};

struct PropertyUpdate {
    std::uint32_t property_index = 0;
    PropertyUpdateKind kind = PropertyUpdateKind::kInt32;
    std::int32_t i32 = 0;
    std::uint32_t u32 = 0;
    double f64 = 0.0;
    bool boolean = false;
    std::array<std::uint8_t, 8> raw8{};
    std::string text;                    // UTF-8
    std::vector<std::uint8_t> bytes;
};

// 读/写内部分项计时（毫秒；仅在调用方传入非空指针时测量，调试用）。
struct ProbeTiming {
    double load_type_ms = 0.0;
    double create_unit_ms = 0.0;
    double props_ms = 0.0;
    double get_all_ms = 0.0;
    double destroy_ms = 0.0;
    double total_ms = 0.0;
};

// probe_read 可选同单元导出当前属性块（空 base 默认块用）：读取属性后在
// 销毁单元前调用 GetAllPropertyData。ok=false 表示库无接口或导出失败。
struct ProbeReadBlock {
    bool ok = false;
    std::vector<std::uint8_t> bytes;
};

// 读：把 block（0x400 条目原始扩展数据，可为空）交给库建单元，按属性表
// 读出全部类型专属属性。成功时按 property_index 升序返回。
common::Result<std::vector<ProbedProperty>> probe_read(
    std::string_view lib_short_name, std::uint32_t type_code,
    std::span<const std::uint8_t> block, ProbeTiming* timing = nullptr,
    ProbeReadBlock* block_out = nullptr);

// 写：以 base_block（可为空）建单元，按 updates 调 NotifyPropertyChanged，
// 再 GetAllPropertyData 导出新的属性块。写入后逐项 GetPropertyData 读回校验，
// 失败返回带上下文的错误。
common::Result<std::vector<std::uint8_t>> probe_write(
    std::string_view lib_short_name, std::uint32_t type_code,
    std::span<const std::uint8_t> base_block,
    std::span<const PropertyUpdate> updates, ProbeTiming* timing = nullptr);

// 最近一次库加载是否触发 ERROR_DLL_INIT_FAILED（或 NTSTATUS 形态异常）。
// 为真时调用方必须在刷新输出后用 TerminateProcess 结束进程，跳过 CRT/
// 加载器的 TLS/FLS 退出清理（与 libmeta::loader_exit_unsafe 同因：DLL
// DllMain 返回 FALSE 后留下指向已卸载模块的退出回调）。本层不卸载任何模块，
// 但仍可能命中 init-failed 的坏库。
bool probe_loader_exit_unsafe() noexcept;

}  // namespace ecxx::window
