#include "sim/rng.h"

#include "core/assert.h"

namespace nr {

Rng::Rng(uint64_t seed, uint64_t stream)
    : increment((stream << 1u) | 1u) {
    next_u32();
    state += seed;
    next_u32();
}

uint32_t Rng::next_u32() {
    const uint64_t old = state;
    state = old * 6364136223846793005ULL + increment;
    const auto shifted = static_cast<uint32_t>(((old >> 18u) ^ old) >> 27u);
    const auto rotation = static_cast<uint32_t>(old >> 59u);
    return (shifted >> rotation) | (shifted << ((32u - rotation) & 31u));
}

float Rng::next_float() {
    return static_cast<float>(next_u32() >> 8u) * 0x1p-24f;
}

int32_t Rng::range(int32_t low, int32_t high) {
    NR_ASSERT(low <= high, "range({}, {}): low is above high", low, high);
    const uint32_t span = static_cast<uint32_t>(high) - static_cast<uint32_t>(low) + 1u;
    if (span == 0) {
        return static_cast<int32_t>(next_u32()); // the whole int32 range
    }
    const uint32_t threshold = (0u - span) % span;
    while (true) {
        const uint32_t value = next_u32();
        if (value >= threshold) {
            return static_cast<int32_t>(static_cast<uint32_t>(low) + value % span);
        }
    }
}

float Rng::range(float low, float high) {
    return low + (high - low) * next_float();
}

} // namespace nr
