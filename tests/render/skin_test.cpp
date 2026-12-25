// Meshes in a pose, moved by the GPU, against the same mesh moved here.

#include "assets/mesh.h"
#include "assets/skeleton.h"
#include "render/renderer.h"
#include "support/gpu.h"

#include <doctest/doctest.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <ostream>
#include <vector>

using namespace nr;
using namespace nr::assets;
using namespace nr::render;

namespace {

constexpr float kHeight = 2.f;
constexpr Sphere kReach{.center = {0.f, 1.f, 0.f}, .radius = 2.5f}; // of any pose used here

// A post of 2 m whose rings follow four joints, one above the other, each vertex between two of them.
Mesh make_post(uint32_t rings, uint32_t sides) {
    MeshData mesh;
    for (uint32_t ring = 0; ring <= rings; ++ring) {
        const float up = static_cast<float>(ring) / static_cast<float>(rings);
        for (uint32_t side = 0; side <= sides; ++side) {
            const float turn = 2.f * kPi * static_cast<float>(side) / static_cast<float>(sides);
            const Vec3 out{std::sin(turn), 0.f, std::cos(turn)};
            mesh.vertices.push_back({.position = out * 0.25f + kUp * (up * kHeight),
                                     .u = static_cast<float>(side) / static_cast<float>(sides),
                                     .normal = out,
                                     .v = up});
            const float joint = std::min(up * 3.f, 2.999f);
            const auto below = static_cast<uint8_t>(joint);
            const auto above = static_cast<uint8_t>(std::lround((joint - std::floor(joint)) * 255.f));
            mesh.skin.push_back({.joints = {below, static_cast<uint8_t>(below + 1), 0, 0},
                                 .weights = {static_cast<uint8_t>(255 - above), above, 0, 0}});
        }
    }
    for (uint32_t ring = 0; ring < rings; ++ring) {
        for (uint32_t side = 0; side < sides; ++side) {
            const uint32_t a = ring * (sides + 1) + side;
            const uint32_t b = a + sides + 1;
            mesh.indices.insert(mesh.indices.end(), {a, a + 1, b, a + 1, b + 1, b});
        }
    }
    Mesh packed = pack(mesh);
    packed.bounds = kReach;
    return packed;
}

// Each joint turned by the same angle over the one below.
std::vector<Mat4> bent(float radians) {
    std::vector<Mat4> joints;
    Mat4 place(1.f);
    for (int i = 0; i < 4; ++i) {
        const Vec3 at = kUp * (kHeight * static_cast<float>(i) / 3.f);
        place = place * glm::translate(Mat4(1.f), at) *
                glm::mat4_cast(quat_from_axis_angle(glm::normalize(Vec3(0.3f, 0.f, 1.f)), radians)) *
                glm::translate(Mat4(1.f), -at);
        joints.push_back(place);
    }
    return joints;
}

// What the shader does, vertex by vertex.
Mesh posed(const Mesh& mesh, const std::vector<Mat4>& joints) {
    MeshData moved{.vertices = {}, .indices = mesh.indices};
    for (uint32_t i = 0; i < mesh.vertices.size(); ++i) {
        Vertex vertex = unpack(mesh, i);
        vertex.position = skinned(vertex.position, mesh.skin[i], joints);
        Vec3 normal(0.f);
        for (size_t k = 0; k < 4; ++k) {
            normal += Mat3(joints[mesh.skin[i].joints[k]]) * vertex.normal *
                      (static_cast<float>(mesh.skin[i].weights[k]) / 255.f);
        }
        vertex.normal = normal;
        moved.vertices.push_back(vertex);
    }
    return pack(moved, {.origin = kReach.center - kReach.radius, .size = 2.f * kReach.radius});
}

struct Difference {
    int largest = 0;
    size_t pixels = 0; // that differ by more than rounding
};

Difference difference_of(const Picture& a, const Picture& b) {
    Difference difference;
    for (size_t i = 0; i < a.rgba.size(); i += 4) {
        int here = 0;
        for (size_t channel = i; channel < i + 3; ++channel) {
            here = std::max(here, std::abs(int{a.rgba[channel]} - int{b.rgba[channel]}));
        }
        difference.largest = std::max(difference.largest, here);
        difference.pixels += here > 3 ? 1 : 0;
    }
    return difference;
}

constexpr platform::Extent kSize{.width = 480, .height = 270};

Picture picture_of(Renderer& renderer, const Frame& frame) {
    Result<Picture> picture = renderer.capture(frame, kSize);
    REQUIRE_MESSAGE(picture, (picture ? "" : picture.error().to_string()));
    return std::move(*picture);
}

} // namespace

