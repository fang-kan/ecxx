// ecxx — 可用于异构查找的字符串哈希/比较。
//
// 供 `std::unordered_map<std::string, …>` / `unordered_set<std::string>`
// 在查找时直接接受 std::string_view，避免为每次查找构造临时 std::string。
#pragma once

#include <cstddef>
#include <functional>
#include <string_view>

namespace ecxx::common {

struct TransparentStringHash {
    using is_transparent = void;
    std::size_t operator()(std::string_view text) const noexcept {
        return std::hash<std::string_view>{}(text);
    }
};

struct TransparentStringEqual {
    using is_transparent = void;
    bool operator()(std::string_view left,
                    std::string_view right) const noexcept {
        return left == right;
    }
};

}  // namespace ecxx::common
