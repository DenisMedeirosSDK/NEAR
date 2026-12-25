#pragma once

// Shows the states that a host sent, one tick at a time and a little late, so that the World of the client
// moves as evenly as the host's even though its states come in jumps and some never do. Whoever draws, plays
// sounds or animates sees a World like any other: ticks one after the other, each with its events.

#include "core/error.h"
#include "net/world_state.h"
#include "sim/components.h"
#include "sim/world.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <span>
#include <vector>

namespace nr::net {

class Playback {
public:
    struct Counts {
        uint64_t shown = 0;  // ticks
        uint64_t waits = 0;  // calls that had nothing to show
        uint64_t extras = 0; // ticks shown together with another, to be less late
    };

    // From the World as it is now.
    void begin(const World& world);

    // Newer than every other one.
    void add(WorldState state);
    // What happened in a tick, as write_events() gives it; also in order.
    void add_events(uint64_t tick, std::span<const std::byte> bytes);

    // How many times to call tick() now, in a call 60 times a second: 1, unless it is too late.
    uint32_t due(const World& world);

    // Goes to the next tick. False when it did not arrive yet: then the World stays as it is, without events.
    // Fails when what arrived does not fit the World.
    Result<bool> tick(World& world);

    // The newest tick that can be shown.
    uint64_t newest() const { return waiting_.empty() ? shown_.tick : waiting_.back().tick; }

    const Counts& counts() const { return counts_; }

private:
    struct Moving {
        Entity entity = kNoEntity;
        Transform from;
        Transform to;
    };

    struct Happened {
        uint64_t tick = 0;
        std::vector<std::byte> bytes;
    };

    // Everything but what moves goes to the next state at once: the events on the way to it speak of
    // entities that are only there.
    Result<void> start_next(World& world);

    WorldState shown_; // the World is like this, except for moving_, which is on its way
    uint64_t from_tick_ = 0;
    std::vector<Moving> moving_;
    std::deque<WorldState> waiting_;
    std::deque<Happened> events_;
    uint64_t least_spare_ = UINT64_MAX; // since the last decision
    uint32_t calls_ = 0;                // since then
    uint64_t extras_ = 0;               // still to show, by that decision
    Counts counts_;
};

} // namespace nr::net
