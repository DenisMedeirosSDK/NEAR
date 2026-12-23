#include "core/file.h"
#include "render/renderer.h"
#include "support/gpu.h"
#include "support/temp_dir.h"

#include <doctest/doctest.h>

#include <array>
#include <filesystem>
#include <optional>
#include <ostream>
#include <string>
#include <utility>

using namespace nr::render;

namespace {

std::optional<Renderer> renderer_or_skip(const RendererDesc& desc = {}) {
    nr::Result<Renderer> renderer = Renderer::create(desc);
    if (!renderer) {
        if (gpu::required()) {
            FAIL(renderer.error().to_string());
        }
        MESSAGE("skipped, no usable GPU: " << renderer.error().to_string());
        return std::nullopt;
    }
    return std::move(*renderer);
}

} // namespace

TEST_CASE("render: the triangle is drawn with Y up and counterclockwise faces") {
    std::optional<Renderer> renderer = renderer_or_skip();
    if (!renderer) {
        return;
    }
    // Twice, at different sizes: the images are rebuilt in between.
    for (const uint32_t size : {64u, 100u}) {
        const nr::Result<Picture> picture = renderer->capture({.width = size, .height = size});
        REQUIRE_MESSAGE(picture, (picture ? "" : picture.error().to_string()));
        CHECK(picture->rgba.size() == size_t{size} * size * 4);
        // Red is the vertex at the top, green the one at the bottom left and blue at the bottom right.
        const std::array<uint8_t, 4> top = picture->at(size / 2, size * 30 / 100);
        CHECK(top[0] > top[1]);
        CHECK(top[0] > top[2]);
        const std::array<uint8_t, 4> left = picture->at(size * 30 / 100, size * 72 / 100);
        CHECK(left[1] > left[0]);
        CHECK(left[1] > left[2]);
        const std::array<uint8_t, 4> right = picture->at(size * 70 / 100, size * 72 / 100);
        CHECK(right[2] > right[0]);
        CHECK(right[2] > right[1]);
        // The background: linear 0.02, 0.03 and 0.05 encoded as sRGB.
        CHECK(picture->at(1, 1) == std::array<uint8_t, 4>{39, 48, 63, 255});
    }
}

TEST_CASE("render: the pipeline cache is written, reused, and ignored when damaged") {
    const TempDir folder;
    const std::filesystem::path path = folder / "pipelines.bin";
    if (!renderer_or_skip({.pipeline_cache = path})) {
        return;
    }
    const nr::Result<std::vector<std::byte>> first = nr::read_bytes(path);
    REQUIRE(first);
    CHECK(first->size() > 100);

    std::vector<std::byte> damaged = *first;
    damaged[damaged.size() / 2] ^= std::byte{0xff};
    REQUIRE(nr::write_atomic(path, damaged));
    CHECK(renderer_or_skip({.pipeline_cache = path}));
    // Replaced by a good one.
    const nr::Result<std::vector<std::byte>> repaired = nr::read_bytes(path);
    REQUIRE(repaired);
    CHECK(*repaired != damaged);
}
