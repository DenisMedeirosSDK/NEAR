// Whole pictures against references, one set per GPU (support/reference.h).

#include "assets/cooked.h"
#include "assets/model.h"
#include "cook/texture.h"
#include "render/renderer.h"
#include "support/cooked.h"
#include "support/gpu.h"
#include "support/reference.h"

#include <doctest/doctest.h>
#include <imgui.h>

#include <cmath>
#include <filesystem>
#include <optional>
#include <ostream>
#include <string_view>
#include <vector>

using namespace nr;
using namespace nr::assets;
using namespace nr::render;

namespace {

// A white and gray checkerboard, to see texture coordinates, mips and orientation: the top left square is
// red.
Picture checkerboard() {
    constexpr uint32_t kSize = 128;
    Picture picture{.width = kSize, .height = kSize, .rgba = {}};
    for (uint32_t y = 0; y < kSize; ++y) {
        for (uint32_t x = 0; x < kSize; ++x) {
            const bool first = x < kSize / 4 && y < kSize / 4;
            const uint8_t value = (x / (kSize / 4) + y / (kSize / 4)) % 2 == 0 ? 255 : 90;
            const uint8_t other = first ? uint8_t{40} : value;
            picture.rgba.insert(picture.rgba.end(), {value, other, other, 255});
        }
    }
    return picture;
}

Instance place(MeshId mesh, MaterialId material, const Vec3& position, const Vec4& tint = Vec4(1.f)) {
    return {
        .transform = glm::translate(Mat4(1.f), position), .tint = tint, .mesh = mesh, .material = material};
}

template <class T>
T must(const Result<T>& result) {
    REQUIRE_MESSAGE(result, (result ? "" : result.error().to_string()));
    return *result;
}

} // namespace

TEST_CASE("image: primitives with one and two views") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    const MeshId box = must(renderer->add_mesh("box", pack(make_box(Vec3(0.5f)))));
    const MeshId sphere = must(renderer->add_mesh("sphere", pack(make_sphere(0.5f))));
    const MeshId capsule = must(renderer->add_mesh("capsule", pack(make_capsule(0.3f, 0.5f))));
    const TextureId checker = must(renderer->add_texture("checker", checkerboard()));
    const MaterialId textured = must(renderer->add_material({.color_texture = checker}));
    const MaterialId green = must(renderer->add_material({.base_color = {0.1f, 0.5f, 0.15f, 1.f}}));

    Frame frame;
    frame.instances.push_back(place(box, green, {0.f, -0.55f, 0.f}));
    frame.instances.back().transform = glm::scale(frame.instances.back().transform, Vec3(8.f, 0.1f, 8.f));
    frame.instances.push_back(place(box, textured, {-1.3f, 0.f, 0.f}));
    frame.instances.push_back(place(sphere, textured, {0.f, 0.f, 0.f}));
    frame.instances.push_back(place(capsule, {}, {1.3f, 0.3f, 0.f}, {0.9f, 0.3f, 0.1f, 1.f}));
    frame.instances.push_back(place(box, {}, {0.f, 0.f, -2.f}, {0.2f, 0.3f, 0.9f, 1.f})); // behind the sphere
    frame.instances.push_back(place(box, {}, {0.f, 0.f, 50.f})); // behind every camera
    const Camera front = look_from({0.f, 1.5f, 4.f}, {0.f, 0.f, 0.f});
    const Camera side = look_from({5.f, 2.f, 1.f}, {0.f, 0.f, 0.f});

    frame.views = {{.camera = front}};
    check_reference("primitives_1_view", must(renderer->capture(frame, {.width = 320, .height = 180})),
                    renderer->gpu());

    const std::vector<Rect> halves = split_screen(2);
    frame.views = {{.camera = front, .rect = halves[0]}, {.camera = side, .rect = halves[1], .slot = 1}};
    check_reference("primitives_2_views", must(renderer->capture(frame, {.width = 320, .height = 180})),
                    renderer->gpu());
}

