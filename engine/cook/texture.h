#pragma once

#include "assets/picture.h"
#include "assets/texture.h"

namespace nr::cook {

// Compresses a picture and every smaller copy of it. Colors are averaged as light, and normals as directions.
assets::Texture make_texture(const assets::Picture& picture, assets::TextureFormat format);

// Back to pixels, to measure what compression changed. Normal gives x and y in red and green.
assets::Picture unpack(const assets::Texture& texture, uint32_t mip = 0);

} // namespace nr::cook
