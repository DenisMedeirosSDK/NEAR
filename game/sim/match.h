#pragma once

// The rules of the game (docs/JOGO.md): the phases of a match, falling, the crown and the points.

#include "game/sim/components.h"
#include "sim/world.h"

namespace game {

// The scene's match, or null.
const Match* find_match(const nr::World& world);

// Not while the match counts down, nor after falling.
bool can_act(const nr::World& world, const PlayerControlled& player);
bool has_crown(const nr::World& world, nr::Entity player);

// Before the players act: remembers where things were, and moves the match from phase to phase.
void update_match(nr::World& world);

// After the physics: who and what fell comes back, then the crown changes hands and gives points.
void update_falls(nr::World& world);
void update_crown(nr::World& world);

} // namespace game
