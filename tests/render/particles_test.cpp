// Particles as they are drawn: order, what hides them, light, and how many each view shows.

#include "assets/mesh.h"
#include "render/particles.h"
#include "render/renderer.h"
#include "support/gpu.h"
#include "support/reference.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <ostream>
#include <vector>

using namespace nr;
using namespace nr::render;

namespace {

constexpr platform::Extent kSize{.width = 100, .height = 100};

template <class T>
T must(const Result<T>& result) {
    REQUIRE_MESSAGE(result, (result ? "" : result.error().to_string()));
    return *result;
}

// The camera looks down -Z from the origin, at particles 5 meters away.
Frame night() {
    Frame frame;
    frame.views = {{}};
    frame.sun.color = Vec3(0.f);
    frame.sun.ambient = Vec3(0.f);
    frame.sky = Vec3(0.f);
    return frame;
}

std::array<int, 3> middle(Renderer& renderer, const Frame& frame) {
    const auto& pixel = must(renderer.capture(frame, kSize)).at(50, 50);
    return {pixel[0], pixel[1], pixel[2]};
}

} // namespace

TEST_CASE("particles: they are sorted from far to near, the same ones in the order given") {
    std::vector<uint32_t> order;
    std::vector<uint32_t> spare;
    sort_far_first(std::vector<float>{}, order, spare);
    CHECK(order.empty());
    sort_far_first(std::vector<float>{3.f, 100.f, 0.01f, 3.f, 5000.f, 7.f}, order, spare);
    CHECK(order == std::vector<uint32_t>{4, 1, 5, 0, 3, 2});
    std::vector<float> many;
    many.reserve(5000);
    uint32_t next = 1;
    for (int i = 0; i < 5000; ++i) {
        next = next * 1664525u + 1013904223u;
        many.push_back(0.1f + static_cast<float>(next >> 16) * 0.001f);
    }
    sort_far_first(many, order, spare);
    REQUIRE(order.size() == many.size());
    for (size_t i = 1; i < order.size(); ++i) {
        CHECK(many[order[i - 1]] >= many[order[i]] * 0.999f);
    }
    std::ranges::sort(order);
    CHECK(std::ranges::adjacent_find(order) == order.end());
}

TEST_CASE("particles: the near one covers the far one, whatever the order of the list") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    Frame frame = night();
    const Particle red{.position = {0.f, 0.f, -5.f},
                       .size = 2.f,
                       .color = {1.f, 0.f, 0.f},
                       .strength = 0.5f,
                       .shape = assets::ParticleShape::Disc};
    Particle green = red;
    green.position.z = -8.f;
    green.color = {0.f, 1.f, 0.f};
    for (const bool near_first : {true, false}) {
        frame.particles = near_first ? std::vector{red, green} : std::vector{green, red};
        const std::array<int, 3> color = middle(*renderer, frame);
        CHECK(color[0] > 150);
        CHECK(color[1] < 10);
    }
    // Glow does not cover: it adds.
    frame.particles[0].glow = 1.f;
    frame.particles[1].glow = 1.f;
    const std::array<int, 3> both = middle(*renderer, frame);
    CHECK(both[0] > 150);
    CHECK(both[1] > 150);
    // Something in front hides them.
    const MeshId box = must(renderer->add_mesh("box", assets::pack(assets::make_box(Vec3(0.5f)))));
    frame.instances = {{.transform = glm::translate(Mat4(1.f), Vec3(0.f, 0.f, -3.f)), .mesh = box}};
    CHECK(middle(*renderer, frame) == std::array<int, 3>{0, 0, 0});
    CHECK(renderer->view_stats().at(0).particles == 2);
}

TEST_CASE("particles: without a light of their own, the scene lights them, and shadows reach them") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    Frame frame = night();
    frame.particles = {{.position = {0.f, 0.f, -5.f}, .size = 2.f, .shape = assets::ParticleShape::Disc}};
    CHECK(middle(*renderer, frame)[0] < 3);
    // A red lamp near it, one that does not reach it, and then a box between.
    frame.lights = {
        {.position = {0.f, 3.f, -5.f}, .range = 8.f, .color = Vec3(20.f, 0.f, 0.f), .shadow = true},
        {.position = {0.f, 0.f, -20.f}, .range = 8.f, .color = Vec3(0.f, 90.f, 0.f)}};
    const std::array<int, 3> lit = middle(*renderer, frame);
    CHECK(lit[0] > 100);
    CHECK(lit[1] < 60); // only what the tone mapping turns to white
    const MeshId box = must(renderer->add_mesh("box", assets::pack(assets::make_box(Vec3(0.5f)))));
    frame.instances = {{.transform = glm::translate(Mat4(1.f), Vec3(0.f, 1.8f, -5.f)), .mesh = box}};
    CHECK(middle(*renderer, frame)[0] < 5);
    // The same with the sun, straight from above.
    frame.lights.clear();
    frame.sun.color = Vec3(3.f);
    frame.sun.direction = {0.f, -1.f, 0.f};
    CHECK(middle(*renderer, frame)[0] < 5);
    frame.instances.clear();
    CHECK(middle(*renderer, frame)[0] > 100);
}

