#include "core/hash.h"

#include <xxhash.h>

namespace nr {

uint64_t hash_bytes(std::span<const std::byte> bytes, uint64_t seed) {
    return XXH3_64bits_withSeed(bytes.data(), bytes.size(), seed);
}

} // namespace nr
