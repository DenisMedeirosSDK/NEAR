#pragma once

// Replays: the commands of every tick plus the state hashes they produced. Playing one back and comparing the
// hashes proves determinism, and when it breaks, says at which tick and in which component
// (docs/FERRAMENTAL.md, section 5). File format: JSON lines, a header and then one line per tick.

#include "core/error.h"
#include "sim/input.h"
#include "sim/world.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace nr {

struct SectionHash {
    std::string name;
    uint64_t hash = 0;
};

struct ReplayTick {
    uint64_t tick = 0;
    std::vector<SlotCommand> commands;
    // Of the state after the tick. A recording may leave it out of most ticks; then nothing is compared.
    std::optional<uint64_t> hash{};
    std::vector<SectionHash> sections{};
};

struct Replay {
    std::string scene;       // as given when recorded, relative to the repository
    uint64_t scene_hash = 0; // of the scene file, to catch a scene edited since
    uint64_t seed = 1;
    std::vector<ReplayTick> ticks; // from 1, or from any other when there is a `state`; consecutive
    // File with the state it starts from, next to the replay. Empty: the scene as loaded.
    std::string state{};
};

std::string write_replay(const Replay& replay);
Result<Replay> read_replay(std::string_view text, std::string_view source);

// Hashes of the World as it is now, with the commands that produced it.
ReplayTick capture_tick(const World& world, std::span<const SlotCommand> commands, Snapshot& scratch);

struct Divergence {
    uint64_t tick = 0;
    std::vector<std::string> sections; // whose hashes differ: "transform", "mover"...

    std::string describe() const;
};

std::optional<Divergence> compare(const ReplayTick& expected, const ReplayTick& actual);

using TickFunction = void (*)(World& world, std::span<const SlotCommand> commands);

// Plays the replay's commands from the World's current state, normally the scene just loaded. With verify,
// stops at the first tick whose hash differs from the recorded one.
std::optional<Divergence> play_replay(World& world, TickFunction tick, const Replay& replay,
                                      uint64_t max_ticks, bool verify);

} // namespace nr