TEST_CASE("particles: each view draws its share of the ones it sees") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    Frame frame = night();
    for (int i = 0; i < 200; ++i) {
        frame.particles.push_back({.position = {static_cast<float>(i % 10) * 0.1f, 0.f, i < 100 ? -5.f : 5.f},
                                   .size = 0.1f,
                                   .rank = static_cast<float>(i % 100) / 100.f});
    }
    const std::vector<Rect> halves = split_screen(2);
    Camera behind;
    behind.rotation = quat_from_axis_angle(kUp, kPi);
    frame.views = {{.rect = halves[0]}, {.camera = behind, .rect = halves[1]}};
    frame.quality.particles = 0.75f;
    must(renderer->capture(frame, kSize));
    CHECK(renderer->view_stats().at(0).particles == 75);
    CHECK(renderer->view_stats().at(1).particles == 75);
    frame.quality.particles = 0.f;
    must(renderer->capture(frame, kSize));
    CHECK(renderer->view_stats().at(0).particles == 0);
}

TEST_CASE("image: particles of every shape") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    const MeshId box = must(renderer->add_mesh("box", assets::pack(assets::make_box(Vec3(0.5f)))));
    Frame frame;
    frame.instances = {
        {.transform = glm::scale(glm::translate(Mat4(1.f), Vec3(0.f, -0.5f, 0.f)), Vec3(12.f, 1.f, 8.f)),
         .tint = {0.3f, 0.3f, 0.32f, 1.f},
         .mesh = box},
        {.transform = glm::translate(Mat4(1.f), Vec3(-1.2f, 0.5f, -0.6f)),
         .tint = {0.2f, 0.3f, 0.7f, 1.f},
         .mesh = box}};
    for (int i = 0; i < 7; ++i) {
        const auto at = static_cast<float>(i);
        const Vec3 shift(at * 0.22f, 0.f, 0.f);
        // Dust on the ground, through a box, sparks, papers, and a flame over smoke.
        frame.particles.push_back({.position = Vec3(-3.4f, 0.1f, 0.8f) + shift,
                                   .size = 0.6f,
                                   .color = {0.6f, 0.55f, 0.45f},
                                   .opacity = 0.6f});
        frame.particles.push_back({.position = Vec3(-1.9f, 0.7f, -0.6f) + shift,
                                   .size = 0.35f,
                                   .color = {0.8f, 0.2f, 0.1f},
                                   .shape = assets::ParticleShape::Disc});
        const Vec3 way = quat_from_axis_angle(kForward, at * 0.8f) * kUp;
        frame.particles.push_back({.position = Vec3(0.9f, 1.f, 0.f) + way * 0.4f,
                                   .size = 0.05f,
                                   .color = {1.f, 0.6f, 0.2f},
                                   .stretch = way * 0.4f,
                                   .glow = 1.f,
                                   .strength = 4.f});
        frame.particles.push_back({.position = Vec3(1.9f, 0.3f + at * 0.2f, 0.f) + shift * 0.5f,
                                   .size = 0.22f,
                                   .color = {0.9f, 0.7f, 0.1f},
                                   .angle = at * 0.7f,
                                   .shape = assets::ParticleShape::Paper});
        frame.particles.push_back({.position = Vec3(3.4f, 0.8f + at * 0.2f, 0.f),
                                   .size = 0.5f + at * 0.1f,
                                   .color = Vec3(0.35f),
                                   .opacity = 0.4f});
        frame.particles.push_back({.position = Vec3(3.4f, 0.2f + at * 0.08f, 0.1f),
                                   .size = 0.5f - at * 0.05f,
                                   .color = {1.f, 0.35f, 0.06f},
                                   .opacity = 0.5f,
                                   .glow = 0.9f,
                                   .strength = 1.5f});
    }
    frame.views = {{.camera = look_from({0.f, 2.f, 5.f}, {0.f, 0.6f, 0.f})}};
    check_reference("particles", must(renderer->capture(frame, {.width = 480, .height = 270})),
                    renderer->gpu());
}
