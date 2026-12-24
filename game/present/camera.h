#pragma once

// The camera of each player.

#include "core/math.h"
#include "game/present/extract.h"
#include "render/frame.h"
#include "sim/world.h"

#include <cstdint>
#include <span>
#include <vector>

namespace game {

// Behind and above someone at `position` (the center of the body), looking by `yaw` and `pitch` in radians:
// 0 looks to -Z, positive turns left and up. Comes closer when a static body is in the way. The angles are
// the ones of the frame, not of the tick, so turning has no delay.
nr::render::Camera third_person(const nr::World& world, const nr::Vec3& position, float yaw, float pitch);

// Where the player of a slot is looking.
struct PlayerLook {
    uint8_t slot = 0;
    float yaw = 0.f;
    float pitch = 0.f;
};

// The screen divided between the players that have an entity to follow; the others are left out.
std::vector<nr::render::View> player_views(const nr::World& world, const Extractor& extractor,
                                           std::span<const PlayerLook> players, float alpha);

} // namespace game
