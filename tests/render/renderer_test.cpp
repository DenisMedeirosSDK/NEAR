#include "assets/cooked.h"
#include "core/file.h"
#include "render/renderer.h"
#include "support/cooked.h"
#include "support/gpu.h"
#include "support/temp_dir.h"

#include <doctest/doctest.h>

#include <array>
#include <filesystem>
#include <optional>
#include <ostream>
#include <string>
#include <vector>

using namespace nr::assets;
using namespace nr::render;

TEST_CASE("render: a frame without views is the background, at any size") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    // The images are rebuilt between sizes.
    for (const uint32_t size : {64u, 100u}) {
        const nr::Result<Picture> picture = renderer->capture({}, {.width = size, .height = size});
        REQUIRE_MESSAGE(picture, (picture ? "" : picture.error().to_string()));
        CHECK(picture->rgba.size() == size_t{size} * size * 4);
        // Linear 0.02, 0.03 and 0.05 encoded as sRGB.
        CHECK(picture->at(size / 2, size / 2) == std::array<uint8_t, 4>{39, 48, 63, 255});
    }
}

TEST_CASE("render: many frames with a growing number of instances") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    const nr::Result<MeshId> box = renderer->add_mesh("box", pack(make_box(nr::Vec3(0.5f))));
    REQUIRE(box);
    // Past the first size of the per-frame buffer (1 MiB) and past the frames in flight.
    Frame frame{.views = {{.camera = look_from({0.f, 0.f, 5.f}, {0.f, 0.f, 0.f})}}};
    for (const size_t count : {size_t{1}, size_t{100}, size_t{5000}, size_t{30000}, size_t{10}}) {
        frame.instances.assign(count, {.mesh = *box});
        const nr::Result<Picture> picture = renderer->capture(frame, {.width = 32, .height = 32});
        REQUIRE_MESSAGE(picture, (picture ? "" : picture.error().to_string()));
        CHECK(picture->at(16, 16) != picture->at(0, 0));
    }
}

TEST_CASE("render: a mesh that does not make sense is refused") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    CHECK_FALSE(renderer->add_mesh("empty", {}));
    const nr::Result<MeshId> bad =
        renderer->add_mesh("bad", pack({.vertices = {{}, {}, {}}, .indices = {0, 1, 7}}));
    REQUIRE_FALSE(bad);
    CHECK(bad.error().message.find("vertex 7 of 3") != std::string::npos);
}

TEST_CASE("render: the pipeline cache is written, reused, and ignored when damaged") {
    const TempDir folder;
    const std::filesystem::path path = folder / "pipelines.bin";
    if (!gpu::renderer_or_skip({.pipeline_cache = path})) {
        return;
    }
    const nr::Result<std::vector<std::byte>> first = nr::read_bytes(path);
    REQUIRE(first);
    CHECK_FALSE(first->empty()); // how much is in it depends on the driver: lavapipe keeps next to nothing

    std::vector<std::byte> damaged = *first;
    damaged[damaged.size() / 2] ^= std::byte{0xff};
    REQUIRE(nr::write_atomic(path, damaged));
    CHECK(gpu::renderer_or_skip({.pipeline_cache = path}));
    // Replaced by a good one.
    const nr::Result<std::vector<std::byte>> repaired = nr::read_bytes(path);
    REQUIRE(repaired);
    CHECK(*repaired != damaged);
}

TEST_CASE("render: a divided screen draws fewer triangles in each view") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    const nr::Result<Model> knot = load_model(cooked_assets(), "models/knot.glb");
    REQUIRE(knot);
    const nr::Result<std::vector<Part>> parts = renderer->add_model("knot", *knot);
    REQUIRE(parts);
    Frame frame{.instances = {{.mesh = parts->at(0).mesh}}};
    const auto triangles = [&](uint32_t players, float distance) {
        frame.views.clear();
        for (const Rect& rect : split_screen(players)) {
            frame.views.push_back({.camera = look_from({0.f, 0.f, distance}, {0.f, 0.f, 0.f}), .rect = rect});
        }
        REQUIRE(renderer->capture(frame, {.width = 1920, .height = 1080}));
        const std::vector<ViewStats> stats = renderer->view_stats();
        REQUIRE(stats.size() == players);
        CHECK(stats.back().instances == 1);
        return stats.back().triangles;
    };
    CHECK(triangles(1, 1.f) == 16384);
    CHECK(triangles(4, 3.f) < triangles(1, 3.f));
    CHECK(triangles(1, 40.f) < 1500);
}
