#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace nr::render {

// An image in main memory: rows from the top, 8-bit sRGB color with alpha.
struct Picture {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> rgba;

    std::array<uint8_t, 4> at(uint32_t x, uint32_t y) const {
        const size_t i = (static_cast<size_t>(y) * width + x) * 4;
        return {rgba[i], rgba[i + 1], rgba[i + 2], rgba[i + 3]};
    }
};

} // namespace nr::render
