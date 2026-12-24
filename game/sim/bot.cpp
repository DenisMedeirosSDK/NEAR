#include "game/sim/bot.h"

#include "game/sim/buttons.h"
#include "game/sim/components.h"
#include "game/sim/match.h"
#include "game/sim/players.h"
#include "physics/physics.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace game {

namespace {

nr::Vec3 flat(const nr::Vec3& v) {
    return {v.x, 0.f, v.z};
}

nr::Vec3 direction(const nr::Vec3& v) {
    const float length = glm::length(v);
    return length > 0.01f ? v / length : nr::kForward;
}

bool blocked(const nr::World& world, const nr::Vec3& from, const nr::Vec3& way, float distance) {
    return nr::physics::free_path(world, from, from + way * distance, 0.25f) < 1.f;
}

bool floor_ahead(const nr::World& world, const nr::Vec3& from, const nr::Vec3& way) {
    const nr::Vec3 ahead = from + way * 1.5f;
    return nr::physics::free_path(world, ahead, ahead - nr::kUp * 3.f, 0.2f) < 1.f;
}

} // namespace

nr::PlayerCommand bot_command(const nr::World& world, uint8_t slot, bool starts) {
    const std::array<nr::Entity, nr::kMaxPlayers> players = players_by_slot(world);
    const auto crowns = world.registry.view<const Crown, const nr::Transform>();
    if (crowns.begin() == crowns.end()) {
        return nr::scripted_command(slot, world.tick + 1);
    }
    const Match* match = find_match(world);
    nr::PlayerInput input;
    if (starts && match != nullptr && match->state == MatchState::Waiting && world.tick % 60 == 59) {
        input.buttons |= kStart;
    }
    const nr::Entity me = players[slot];
    if (me == nr::kNoEntity || (match != nullptr && match->state == MatchState::Finished)) {
        return nr::quantize(input);
    }
    const nr::Entity item = *crowns.begin();
    const auto& crown = crowns.get<const Crown>(item);
    const nr::Vec3 here = world.registry.get<nr::Transform>(me).position;
    const Home* home = world.registry.try_get<Home>(item);
    const nr::Vec3 center = home != nullptr ? home->position : nr::Vec3(0.f);

    nr::Entity rival = nr::kNoEntity;
    float rival_distance = std::numeric_limits<float>::max();
    for (const nr::Entity other : players) {
        if (other != nr::kNoEntity && other != me) {
            const float distance = glm::length(world.registry.get<nr::Transform>(other).position - here);
            if (distance < rival_distance) {
                rival_distance = distance;
                rival = other;
            }
        }
    }

    const bool holding = crown.holder == me;
    nr::Vec3 target = crowns.get<const nr::Transform>(item).position;
    nr::Vec3 way = direction(flat(target - here));
    if (holding && rival != nr::kNoEntity) {
        // Away from the nearest, turning to the center as the edge comes closer.
        const nr::Vec3 away = direction(flat(here - world.registry.get<nr::Transform>(rival).position));
        const nr::Vec3 inside = flat(center - here);
        const float edge = std::min(1.f, glm::length(inside) / 11.f);
        way = direction(away + direction(inside) * (2.f * edge * edge * edge));
        target = here;
    }
    const bool stuck = blocked(world, here, way, 1.f);
    if (stuck) {
        // Around it, by one side and then by the other.
        const float side = (world.tick / 120 + slot) % 2 == 0 ? 1.f : -1.f;
        way = nr::quat_from_axis_angle(nr::kUp, side * 1.1f) * way;
    }
    if (!floor_ahead(world, here, way)) {
        way = direction(flat(center - here));
    }
    input.move = {0.f, 1.f};
    input.yaw = std::atan2(-way.x, -way.z);
    if (!holding) {
        input.buttons |= kRun;
    }
    const bool beat = (world.tick + uint64_t{slot} * 5u) % 20 == 0; // buttons count when they go down
    if (beat && (stuck || (target.y - here.y > 0.5f && glm::length(flat(target - here)) < 3.f &&
                           crown.holder == nr::kNoEntity))) {
        input.buttons |= kJump;
    }
    // Reacts now and then, each at its own time: with perfect reflexes the crown would stay with nobody.
    const bool reacts = (world.tick + uint64_t{slot} * 17u) % 50 == 0;
    const auto& player = world.registry.get<PlayerControlled>(me);
    if (rival != nr::kNoEntity && rival_distance < player.push_reach && player.push_wait == 0 && reacts &&
        (holding || crown.holder == rival)) {
        const nr::Vec3 at = direction(flat(world.registry.get<nr::Transform>(rival).position - here));
        input.yaw = std::atan2(-at.x, -at.z);
        input.buttons |= kPush;
    }
    return nr::quantize(input);
}

} // namespace game
