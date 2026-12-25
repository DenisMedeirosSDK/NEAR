#include "net/playback.h"

#include "core/assert.h"

#include <algorithm>
#include <utility>

namespace nr::net {

namespace {

// Two seconds with more than this in hand all the time, and it is showing things later than it must.
constexpr uint64_t kSpare = 2;
constexpr uint32_t kCallsToDecide = 120;
// Then it goes a little faster: an extra tick in every few, which nobody notices.
constexpr uint32_t kCallsPerExtra = 4;
// After a pause of this machine there is a lot to show, and it goes by quickly.
constexpr uint64_t kFarBehind = 30;
constexpr uint64_t kMostAtOnce = 4;
// In meters per tick. Whoever is faster was put somewhere else, and does not pass through the middle.
constexpr float kFastest = 1.f;

} // namespace

void Playback::begin(const World& world) {
    capture(world, shown_);
    from_tick_ = world.tick;
    moving_.clear();
    waiting_.clear();
    events_.clear();
    least_spare_ = UINT64_MAX;
    calls_ = 0;
    extras_ = 0;
}

void Playback::add(WorldState state) {
    NR_ASSERT(state.tick > newest(), "state of tick {} after the one of {}", state.tick, newest());
    waiting_.push_back(std::move(state));
}

void Playback::add_events(uint64_t tick, std::span<const std::byte> bytes) {
    events_.push_back({.tick = tick, .bytes = {bytes.begin(), bytes.end()}});
}

// How many ticks to go now.
uint64_t Playback::due(const World& world) {
    const uint64_t spare = newest() - world.tick;
    if (spare > kFarBehind) {
        return kMostAtOnce;
    }
    ++calls_;
    if (extras_ > 0) {
        if (calls_ % kCallsPerExtra != 0) {
            return 1;
        }
        calls_ = --extras_ > 0 ? calls_ : 0;
        return 2;
    }
    least_spare_ = std::min(least_spare_, spare);
    if (calls_ >= kCallsToDecide) {
        extras_ = least_spare_ > kSpare ? least_spare_ - kSpare : 0;
        least_spare_ = UINT64_MAX;
        calls_ = 0;
    }
    return 1;
}

Result<bool> Playback::tick(World& world) {
    const uint64_t last = world.tick;
    const uint64_t next = std::min(last + due(world), newest());
    if (next == last) {
        world.begin_copied_tick(last, world.players.active);
        ++counts_.waits;
        return false;
    }
    world.begin_copied_tick(next, world.players.active);
    while (next > shown_.tick) {
        if (Result<void> started = start_next(world); !started) {
            return std::unexpected(std::move(started).error());
        }
    }
    world.players.active = shown_.active;
    const float way = static_cast<float>(next - from_tick_) / static_cast<float>(shown_.tick - from_tick_);
    for (const Moving& moving : moving_) {
        world.registry.get<Transform>(moving.entity) =
            next == shown_.tick ? moving.to : interpolate(moving.from, moving.to, way);
    }
    while (!events_.empty() && events_.front().tick <= next) {
        const Happened& happened = events_.front();
        if (happened.tick > last && !read_events(world, happened.bytes)) {
            return fail("the events of tick {} make no sense", happened.tick);
        }
        events_.pop_front();
    }
    counts_.shown += next - last;
    counts_.extras += next - last - 1;
    return true;
}

Result<void> Playback::start_next(World& world) {
    WorldState next = std::move(waiting_.front());
    waiting_.pop_front();
    from_tick_ = shown_.tick;
    const auto ticks = static_cast<float>(next.tick - from_tick_);
    for (const Moving& moving : moving_) { // the way to shown_ may have been cut short
        world.registry.get<Transform>(moving.entity) = moving.to;
    }
    moving_.clear();
    for (const auto& [entity, before] : changed_transforms(world, shown_, next)) {
        moving_.push_back({.entity = entity, .from = before, .to = {}});
    }
    if (Result<void> shown = show(world, shown_, next); !shown) {
        return shown;
    }
    std::erase_if(moving_, [&](Moving& moving) {
        moving.to = world.registry.get<Transform>(moving.entity);
        return glm::distance(moving.from.position, moving.to.position) > kFastest * ticks;
    });
    shown_ = std::move(next);
    return {};
}

} // namespace nr::net
