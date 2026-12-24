#include "game/present/camera.h"

#include "physics/physics.h"

namespace game {

namespace {

constexpr float kHead = 1.1f;      // what it turns around, above the center of the body
constexpr float kDistance = 5.f;   // from there, when nothing is in the way
constexpr float kClearance = 0.2f; // kept from walls, so the picture never shows their inside

} // namespace

nr::render::Camera third_person(const nr::World& world, const nr::Vec3& position, float yaw, float pitch) {
    const nr::Quat rotation =
        nr::quat_from_axis_angle(nr::kUp, yaw) * nr::quat_from_axis_angle(nr::kRight, pitch);
    const nr::Vec3 head = position + nr::kUp * kHead;
    const nr::Vec3 behind = head - rotation * nr::kForward * kDistance;
    const float free = nr::physics::free_path(world, head, behind, kClearance);
    return {.position = glm::mix(head, behind, free), .rotation = rotation};
}

} // namespace game
