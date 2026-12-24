#include "render/clusters.h"
#include "render/renderer.h"
#include "render/shaders.h"
#include "sim/rng.h"
#include "support/gpu.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <ostream>
#include <set>
#include <span>
#include <vector>

using namespace nr;
using namespace nr::render;

namespace nr::render::shaders {
std::span<const uint32_t> every_light(); // tests/render/every_light.slang
} // namespace nr::render::shaders

namespace {

std::vector<Light> random_lights(size_t count, uint64_t seed) {
    Rng rng(seed);
    std::vector<Light> lights;
    for (size_t i = 0; i < count; ++i) {
        Light light{.position = {rng.range(-12.f, 12.f), rng.range(0.2f, 5.f), rng.range(-24.f, 8.f)},
                    .range = rng.range(0.5f, 9.f),
                    .color = {rng.range(0.f, 6.f), rng.range(0.f, 6.f), rng.range(0.f, 6.f)}};
        if (i % 3 == 0) {
            light.direction =
                glm::normalize(Vec3(rng.range(-1.f, 1.f), rng.range(-1.f, 1.f), rng.range(-1.f, 1.f)));
            light.cos_outer = rng.range(0.1f, 0.95f);
            light.cos_inner = light.cos_outer + 0.04f;
        }
        lights.push_back(light);
    }
    return lights;
}

std::span<const uint32_t> lights_of(const LightClusters& clusters, uint32_t cluster) {
    const uint32_t packed = clusters.clusters()[cluster];
    return clusters.indices().subspan(packed >> kLightCountBits, packed & ((1u << kLightCountBits) - 1));
}

} // namespace

