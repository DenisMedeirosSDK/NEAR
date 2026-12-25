#include "render/renderer.h"
#include "render/sun.h"
#include "sim/rng.h"
#include "support/gpu.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <ostream>
#include <vector>

using namespace nr;
using namespace nr::render;

namespace {

constexpr float kAspect = 16.f / 9.f;

std::vector<Cascade> cascades(const Camera& camera, const Vec3& direction = {-0.4f, -1.f, -0.6f}) {
    std::vector<Cascade> all;
    sun_cascades(camera, kAspect, direction, {}, all);
    return all;
}

} // namespace

TEST_CASE("sun: every point that the camera sees is in a picture of the sun, near ones in more detail") {
    const Camera camera = look_from({3.f, 2.f, 7.f}, {-4.f, 1.f, -9.f});
    const assets::Quality quality;
    const std::vector<Cascade> all = cascades(camera);
    REQUIRE(all.size() == quality.sun_cascades);
    for (size_t i = 1; i < all.size(); ++i) {
        CHECK(all[i].texel > all[i - 1].texel * 1.3f);
    }
    CHECK(all[0].texel < 0.01f);

    Rng rng(5);
    const float slope = std::tan(camera.fov_y * 0.5f);
    const float edge =
        1.f - 2.f * static_cast<float>(kCascadeBorder - 1) / static_cast<float>(quality.sun_shadow_size);
    size_t outside = 0;
    for (int i = 0; i < 20'000; ++i) {
        const float depth = rng.range(camera.z_near, quality.sun_shadow_distance);
        const Vec3 local(rng.range(-1.f, 1.f) * slope * kAspect * depth, rng.range(-1.f, 1.f) * slope * depth,
                         -depth);
        const Vec4 point(camera.position + camera.rotation * local, 1.f);
        outside += std::ranges::any_of(all,
                                       [&](const Cascade& cascade) {
                                           const Vec4 clip = cascade.world_to_clip * point;
                                           return std::abs(clip.x) <= edge && std::abs(clip.y) <= edge &&
                                                  clip.z > 0.f && clip.z <= 1.f;
                                       })
                       ? 0
                       : 1;
    }
    CHECK(outside == 0);
}

TEST_CASE("sun: a pixel covers the same piece of the world wherever the camera goes") {
    const Vec3 point(1.234f, 0.5f, -3.21f);
    const auto half_size = static_cast<float>(assets::Quality{}.sun_shadow_size) * 0.5f;
    const std::vector<Cascade> first = cascades(look_from({0.f, 2.f, 5.f}, {0.f, 0.f, -10.f}));
    Rng rng(9);
    for (int step = 1; step < 200; ++step) {
        const Vec3 eye(static_cast<float>(step) * 0.013f, 2.f + rng.range(-0.5f, 0.5f), 5.f);
        const std::vector<Cascade> now =
            cascades(look_from(eye, {rng.range(-9.f, 9.f), rng.range(-2.f, 2.f), -10.f}));
        for (size_t i = 0; i < now.size(); ++i) {
            CHECK(now[i].texel == first[i].texel);
            const Vec4 before = first[i].world_to_clip * Vec4(point, 1.f);
            const Vec4 after = now[i].world_to_clip * Vec4(point, 1.f);
            for (int axis = 0; axis < 2; ++axis) {
                const float moved = (after[axis] - before[axis]) * half_size; // in pixels
                CHECK(std::abs(moved - std::round(moved)) < 0.02f);
            }
        }
    }
}

TEST_CASE("sun: a far model, drawn with less detail than in its shadow, does not shade itself") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    const Result<MeshId> ball = renderer->add_mesh("ball", assets::make_round(0.9f, 0.f));
    REQUIRE(ball);
    Frame frame{.instances = {{.mesh = *ball}}};
    // From the side of the sun, so that everything in the picture is lit.
    const Vec3 to_sun = -glm::normalize(frame.sun.direction);
    // A lamp there would do the same.
    const Light lamp{.position = to_sun * 6.f, .range = 20.f, .color = Vec3(60.f), .shadow = true};
    for (const bool by_lamp : {false, true}) {
        CAPTURE(by_lamp);
        if (by_lamp) {
            frame.sun.color = Vec3(0.f);
            frame.lights = {lamp};
        }
        for (const uint32_t size : {60u, 100u, 200u}) {
            CAPTURE(size);
            frame.views = {{.camera = look_from(to_sun * 9.f, Vec3(0.f))}};
            const platform::Extent extent{.width = size, .height = size};
            frame.quality.sun_cascades = 4;
            const Result<assets::Picture> with = renderer->capture(frame, extent);
            frame.quality.sun_cascades = 0;
            Frame open = frame;
            for (Light& light : open.lights) {
                light.shadow = false;
            }
            const Result<assets::Picture> without = renderer->capture(open, extent);
            REQUIRE(with);
            REQUIRE(without);
            int darker = 0;
            for (size_t i = 0; i < with->rgba.size(); ++i) {
                darker += int{without->rgba[i]} - int{with->rgba[i]} > 6 ? 1 : 0;
            }
            CHECK(darker == 0);
        }
    }
}