TEST_CASE("skin: the picture is that of the mesh moved by the CPU, in every view and shadow") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    const Mesh mesh = make_post(24, 24);
    const std::vector<std::vector<Mat4>> poses{bent(0.f), bent(0.35f), bent(-0.5f)};
    const Result<MeshId> post = renderer->add_mesh("post", mesh);
    const Result<MeshId> floor = renderer->add_mesh("floor", pack(make_box({6.f, 0.1f, 6.f})));
    REQUIRE(post);
    REQUIRE(floor);
    // Both frames have the same things in the same places, one with joints and the other with moved meshes.
    Frame by_gpu;
    by_gpu.lights = {{.position = {0.f, 3.5f, 2.f}, .range = 9.f, .color = Vec3(9.f), .shadow = true}};
    for (const Rect& rect : split_screen(2)) {
        const float side = rect.x == 0.f ? -1.f : 1.f;
        by_gpu.views.push_back({.camera = look_from({4.f * side, 3.f, 5.f}, {0.f, 0.8f, 0.f}), .rect = rect});
    }
    by_gpu.instances = {{.transform = glm::translate(Mat4(1.f), Vec3(0.f, -0.1f, 0.f)), .mesh = *floor}};
    Frame by_cpu = by_gpu;
    for (size_t i = 0; i < poses.size(); ++i) {
        const Mat4 place = glm::translate(Mat4(1.f), Vec3(1.6f * (static_cast<float>(i) - 1.f), 0.f, 0.f)) *
                           glm::mat4_cast(quat_from_axis_angle(kUp, 0.4f * static_cast<float>(i)));
        const Result<MeshId> moved = renderer->add_mesh("moved post", posed(mesh, poses[i]));
        REQUIRE(moved);
        by_cpu.instances.push_back({.transform = place, .mesh = *moved});
        by_gpu.instances.push_back({.transform = place,
                                    .mesh = *post,
                                    .first_joint = static_cast<uint32_t>(by_gpu.joints.size()),
                                    .joint_count = 4});
        by_gpu.joints.insert(by_gpu.joints.end(), poses[i].begin(), poses[i].end());
    }
    const Picture expected = picture_of(*renderer, by_cpu);
    CHECK(renderer->meshes_posed() == 0);
    const Picture found = picture_of(*renderer, by_gpu);
    CHECK(renderer->meshes_posed() == 3); // once each, for two views, the sun and the lamp
    const Difference difference = difference_of(found, expected);
    CAPTURE(difference.largest);
    CHECK(difference.pixels <= 20); // of 129,600: edges that rounding moves across a sample

    // The pose is what makes it: without it, the picture is another.
    Frame straight = by_gpu;
    for (Instance& instance : straight.instances) {
        instance.joint_count = 0;
    }
    CHECK(difference_of(picture_of(*renderer, straight), expected).pixels > 1000);
}

TEST_CASE("skin: a pose that changes redraws the shadow, and one that nobody shows costs nothing") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    const Result<MeshId> post = renderer->add_mesh("post", make_post(8, 8));
    REQUIRE(post);
    Frame frame{.instances = {{.mesh = *post, .joint_count = 4}},
                .joints = bent(0.2f),
                .lights = {{.position = {0.f, 4.f, 2.f}, .range = 8.f, .shadow = true}},
                .views = {{.camera = look_from({0.f, 1.f, 6.f}, {0.f, 1.f, 0.f})}}};
    picture_of(*renderer, frame);
    CHECK(renderer->shadow_tiles_drawn() == 6);
    picture_of(*renderer, frame);
    CHECK(renderer->shadow_tiles_drawn() == 0);
    frame.joints = bent(0.3f);
    picture_of(*renderer, frame);
    CHECK(renderer->shadow_tiles_drawn() == 6);

    frame.lights.clear();
    frame.sun.color = Vec3(0.f);
    CHECK(renderer->meshes_posed() == 1);
    frame.views[0].camera = look_from({0.f, 1.f, 6.f}, {0.f, 1.f, 12.f}); // the other way
    picture_of(*renderer, frame);
    CHECK(renderer->meshes_posed() == 0);
}

TEST_CASE("skin: a mesh whose skin does not match it is refused, and the room comes back") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    Mesh wrong = make_post(4, 4);
    wrong.skin.pop_back();
    const Result<MeshId> refused = renderer->add_mesh("wrong", wrong);
    REQUIRE_FALSE(refused);
    CHECK(refused.error().message.contains("a skin for 24 vertices of 25"));
    // More than fits at once, if each stayed.
    const Mesh large = make_post(200, 200);
    for (int i = 0; i < 6; ++i) {
        const Result<MeshId> added = renderer->add_mesh("large", large);
        REQUIRE_MESSAGE(added, (added ? "" : added.error().to_string()));
        const std::array parts{Part{.mesh = *added, .material = {}}};
        renderer->remove_model(parts);
    }
}
