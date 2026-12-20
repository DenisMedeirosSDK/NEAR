#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace nr {

// Fast content hash (xxHash3, 64 bits). Same value on every platform; use it for state and asset hashes.
uint64_t hash_bytes(std::span<const std::byte> bytes, uint64_t seed = 0);

inline uint64_t hash_string(std::string_view text, uint64_t seed = 0) {
    return hash_bytes(std::as_bytes(std::span(text.data(), text.size())), seed);
}

// FNV-1a, usable at compile time. Only for short names; it is not a content hash.
constexpr uint64_t fnv1a(std::string_view text) {
    uint64_t hash = 14695981039346656037ull;
    for (const char c : text) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 1099511628211ull;
    }
    return hash;
}

} // namespace nr
