#include "render/frame.h"

#include "core/assert.h"

#include <algorithm>
#include <cmath>

namespace nr::render {

Camera look_from(const Vec3& position, const Vec3& target) {
    const Vec3 forward = glm::normalize(target - position);
    // Straight up or down, the usual up says nothing about the roll.
    const Vec3 up = std::abs(glm::dot(forward, kUp)) > 0.999f ? kForward : kUp;
    return {.position = position, .rotation = glm::quatLookAtRH(forward, up)};
}

Mat4 world_to_clip(const Camera& camera, float aspect) {
    const Mat4 view =
        glm::mat4_cast(glm::conjugate(camera.rotation)) * glm::translate(Mat4(1.f), -camera.position);
    return perspective_reverse_z(camera.fov_y, aspect, camera.z_near) * view;
}

Quality quality_for(size_t views) {
    return {.samples = views > 2 ? 2u : 4u};
}

std::vector<Rect> split_screen(uint32_t players) {
    NR_ASSERT(players >= 1 && players <= 4, "the screen is divided between 1 to 4 players, got {}", players);
    if (players == 1) {
        return {{}};
    }
    if (players == 2) {
        return {{.width = 0.5f}, {.x = 0.5f, .width = 0.5f}};
    }
    std::vector<Rect> rects;
    rects.reserve(players);
    for (uint32_t i = 0; i < players; ++i) {
        rects.push_back(
            {.x = i % 2 == 0 ? 0.f : 0.5f, .y = i < 2 ? 0.f : 0.5f, .width = 0.5f, .height = 0.5f});
    }
    return rects;
}

Frustum::Frustum(const Mat4& world_to_clip) {
    // Inside is -w <= x <= w, -w <= y <= w and, with reverse-Z, z <= w. Each is a plane in world space.
    const Mat4 rows = glm::transpose(world_to_clip);
    planes = {rows[3] + rows[0], rows[3] - rows[0], rows[3] + rows[1], rows[3] - rows[1], rows[3] - rows[2]};
    for (Vec4& plane : planes) {
        plane /= glm::length(Vec3(plane));
    }
}

bool Frustum::touches(const assets::Sphere& sphere) const {
    return std::ranges::all_of(planes, [&](const Vec4& plane) {
        return glm::dot(Vec3(plane), sphere.center) + plane.w >= -sphere.radius;
    });
}

float pixels_per_meter(const Camera& camera, float height, const assets::Sphere& sphere) {
    const float distance =
        std::max(glm::distance(camera.position, sphere.center) - sphere.radius, camera.z_near);
    return height * 0.5f / (std::tan(camera.fov_y * 0.5f) * distance);
}

size_t choose_lod(std::span<const assets::Lod> lods, float pixels_per_unit) {
    size_t chosen = 0;
    while (chosen + 1 < lods.size() && lods[chosen + 1].error * pixels_per_unit < 1.f) {
        ++chosen;
    }
    return chosen;
}

assets::Sphere transformed(const assets::Sphere& sphere, const Mat4& transform) {
    const float scale = std::max(
        {glm::length(Vec3(transform[0])), glm::length(Vec3(transform[1])), glm::length(Vec3(transform[2]))});
    return {.center = Vec3(transform * Vec4(sphere.center, 1.f)), .radius = sphere.radius * scale};
}

} // namespace nr::render
