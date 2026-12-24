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
// forward, move_x right), runs, jumps and pushes other players.
struct PlayerControlled {
    uint8_t slot = 0;
    float walk_speed = 4.f;        // meters per second
    float run_speed = 7.f;         // while the run button is down; nobody runs with the crown
    float jump_speed = 5.f;        // upwards, at the start of a jump
    float acceleration = 40.f;     // meters per second, per second, on the ground
    float air_acceleration = 10.f; // the same while in the air: less control
    float push_reach = 1.8f;       // meters between centers, to whoever is in front
    float push_speed = 9.f;        // given to who is pushed, away
    float push_lift = 3.f;         // and up
    int32_t push_cooldown_ticks = 60;
    // Changes all the time.
    int32_t push_wait = 0;    // ticks until it can push again
    int32_t respawn_wait = 0; // ticks until it is back after falling; 0 while playing
};
NR_REFLECT(PlayerControlled, slot, walk_speed, run_speed, jump_speed, acceleration, air_acceleration,
           push_reach, push_speed, push_lift, push_cooldown_ticks, push_wait, respawn_wait)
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

// Slides between its place and `open_offset` from there, when a FloorButton uses it. Needs a kinematic body,
// which pushes what is in the way.
enum class DoorState : uint8_t { Closed, Opening, Open, Closing };
NR_ENUM(DoorState, Closed, Opening, Open, Closing)

struct Door {
    nr::Vec3 open_offset{0.f, -2.f, 0.f};
    int32_t travel_ticks = 45;
    // Changes all the time.
    DoorState state = DoorState::Closed;
    int32_t ticks = 0;             // since the state began
    nr::Vec3 closed_position{0.f}; // where it was when it began to open
};
NR_REFLECT(Door, open_offset, travel_ticks, state, ticks, closed_position)
nr::Result<void> nr_validate(const Door& door);

// Uses its door each time something steps on it while it is free. Needs a body in layer sensor.
struct FloorButton {
    nr::Entity door = nr::kNoEntity;
    int32_t touching = 0; // bodies on it now
};
NR_REFLECT(FloorButton, door, touching)

// Players start looking a little down, to see the ground ahead; radians.
inline constexpr float kStartPitch = -0.2f;

// Of a player: one point for each second with the crown.
struct Score {
    int32_t points = 0;
    int32_t held_ticks = 0; // towards the next point
};
NR_REFLECT(Score, points, held_ticks)

// The rules of a match (docs/JOGO.md). One entity of the scene has it; without any, everybody just walks
// around.
enum class MatchState : uint8_t { Waiting, Countdown, Playing, Finished };
NR_ENUM(MatchState, Waiting, Countdown, Playing, Finished)

struct Match {
    int32_t points_to_win = 60;
    int32_t time_limit_s = 180;
    int32_t countdown_s = 3;
    int32_t respawn_s = 2;
    int32_t result_s = 3;     // the result stays at least this long
    float fall_height = -6.f; // whoever is below this has fallen
    // Changes all the time.
    MatchState state = MatchState::Waiting;
    int32_t ticks = 0;                 // since the state began
    nr::Entity winner = nr::kNoEntity; // when finished
};
NR_REFLECT(Match, points_to_win, time_limit_s, countdown_s, respawn_s, result_s, fall_height, state, ticks,
           winner)
nr::Result<void> nr_validate(const Match& match);

// Who touches it carries it, over the head, until pushed or fallen.
struct Crown {
    float reach = 0.9f;        // meters from the body of who takes it
    int32_t drop_ticks = 30;   // after a drop, when nobody can take it
    float carry_height = 1.2f; // above the center of who holds it
    // Changes all the time.
    nr::Entity holder = nr::kNoEntity;
    int32_t wait = 0; // ticks until it can be taken
};
NR_REFLECT(Crown, reach, drop_ticks, carry_height, holder, wait)

// Goes back to where the scene put it when it falls and when a match starts.
struct Home {
    bool known = false; // written with the rest by the first tick
    nr::Vec3 position{0.f};
    nr::Quat rotation = nr::quat_from_xyzw(0.f, 0.f, 0.f, 1.f);
};
NR_REFLECT(Home, known, position, rotation)

} // namespace game
