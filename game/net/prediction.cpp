#include "game/net/prediction.h"

#include "core/assert.h"
#include "game/sim/components.h"
#include "game/sim/events.h"
#include "game/sim/match.h"
#include "game/sim/players.h"
#include "game/sim/schema.h"
#include "physics/physics.h"

#include <algorithm>
#include <bit>
#include <utility>

namespace game {

namespace {

// Of a correction, in each tick. In a quarter of a second, a tenth is left.
constexpr float kLeftPerTick = 0.85f;
constexpr float kNothing = 0.0005f; // meters
// More than the way of the wire rounds.
constexpr float kCorrection = 0.003f;
// In meters per tick of the host. Whoever is faster was put somewhere else, and is shown there at once. A
// push, however strong, is not: it is shown on its way.
constexpr float kFastest = 1.f;
// Half a second without an answer; then the oldest are forgotten.
constexpr size_t kMostSent = 30;

// Calls f(entity, slot) for each player of these slots that has a body.
template <class F>
void each_player(const nr::World& world, uint32_t slots, F&& f) {
    const std::array<nr::Entity, nr::kMaxPlayers> players = players_by_slot(world);
    for (; slots != 0; slots &= slots - 1) {
        const auto slot = static_cast<uint8_t>(std::countr_zero(slots));
        const nr::Entity entity = players.at(slot);
        if (entity != nr::kNoEntity && world.registry.all_of<nr::Transform, nr::physics::Character>(entity)) {
            f(entity, slot);
        }
    }
}

} // namespace

void Prediction::restart(uint32_t match) {
    ahead_ = std::make_unique<nr::World>(make_schema());
    nr::physics::attach(*ahead_, *jobs_);
    ahead_->assets = assets_;
    state_.clear();
    match_ = match;
    number_ = 0;
    offsets_ = {};
}

nr::Result<void> Prediction::tick(const nr::net::Client& client, std::span<const nr::PlayerCommand> commands,
                                  nr::World& shown) {
    const uint32_t slots = client.slots();
    NR_ASSERT(commands.size() == static_cast<size_t>(std::popcount(slots)), "{} commands for slots {:#x}",
              commands.size(), slots);
    const bool fresh = ahead_ == nullptr || client.match() != match_;
    if (fresh) {
        restart(client.match());
    }
    if (fresh || client.newest_number() != number_) {
        if (nr::Result<void> corrected = correct(client, slots); !corrected) {
            return corrected;
        }
    }
    Sent now{.number = client.sent(), .commands = {}};
    uint32_t left = slots;
    for (const nr::PlayerCommand& command : commands) {
        now.commands.push_back({static_cast<uint8_t>(std::countr_zero(left)), command});
        left &= left - 1;
    }
    play(now);
    sent_.push_back(std::move(now));
    if (sent_.size() > kMostSent) {
        sent_.pop_front();
    }
    for (nr::Vec3& offset : offsets_) {
        offset = glm::length(offset) < kNothing ? nr::Vec3(0.f) : offset * kLeftPerTick;
    }
    ++counts_.ticks;
    show(shown, slots);
    return {};
}

nr::Result<void> Prediction::correct(const nr::net::Client& client, uint32_t slots) {
    Places before{};
    uint32_t known = 0;
    each_player(*ahead_, slots, [&](nr::Entity entity, uint8_t slot) {
        before.at(slot) = ahead_->registry.get<nr::Transform>(entity).position;
        known |= 1u << slot;
    });

    const nr::net::WorldState& newest = client.newest();
    const uint64_t ticks = newest.tick - state_.tick;
    ahead_->begin_copied_tick(newest.tick, newest.active);
    if (nr::Result<void> done = nr::net::show(*ahead_, state_, newest); !done) {
        return done;
    }
    state_ = newest;
    number_ = client.newest_number();
    // What play() changed may be the same in both states.
    each_player(*ahead_, slots,
                [&](nr::Entity entity, uint8_t) { nr::net::show_again(*ahead_, state_, entity); });
    for (const nr::Entity entity : ahead_->registry.view<Match>()) {
        nr::net::show_again(*ahead_, state_, entity);
    }
    uint32_t placed = 0;
    each_player(*ahead_, slots, [&](nr::Entity entity, uint8_t slot) {
        const nr::Vec3 now = ahead_->registry.get<nr::Transform>(entity).position;
        const bool elsewhere = glm::distance(now, at_host_.at(slot)) > kFastest * static_cast<float>(ticks);
        placed |= elsewhere ? 1u << slot : 0u;
        at_host_.at(slot) = now;
    });
    nr::physics::follow(*ahead_);

    // The last command that is in the state stays: what is pressed next depends on it.
    while (!sent_.empty() && sent_.front().number < client.taken()) {
        sent_.pop_front();
    }
    for (const Sent& sent : sent_) {
        if (sent.number > client.taken()) {
            play(sent);
        } else {
            ahead_->begin_tick(sent.commands);
        }
    }
    each_player(*ahead_, slots, [&](nr::Entity entity, uint8_t slot) {
        if (((known >> slot) & 1u) == 0) {
            return;
        }
        const nr::Vec3 error = before.at(slot) - ahead_->registry.get<nr::Transform>(entity).position;
        const float size = glm::length(error);
        nr::Vec3& offset = offsets_.at(slot);
        if (((placed >> slot) & 1u) != 0) {
            offset = nr::Vec3(0.f);
            return;
        }
        offset += error;
        if (size > kCorrection) {
            ++counts_.corrections;
            counts_.largest = std::max(counts_.largest, size);
        }
    });
    return {};
}

// The part of game::tick that says where these players go, in the same order.
void Prediction::play(const Sent& sent) {
    ahead_->begin_tick(sent.commands);
    if (const Match* match = find_match(*ahead_); match != nullptr && match->state == MatchState::Countdown) {
        update_match(*ahead_); // it ends at a known time
    }
    uint32_t slots = 0;
    for (const nr::SlotCommand& command : sent.commands) {
        slots |= 1u << command.slot;
    }
    each_player(*ahead_, slots, [&](nr::Entity entity, uint8_t) { walk_player(*ahead_, entity); });
    each_player(*ahead_, slots, [&](nr::Entity entity, uint8_t) { start_push(*ahead_, entity); });
    each_player(*ahead_, slots,
                [&](nr::Entity entity, uint8_t) { nr::physics::move_alone(*ahead_, entity); });
}

void Prediction::show(nr::World& shown, uint32_t slots) const {
    // The jumps of these players were shown when they began.
    auto& jumps = shown.registry.ctx().get<nr::EventQueue<PlayerJumped>>().items;
    each_player(shown, slots, [&](nr::Entity entity, uint8_t slot) {
        std::erase_if(jumps, [&](const nr::Event<PlayerJumped>& jump) { return jump.data.player == entity; });
        const nr::World& ahead = *ahead_;
        if (!ahead.registry.valid(entity) || players_by_slot(ahead).at(slot) != entity) {
            return; // it is gone from the host already
        }
        auto& transform = shown.registry.get<nr::Transform>(entity);
        transform = ahead.registry.get<nr::Transform>(entity);
        transform.position += offsets_.at(slot);
        shown.registry.get<nr::physics::Character>(entity) =
            ahead.registry.get<nr::physics::Character>(entity);
        shown.registry.get<PlayerControlled>(entity).push_wait =
            ahead.registry.get<PlayerControlled>(entity).push_wait;
        for (const nr::Event<PlayerJumped>& jump : nr::events<PlayerJumped>(ahead)) {
            if (jump.data.player == entity) {
                nr::emit(shown, jump.data);
            }
        }
        for (const auto [item, crown, at] : shown.registry.view<Crown, nr::Transform>().each()) {
            if (crown.holder == entity) {
                at = {.position = transform.position + nr::kUp * crown.carry_height,
                      .rotation = transform.rotation,
                      .scale = at.scale};
            }
        }
    });
}

} // namespace game
