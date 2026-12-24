#include "game/sim/components.h"

#include "sim/input.h"

namespace game {

namespace {

nr::Result<void> check_slot(uint8_t slot) {
    if (slot >= nr::kMaxPlayers) {
        return nr::fail("slot must be 0..{}, got {}", nr::kMaxPlayers - 1, slot);
    }
    return {};
}

} // namespace

nr::Result<void> nr_validate(const PlayerControlled& player) {
    if (!(player.walk_speed >= 0.f && player.run_speed >= 0.f && player.jump_speed >= 0.f &&
          player.acceleration >= 0.f && player.air_acceleration >= 0.f)) {
        return nr::fail("speeds and accelerations must be 0 or more");
    }
    return check_slot(player.slot);
}

nr::Result<void> nr_validate(const PlayerStart& start) {
    if (start.prefab.path.empty()) {
        return nr::fail("a player_start needs a prefab, such as \"prefabs/player.json\"");
    }
    return check_slot(start.slot);
}

nr::Result<void> nr_validate(const Door& door) {
    if (door.travel_ticks < 1) {
        return nr::fail("travel_ticks must be 1 or more, got {}", door.travel_ticks);
    }
    return {};
}

} // namespace game
