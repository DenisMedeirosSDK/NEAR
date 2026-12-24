#pragma once

#include "sim/world.h"

namespace game {

// After the physics: turns this tick's collisions into pressed buttons, which use their doors.
void press_buttons(nr::World& world);

// Moves the doors that are opening or closing.
void update_doors(nr::World& world);

} // namespace game
