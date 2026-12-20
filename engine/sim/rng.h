#pragma once

#include <cstdint>

namespace nr {

// PCG32 (pcg-random.org). The only source of randomness in the simulation: it lives in the World, so it is
// saved, restored and replayed with it. Same sequence on every platform and compiler, unlike the C library
// generator and the standard distributions.
class Rng {
public:
    explicit Rng(uint64_t seed = 1, uint64_t stream = 54);

    uint32_t next_u32();
    // [0, 1), 24 bits of resolution.
    float next_float();
    // [low, high], both included, without modulo bias.
    int32_t range(int32_t low, int32_t high);
    // [low, high)
    float range(float low, float high);

    uint64_t state = 0;
    uint64_t increment = 0;
};

} // namespace nr
