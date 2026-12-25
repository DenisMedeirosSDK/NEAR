#pragma once

// The players of this machine move at once in a game that somebody else hosts (docs/ARQUITETURA.md, section
// 6.3). A second World, ahead of the one that is shown, has the newest state of the host; the commands that
// were sent and are not in it yet are played again on top of it, only for the players of this machine. The
// rest of the game is always the host's.

#include "core/jobs.h"
#include "core/math.h"
#include "net/client.h"
#include "net/world_state.h"
#include "sim/assets.h"
#include "sim/input.h"
#include "sim/world.h"

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <span>
#include <vector>

namespace game {

class Prediction {
public:
    struct Counts {
        uint64_t ticks = 0;
        uint64_t corrections = 0; // times that one of them was not where the host had it, nor put elsewhere
        float largest = 0.f;      // meters
    };

    // Both must outlive it.
    Prediction(nr::JobSystem& jobs, nr::Assets& assets)
        : jobs_(&jobs)
        , assets_(&assets) {}

    // Once per tick while in the game, after Client::send with these commands and Client::tick with `shown`:
    // puts the players of this machine in it where they are now, with what they carry. Fails when the state
    // of the host does not fit.
    nr::Result<void> tick(const nr::net::Client& client, std::span<const nr::PlayerCommand> commands,
                          nr::World& shown);

    const Counts& counts() const { return counts_; }

private:
    struct Sent {
        uint32_t number = 0;
        std::vector<nr::SlotCommand> commands;
    };

    using Places = std::array<nr::Vec3, nr::kMaxPlayers>;

    void restart(uint32_t match);
    // To the newest state of the host, and again up to the last tick that was already shown.
    nr::Result<void> correct(const nr::net::Client& client, uint32_t slots);
    void play(const Sent& sent);
    void show(nr::World& shown, uint32_t slots) const;

    nr::JobSystem* jobs_;
    nr::Assets* assets_;
    std::unique_ptr<nr::World> ahead_;
    nr::net::WorldState state_; // of the host, that ahead_ began from
    uint32_t match_ = 0;
    uint32_t number_ = 0;   // of state_
    std::deque<Sent> sent_; // the ones not in state_, after the last one that is
    // From where a player is to where it is shown: what is left of the corrections.
    Places offsets_{};
    Places at_host_{}; // in state_
    Counts counts_;
};

} // namespace game