TEST_CASE("image: glTF models with the right orientation, scale and texture") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    Frame frame;
    const auto add = [&](const char* name, const Vec3& position) {
        const Model model = must(load_model(cooked_assets(), name));
        for (const Part& part : must(renderer->add_model(name, model))) {
            frame.instances.push_back(place(part.mesh, part.material, position));
        }
    };
    add("models/axes.glb", {0.f, 0.f, 0.f});
    add("models/crate.glb", {2.f, 0.5f, 0.f});
    frame.views = {{.camera = look_from({4.f, 3.f, 5.f}, {0.8f, 0.7f, 0.5f})}};
    check_reference("models", must(renderer->capture(frame, {.width = 320, .height = 180})), renderer->gpu());
}

TEST_CASE("image: a grid of materials") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    const MeshId sphere = must(renderer->add_mesh("sphere", make_round(0.45f, 0.f)));
    const MeshId box = must(renderer->add_mesh("box", pack(make_box(Vec3(0.42f)))));
    Frame frame;
    // Plastic above, gold below, from polished to rough.
    for (int metallic = 0; metallic < 2; ++metallic) {
        for (int i = 0; i < 6; ++i) {
            const MaterialId material = must(renderer->add_material(
                {.base_color = metallic != 0 ? Vec4(1.f, 0.62f, 0.2f, 1.f) : Vec4(0.6f, 0.05f, 0.04f, 1.f),
                 .metallic = static_cast<float>(metallic),
                 .roughness = static_cast<float>(i) / 5.f}));
            frame.instances.push_back(place(
                sphere, material, {static_cast<float>(i) - 3.f, 0.5f - static_cast<float>(metallic), 0.f}));
        }
    }
    // Domes made only by normals, next to the same with occlusion and rust in the valleys, and a lamp.
    constexpr uint32_t kSize = 128;
    Picture domes{.width = kSize, .height = kSize, .rgba = {}};
    Picture surface{.width = kSize, .height = kSize, .rgba = {}};
    for (uint32_t y = 0; y < kSize; ++y) {
        for (uint32_t x = 0; x < kSize; ++x) {
            const Vec2 at =
                Vec2(static_cast<float>(x % 64) - 31.5f, 31.5f - static_cast<float>(y % 64)) / 26.f;
            const bool inside = glm::length(at) < 1.f;
            const Vec2 slope = inside ? at * 0.8f : Vec2(0.f);
            const auto byte = [](float v) {
                return static_cast<uint8_t>(std::lround((v * 0.5f + 0.5f) * 255.f));
            };
            domes.rgba.insert(domes.rgba.end(), {byte(slope.x), byte(slope.y), 255, 255});
            const uint8_t high = inside ? 255 : 0;
            surface.rgba.insert(surface.rgba.end(), {static_cast<uint8_t>(inside ? 255 : 80),
                                                     static_cast<uint8_t>(inside ? 90 : 255), high, 255});
        }
    }
    const TextureId normals =
        must(renderer->add_texture("domes", cook::make_texture(domes, TextureFormat::Normal)));
    const TextureId worn =
        must(renderer->add_texture("worn", cook::make_texture(surface, TextureFormat::Data)));
    const Vec4 grey(0.5f, 0.5f, 0.5f, 1.f);
    const MaterialId bumpy = must(renderer->add_material({.base_color = grey, .normal_texture = normals}));
    const MaterialId rusty = must(renderer->add_material({.base_color = grey,
                                                          .metallic = 1.f,
                                                          .roughness = 1.f,
                                                          .surface_texture = worn,
                                                          .normal_texture = normals}));
    const MaterialId lamp = must(renderer->add_material(
        {.base_color = {0.f, 0.f, 0.f, 1.f}, .emission = {0.3f, 2.f, 3.f}, .roughness = 1.f}));
    frame.instances.push_back(place(box, bumpy, {3.1f, 0.5f, 0.f}));
    frame.instances.push_back(place(box, rusty, {3.1f, -0.5f, 0.f}));
    frame.instances.push_back(place(sphere, lamp, {4.1f, 0.f, 0.f}));
    frame.sun.direction = {-0.6f, -1.f, -0.8f};
    frame.views = {{.camera = look_from({0.6f, 0.f, 14.f}, {0.6f, 0.f, 0.f})}};
    frame.views[0].camera.fov_y = 0.17f;
    check_reference("materials", must(renderer->capture(frame, {.width = 640, .height = 180})),
                    renderer->gpu());
}

