#include "editor/viewport.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace nr;
using namespace nr::editor;

namespace {

bool close(const Vec3& a, const Vec3& b, float tolerance = 1e-4f) {
    return glm::distance(a, b) < tolerance;
}

game::Box unit_box(const Mat4& to_world) {
    return {.to_world = to_world, .low = Vec3(-0.5f), .high = Vec3(0.5f)};
}

} // namespace

TEST_CASE(
    "viewport: the camera takes over from any other, turns, stops at the poles, and moves as it looks") {
    const render::Camera from = render::look_from({3.f, 4.f, 5.f}, {-1.f, 1.f, 0.f});
    FlyCamera camera = FlyCamera::from(from);
    CHECK(close(camera.camera().rotation * kForward, from.rotation * kForward));
    CHECK(close(camera.camera().rotation * kRight, from.rotation * kRight));

    camera = {};
    camera.move({1.f, 2.f, 3.f});
    CHECK(close(camera.position, {1.f, 2.f, -3.f}));
    camera.turn({-10.f, 0.f}); // to the left
    CHECK((camera.camera().rotation * kForward).x < 0.f);
    camera.turn({0.f, -10.f}); // up
    CHECK((camera.camera().rotation * kForward).y > 0.f);
    camera.turn({0.f, 1e6f});
    const Vec3 down = camera.camera().rotation * kForward;
    CHECK(down.y < -0.999f);
    CHECK(std::isfinite(down.x));
    // Straight down is a camera that others make too.
    CHECK(std::isfinite(FlyCamera::from(render::look_from({0.f, 5.f, 0.f}, Vec3(0.f))).yaw));
}

TEST_CASE("viewport: looking at a box puts all of it in the picture, whatever its size") {
    for (const float size : {0.01f, 1.f, 200.f}) {
        CAPTURE(size);
        const game::Box box =
            unit_box(glm::scale(glm::translate(Mat4(1.f), Vec3(5.f, 1.f, -7.f)), Vec3(size)));
        FlyCamera camera{.yaw = 0.7f, .pitch = -0.4f};
        camera.look_at(box);
        const Mat4 to_clip = render::world_to_clip(camera.camera(), 1.f);
        for (int i = 0; i < 8; ++i) {
            const Vec4 corner{(i & 1) != 0 ? 0.5f : -0.5f, (i & 2) != 0 ? 0.5f : -0.5f,
                              (i & 4) != 0 ? 0.5f : -0.5f, 1.f};
            const Vec4 clip = to_clip * box.to_world * corner;
            CHECK(clip.w > 0.f);
            CHECK(std::max(std::abs(clip.x), std::abs(clip.y)) <= clip.w);
        }
    }
}

TEST_CASE("viewport: the ray of a pixel goes through what is drawn there, also in part of the picture") {
    constexpr platform::Extent kPicture{.width = 1000, .height = 600};
    const render::View view{.camera = render::look_from({4.f, 3.f, 8.f}, {0.f, 1.f, 0.f}),
                            .rect = {.x = 0.25f, .y = 0.f, .width = 0.75f, .height = 0.9f}};
    const Mat4 to_clip = render::world_to_clip(view.camera, 750.f / 540.f);
    for (const Vec3& point : {Vec3(0.f, 1.f, 0.f), Vec3(2.f, 0.f, 1.f), Vec3(-3.f, 2.f, -9.f)}) {
        const Vec4 clip = to_clip * Vec4(point, 1.f);
        const Vec2 pixel{250.f + (clip.x / clip.w * 0.5f + 0.5f) * 750.f,
                         (0.5f - clip.y / clip.w * 0.5f) * 540.f};
        const Ray ray = ray_through(view, kPicture, pixel).value_or(Ray{.direction = Vec3(0.f)});
        CHECK(close(ray.direction, glm::normalize(point - view.camera.position), 1e-3f));
    }
    CHECK(!ray_through(view, kPicture, {249.f, 100.f})); // the panel at the left
    CHECK(!ray_through(view, kPicture, {500.f, 541.f})); // the status line
    CHECK(!ray_through(view, kPicture, {-1.f, -1.f}));
}

TEST_CASE("viewport: a ray enters boxes that are moved, turned and stretched, at the right distance") {
    const Ray ahead{.origin = {0.f, 0.f, 10.f}};
    CHECK(enters(ahead, unit_box(Mat4(1.f))).value_or(0.f) == doctest::Approx(9.5f));
    CHECK(!enters(ahead, unit_box(glm::translate(Mat4(1.f), Vec3(0.6f, 0.f, 0.f)))));
    CHECK(!enters(ahead, unit_box(glm::translate(Mat4(1.f), Vec3(0.f, 0.f, 20.f))))); // behind

    const Mat4 stretched = glm::scale(glm::translate(Mat4(1.f), Vec3(1.f, 0.f, 0.f)), Vec3(4.f, 1.f, 6.f));
    CHECK(enters(ahead, unit_box(stretched)).value_or(0.f) == doctest::Approx(7.f));
    // Standing on an edge, it is nearer by half of the diagonal.
    const Mat4 turned = glm::mat4_cast(quat_from_axis_angle(kUp, deg_to_rad(45.f)));
    CHECK(enters(ahead, unit_box(turned)).value_or(0.f) == doctest::Approx(10.f - std::sqrt(0.5f)));
    CHECK(!enters(ahead, unit_box(glm::scale(Mat4(1.f), Vec3(100.f))))); // from the inside

    std::vector<render::Line> lines;
    add_edges(unit_box(stretched), Vec3(1.f), lines);
    CHECK(lines.size() == 12);
}
