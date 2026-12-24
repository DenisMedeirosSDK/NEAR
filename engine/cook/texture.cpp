#include "cook/texture.h"

#include "core/assert.h"
#include "core/math.h"

#include <basisu/encoder/basisu_bc15_spmd.h>
#include <basisu/encoder/basisu_enc.h>
#include <basisu/transcoder/basisu_transcoder.h>
#include <basisu/transcoder/basisu_transcoder_internal.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <vector>

namespace nr::cook {

using namespace assets;

namespace {

// The library has one kind of color for its encoder and another for its transcoder.
template <class Color>
using Block = std::array<Color, 16>;

float to_linear(uint8_t srgb) {
    const float c = static_cast<float>(srgb) / 255.f;
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

float to_srgb(float linear) {
    return linear <= 0.0031308f ? linear * 12.92f : 1.055f * std::pow(linear, 1.f / 2.4f) - 0.055f;
}

uint8_t to_byte(float value) {
    return static_cast<uint8_t>(std::lround(std::clamp(value, 0.f, 1.f) * 255.f));
}

// What the numbers of a pixel mean, so that they can be averaged.
class Averager {
public:
    explicit Averager(TextureFormat format)
        : format_(format) {
        for (size_t i = 0; i < linear_.size(); ++i) {
            linear_[i] = format == TextureFormat::Color ? to_linear(static_cast<uint8_t>(i))
                                                        : static_cast<float>(i) / 255.f;
        }
    }

    Vec4 read(const uint8_t* rgba) const {
        const Vec4 value(linear_[rgba[0]], linear_[rgba[1]], linear_[rgba[2]],
                         static_cast<float>(rgba[3]) / 255.f);
        return format_ == TextureFormat::Normal ? value * 2.f - 1.f : value;
    }

    void write(Vec4 value, uint8_t* rgba) const {
        if (format_ == TextureFormat::Color) {
            value = {to_srgb(value.x), to_srgb(value.y), to_srgb(value.z), value.w};
        } else if (format_ == TextureFormat::Normal) {
            const Vec3 normal(value);
            const float length = glm::length(normal);
            value = Vec4(length > 0.f ? normal / length : Vec3(0.f, 0.f, 1.f), 1.f) * 0.5f + 0.5f;
        }
        for (int i = 0; i < 4; ++i) {
            rgba[i] = to_byte(value[i]);
        }
    }

private:
    TextureFormat format_;
    std::array<float, 256> linear_{};
};

// The pixels of the larger side that one of the smaller side covers. Three of them when the larger is odd,
// the ones at the ends only in part.
struct Cover {
    std::array<uint32_t, 3> pixel{};
    std::array<float, 3> weight{};
};

Cover cover(uint32_t at, uint32_t small, uint32_t large) {
    const float scale = static_cast<float>(large) / static_cast<float>(small);
    const float begin = static_cast<float>(at) * scale;
    const float end = begin + scale;
    Cover result;
    for (uint32_t i = 0; i < 3; ++i) {
        const uint32_t pixel = static_cast<uint32_t>(begin) + i;
        const float inside =
            std::min(end, static_cast<float>(pixel + 1)) - std::max(begin, static_cast<float>(pixel));
        result.pixel[i] = std::min(pixel, large - 1);
        result.weight[i] = std::max(0.f, inside) / scale;
    }
    return result;
}

Picture half(const Picture& large, const Averager& averager) {
    Picture small{.width = mip_size(large.width, 1), .height = mip_size(large.height, 1), .rgba = {}};
    small.rgba.resize(size_t{small.width} * small.height * 4);
    for (uint32_t y = 0; y < small.height; ++y) {
        const Cover rows = cover(y, small.height, large.height);
        for (uint32_t x = 0; x < small.width; ++x) {
            const Cover columns = cover(x, small.width, large.width);
            Vec4 sum(0.f);
            for (size_t j = 0; j < 3; ++j) {
                for (size_t i = 0; i < 3; ++i) {
                    if (const float weight = rows.weight[j] * columns.weight[i]; weight > 0.f) {
                        const size_t at = (size_t{rows.pixel[j]} * large.width + columns.pixel[i]) * 4;
                        sum += averager.read(&large.rgba[at]) * weight;
                    }
                }
            }
            averager.write(sum, &small.rgba[(size_t{y} * small.width + x) * 4]);
        }
    }
    return small;
}

// 4x4 pixels; the last ones repeat past the border.
template <class Color>
Block<Color> block_at(const Picture& picture, uint32_t x, uint32_t y) {
    Block<Color> block;
    for (uint32_t i = 0; i < 16; ++i) {
        const auto [r, g, b, a] =
            picture.at(std::min(x + i % 4, picture.width - 1), std::min(y + i / 4, picture.height - 1));
        block[i].set(r, g, b, a);
    }
    return block;
}

void start_library() {
    static const bool started = basisu::basisu_encoder_init();
    NR_ASSERT(started, "the texture encoder did not start");
}

} // namespace

Texture make_texture(const Picture& picture, TextureFormat format) {
    NR_ASSERT(picture.width > 0 && picture.height > 0, "an empty picture has no texture");
    start_library();
    const Averager averager(format);
    Texture texture{.width = picture.width,
                    .height = picture.height,
                    .mips = static_cast<uint32_t>(std::bit_width(std::max(picture.width, picture.height))),
                    .format = format,
                    .bytes = {}};
    Picture current = picture;
    for (uint32_t mip = 0; mip < texture.mips; ++mip) {
        if (mip > 0) {
            current = half(current, averager);
        }
        for (uint32_t y = 0; y < current.height; y += 4) {
            for (uint32_t x = 0; x < current.width; x += 4) {
                const size_t at = texture.bytes.size();
                texture.bytes.resize(at + 16);
                auto* out = reinterpret_cast<uint8_t*>(&texture.bytes[at]);
                if (format == TextureFormat::Normal) {
                    const auto pixels = block_at<basisu::color_rgba>(current, x, y);
                    basisu::bc_spmd::encode_bc5(out, pixels.data(), 1, false, true);
                } else {
                    const auto pixels = block_at<basist::color_rgba>(current, x, y);
                    basist::bc7f::fast_pack_bc7_auto_rgba(
                        out, pixels.data(), basist::bc7f::cPackBC7FlagDefaultPartiallyAnalytical);
                }
            }
        }
    }
    return texture;
}

Picture unpack(const Texture& texture, uint32_t mip) {
    start_library();
    Picture picture{
        .width = mip_size(texture.width, mip), .height = mip_size(texture.height, mip), .rgba = {}};
    picture.rgba.resize(size_t{picture.width} * picture.height * 4);
    const std::span<const std::byte> bytes = mips_of(texture)[mip];
    size_t block = 0;
    for (uint32_t y = 0; y < picture.height; y += 4) {
        for (uint32_t x = 0; x < picture.width; x += 4, ++block) {
            Block<basist::color_rgba> pixels;
            pixels.fill(basist::color_rgba(0, 0, 0, 255));
            if (texture.format == TextureFormat::Normal) {
                basist::bcu::unpack_bc5(&bytes[block * 16], pixels.data());
            } else {
                const bool read = basist::bc7u::unpack_bc7(&bytes[block * 16], pixels.data());
                NR_ASSERT(read, "block {} is not BC7", block);
            }
            for (uint32_t i = 0; i < 16; ++i) {
                const uint32_t to_x = x + i % 4;
                const uint32_t to_y = y + i / 4;
                if (to_x < picture.width && to_y < picture.height) {
                    uint8_t* out = &picture.rgba[(size_t{to_y} * picture.width + to_x) * 4];
                    for (uint32_t c = 0; c < 4; ++c) {
                        out[c] = pixels[i][c];
                    }
                }
            }
        }
    }
    return picture;
}

} // namespace nr::cook
