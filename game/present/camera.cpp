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

std::vector<nr::render::View> player_views(const nr::World& world, const Extractor& extractor,
                                           std::span<const PlayerLook> players, float alpha) {
    std::vector<nr::render::View> views;
    views.reserve(players.size());
    for (const PlayerLook& player : players) {
        if (const nr::Result<nr::Transform> body = extractor.player(player.slot, alpha)) {
            views.push_back({.camera = third_person(world, body->position, player.yaw, player.pitch),
                             .rect = {},
                             .slot = player.slot});
        }
    }
    if (!views.empty()) {
        const std::vector<nr::render::Rect> rects =
            nr::render::split_screen(static_cast<uint32_t>(views.size()));
        for (size_t i = 0; i < views.size(); ++i) {
            views[i].rect = rects[i];
        }
    }
    return views;
}

} // namespace game
