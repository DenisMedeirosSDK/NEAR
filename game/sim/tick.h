#pragma once

#include "sim/world.h"

namespace game {

// One fixed step of 1/60 s. The order of systems is written here and nowhere else.
void tick(nr::World& world);

} // namespace game
