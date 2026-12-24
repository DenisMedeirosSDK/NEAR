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

// The player in `slot` pressed button 1 this tick.
struct PlayerAction {
    uint8_t slot = 0;
    nr::Entity player = nr::kNoEntity;
};
NR_REFLECT(PlayerAction, slot, player)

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
