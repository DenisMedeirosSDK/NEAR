#pragma once

#include "data/reflect.h"
#include "game/sim/components.h"
#include "sim/components.h"

#include <cstdint>

namespace game {

// A spawner fired; the spawned entity exists from the end of the tick.
struct Spawned {
    nr::Entity spawner = nr::kNoEntity;
};
NR_REFLECT(Spawned, spawner)

// A Lifetime reached zero; the entity is destroyed at the end of the tick.
struct Expired {
    nr::Entity entity = nr::kNoEntity;
};
NR_REFLECT(Expired, entity)

// A player was put at its start point: it joined, a match began, or it is back from a fall. `yaw` is where
// it should look, in radians; the camera belongs to whoever sends the commands.
struct PlayerPlaced {
    uint8_t slot = 0;
    float yaw = 0.f;
};
NR_REFLECT(PlayerPlaced, slot, yaw)

struct PlayerJumped {
    nr::Entity player = nr::kNoEntity;
};
NR_REFLECT(PlayerJumped, player)

struct PlayerPushed {
    nr::Entity by = nr::kNoEntity;
    nr::Entity player = nr::kNoEntity;
};
NR_REFLECT(PlayerPushed, by, player)

struct PlayerFell {
    nr::Entity player = nr::kNoEntity;
};
NR_REFLECT(PlayerFell, player)

struct CrownTaken {
    nr::Entity player = nr::kNoEntity;
};
NR_REFLECT(CrownTaken, player)

struct CrownDropped {
    nr::Entity player = nr::kNoEntity;
};
NR_REFLECT(CrownDropped, player)

struct PointScored {
    nr::Entity player = nr::kNoEntity;
    int32_t points = 0; // in all
};
NR_REFLECT(PointScored, player, points)

struct MatchChanged {
    MatchState state = MatchState::Waiting;
    nr::Entity winner = nr::kNoEntity;
};
NR_REFLECT(MatchChanged, state, winner)

// Something stepped on a free button.
struct ButtonPressed {
    nr::Entity button = nr::kNoEntity;
};
NR_REFLECT(ButtonPressed, button)

// A door went into another state.
struct DoorChanged {
    nr::Entity door = nr::kNoEntity;
    DoorState state = DoorState::Closed;
};
NR_REFLECT(DoorChanged, door, state)

} // namespace game
