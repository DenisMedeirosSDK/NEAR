#include "assets/mesh.h"
#include "render/frame.h"

#include <doctest/doctest.h>

#include <array>
#include <ostream>

using namespace nr;
using namespace nr::assets;
using namespace nr::render;

namespace {

// Closed, wound outward around the origin, with unit normals that agree with the triangles.
void check_solid(const MeshData& mesh) {
    float volume = 0.f;
    for (size_t i = 0; i < mesh.indices.size(); i += 3) {
        const Vertex& a = mesh.vertices.at(mesh.indices[i]);
        const Vertex& b = mesh.vertices.at(mesh.indices[i + 1]);
        const Vertex& c = mesh.vertices.at(mesh.indices[i + 2]);
        const Vec3 face = glm::cross(b.position - a.position, c.position - a.position);
        CHECK(glm::length(face) > 1e-6f);
        CHECK(glm::dot(face, a.normal + b.normal + c.normal) > 0.f);
        volume += glm::dot(a.position, glm::cross(b.position, c.position)) / 6.f;
    }
    CHECK(volume > 0.f);
    for (const Vertex& vertex : mesh.vertices) {
        CHECK(glm::length(vertex.normal) == doctest::Approx(1.f));
    }
}

} // namespace

TEST_CASE("mesh: primitives are closed and wound outward") {
    check_solid(make_box({0.5f, 1.f, 2.f}));
    check_solid(make_sphere(0.5f, 12, 6));
    check_solid(make_capsule(0.5f, 1.f, 12, 6));
}

TEST_CASE("mesh: bounding spheres contain the primitives") {
    CHECK(bounding_sphere(make_box({3.f, 4.f, 0.f})).radius == doctest::Approx(5.f));
    CHECK(bounding_sphere(make_sphere(2.f)).radius == doctest::Approx(2.f));
    CHECK(bounding_sphere(make_capsule(0.5f, 1.f)).radius == doctest::Approx(1.5f));
    const Sphere moved = transformed({.center = {1.f, 0.f, 0.f}, .radius = 1.f},
                                     glm::translate(Mat4(1.f), Vec3(0.f, 5.f, 0.f)) *
                                         glm::scale(Mat4(1.f), Vec3(2.f, 3.f, 1.f)));
    CHECK(moved.center == Vec3(2.f, 5.f, 0.f));
    CHECK(moved.radius == doctest::Approx(3.f));
}

TEST_CASE("frame: the camera sees what is ahead, with depth 1 near and 0 far") {
    const Camera camera = look_from({0.f, 0.f, 5.f}, {0.f, 0.f, 0.f});
    const Mat4 clip = world_to_clip(camera, 1.f);
    const auto project = [&](const Vec3& point) {
        const Vec4 p = clip * Vec4(point, 1.f);
        return Vec3(p) / p.w;
    };
    CHECK(project({0.f, 0.f, 4.9f}).z == doctest::Approx(1.f));
    CHECK(project({0.f, 0.f, -10000.f}).z == doctest::Approx(0.f).epsilon(0.001));
    CHECK(project({1.f, 0.f, 0.f}).x > 0.f);
    CHECK(project({0.f, 1.f, 0.f}).y > 0.f);
}

TEST_CASE("frame: culling keeps what touches the view") {
    const Frustum frustum(world_to_clip(look_from({0.f, 0.f, 5.f}, {0.f, 0.f, 0.f}), 1.f));
    CHECK(frustum.touches({.center = {0.f, 0.f, 0.f}, .radius = 0.1f}));
    CHECK(frustum.touches({.center = {0.f, 0.f, -100000.f}, .radius = 0.1f})); // no far plane
    CHECK_FALSE(frustum.touches({.center = {0.f, 0.f, 6.f}, .radius = 0.5f})); // behind
    CHECK(frustum.touches({.center = {0.f, 0.f, 6.f}, .radius = 2.f}));
    // At 5 m and 30 degrees to each side, the edge is at 2.89 m.
    CHECK_FALSE(frustum.touches({.center = {4.f, 0.f, 0.f}, .radius = 0.5f}));
    CHECK(frustum.touches({.center = {3.f, 0.f, 0.f}, .radius = 0.5f}));
}

TEST_CASE("frame: looking straight down is a valid camera") {
    const Camera camera = look_from({0.f, 10.f, 0.f}, {0.f, 0.f, 0.f});
    const Vec3 forward = camera.rotation * kForward;
    CHECK(forward.y == doctest::Approx(-1.f));
    CHECK(glm::length(camera.rotation) == doctest::Approx(1.f));
}

TEST_CASE("frame: the split screen covers the picture without overlap") {
    for (const uint32_t players : {1u, 2u, 3u, 4u}) {
        const std::vector<Rect> rects = split_screen(players);
        REQUIRE(rects.size() == players);
        float area = 0.f;
        for (const Rect& rect : rects) {
            area += rect.width * rect.height;
            CHECK(rect.x + rect.width <= 1.f);
            CHECK(rect.y + rect.height <= 1.f);
        }
        CHECK(area == doctest::Approx(players == 3 ? 0.75f : 1.f));
    }
}

TEST_CASE("mesh: packed vertices are where they were") {
    const MeshData capsule = make_capsule(0.3f, 0.5f);
    const Mesh mesh = pack(capsule);
    REQUIRE(mesh.vertices.size() == capsule.vertices.size());
    for (uint32_t i = 0; i < mesh.vertices.size(); ++i) {
        const Vertex actual = unpack(mesh, i);
        const Vertex& expected = capsule.vertices[i];
        CHECK(glm::distance(actual.position, expected.position) < 1.6f / 65535.f);
        CHECK(glm::distance(actual.normal, expected.normal) < 0.0001f);
        CHECK(actual.u == doctest::Approx(expected.u).epsilon(0.0001));
        CHECK(actual.v == doctest::Approx(expected.v).epsilon(0.0001));
    }
}

TEST_CASE("mesh: the detail is the simplest that moves less than a pixel") {
    constexpr std::array<Lod, 3> kLods{Lod{.error = 0.f}, Lod{.error = 0.01f}, Lod{.error = 0.1f}};
    CHECK(choose_lod(kLods, 1000.f) == 0);
    CHECK(choose_lod(kLods, 99.f) == 1);
    CHECK(choose_lod(kLods, 9.f) == 2);

    // Half the height is half the pixels, as in a divided screen.
    const Camera camera{.position = {0.f, 0.f, 10.f}, .fov_y = deg_to_rad(90.f)};
    const Sphere sphere{.center = {0.f, 0.f, 0.f}, .radius = 2.f};
    CHECK(pixels_per_meter(camera, 1080.f, sphere) == doctest::Approx(540.f / 8.f));
    CHECK(pixels_per_meter(camera, 540.f, sphere) == doctest::Approx(270.f / 8.f));
    CHECK(pixels_per_meter({.position = {0.f, 0.f, 1.f}}, 1080.f, sphere) > 1000.f); // inside
}
