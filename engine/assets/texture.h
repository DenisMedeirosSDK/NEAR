#pragma once

// Pictures as the GPU reads them, with their smaller copies. Made by engine/cook.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace nr::assets {

// Both take 16 bytes for each 4x4 pixels, a quarter of what the picture takes.
enum class TextureFormat : uint8_t {
    Color,  // BC7, sRGB
    Data,   // BC7, linear: numbers such as roughness
    Normal, // BC5: x and y of a direction, from which the shader finds z
};

// What a picture in assets/ holds, by the end of its name: wood_normal.png are normals, wood_surface.png is
// data, and any other name is a color.
TextureFormat texture_format(std::string_view path);

struct Texture {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t mips = 1; // down to 1x1
    TextureFormat format = TextureFormat::Color;
    std::vector<std::byte> bytes; // the mips, from the largest on
};

constexpr uint32_t mip_size(uint32_t size, uint32_t mip) {
    return std::max(1u, size >> mip);
}

constexpr size_t mip_bytes(uint32_t width, uint32_t height, uint32_t mip) {
    const auto blocks = [mip](uint32_t size) { return static_cast<size_t>((mip_size(size, mip) + 3) / 4); };
    return blocks(width) * blocks(height) * 16;
}

// The bytes of each mip.
inline std::vector<std::span<const std::byte>> mips_of(const Texture& texture) {
    std::vector<std::span<const std::byte>> mips;
    size_t at = 0;
    for (uint32_t mip = 0; mip < texture.mips; ++mip) {
        const size_t size = mip_bytes(texture.width, texture.height, mip);
        mips.push_back(std::span(texture.bytes).subspan(at, size));
        at += size;
    }
    return mips;
}

} // namespace nr::assets
