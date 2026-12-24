#include "assets/cooked.h"
#include "core/file.h"
#include "render/renderer.h"
#include "support/cooked.h"
#include "support/gpu.h"
#include "support/temp_dir.h"

#include <doctest/doctest.h>

#include <array>
#include <cstdlib>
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
        // Linear 0.02, 0.03 and 0.05 encoded as sRGB, which drivers may round either way.
        const std::array<uint8_t, 4> sky = picture->at(size / 2, size / 2);
        for (size_t i = 0; i < 3; ++i) {
            CHECK(std::abs(int{sky[i]} - std::array{39, 48, 63}[i]) <= 1);
        }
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

TEST_CASE("render: frames that nobody sees are timed and leave the next picture as it would be") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    const nr::Result<MeshId> box = renderer->add_mesh("box", pack(make_box(nr::Vec3(0.5f))));
    REQUIRE(box);
    Frame frame{.views = {{.camera = look_from({1.f, 2.f, 5.f}, {0.f, 0.f, 0.f})}}};
    frame.instances = {{.mesh = *box}};
    const nr::Result<Picture> before = renderer->capture(frame, {.width = 64, .height = 64});
    REQUIRE(before);
    // More than the frames in flight, and each different: what one draws must not reach another.
    for (int i = 0; i < 7; ++i) {
        Frame other = frame;
        other.instances.resize(static_cast<size_t>(i) * 200 + 1, {.mesh = *box});
        REQUIRE(renderer->draw_unseen(other, {.width = 64, .height = 64}));
        CHECK(renderer->record_milliseconds() > 0.0);
    }
    CHECK_FALSE(renderer->gpu_times().empty());
    REQUIRE(renderer->draw_unseen(frame, {.width = 80, .height = 48})); // rebuilds the images in use
    const nr::Result<Picture> after = renderer->capture(frame, {.width = 64, .height = 64});
    REQUIRE(after);
    CHECK(after->rgba == before->rgba);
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

TEST_CASE("render: strong light turns white little by little instead of clipping") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    const nr::Result<MeshId> box = renderer->add_mesh("box", pack(make_box(nr::Vec3(0.5f))));
    REQUIRE(box);
    // An orange wall that faces the sun and fills the picture.
    Frame frame{.instances = {{.tint = {0.8f, 0.3f, 0.05f, 1.f}, .mesh = *box}},
                .views = {{.camera = look_from({0.f, 0.f, 0.8f}, {0.f, 0.f, 0.f})}},
                .sun = {.direction = {0.f, 0.f, -1.f}, .ambient = nr::Vec3(0.f)}};
    const auto wall = [&](float light) {
        frame.sun.color = nr::Vec3(light * nr::kPi);
        const nr::Result<Picture> picture = renderer->capture(frame, {.width = 32, .height = 32});
        REQUIRE(picture);
        return picture->at(16, 16);
    };
    std::array<uint8_t, 4> before = wall(0.5f);
    for (const float light : {1.f, 2.f, 4.f, 8.f, 16.f}) {
        CAPTURE(light);
        const std::array<uint8_t, 4> now = wall(light);
        CHECK(now[1] < 255);
        CHECK(now[0] >= before[0]);
        CHECK(now[1] > before[1]); // still tells one light from the other
        CHECK(now[2] > before[2]);
        CHECK(now[0] > now[1]); // and still orange
        CHECK(now[1] > now[2]);
        before = now;
    }
    // The exposure does the same as more light.
    frame.exposure = 16.f;
    const std::array<uint8_t, 4> exposed = wall(1.f);
    CHECK(std::abs(exposed[0] - before[0]) <= 1);
    CHECK(std::abs(exposed[1] - before[1]) <= 1);
}

TEST_CASE("render: with more samples the edges have colors in between") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    const nr::Result<MeshId> box = renderer->add_mesh("box", pack(make_box(nr::Vec3(0.5f))));
    REQUIRE(box);
    // Turned around the eye, so only one face shows, with four edges that cross the pixels.
    Frame frame{
        .instances = {{.transform = glm::rotate(nr::Mat4(1.f), 0.3f, nr::Vec3(0.f, 0.f, 1.f)), .mesh = *box}},
        .views = {{.camera = look_from({0.f, 0.f, 3.f}, {0.f, 0.f, 0.f})}},
        .sun = {.direction = {0.f, 0.f, -1.f}}};
    const auto edge_colors = [&](uint32_t samples) {
        frame.quality.samples = samples;
        const nr::Result<Picture> picture = renderer->capture(frame, {.width = 64, .height = 64});
        REQUIRE(picture);
        const uint8_t sky = picture->at(1, 1)[0];
        const uint8_t face = picture->at(32, 32)[0];
        REQUIRE(face > sky + 40);
        size_t between = 0;
        for (uint32_t y = 0; y < 64; ++y) {
            for (uint32_t x = 0; x < 64; ++x) {
                const uint8_t color = picture->at(x, y)[0];
                between += color > sky + 10 && color < face - 10 ? 1 : 0;
            }
        }
        return between;
    };
    CHECK(edge_colors(1) == 0);
    CHECK(edge_colors(4) > 40);
    CHECK(edge_colors(2) > 20); // or more, where the GPU has no 2
    CHECK(edge_colors(1) == 0);
}
