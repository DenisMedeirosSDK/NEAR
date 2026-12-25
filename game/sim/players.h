#pragma once

// What players do by themselves: appear, walk, jump and push. The rules around them are in match.h.

#include "sim/world.h"

#include <array>

namespace game {

// The entity of each slot, or kNoEntity.
std::array<nr::Entity, nr::kMaxPlayers> players_by_slot(const nr::World& world);

// The heading of a rotation, as commands have it: 0 looks to -Z, positive turns left.
float yaw_of(const nr::Quat& rotation);

// Whoever starts to play appears at the end of this tick, at the start point of the slot.
void spawn_players(nr::World& world);

// Puts a player at the start point of its slot, or where it is when the scene has none.
void place_at_start(nr::World& world, nr::Entity player);

// Turns the commands of this tick into velocities and pushes. The physics moves them.
void walk_players(nr::World& world);
void push_players(nr::World& world);

// The part of one player, which depends on nobody else: a client repeats it ahead of the host. start_push()
// says whether it pushes in this tick.
void walk_player(nr::World& world, nr::Entity player);
bool start_push(nr::World& world, nr::Entity player);

} // namespace game
