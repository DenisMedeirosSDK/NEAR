#pragma once

#include "core/hash.h"

#include <compare>
#include <cstdint>
#include <functional>
#include <string_view>

namespace nr {

// Name turned into a number, so nothing compares strings during the game. Made where text is read, never per
// tick:
//   constexpr NameId kJump = "jump"_id;
struct NameId {
    uint64_t value = 0;

    constexpr NameId() = default;

    constexpr explicit NameId(std::string_view name)
        : value(fnv1a(name)) {}

    constexpr bool valid() const { return value != 0; }

    constexpr auto operator<=>(const NameId&) const = default;
};

inline namespace literals {

consteval NameId operator""_id(const char* text, size_t size) {
    return NameId(std::string_view(text, size));
}

} // namespace literals

} // namespace nr

template <>
struct std::hash<nr::NameId> {
    size_t operator()(const nr::NameId& id) const noexcept { return static_cast<size_t>(id.value); }
};
