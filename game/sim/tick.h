#pragma once

#include "sim/input.h"
#include "sim/world.h"

#include <span>

namespace game {

// One fixed step of 1/60 s with the players' commands for it. The order of systems is written here and
// nowhere else.
void tick(nr::World& world, std::span<const nr::SlotCommand> commands = {});

} // namespace game
