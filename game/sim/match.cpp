#include "game/sim/match.h"

#include "game/sim/buttons.h"
#include "game/sim/events.h"
#include "game/sim/players.h"
#include "physics/physics.h"
#include "sim/fsm.h"

#include <algorithm>
#include <bit>

namespace game {

namespace {

constexpr auto kTicksPerSecond = static_cast<int32_t>(nr::kTickRate);

enum class MatchTrigger : uint8_t { Start, Elapsed, Won };

constexpr nr::Transition<MatchState, MatchTrigger> kMatchTable[] = {
    {MatchState::Waiting, MatchTrigger::Start, MatchState::Countdown},
    {MatchState::Countdown, MatchTrigger::Elapsed, MatchState::Playing},
    {MatchState::Playing, MatchTrigger::Won, MatchState::Finished},
    {MatchState::Finished, MatchTrigger::Start, MatchState::Countdown},
};
static_assert(nr::valid_table(kMatchTable));

Match* match_of(nr::World& world) {
    const auto view = world.registry.view<Match>();
    return view.empty() ? nullptr : &view.get<Match>(view.front());
}

void drop_crown(nr::World& world, Crown& crown) {
    nr::emit(world, CrownDropped{crown.holder});
    crown.holder = nr::kNoEntity;
    crown.wait = crown.drop_ticks;
}

void go_home(nr::World& world, nr::Entity entity, const Home& home) {
    nr::physics::place(world, entity, home.position, home.rotation);
}

void remember_homes(nr::World& world) {
    for (const auto [entity, home, transform] : world.registry.view<Home, nr::Transform>().each()) {
        if (!home.known) {
            home = {.known = true, .position = transform.position, .rotation = transform.rotation};
        }
    }
}

// Everything back in its place, and no points.
void reset_arena(nr::World& world) {
    for (const auto [entity, crown] : world.registry.view<Crown>().each()) {
        crown.holder = nr::kNoEntity;
        crown.wait = 0;
    }
    for (const auto [entity, home, transform] : world.registry.view<Home, nr::Transform>().each()) {
        go_home(world, entity, home);
    }
    for (const nr::Entity entity : players_by_slot(world)) {
        if (entity == nr::kNoEntity) {
            continue;
        }
        auto& player = world.registry.get<PlayerControlled>(entity);
        player.push_wait = 0;
        player.respawn_wait = 0;
        if (auto* score = world.registry.try_get<Score>(entity)) {
            *score = {};
        }
        place_at_start(world, entity);
    }
}

bool anyone_pressed(const nr::World& world, uint32_t buttons) {
    for (uint32_t slot = 0; slot < nr::kMaxPlayers; ++slot) {
        if (world.players.pressed(static_cast<uint8_t>(slot), buttons)) {
            return true;
        }
    }
    return false;
}

// Enough points, or the most when the time is over. On a tie, the first of the tied to have the crown.
nr::Entity winner_of(const nr::World& world, const Match& match) {
    int32_t most = 0;
    int leaders = 0;
    nr::Entity leader = nr::kNoEntity;
    nr::Entity crowned = nr::kNoEntity;
    for (const nr::Entity entity : players_by_slot(world)) {
        const Score* score = entity != nr::kNoEntity ? world.registry.try_get<Score>(entity) : nullptr;
        if (score == nullptr || (leaders > 0 && score->points < most)) {
            continue;
        }
        if (leaders == 0 || score->points > most) {
            most = score->points;
            leaders = 0;
            crowned = nr::kNoEntity;
        }
        ++leaders;
        leader = entity;
        if (has_crown(world, entity)) {
            crowned = entity;
        }
    }
    const bool over = match.ticks >= match.time_limit_s * kTicksPerSecond;
    if (most < match.points_to_win && !over) {
        return nr::kNoEntity;
    }
    return leaders == 1 ? leader : crowned;
}

} // namespace

const Match* find_match(const nr::World& world) {
    const auto view = world.registry.view<const Match>();
    return view.empty() ? nullptr : &view.get<const Match>(view.front());
}

bool can_act(const nr::World& world, const PlayerControlled& player) {
    const Match* match = find_match(world);
    return player.respawn_wait == 0 && (match == nullptr || match->state != MatchState::Countdown);
}

bool has_crown(const nr::World& world, nr::Entity player) {
    const auto view = world.registry.view<const Crown>();
    return std::ranges::any_of(
        view, [&](nr::Entity entity) { return view.get<const Crown>(entity).holder == player; });
}

void update_match(nr::World& world) {
    remember_homes(world);
    Match* match = match_of(world);
    if (match == nullptr) {
        return;
    }
    ++match->ticks;
    const auto trigger = [&](MatchTrigger with) {
        if (nr::advance(kMatchTable, match->state, with)) {
            match->ticks = 0;
            nr::emit(world, MatchChanged{match->state, match->winner});
        }
    };
    const bool enough = std::popcount(world.players.active) >= 2;
    switch (match->state) {
    case MatchState::Waiting:
    case MatchState::Finished: {
        const bool waiting = match->state == MatchState::Waiting;
        const bool pressed = anyone_pressed(world, waiting ? kStart : kStart | kJump | kPush | kRun);
        if (enough && pressed && (waiting || match->ticks > match->result_s * kTicksPerSecond)) {
            match->winner = nr::kNoEntity;
            reset_arena(world);
            trigger(MatchTrigger::Start);
        }
        break;
    }
    case MatchState::Countdown:
        if (match->ticks >= match->countdown_s * kTicksPerSecond) {
            trigger(MatchTrigger::Elapsed);
        }
        break;
    case MatchState::Playing:
        match->winner = winner_of(world, *match);
        if (match->winner != nr::kNoEntity) {
            trigger(MatchTrigger::Won);
        }
        break;
    }
}

void update_falls(nr::World& world) {
    const Match* match = find_match(world);
    if (match == nullptr) {
        return;
    }
    for (const nr::Entity entity : players_by_slot(world)) {
        if (entity == nr::kNoEntity || !world.registry.all_of<nr::Transform>(entity)) {
            continue;
        }
        auto& player = world.registry.get<PlayerControlled>(entity);
        if (player.respawn_wait > 0) {
            if (--player.respawn_wait == 0) {
                place_at_start(world, entity);
            }
        } else if (world.registry.get<nr::Transform>(entity).position.y < match->fall_height) {
            nr::emit(world, PlayerFell{entity});
            player.respawn_wait = std::max(1, match->respawn_s * kTicksPerSecond);
            for (const auto [item, crown, home] : world.registry.view<Crown, Home>().each()) {
                if (crown.holder == entity) {
                    drop_crown(world, crown);
                    go_home(world, item, home);
                }
            }
        }
    }
    for (const auto [entity, home, transform] : world.registry.view<Home, nr::Transform>().each()) {
        if (transform.position.y < match->fall_height) {
            go_home(world, entity, home);
        }
    }
}

void update_crown(nr::World& world) {
    const Match* match = find_match(world);
    const std::array<nr::Entity, nr::kMaxPlayers> players = players_by_slot(world);
    for (const auto [item, crown, transform] : world.registry.view<Crown, nr::Transform>().each()) {
        for (const auto& [sequence, push] : nr::events<PlayerPushed>(world)) {
            if (crown.holder != nr::kNoEntity && push.player == crown.holder) {
                drop_crown(world, crown);
                nr::physics::place(world, item, transform.position, transform.rotation, nr::kUp * 2.f);
            }
        }
        crown.wait = std::max(0, crown.wait - 1);
        if (crown.holder == nr::kNoEntity && crown.wait == 0) {
            float nearest = crown.reach;
            for (const nr::Entity entity : players) {
                if (entity == nr::kNoEntity || !world.registry.all_of<nr::physics::Character>(entity) ||
                    !can_act(world, world.registry.get<PlayerControlled>(entity))) {
                    continue;
                }
                const auto& body = world.registry.get<nr::physics::Character>(entity);
                nr::Vec3 apart = transform.position - world.registry.get<nr::Transform>(entity).position;
                const float half = body.height / 2.f - body.radius;
                apart.y -= std::clamp(apart.y, -half, half); // from the line inside the capsule
                if (glm::length(apart) < nearest) {
                    nearest = glm::length(apart);
                    crown.holder = entity;
                }
            }
            if (crown.holder != nr::kNoEntity) {
                nr::emit(world, CrownTaken{crown.holder});
            }
        }
        if (crown.holder == nr::kNoEntity) {
            continue;
        }
        const auto& head = world.registry.get<nr::Transform>(crown.holder);
        nr::physics::place(world, item, head.position + nr::kUp * crown.carry_height, head.rotation);
        auto* score = world.registry.try_get<Score>(crown.holder);
        if (score != nullptr && match != nullptr && match->state == MatchState::Playing &&
            ++score->held_ticks == kTicksPerSecond) {
            score->held_ticks = 0;
            ++score->points;
            nr::emit(world, PointScored{crown.holder, score->points});
        }
    }
}

} // namespace game
