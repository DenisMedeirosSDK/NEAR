#include "editor/viewport.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace nr::editor {

namespace {

constexpr float kRadiansPerPixel = 0.0035f;
constexpr float kSteepest = deg_to_rad(89.f);
constexpr float kNearest = 0.5f; // meters from what look_at() shows

} // namespace

FlyCamera FlyCamera::from(const render::Camera& camera) {
    const Vec3 ahead = camera.rotation * kForward;
    return {.position = camera.position,
            .yaw = std::atan2(-ahead.x, -ahead.z),
            .pitch = std::clamp(std::asin(std::clamp(ahead.y, -1.f, 1.f)), -kSteepest, kSteepest),
            .fov_y = camera.fov_y};
}

render::Camera FlyCamera::camera() const {
    return {.position = position,
            .rotation = quat_from_axis_angle(kUp, yaw) * quat_from_axis_angle(kRight, pitch),
            .fov_y = fov_y};
}

void FlyCamera::turn(const Vec2& motion) {
    yaw = std::remainder(yaw - motion.x * kRadiansPerPixel, 2.f * kPi);
    pitch = std::clamp(pitch - motion.y * kRadiansPerPixel, -kSteepest, kSteepest);
}

void FlyCamera::move(const Vec3& by) {
    const Quat rotation = camera().rotation;
    position += rotation * (kRight * by.x + kForward * by.z) + kUp * by.y;
}

void FlyCamera::look_at(const game::Box& box) {
    const Vec3 center = Vec3(box.to_world * Vec4((box.low + box.high) * 0.5f, 1.f));
    const float radius = glm::length(Mat3(box.to_world) * ((box.high - box.low) * 0.5f));
    const float distance = std::max(radius / std::sin(fov_y * 0.5f), kNearest);
    position = center - camera().rotation * kForward * distance;
}

std::optional<Ray> ray_through(const render::View& view, platform::Extent picture, const Vec2& pixel) {
    const Vec2 size{static_cast<float>(picture.width), static_cast<float>(picture.height)};
    const Vec2 from = Vec2{view.rect.x, view.rect.y} * size;
    const Vec2 extent = Vec2{view.rect.width, view.rect.height} * size;
    const Vec2 inside = (pixel - from) / extent;
    if (inside.x < 0.f || inside.y < 0.f || inside.x >= 1.f || inside.y >= 1.f) {
        return std::nullopt;
    }
    const float up = std::tan(view.camera.fov_y * 0.5f);
    const float right = up * extent.x / extent.y;
    const Vec3 ahead{(inside.x * 2.f - 1.f) * right, (1.f - inside.y * 2.f) * up, -1.f};
    return Ray{.origin = view.camera.position, .direction = glm::normalize(view.camera.rotation * ahead)};
}

std::optional<float> enters(const Ray& ray, const game::Box& box) {
    // In the space of the box, where its sides are straight. The direction is not made unit again, so the
    // distances along it are still in meters.
    const Mat4 inverse = glm::inverse(box.to_world);
    const Vec3 origin = Vec3(inverse * Vec4(ray.origin, 1.f));
    const Vec3 direction = Mat3(inverse) * ray.direction;
    float enter = 0.f;
    float leave = std::numeric_limits<float>::max();
    for (glm::length_t axis = 0; axis < 3; ++axis) {
        if (std::abs(direction[axis]) < 1e-9f) {
            if (origin[axis] < box.low[axis] || origin[axis] > box.high[axis]) {
                return std::nullopt;
            }
            continue;
        }
        const float a = (box.low[axis] - origin[axis]) / direction[axis];
        const float b = (box.high[axis] - origin[axis]) / direction[axis];
        enter = std::max(enter, std::min(a, b));
        leave = std::min(leave, std::max(a, b));
    }
    if (enter <= 0.f || enter > leave) {
        return std::nullopt;
    }
    return enter;
}

void add_edges(const game::Box& box, const Vec3& color, std::vector<render::Line>& lines) {
    std::array<Vec3, 8> corners{};
    for (size_t i = 0; i < corners.size(); ++i) {
        const Vec3 corner{(i & 1) != 0 ? box.high.x : box.low.x, (i & 2) != 0 ? box.high.y : box.low.y,
                          (i & 4) != 0 ? box.high.z : box.low.z};
        corners[i] = Vec3(box.to_world * Vec4(corner, 1.f));
    }
    for (size_t i = 0; i < corners.size(); ++i) {
        for (const size_t axis : {size_t{1}, size_t{2}, size_t{4}}) {
            if ((i & axis) == 0) {
                lines.push_back({.from = corners[i], .to = corners[i | axis], .color = color});
            }
        }
    }
}

} // namespace nr::editor