TEST_CASE("image: debug lines and interface over the scene") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    const MeshId box = must(renderer->add_mesh("box", pack(make_box(Vec3(0.5f)))));
    Frame frame{.views = {{.camera = look_from({2.f, 1.5f, 3.f}, {0.f, 0.f, 0.f})}}};
    frame.instances.push_back(place(box, {}, {0.f, 0.f, 0.f}, {0.5f, 0.5f, 0.5f, 1.f}));
    // The edges of the box: the three behind it are darker.
    for (const float a : {-0.5f, 0.5f}) {
        for (const float b : {-0.5f, 0.5f}) {
            frame.lines.push_back({.from = {-0.5f, a, b}, .to = {0.5f, a, b}, .color = {1.f, 0.f, 0.f}});
            frame.lines.push_back({.from = {a, -0.5f, b}, .to = {a, 0.5f, b}, .color = {0.f, 1.f, 0.f}});
            frame.lines.push_back({.from = {a, b, -0.5f}, .to = {a, b, 0.5f}, .color = {0.f, 0.2f, 1.f}});
        }
    }
    constexpr platform::Extent kSize{.width = 320, .height = 180};
    renderer->begin_ui({}, kSize, 1.f / 60.f); // dropped: nothing drew it
    renderer->begin_ui({}, kSize, 1.f / 60.f);
    ImGui::SetNextWindowPos({8.f, 8.f});
    ImGui::SetNextWindowSize({120.f, 64.f}); // with an automatic height, ImGui hides it for one frame
    ImGui::Begin("Panel");
    ImGui::TextUnformatted("text 123");
    ImGui::ProgressBar(0.5f);
    ImGui::End();
    const Picture with = must(renderer->capture(frame, kSize));
    CHECK(with.at(20, 14) != with.at(300, 14)); // the title bar
    check_reference("debug", with, renderer->gpu());

    // The interface lasts one frame, and the GPU times arrive when the frame's slot comes around again.
    const Picture without = must(renderer->capture(frame, kSize));
    CHECK(without.at(20, 14) == without.at(300, 14));
    static_cast<void>(must(renderer->capture(frame, kSize)));
    const std::vector<GpuTime> times = renderer->gpu_times();
    std::vector<std::string_view> passes;
    passes.reserve(times.size());
    for (const GpuTime& time : times) {
        passes.emplace_back(time.pass);
    }
    REQUIRE(passes ==
            std::vector<std::string_view>{"frame", "sun", "prepass", "scene", "tonemap", "ui", "copy"});
    CHECK(times[0].milliseconds >= times[1].milliseconds);
    CHECK(times[0].milliseconds > 0.0);
}

TEST_CASE("image: lamps and spots") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    const MeshId box = must(renderer->add_mesh("box", pack(make_box(Vec3(0.5f)))));
    const MeshId sphere = must(renderer->add_mesh("sphere", pack(make_sphere(0.5f))));
    Frame frame{.sun = {.color = Vec3(0.f), .ambient = Vec3(0.03f)}};
    frame.instances.push_back(place(box, {}, {0.f, -0.05f, 0.f}));
    frame.instances.back().transform = glm::scale(frame.instances.back().transform, Vec3(10.f, 0.1f, 8.f));
    for (const float x : {-2.5f, 0.f, 2.5f}) {
        frame.instances.push_back(place(x == 0.f ? box : sphere, {}, {x, 0.5f, 0.f}));
    }
    // One of each primary color where they mix, and a spot from above that ends in a circle on the floor.
    frame.lights = {{.position = {-1.3f, 1.2f, 0.9f}, .range = 4.f, .color = {5.f, 0.4f, 0.2f}},
                    {.position = {1.3f, 1.2f, 0.9f}, .range = 4.f, .color = {0.2f, 0.6f, 5.f}},
                    {.position = {0.f, 3.f, 1.6f},
                     .range = 5.f,
                     .color = {8.f, 18.f, 8.f},
                     .cos_inner = 0.96f,
                     .cos_outer = 0.94f}};
    frame.views = {{.camera = look_from({0.f, 3.f, 5.f}, {0.f, 0.3f, 0.f})}};
    check_reference("lamps", must(renderer->capture(frame, {.width = 320, .height = 180})), renderer->gpu());
}

