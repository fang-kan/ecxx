// ecxx — `--debug-build` 调试运行期桩实现（W37-P1/P2）
#include "codegen/debug_runtime.h"

#include "../../scripts/stub/debug_runtime_stub_inc.h"
#include "common/file_io.h"

#include <span>
#include <string>

namespace ecxx::codegen {

common::Result<std::string> compile_debug_runtime(std::string_view obj_path) {
    if (obj_path.empty()) {
        return common::Status::failure("调试运行期桩输出路径为空");
    }
    const std::span<const std::uint8_t> stub(
        detail::kDebugRuntimeStub, detail::kDebugRuntimeStubSize);
    if (auto status = common::write_all(obj_path, stub); !status.ok()) {
        return status;
    }
    return std::string(obj_path);
}

}  // namespace ecxx::codegen
