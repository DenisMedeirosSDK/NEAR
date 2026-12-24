#pragma once

#include "sim/world.h"

namespace game {

// Plays for a slot from what it sees in the World: goes after the crown, pushes who has it, and runs away
// with it. Without a crown in the scene it is nr::scripted_command. The same World gives the same command.
// `starts` also presses the button that starts the match, for when nobody else will.
nr::PlayerCommand bot_command(const nr::World& world, uint8_t slot, bool starts);

} // namespace game
