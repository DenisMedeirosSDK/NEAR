#pragma once

// The side with authority. The game goes on in its World as if everybody were on this machine; this only
// lets others in and gives them slots (docs/ARQUITETURA.md, section 6.3).

#include "net/client.h"
#include "net/command_queue.h"
#include "net/transport.h"
#include "net/world_state.h"
#include "sim/input.h"
#include "sim/world.h"

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace nr::net {

class Host {
public:
    struct Desc {
        uint64_t data = 0; // data_hash() of this machine's assets
        // The ones a guest may press. The others are for this machine alone.
        uint32_t buttons = ~0u;
    };

    // Another machine in the game.
    struct Guest {
        Peer peer = 0;
        uint32_t slots = 0; // of its players, one bit each
        CommandQueue commands;
        uint32_t seen = 0;  // the last snapshot that it has
        uint64_t since = 0; // tick of the whole state that it began with
        uint64_t sent_bytes = 0;
    };

    Host(std::unique_ptr<ITransport> transport, const Desc& desc);

    // Reads what arrived and lets in who fits. Only between ticks: who enters receives `world` as it is.
    // `open` are the slots that nobody on this machine uses, one bit each.
    void update(double seconds, const World& world, uint32_t open);

    // Once per tick: adds what the players of the guests want. Players who are gone stand still, until
    // someone else enters in their place.
    void commands(std::vector<SlotCommand>& out);

    // After each tick, always: sends what changed, in every second one, and what happened.
    void after_tick(const World& world);

    // The World was replaced, such as by another match: everybody goes on from this one, and the players who
    // are gone are not in it.
    void send_state(const World& world);

    // In the order they came.
    std::span<const Guest> guests() const { return guests_; }

    // All slots of the guests.
    uint32_t taken() const;

    // Slots of players who are gone.
    uint32_t vacant() const;

private:
    // Connected, and did not say who it is yet.
    struct Stranger {
        Peer peer = 0;
        double since = 0.0;
    };

    struct Happened {
        uint64_t tick = 0;
        std::vector<std::byte> bytes;
    };

    void hear_commands(Guest& guest, data::BinaryReader& in);
    void read(Peer peer, std::span<const std::byte> bytes, const World& world, uint32_t open);
    void welcome(Peer peer, uint8_t players, const World& world, uint32_t open);
    // Out, with the reason.
    void refuse(Peer peer, Ending why);
    void forget(Peer peer);
    void send_state(Guest& guest, const World& world);
    void send_snapshot(Guest& guest, const WorldState& now);
    void send(Guest& guest, Delivery delivery, std::span<const std::byte> bytes);

    std::unique_ptr<ITransport> transport_;
    Desc desc_;
    std::vector<Incoming> incoming_;
    std::vector<Guest> guests_;
    std::vector<Stranger> strangers_;
    std::vector<SlotCommand> gone_;  // the last of each player who is gone
    std::vector<Happened> happened_; // in the last ticks that had events
    Snapshot scratch_;
    uint32_t match_ = 1;
    uint32_t number_ = 0;          // of the last snapshot
    uint32_t match_began_ = 0;     // number_ then
    std::vector<WorldState> kept_; // the last snapshots, each at its number modulo the size
};

} // namespace nr::net
