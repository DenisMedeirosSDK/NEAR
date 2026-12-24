#include "sim/recorder.h"

namespace nr {

void Recorder::before_tick(const World& world, std::span<const SlotCommand> commands) {
    replay_.ticks.push_back({.tick = world.tick + 1, .commands = {commands.begin(), commands.end()}});
}

void Recorder::after_tick(const World& world) {
    if (world.tick % kHashEvery == 0) {
        hash_last(world);
    }
}

void Recorder::hash_last(const World& world) {
    if (replay_.ticks.empty() || replay_.ticks.back().tick != world.tick) {
        return; // nothing was simulated yet
    }
    ReplayTick& last = replay_.ticks.back();
    if (!last.hash) {
        last = capture_tick(world, last.commands, scratch_);
    }
}

} // namespace nr
