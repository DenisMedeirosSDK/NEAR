#pragma once

#include "core/error.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace nr::assets {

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

Result<void> write_png(const std::filesystem::path& path, const Picture& picture);
Result<Picture> read_png(const std::filesystem::path& path);
// PNG or JPEG, from the bytes of the file; `name` is for the error.
Result<Picture> decode_picture(std::span<const std::byte> file, std::string_view name);

// How much two pictures may differ and still count as the same. Drivers round differently; people do not see
// it.
struct Tolerance {
    uint8_t channel = 3;     // of 255; a pixel within it in every channel is equal
    double fraction = 0.001; // of the pixels that may differ by more than that
};

struct Comparison {
    bool same = false;
    std::string report; // what differs, with the first position; empty when nothing does
    Picture
        difference; // differing pixels in red over a dim copy of the first picture; empty when sizes differ
};

Comparison compare(const Picture& actual, const Picture& expected, Tolerance tolerance = {});

} // namespace nr::assets