TEST_CASE("image: shadows of a lamp and of a spot") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    const MeshId box = must(renderer->add_mesh("box", pack(make_box(Vec3(0.5f)))));
    const MeshId sphere = must(renderer->add_mesh("sphere", pack(make_sphere(0.5f))));
    Frame frame{.sun = {.color = Vec3(0.f), .ambient = Vec3(0.06f)}};
    frame.instances.push_back(place(box, {}, {0.f, -0.05f, 0.f}));
    frame.instances.back().transform = glm::scale(frame.instances.back().transform, Vec3(12.f, 0.1f, 9.f));
    for (int i = 0; i < 8; ++i) {
        const float turn = static_cast<float>(i) * 0.785398f + 0.3f;
        frame.instances.push_back(
            place(i % 2 == 0 ? box : sphere, {}, {std::cos(turn) * 2.f - 1.2f, 0.5f, std::sin(turn) * 2.f}));
        frame.instances.back().transform =
            glm::scale(frame.instances.back().transform, Vec3(0.5f, 1.f, 0.5f));
    }
    frame.instances.push_back(place(sphere, {}, {3.2f, 0.8f, 0.6f}));
    frame.lights = {{.position = {-1.2f, 0.9f, 0.f}, .range = 7.f, .color = {6.f, 4.f, 2.f}, .shadow = true},
                    {.position = {4.6f, 3.4f, 2.f},
                     .range = 8.f,
                     .color = {10.f, 16.f, 24.f},
                     .direction = glm::normalize(Vec3(-1.4f, -3.f, -1.4f)),
                     .cos_inner = 0.9f,
                     .cos_outer = 0.86f,
                     .shadow = true}};
    frame.views = {{.camera = look_from({0.f, 5.f, 6.f}, {0.f, 0.f, 0.3f})}};
    check_reference("shadows", must(renderer->capture(frame, {.width = 480, .height = 270})),
                    renderer->gpu());
}

TEST_CASE("image: textures laid in meters on boxes of any size") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    // The red square is at the top left of every meter, counted from a corner of the box, and stays square.
    const TextureId squares = must(renderer->add_texture("squares", checkerboard()));
    const MaterialId meter =
        must(renderer->add_material({.roughness = 1.f, .color_texture = squares, .tile_meters = 1.f}));
    const MeshId box = must(renderer->add_mesh("box", pack(make_box(Vec3(0.5f)))));
    Frame frame{.sun = {.direction = {-0.3f, -1.f, -0.7f}}, .sky = {0.f, 0.02f, 0.05f}};
    const auto add = [&](Vec3 at, Vec3 size) {
        frame.instances.push_back(place(box, meter, at));
        frame.instances.back().transform = glm::scale(frame.instances.back().transform, size);
    };
    add({0.f, -0.1f, 0.f}, {6.f, 0.2f, 4.f});
    add({-1.5f, 1.f, -0.5f}, {1.f, 2.f, 1.f});
    add({1.f, 0.5f, -0.5f}, {3.f, 1.f, 0.5f});
    frame.views = {{.camera = look_from({2.f, 3.f, 5.f}, {0.f, 0.5f, 0.f})}};
    check_reference("meters", must(renderer->capture(frame, {.width = 480, .height = 270})), renderer->gpu());
}
