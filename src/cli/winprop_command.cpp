// ecxx — 内部隐藏命令 `__winprop`：支持库窗口单元属性动态读/写探测。
//
// 只做请求/响应 JSON 与 src/window/property_probe 之间的桥接。本命令自身
// **不负责超时**；父进程（下一步 e2t/t2e）必须把它放进独立子进程，用
// Job Object + WaitForSingleObject 限制危险库的 CreateUnit（ExuiKrnln 反例）。
// 单个请求失败只标记该请求失败并继续后续请求。
//
// 请求/响应 JSON 见 property_probe.h 顶部注释：
//   read 请求:  [{lib,type_code,block_hex}, ...]
//   read 响应:  [{ok,properties:[{index,ud,kind,value|text|bytes_hex}]}, ...]
//   write 请求: [{lib,type_code,base_hex,updates:[{index,ud,kind,...value}]}]
//   write 响应: [{ok,block_hex|error}, ...]
#include "cli/cli_internal.h"

#include "common/stage_trace.h"
#include "window/property_probe.h"

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ecxx::cli {
namespace {

using common::json::Value;
using window::ProbedKind;
using window::ProbedProperty;
using window::ProbedValue;
using window::PropertyUpdate;
using window::PropertyUpdateKind;

constexpr std::string_view kUsage =
    "用法: ecxx __winprop read|write <request.json> <response.json>\n";

bool hex_nibble(char ch, unsigned& out) {
    if (ch >= '0' && ch <= '9') {
        out = static_cast<unsigned>(ch - '0');
        return true;
    }
    if (ch >= 'a' && ch <= 'f') {
        out = static_cast<unsigned>(ch - 'a' + 10);
        return true;
    }
    if (ch >= 'A' && ch <= 'F') {
        out = static_cast<unsigned>(ch - 'A' + 10);
        return true;
    }
    return false;
}

common::Result<std::vector<std::uint8_t>> decode_hex(std::string_view text) {
    if (text.size() % 2 != 0) {
        return common::Status::failure("十六进制串长度为奇数");
    }
    std::vector<std::uint8_t> out;
    out.reserve(text.size() / 2);
    for (std::size_t i = 0; i + 1 < text.size(); i += 2) {
        unsigned high = 0;
        unsigned low = 0;
        if (!hex_nibble(text[i], high) || !hex_nibble(text[i + 1], low)) {
            return common::Status::failure("非法十六进制字符");
        }
        out.push_back(static_cast<std::uint8_t>((high << 4) | low));
    }
    return out;
}

std::string encode_hex(std::span<const std::uint8_t> bytes) {
    return common::format_hex_bytes(bytes, bytes.size());
}

std::string_view probed_kind_name(ProbedKind kind) {
    switch (kind) {
        case ProbedKind::kInt32: return "int32";
        case ProbedKind::kUInt32: return "uint32";
        case ProbedKind::kDouble: return "double";
        case ProbedKind::kDate: return "date";
        case ProbedKind::kBool: return "bool";
        case ProbedKind::kText: return "text";
        case ProbedKind::kBytes: return "bytes";
    }
    return "unknown";
}

bool parse_update_kind(std::string_view name, PropertyUpdateKind& out) {
    if (name == "int32") { out = PropertyUpdateKind::kInt32; return true; }
    if (name == "uint32") { out = PropertyUpdateKind::kUInt32; return true; }
    if (name == "double") { out = PropertyUpdateKind::kDouble; return true; }
    if (name == "date") { out = PropertyUpdateKind::kDate; return true; }
    if (name == "bool") { out = PropertyUpdateKind::kBool; return true; }
    if (name == "text") { out = PropertyUpdateKind::kText; return true; }
    if (name == "bytes") { out = PropertyUpdateKind::kBytes; return true; }
    return false;
}

Value probed_value_json(const ProbedProperty& property) {
    const ProbedValue& value = property.value;
    Value object = Value::object();
    object.set("index", Value::integer(property.property_index));
    object.set("ud", Value::integer(value.ud));
    object.set("kind", Value::string(std::string(probed_kind_name(value.kind))));
    switch (value.kind) {
        case ProbedKind::kInt32:
            object.set("value", Value::integer(value.i32));
            break;
        case ProbedKind::kUInt32:
            object.set("value", Value::number(static_cast<double>(value.u32)));
            break;
        case ProbedKind::kDouble:
            object.set("value", Value::number(value.f64));
            object.set("bits", Value::string(
                                   encode_hex(std::span<const std::uint8_t>(
                                       value.raw8.data(), value.raw8.size()))));
            break;
        case ProbedKind::kDate:
            object.set("bits", Value::string(
                                   encode_hex(std::span<const std::uint8_t>(
                                       value.raw8.data(), value.raw8.size()))));
            break;
        case ProbedKind::kBool:
            object.set("value", Value::boolean(value.boolean));
            break;
        case ProbedKind::kText:
            object.set("text", Value::string(value.text));
            break;
        case ProbedKind::kBytes:
            object.set("bytes_hex", Value::string(encode_hex(value.bytes)));
            break;
    }
    return object;
}

// 从请求对象取 lib / type_code；失败返回带上下文的 Status。
common::Result<std::pair<std::string, std::uint32_t>> request_target(
    const Value& request) {
    const Value* lib = request.find("lib");
    const Value* type_code = request.find("type_code");
    if (lib == nullptr || !lib->is_string()) {
        return common::Status::failure("请求缺少字符串字段 lib");
    }
    if (type_code == nullptr || !type_code->is_number()) {
        return common::Status::failure("请求缺少数字字段 type_code");
    }
    const std::int64_t raw = type_code->as_int64(-1);
    if (raw < 0 || raw > 0xFFFFFFFFll) {
        return common::Status::failure("type_code 超出 uint32 范围");
    }
    return std::make_pair(lib->as_string(),
                          static_cast<std::uint32_t>(raw));
}

common::Result<std::vector<std::uint8_t>> request_block(const Value& request,
                                                        const char* field) {
    const Value* hex = request.find(field);
    if (hex == nullptr || hex->is_null()) return std::vector<std::uint8_t>{};
    if (!hex->is_string()) {
        return common::Status::failure(std::string(field) + " 不是字符串");
    }
    return decode_hex(hex->as_string());
}

Value error_response(std::string message) {
    Value object = Value::object();
    object.set("ok", Value::boolean(false));
    object.set("error", Value::string(std::move(message)));
    return object;
}

Value handle_read_request(const Value& request,
                          window::ProbeTiming* timing = nullptr) {
    auto target = request_target(request);
    if (!target.ok()) return error_response(target.status().to_string());
    auto block = request_block(request, "block_hex");
    if (!block.ok()) return error_response(block.status().to_string());
    const Value* with_block_value = request.find("with_block");
    const bool with_block = with_block_value != nullptr &&
                            with_block_value->is_bool() &&
                            with_block_value->as_bool();
    window::ProbeReadBlock block_result;
    auto result = window::probe_read(
        target.value().first, target.value().second,
        std::span<const std::uint8_t>(block.value()), timing,
        with_block ? &block_result : nullptr);
    if (!result.ok()) {
        Value object = error_response(result.status().to_string());
        if (with_block) {
            // 读属性失败时默认块仍可独立导出（与原先独立默认块 write
            // 子进程语义一致）：退化为空 base 无更新的 GetAllPropertyData。
            auto fallback = window::probe_write(
                target.value().first, target.value().second, {}, {});
            if (fallback.ok()) {
                object.set("block_hex",
                           Value::string(encode_hex(fallback.value())));
            }
        }
        return object;
    }
    Value object = Value::object();
    object.set("ok", Value::boolean(true));
    Value properties = Value::array();
    for (const ProbedProperty& property : result.value()) {
        properties.push(probed_value_json(property));
    }
    object.set("properties", std::move(properties));
    if (with_block && block_result.ok) {
        object.set("block_hex", Value::string(encode_hex(block_result.bytes)));
    }
    return object;
}

common::Result<PropertyUpdate> parse_update(const Value& update,
                                            std::string& error) {
    const Value* index = update.find("index");
    const Value* kind = update.find("kind");
    if (index == nullptr || !index->is_number()) {
        error = "更新缺少数字字段 index";
        return common::Status::failure(error);
    }
    if (kind == nullptr || !kind->is_string()) {
        error = "更新缺少字符串字段 kind";
        return common::Status::failure(error);
    }
    PropertyUpdate parsed;
    parsed.property_index =
        static_cast<std::uint32_t>(index->as_int64(0));
    if (!parse_update_kind(kind->as_string(), parsed.kind)) {
        error = "未知 kind: " + kind->as_string();
        return common::Status::failure(error);
    }
    const Value* value = update.find("value");
    const Value* text = update.find("text");
    const Value* bytes_hex = update.find("bytes_hex");
    const Value* bits = update.find("bits");
    switch (parsed.kind) {
        case PropertyUpdateKind::kInt32:
            parsed.i32 = static_cast<std::int32_t>(
                value != nullptr ? value->as_int64(0) : 0);
            break;
        case PropertyUpdateKind::kUInt32:
            parsed.u32 = static_cast<std::uint32_t>(
                value != nullptr ? value->as_int64(0) : 0);
            break;
        case PropertyUpdateKind::kBool:
            parsed.boolean = value != nullptr && value->as_bool(false);
            break;
        case PropertyUpdateKind::kDouble:
        case PropertyUpdateKind::kDate:
            if (bits != nullptr && bits->is_string()) {
                auto raw = decode_hex(bits->as_string());
                if (!raw.ok() || raw.value().size() != 8) {
                    error = "bits 必须是 16 位十六进制（8 字节）";
                    return common::Status::failure(error);
                }
                std::memcpy(parsed.raw8.data(), raw.value().data(), 8);
                if (parsed.kind == PropertyUpdateKind::kDouble) {
                    std::memcpy(&parsed.f64, parsed.raw8.data(), 8);
                }
            } else if (parsed.kind == PropertyUpdateKind::kDouble && value != nullptr) {
                parsed.f64 = value->as_number(0.0);
                std::memcpy(parsed.raw8.data(), &parsed.f64, 8);
            } else {
                error = "double/date 需要 bits 或 value";
                return common::Status::failure(error);
            }
            break;
        case PropertyUpdateKind::kText:
            parsed.text = text != nullptr && text->is_string()
                              ? text->as_string()
                              : (value != nullptr && value->is_string()
                                     ? value->as_string()
                                     : std::string());
            break;
        case PropertyUpdateKind::kBytes: {
            if (bytes_hex == nullptr || !bytes_hex->is_string()) {
                error = "bytes 更新缺少 bytes_hex";
                return common::Status::failure(error);
            }
            auto raw = decode_hex(bytes_hex->as_string());
            if (!raw.ok()) {
                error = raw.status().to_string();
                return common::Status::failure(error);
            }
            parsed.bytes = raw.take();
            break;
        }
    }
    return parsed;
}

Value handle_write_request(const Value& request,
                           window::ProbeTiming* timing = nullptr) {
    auto target = request_target(request);
    if (!target.ok()) return error_response(target.status().to_string());
    auto base = request_block(request, "base_hex");
    if (!base.ok()) return error_response(base.status().to_string());
    std::vector<PropertyUpdate> updates;
    if (const Value* list = request.find("updates");
        list != nullptr && list->is_array()) {
        updates.reserve(list->items().size());
        for (const Value& item : list->items()) {
            std::string error;
            auto parsed = parse_update(item, error);
            if (!parsed.ok()) return error_response(parsed.status().to_string());
            updates.push_back(parsed.take());
        }
    }
    auto result = window::probe_write(
        target.value().first, target.value().second,
        std::span<const std::uint8_t>(base.value()), updates, timing);
    if (!result.ok()) return error_response(result.status().to_string());
    Value object = Value::object();
    object.set("ok", Value::boolean(true));
    object.set("block_hex", Value::string(encode_hex(result.value())));
    return object;
}

int run_winprop(std::ostream& out, std::ostream& err,
                std::span<const std::string_view> args) {
    if (args.size() != 3) {
        err << kUsage;
        return 2;
    }
    const std::string_view mode = args[0];
    if (mode != "read" && mode != "write") {
        err << "ecxx __winprop: 未知模式 " << mode << "\n" << kUsage;
        return 2;
    }
    const bool trace = common::stage_trace_enabled();
    using TraceClock = std::chrono::steady_clock;
    const auto trace_start = TraceClock::now();
    auto file = common::read_all(args[1]);
    if (!file.ok()) {
        err << "ecxx __winprop: 读取请求失败: " << file.status().to_string()
            << "\n";
        return 1;
    }
    const std::string_view text(
        reinterpret_cast<const char*>(file.value().data()), file.value().size());
    auto parsed = common::json::parse(text);
    if (!parsed.ok()) {
        err << "ecxx __winprop: 请求 JSON 解析失败: "
            << parsed.status().to_string() << "\n";
        return 1;
    }
    if (!parsed.value().is_array()) {
        err << "ecxx __winprop: 请求必须是 JSON 数组\n";
        return 1;
    }
    const auto trace_parsed = TraceClock::now();
    Value response = Value::array();
    std::size_t request_index = 0;
    for (const Value& request : parsed.value().items()) {
        if (!request.is_object()) {
            response.push(error_response("请求元素必须是对象"));
            ++request_index;
            continue;
        }
        const auto handler_start = TraceClock::now();
        window::ProbeTiming probe_timing;
        Value entry =
            mode == "read"
                ? handle_read_request(request, trace ? &probe_timing : nullptr)
                : handle_write_request(request, trace ? &probe_timing : nullptr);
        const auto handler_end = TraceClock::now();
        if (trace && entry.is_object()) {
            Value timing = Value::object();
            timing.set(
                "winprop_handler_ms",
                Value::number(common::stage_ms(handler_start, handler_end)));
            if (request_index == 0) {
                timing.set(
                    "winprop_parse_req_ms",
                    Value::number(common::stage_ms(trace_start, trace_parsed)));
            }
            timing.set("probe_load_type_ms",
                       Value::number(probe_timing.load_type_ms));
            timing.set("probe_create_unit_ms",
                       Value::number(probe_timing.create_unit_ms));
            timing.set("probe_props_ms",
                       Value::number(probe_timing.props_ms));
            timing.set("probe_get_all_ms",
                       Value::number(probe_timing.get_all_ms));
            timing.set("probe_destroy_ms",
                       Value::number(probe_timing.destroy_ms));
            timing.set("probe_total_ms",
                       Value::number(probe_timing.total_ms));
            entry.set("timing", std::move(timing));
        }
        response.push(std::move(entry));
        ++request_index;
    }
    // 紧凑 JSON：父进程只解析结构；避免 2MB 响应里的大量缩进空白。
    const std::string serialized = common::json::serialize(response, 0);
    const std::span<const std::uint8_t> bytes(
        reinterpret_cast<const std::uint8_t*>(serialized.data()),
        serialized.size());
    const common::Status written = common::write_all(args[2], bytes);
    if (!written.ok()) {
        err << "ecxx __winprop: 写响应失败: " << written.to_string() << "\n";
        return 1;
    }
    out.flush();
    err.flush();
    // 坏库 DllMain 返回 FALSE 后，进程正常退出会回调已卸载模块。
    // 响应已落盘，直接 TerminateProcess 跳过 CRT/加载器清理。
    if (window::probe_loader_exit_unsafe()) {
        TerminateProcess(GetCurrentProcess(), 0);
    }
    return 0;
}

}  // namespace

int winprop_command(CommandContext& context) {
    return run_winprop(context.out, context.err, context.args);
}

}  // namespace ecxx::cli
