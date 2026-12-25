#pragma once

// The commands of one guest, between the network, which brings them in bursts, and the ticks of the host,
// which take one each. A few wait here on purpose: they are the ticks that a late message has to arrive.

#include "sim/input.h"

#include <cstdint>
#include <map>
#include <span>
#include <vector>

namespace nr::net {

class CommandQueue {
public:
    // Ticks that wait before the first is taken, and that are kept waiting afterwards.
    static constexpr size_t kSpare = 2;
    // A guest that went silent goes on doing the same for this long, and then stands still.
    static constexpr int32_t kTicksToRepeat = 15;

    explicit CommandQueue(size_t players);

    // What one player each wanted in a tick. Ignored when that tick already passed.
    void push(uint32_t tick, std::span<const PlayerCommand> commands);

    // Of the next tick. When there is none, the last one again.
    std::span<const PlayerCommand> next();

    // What next() gave last.
    std::span<const PlayerCommand> last() const { return last_; }

    // The last tick that next() took from the guest, 0 before the first.
    uint32_t taken() const { return taken_; }

    // Ticks of the host that found nothing here, since the first command.
    uint64_t missed() const { return missed_; }

    size_t waiting() const { return waiting_.size(); }

private:
    void skip();

    std::map<uint32_t, std::vector<PlayerCommand>> waiting_;
    std::vector<PlayerCommand> last_;
    uint32_t taken_ = 0;
    uint64_t missed_ = 0;
    int32_t silent_ = 0; // ticks in a row
    bool started_ = false;
    // The fewest that waited in the last ticks. When there are always more than needed, the guest is seen
    // later than it could be.
    size_t fewest_ = SIZE_MAX;
    int32_t watched_ = 0;
};

// Stands still, looking the same way.
PlayerCommand at_rest(const PlayerCommand& last);

} // namespace nr::net
