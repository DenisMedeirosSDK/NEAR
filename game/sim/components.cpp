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
    if (!(player.push_reach >= 0.f && player.push_speed >= 0.f && player.push_cooldown_ticks >= 0)) {
        return nr::fail("push_reach, push_speed and push_cooldown_ticks must be 0 or more");
    }
    return check_slot(player.slot);
}

nr::Result<void> nr_validate(const PlayerStart& start) {
    if (start.prefab.path.empty()) {
        return nr::fail("a player_start needs a prefab, such as \"prefabs/player.json\"");
    }
    return check_slot(start.slot);
}

nr::Result<void> nr_validate(const Match& match) {
    if (match.points_to_win < 1 || match.time_limit_s < 1) {
        return nr::fail("points_to_win and time_limit_s must be 1 or more, got {} and {}",
                        match.points_to_win, match.time_limit_s);
    }
    if (match.countdown_s < 0 || match.respawn_s < 0 || match.result_s < 0) {
        return nr::fail("countdown_s, respawn_s and result_s must be 0 or more, got {}, {} and {}",
                        match.countdown_s, match.respawn_s, match.result_s);
    }
    return {};
}

nr::Result<void> nr_validate(const Door& door) {
    if (door.travel_ticks < 1) {
        return nr::fail("travel_ticks must be 1 or more, got {}", door.travel_ticks);
    }
    return {};
}

} // namespace game
