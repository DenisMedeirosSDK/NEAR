#include "core/math.h"

#include <doctest/doctest.h>

using namespace nr;

namespace {

bool near_equal(const Vec3& a, const Vec3& b, float tolerance = 1e-5f) {
    return glm::length(a - b) <= tolerance;
}

float clip_depth(const Mat4& projection, float z_view) {
    const Vec4 clip = projection * Vec4(0.f, 0.f, z_view, 1.f);
    return clip.z / clip.w;
}

} // namespace

TEST_CASE("math: axes are right-handed with Y up and -Z forward") {
    CHECK(near_equal(glm::cross(kRight, kUp), Vec3(0.f, 0.f, 1.f)));
    CHECK(near_equal(glm::cross(kRight, kUp), -kForward));
}

TEST_CASE("math: quaternions are built and read in x, y, z, w order") {
    const Quat identity = quat_from_xyzw(0.f, 0.f, 0.f, 1.f);
    CHECK(near_equal(identity * kForward, kForward));

    const auto xyzw = to_xyzw(quat_from_xyzw(0.1f, 0.2f, 0.3f, 0.9f));
    CHECK(xyzw[0] == 0.1f);
    CHECK(xyzw[3] == 0.9f);

    // Positive rotation around +Y turns -Z (forward) toward -X (left), as in any right-handed system.
    const Quat turn_left = quat_from_axis_angle(kUp, deg_to_rad(90.f));
    CHECK(near_equal(turn_left * kForward, -kRight));
}

TEST_CASE("math: reverse-Z puts the near plane at 1 and infinity at 0") {
    const Mat4 projection = perspective_reverse_z(deg_to_rad(60.f), 16.f / 9.f, 0.1f);
    CHECK(clip_depth(projection, -0.1f) == doctest::Approx(1.f));
    CHECK(clip_depth(projection, -1.f) == doctest::Approx(0.1f));
    CHECK(clip_depth(projection, -1.0e6f) == doctest::Approx(0.f).epsilon(1e-6));
    CHECK(clip_depth(projection, -10.f) < clip_depth(projection, -5.f)); // farther is smaller
}

TEST_CASE("math: look_at keeps the target in front of the camera") {
    const Mat4 view = look_at(Vec3(0.f, 2.f, 10.f), Vec3(0.f, 2.f, 0.f));
    const Vec4 target = view * Vec4(0.f, 2.f, 0.f, 1.f);
    CHECK(target.z == doctest::Approx(-10.f));
}
