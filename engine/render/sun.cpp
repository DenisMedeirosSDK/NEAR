#include "render/sun.h"

#include <algorithm>
#include <cmath>

namespace nr::render {

namespace {

// How far toward the sun, from what the camera sees, something may be and still make a shadow. Meters.
constexpr float kCasterDistance = 200.f;

// Where each stretch ends: mostly in equal steps of proportion, as perspective has it, and a bit in equal
// steps of distance, or the first ones would be too short.
float split(float distance, uint32_t index, uint32_t count) {
    constexpr float kFirst = 0.5f;
    constexpr float kProportional = 0.8f;
    const float at = static_cast<float>(index) / static_cast<float>(count);
    return kProportional * kFirst * std::pow(distance / kFirst, at) + (1.f - kProportional) * distance * at;
}

// The smallest sphere around what the camera sees between two distances. Its size does not depend on where
// the camera is or looks.
assets::Sphere around(const Camera& camera, float aspect, float from, float to) {
    const float slope = std::tan(camera.fov_y * 0.5f) * std::sqrt(1.f + aspect * aspect); // of a corner
    const float depth = std::min((from + to) * 0.5f * (1.f + slope * slope), to);
    const float ahead = to - depth;
    return {.center = camera.position + camera.rotation * Vec3(0.f, 0.f, -depth),
            .radius = std::sqrt(ahead * ahead + to * slope * to * slope)};
}

} // namespace

void sun_cascades(const Camera& camera, float aspect, const Vec3& direction, const assets::Quality& quality,
                  std::vector<Cascade>& out) {
    out.clear();
    const Mat4 to_sun = glm::mat4_cast(glm::conjugate(look_from(Vec3(0.f), direction).rotation));
    float from = camera.z_near;
    for (uint32_t i = 0; i < quality.sun_cascades; ++i) {
        const float to =
            std::max(split(quality.sun_shadow_distance, i + 1, quality.sun_cascades), from * 1.01f);
        const assets::Sphere covers = around(camera, aspect, from, to);
        from = to;
        const auto size = static_cast<float>(quality.sun_shadow_size);
        const float texel = 2.f * covers.radius / (size - 2.f * static_cast<float>(kCascadeBorder));
        const float half = texel * size * 0.5f;
        // In whole pixels, counted from the origin of the world.
        const auto center = Vec3(to_sun * Vec4(covers.center, 1.f));
        const float x = std::floor(center.x / texel) * texel;
        const float y = std::floor(center.y / texel) * texel;
        // The sun looks down -Z.
        const float nearest = center.z + covers.radius + kCasterDistance;
        const float farthest = center.z - covers.radius;
        Mat4 to_clip(0.f);
        to_clip[0][0] = 1.f / half;
        to_clip[1][1] = 1.f / half;
        to_clip[2][2] = 1.f / (nearest - farthest);
        to_clip[3] = Vec4(-x / half, -y / half, -farthest / (nearest - farthest), 1.f);
        out.push_back({.world_to_clip = to_clip * to_sun, .covers = covers, .texel = texel});
    }
}

} // namespace nr::render
