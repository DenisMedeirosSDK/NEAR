#include "core/math.h"

#include "core/assert.h"

#include <cmath>

namespace nr {

Mat4 perspective_reverse_z(float fov_y_radians, float aspect, float z_near) {
    NR_ASSERT(fov_y_radians > 0.f && fov_y_radians < kPi, "fov_y {} rad is outside (0, pi)", fov_y_radians);
    NR_ASSERT(aspect > 0.f && z_near > 0.f, "aspect {} and z_near {} must be positive", aspect, z_near);
    const float f = 1.f / std::tan(fov_y_radians * 0.5f);
    Mat4 m(0.f); // GLM is column-major: m[column][row]
    m[0][0] = f / aspect;
    m[1][1] = f;
    m[2][3] = -1.f;   // w = -z_view
    m[3][2] = z_near; // z = z_near, so depth = z_near / -z_view
    return m;
}

Mat4 look_at(const Vec3& eye, const Vec3& target, const Vec3& up) {
    return glm::lookAtRH(eye, target, up);
}

} // namespace nr