TEST_CASE("sun: a box hides the floor behind it, and a surface does not shade itself") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    const Result<MeshId> box = renderer->add_mesh("box", assets::pack(assets::make_box(Vec3(0.5f))));
    const Result<MeshId> sphere = renderer->add_mesh("sphere", assets::pack(assets::make_sphere(0.5f)));
    REQUIRE(box);
    REQUIRE(sphere);
    constexpr platform::Extent kSize{.width = 200, .height = 200};
    const auto capture = [&](const Frame& frame) {
        const Result<assets::Picture> picture = renderer->capture(frame, kSize);
        REQUIRE(picture);
        return *picture;
    };
    Frame frame;
    frame.instances = {
        {.transform = glm::scale(glm::translate(Mat4(1.f), Vec3(0.f, -0.5f, 0.f)), Vec3(200.f, 1.f, 200.f)),
         .mesh = *box}};

    // The floor alone, seen low so that it goes far past every picture of the sun, under a high and a low
    // sun.
    frame.views = {{.camera = look_from({0.f, 3.f, 0.f}, {0.f, 0.f, -12.f})}};
    for (const Vec3& direction : {Vec3(-0.4f, -1.f, -0.6f), Vec3(1.f, -0.25f, 0.3f), Vec3(0.f, -1.f, 0.f)}) {
        CAPTURE(direction.y);
        frame.sun.direction = direction;
        frame.quality.sun_cascades = 4;
        const assets::Picture with = capture(frame);
        frame.quality.sun_cascades = 0;
        const assets::Picture without = capture(frame);
        int worst = 0;
        for (size_t i = 0; i < with.rgba.size(); ++i) {
            worst = std::max(worst, std::abs(int{with.rgba[i]} - int{without.rgba[i]}));
        }
        CHECK(worst <= 1);
    }

    // From straight above, 10 m wide: a pixel is 5 cm. A box of 1 m under a sun at 45 degrees hides 1 m of
    // floor.
    frame.sun.direction = {1.f, -1.f, 0.f};
    frame.views = {{.camera = look_from({0.f, 8.6602540f, 0.f}, Vec3(0.f))}};
    frame.instances.push_back({.transform = glm::translate(Mat4(1.f), Vec3(0.f, 0.5f, 0.f)), .mesh = *box});
    for (const uint32_t count : {1u, 2u, 4u}) {
        CAPTURE(count);
        frame.quality.sun_cascades = count;
        const assets::Picture picture = capture(frame);
        const auto color = [&](float x, float z) {
            return int{picture.at(static_cast<uint32_t>(100.f + x * 20.f),
                                  static_cast<uint32_t>(100.f + z * 20.f))[0]};
        };
        const int lit = color(-3.f, 0.f);
        const int dark = color(1.f, 0.f);
        CHECK(lit > dark + 40);
        for (const float x : {0.75f, 1.3f}) {
            CHECK(std::abs(color(x, 0.35f) - dark) <= 3);
            CHECK(std::abs(color(x, 0.7f) - lit) <= 3);
        }
        CHECK(std::abs(color(1.7f, 0.f) - lit) <= 3);
        CHECK(std::abs(color(-0.7f, 0.f) - lit) <= 3);
    }

    // High above, and outside of what the camera sees.
    frame.instances[1].transform = glm::translate(Mat4(1.f), Vec3(-60.f, 60.f, 0.f));
    CHECK(capture(frame).at(100, 100)[0] < capture(frame).at(20, 100)[0] - 40);
}
