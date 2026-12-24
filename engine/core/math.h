#pragma once

// The only header that includes GLM. Conventions (docs/ARQUITETURA.md, section 3): right-handed, Y up, camera
// looks down -Z, meters and radians, reverse-Z depth in 0..1.

#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/ext/quaternion_float.hpp>
#include <glm/ext/quaternion_trigonometric.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <array>
#include <numbers>

#if !defined(GLM_FORCE_DEPTH_ZERO_TO_ONE)
#error "GLM_FORCE_DEPTH_ZERO_TO_ONE must come from near::core; include core/math.h instead of GLM"
#endif

namespace nr {

using Vec2 = glm::vec2;
using Vec3 = glm::vec3;
using Vec4 = glm::vec4;
using Mat3 = glm::mat3;
using Mat4 = glm::mat4;
// Careful: glm::quat's constructor takes w first. Build quaternions with quat_from_xyzw or the functions
// below.
using Quat = glm::quat;

constexpr float kPi = std::numbers::pi_v<float>;

constexpr Vec3 kRight{1.f, 0.f, 0.f};
constexpr Vec3 kUp{0.f, 1.f, 0.f};
constexpr Vec3 kForward{0.f, 0.f, -1.f};

constexpr float deg_to_rad(float degrees) {
    return degrees * (kPi / 180.f);
}

constexpr float rad_to_deg(float radians) {
    return radians * (180.f / kPi);
}

// Same order as files, dumps and Jolt.
constexpr Quat quat_from_xyzw(float x, float y, float z, float w) {
    return Quat::wxyz(w, x, y, z);
}

constexpr std::array<float, 4> to_xyzw(const Quat& q) {
    return {q.x, q.y, q.z, q.w};
}

inline Quat quat_from_axis_angle(const Vec3& axis, float radians) {
    return glm::angleAxis(radians, axis);
}

// Infinite far plane, depth 1 at z_near and approaching 0 at infinity. Input is view space, output Vulkan
// clip space except for Y, which the rhi flips with a negative viewport height.
Mat4 perspective_reverse_z(float fov_y_radians, float aspect, float z_near);

Mat4 look_at(const Vec3& eye, const Vec3& target, const Vec3& up = kUp);

} // namespace nr
