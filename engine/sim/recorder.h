#pragma once

// Records a game while it is played, for reports of bugs: every command since the start, which are a few
// bytes, and the hashes of the state now and then, which take longer.

#include "sim/replay.h"
#include "sim/world.h"

#include <cstdint>
#include <span>

namespace nr {

class Recorder {
public:
    // Measured in many_bodies: hashing takes 1 ms, as much as the tick, so it is not done in all of them.
    static constexpr uint64_t kHashEvery = 10;

    // `start` says where the game starts from, and has no ticks.
    explicit Recorder(Replay start)
        : replay_(std::move(start)) {}

    // Before the tick, so that the commands of one that crashes are in the recording.
    void before_tick(const World& world, std::span<const SlotCommand> commands);
    void after_tick(const World& world);
    // Hashes the last tick, even if it is not its turn: the state a report is about.
    void hash_last(const World& world);

    const Replay& replay() const { return replay_; }

private:
    Replay replay_;
    Snapshot scratch_;
};

} // namespace nr
