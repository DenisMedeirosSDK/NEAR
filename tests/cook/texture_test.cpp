#include "cook/gltf.h"
#include "cook/texture.h"

#include <doctest/doctest.h>

#include <array>
#include <cmath>
#include <filesystem>
#include <ostream>

using namespace nr;
using namespace nr::assets;

namespace {

// Decibels: 30 is visible, 40 is not. Of the channels that count.
double quality(const Picture& actual, const Picture& expected, size_t channels) {
    REQUIRE(actual.rgba.size() == expected.rgba.size());
    double sum = 0.0;
    for (size_t i = 0; i < actual.rgba.size(); ++i) {
        if (i % 4 < channels) {
            const double difference = static_cast<double>(actual.rgba[i]) - expected.rgba[i];
            sum += difference * difference;
        }
    }
    const double mean = sum / (static_cast<double>(actual.rgba.size() * channels) / 4.0);
    return mean == 0.0 ? 100.0 : 10.0 * std::log10(255.0 * 255.0 / mean);
}

Picture filled(uint32_t width, uint32_t height, auto&& color) {
    Picture picture{.width = width, .height = height, .rgba = {}};
    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            const std::array<uint8_t, 4> rgba = color(x, y);
            picture.rgba.insert(picture.rgba.end(), rgba.begin(), rgba.end());
        }
    }
    return picture;
}

} // namespace

TEST_CASE("texture: a compressed picture takes a quarter and looks the same") {
    const Result<cook::ImportedModel> crate =
        cook::read_gltf(std::filesystem::path(NEAR_SOURCE_DIR) / "assets/models/crate.glb");
    REQUIRE(crate);
    const Picture& picture = crate->pictures.at(0).picture;
    const Texture texture = cook::make_texture(picture, TextureFormat::Color);
    CHECK(texture.mips == 8); // 128 pixels
    CHECK(mips_of(texture)[0].size() == picture.rgba.size() / 4);
    CHECK(texture.bytes.size() == 16 * (1024 + 256 + 64 + 16 + 4 + 1 + 1 + 1));
    CHECK(quality(cook::unpack(texture), picture, 3) > 40.0);
}

TEST_CASE("texture: colors are averaged as light, and numbers as numbers") {
    const Picture stripes = filled(8, 8, [](uint32_t x, uint32_t) {
        const uint8_t v = x % 2 == 0 ? 255 : 0;
        return std::array<uint8_t, 4>{v, v, v, 255};
    });
    const auto smaller = [&](TextureFormat format) {
        return cook::unpack(cook::make_texture(stripes, format), 1).at(1, 1)[0];
    };
    CHECK(std::abs(smaller(TextureFormat::Color) - 188) <= 1); // half of the light, in sRGB
    CHECK(std::abs(smaller(TextureFormat::Data) - 128) <= 1);
}

TEST_CASE("texture: normals keep x and y, and their average is a direction") {
    const Picture slopes = filled(16, 16, [](uint32_t x, uint32_t y) {
        const float a = static_cast<float>(x) / 16.f - 0.5f;
        const float b = static_cast<float>(y) / 16.f - 0.5f;
        const float z = std::sqrt(1.f - a * a - b * b);
        const auto byte = [](float v) {
            return static_cast<uint8_t>(std::lround((v * 0.5f + 0.5f) * 255.f));
        };
        return std::array<uint8_t, 4>{byte(a), byte(b), byte(z), 255};
    });
    const Texture texture = cook::make_texture(slopes, TextureFormat::Normal);
    CHECK(quality(cook::unpack(texture), slopes, 2) > 40.0);

    // Left and right in turns: straight up, and not a short vector.
    const Picture zigzag = filled(4, 4, [](uint32_t x, uint32_t) {
        return std::array<uint8_t, 4>{static_cast<uint8_t>(x % 2 == 0 ? 218 : 37), 128, 218, 255};
    });
    const auto up = cook::unpack(cook::make_texture(zigzag, TextureFormat::Normal), 1).at(0, 0);
    CHECK(std::abs(up[0] - 128) <= 2);
    CHECK(std::abs(up[1] - 128) <= 2);
}

TEST_CASE("texture: any size works, down to one pixel") {
    for (const auto [width, height] : {std::array{1u, 1u}, std::array{3u, 5u}, std::array{100u, 7u}}) {
        CAPTURE(width);
        const Picture picture = filled(
            width, height, [](uint32_t, uint32_t) { return std::array<uint8_t, 4>{200, 100, 50, 255}; });
        const Texture texture = cook::make_texture(picture, TextureFormat::Color);
        CHECK(mips_of(texture).back().data() + 16 == texture.bytes.data() + texture.bytes.size());
        for (uint32_t mip = 0; mip < texture.mips; ++mip) {
            const Picture small = cook::unpack(texture, mip);
            CHECK(std::abs(small.at(small.width - 1, small.height - 1)[0] - 200) <= 2);
        }
    }
}