TEST_CASE("clusters: every point that a light reaches finds it") {
    const Camera camera = look_from({1.f, 2.f, 9.f}, {-1.f, 0.5f, -10.f});
    constexpr float kAspect = 16.f / 9.f;
    const std::vector<Light> lights = random_lights(60, 7);
    LightClusters clusters;
    clusters.build(camera, kAspect, lights);
    REQUIRE(clusters.clusters().size() == kClusters);

    const Mat4 to_clip = world_to_clip(camera, kAspect);
    Rng rng(11);
    size_t seen = 0;
    size_t missing = 0;
    for (int i = 0; i < 200'000; ++i) {
        const auto light = static_cast<uint32_t>(i) % static_cast<uint32_t>(lights.size());
        const assets::Sphere sphere = bounds_of(lights[light]);
        const Vec3 offset(rng.range(-1.f, 1.f), rng.range(-1.f, 1.f), rng.range(-1.f, 1.f));
        if (glm::length(offset) > 0.999f) {
            continue;
        }
        const Vec4 clip = to_clip * Vec4(sphere.center + offset * sphere.radius, 1.f);
        if (clip.w < camera.z_near || std::abs(clip.x) >= clip.w || std::abs(clip.y) >= clip.w) {
            continue;
        }
        // As the shader does, with the row from the top.
        const auto column = static_cast<uint32_t>((clip.x / clip.w * 0.5f + 0.5f) * kClusterColumns);
        const auto row = static_cast<uint32_t>((0.5f - clip.y / clip.w * 0.5f) * kClusterRows);
        const uint32_t cluster = (slice_at(clip.w) * kClusterRows + row) * kClusterColumns + column;
        ++seen;
        missing +=
            std::ranges::find(lights_of(clusters, cluster), light) == lights_of(clusters, cluster).end() ? 1
                                                                                                         : 0;
    }
    CHECK(seen > 10'000);
    CHECK(missing == 0);
}

TEST_CASE("clusters: a small light is in few of them, each once") {
    LightClusters clusters;
    const Camera camera;
    clusters.build(camera, 1.f, std::vector{Light{.position = {0.f, 0.f, -20.f}, .range = 0.5f}});
    CHECK(clusters.indices().size() >= 1);
    CHECK(clusters.indices().size() <= 8);
    // Behind the camera, and beside what it sees.
    clusters.build(camera, 1.f,
                   std::vector{Light{.position = {0.f, 0.f, 5.f}, .range = 4.f},
                               Light{.position = {60.f, 0.f, -10.f}, .range = 4.f}});
    CHECK(clusters.indices().empty());
    // Around the camera: everything near it.
    clusters.build(camera, 1.f, std::vector{Light{.range = 1000.f}, Light{.range = 1000.f}});
    CHECK(clusters.indices().size() == size_t{2} * kClusters);
    for (uint32_t i = 0; i < kClusters; i += 97) {
        const std::span<const uint32_t> found = lights_of(clusters, i);
        CHECK(std::set<uint32_t>(found.begin(), found.end()).size() == 2);
    }
}

TEST_CASE("clusters: the sphere around a spot has the whole cone") {
    Rng rng(3);
    for (const float cosine : {0.05f, 0.4f, 0.7f, 0.72f, 0.99f}) {
        const Light light{
            .position = {1.f, 2.f, 3.f}, .range = 5.f, .direction = {0.f, 0.f, -1.f}, .cos_outer = cosine};
        const assets::Sphere sphere = bounds_of(light);
        CHECK(sphere.radius <= light.range * 1.001f);
        for (int i = 0; i < 2000; ++i) {
            const Vec3 offset(rng.range(-5.f, 5.f), rng.range(-5.f, 5.f), rng.range(-5.f, 5.f));
            const float length = glm::length(offset);
            if (length > light.range || glm::dot(offset / length, light.direction) < cosine) {
                continue;
            }
            CHECK(glm::length(light.position + offset - sphere.center) <= sphere.radius * 1.001f);
        }
    }
}

TEST_CASE("clusters: the picture is the same as when every pixel adds every light") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    const Result<MeshId> box = renderer->add_mesh("box", assets::pack(assets::make_box(Vec3(0.5f))));
    const Result<MeshId> sphere = renderer->add_mesh("sphere", assets::pack(assets::make_sphere(0.5f)));
    REQUIRE(box);
    REQUIRE(sphere);
    Frame frame{.lights = random_lights(80, 21), .sun = {.color = Vec3(0.f), .ambient = Vec3(0.02f)}};
    frame.instances.push_back(
        {.transform = glm::scale(glm::translate(Mat4(1.f), Vec3(0.f, -0.5f, -8.f)), Vec3(30.f, 1.f, 40.f)),
         .mesh = *box});
    for (int i = 0; i < 24; ++i) {
        const int row = i / 6;
        const Vec3 at(static_cast<float>(i % 6) * 4.f - 10.f, 0.8f, 4.f - 7.f * static_cast<float>(row));
        frame.instances.push_back({.transform = glm::scale(glm::translate(Mat4(1.f), at), Vec3(1.6f)),
                                   .mesh = i % 2 == 0 ? *box : *sphere});
    }
    for (const uint32_t views : {1u, 3u, 4u}) {
        CAPTURE(views);
        frame.views.clear();
        const std::vector<Rect> rects = split_screen(views);
        for (uint32_t i = 0; i < views; ++i) {
            const Vec3 eye(static_cast<float>(i) * 5.f - 6.f, 2.5f, 11.f - static_cast<float>(i) * 6.f);
            frame.views.push_back({.camera = look_from(eye, {0.f, 0.f, -10.f}), .rect = rects[i]});
        }
        frame.quality = assets::QualityProfile{}.of(views);
        constexpr platform::Extent kSize{.width = 480, .height = 270};
        REQUIRE(renderer->replace_shader("scene", shaders::scene()));
        const Result<assets::Picture> near_ones = renderer->capture(frame, kSize);
        REQUIRE(renderer->replace_shader("scene", shaders::every_light()));
        const Result<assets::Picture> all = renderer->capture(frame, kSize);
        REQUIRE(near_ones);
        REQUIRE(all);
        size_t different = 0;
        int largest = 0;
        size_t lit = 0;
        for (size_t i = 0; i < all->rgba.size(); ++i) {
            const int difference = std::abs(int{all->rgba[i]} - int{near_ones->rgba[i]});
            different += difference > 0 ? 1 : 0;
            largest = std::max(largest, difference);
            lit += i % 4 != 3 && all->rgba[i] > 100 ? 1 : 0;
        }
        CHECK(lit > all->rgba.size() / 20); // the picture is not just dark
        CHECK(largest <= 1);
        CHECK(different < 20);
    }
}
