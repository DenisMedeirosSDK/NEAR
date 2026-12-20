#pragma once

#include "core/math.h"
#include "data/reflect.h"
#include "sim/component_table.h"

#include <cstdint>

namespace game {

// Moves the Transform by a constant velocity, in meters per second.
struct Mover {
    nr::Vec3 velocity{0.f};
};
NR_REFLECT(Mover, velocity)

// Destroyed when it reaches zero.
struct Lifetime {
    int32_t ticks = 60;
};
NR_REFLECT(Lifetime, ticks)

// Every `interval` ticks, spawns a mover in a random direction on the XZ plane, living `lifetime` ticks.
struct Spawner {
    int32_t interval = 30;
    float speed = 2.f;
    int32_t lifetime = 120;
};
NR_REFLECT(Spawner, interval, speed, lifetime)

// Walks by the commands of one player slot: move_y forward, move_x right, relative to the command's yaw.
struct PlayerControlled {
    uint8_t slot = 0;
    float speed = 4.f; // meters per second
};
NR_REFLECT(PlayerControlled, slot, speed)

// The single list of components the game knows, engine ones included, in the order of dumps and snapshots.
nr::ComponentTable make_component_table();

} // namespace game
