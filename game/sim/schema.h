#pragma once

#include "sim/world.h"

namespace game {

// Every component and event the game knows, engine ones included, in the order of dumps and snapshots.
// Listed in schema.cpp and nowhere else: nothing registers itself.
nr::Schema make_schema();

} // namespace game
