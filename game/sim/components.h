#pragma once

#include "core/error.h"
#include "core/math.h"
#include "data/reflect.h"
#include "sim/components.h"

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

// Obeys the commands of one player slot: turns to the command's yaw and, with a Character, walks (move_y
// forward, move_x right), runs and jumps.
struct PlayerControlled {
    uint8_t slot = 0;
    float walk_speed = 4.f;        // meters per second
    float run_speed = 7.f;         // while the run button is down
    float jump_speed = 5.f;        // upwards, at the start of a jump
    float acceleration = 40.f;     // meters per second, per second, on the ground
    float air_acceleration = 10.f; // the same while in the air: less control
};
NR_REFLECT(PlayerControlled, slot, walk_speed, run_speed, jump_speed, acceleration, air_acceleration)
nr::Result<void> nr_validate(const PlayerControlled& player);

// Where a player appears when somebody starts to play in `slot`: a copy of `prefab` named "player_<slot>",
// unless the slot already has an entity.
struct PlayerStart {
    uint8_t slot = 0;
    nr::AssetRef prefab;
    nr::Vec3 color{1.f}; // sRGB, of the player's visual
};
NR_REFLECT(PlayerStart, slot, prefab, color)
nr::Result<void> nr_validate(const PlayerStart& start);

// Players start looking a little down, to see the ground ahead; radians.
inline constexpr float kStartPitch = -0.2f;

// Counts the actions (button 1) of a player; fed by the PlayerAction event.
struct Score {
    int32_t actions = 0;
};
NR_REFLECT(Score, actions)

} // namespace game
