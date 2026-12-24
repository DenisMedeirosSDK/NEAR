#pragma once

// The camera of each player.

#include "core/math.h"
#include "render/frame.h"
#include "sim/world.h"

namespace game {

// Behind and above someone at `position` (the center of the body), looking by `yaw` and `pitch` in radians:
// 0 looks to -Z, positive turns left and up. Comes closer when a static body is in the way. The angles are
// the ones of the frame, not of the tick, so turning has no delay.
nr::render::Camera third_person(const nr::World& world, const nr::Vec3& position, float yaw, float pitch);

} // namespace game
