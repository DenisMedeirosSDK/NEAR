#pragma once

// The side that joins somebody else's game. Its World is a copy: the host decides what happens in it, and
// whoever draws it does not know the difference (docs/ARQUITETURA.md, section 6.3).

#include "data/reflect.h"
#include "net/playback.h"
#include "net/transport.h"
#include "net/world_state.h"
#include "sim/input.h"
#include "sim/world.h"

#include <cstdint>
#include <deque>
#include <memory>
#include <span>
#include <vector>

namespace nr::net {

// Why it is over.
enum class Ending : uint8_t {
    None,
    Unreachable,   // nobody answered at that address
    OtherVersion,  // the games speak different protocols, or have other components
    OtherData,     // same program, but scenes or prefabs are not the same
    Full,          // no slots for everyone who wanted to come
    Misunderstood, // one side sent what the other cannot read
    Lost           // the host closed the game, or stopped answering
};
NR_ENUM(Ending, None, Unreachable, OtherVersion, OtherData, Full, Misunderstood, Lost)

class Client {
public:
    struct Desc {
        uint64_t data = 0;   // data_hash() of this machine's assets
        uint8_t players = 1; // who play on this machine
    };

    // `transport` is already on its way to the host.
    Client(std::unique_ptr<ITransport> transport, const Desc& desc);

    // Reads what arrived. Only between ticks: when a match begins, it replaces the whole state of `world`,
    // which must have the same components and parts as the host's.
    void update(double seconds, World& world);

    // While in the game, 60 times a second, instead of simulating: takes `world` to its next tick, as the
    // host had it, with its events; or a few ticks at once, when it is late. False when the next did not
    // arrive; then nothing moves and nothing happens, but the events before are gone.
    bool tick(World& world);

    // Once per tick, after joining: what the players here want, one command for each of slots(), in order.
    void send(std::span<const PlayerCommand> commands);

    // In the game: `world` is the host's.
    bool joined() const { return joined_; }

    // The slots of this machine's players, one bit each. 0 before joining.
    uint32_t slots() const { return slots_; }

    // The number of the last send().
    uint32_t sent() const { return newest_; }

    // The newest state of the host, which tick() shows later, its number, and the last send() that is in it.
    const WorldState& newest() const { return seen_.empty() ? first_ : seen_.back().state; }

    uint32_t newest_number() const { return seen_.empty() ? 0 : seen_.back().number; }

    uint32_t taken() const { return taken_; }

    // Another number when `world` was replaced.
    uint32_t match() const { return match_; }

    const Playback& playback() const { return playback_; }

    // None while it is not over. Afterwards nothing else happens here.
    Ending ending() const { return ending_; }

private:
    // A snapshot of which not everything arrived yet.
    struct Pieces {
        uint32_t number = 0;
        size_t missing = 0;
        std::vector<std::vector<std::byte>> pieces;
    };

    struct Seen {
        uint32_t number = 0;
        WorldState state;
    };

    void read(std::span<const std::byte> bytes, World& world);
    void begin_match(uint32_t match, uint32_t taken, std::span<const std::byte> state, World& world);
    void read_piece(data::BinaryReader& in);
    void read_snapshot(uint32_t number, std::span<const std::byte> bytes);
    void end(Ending why);

    std::unique_ptr<ITransport> transport_;
    Desc desc_;
    std::vector<Incoming> incoming_;
    Peer host_ = 0; // 0 until the connection opens
    uint32_t slots_ = 0;
    // The last ticks, the newest at the end, each with a command per player.
    std::deque<std::vector<PlayerCommand>> sent_;
    uint32_t newest_ = 0;
    uint32_t match_ = 0;
    std::vector<Pieces> waiting_; // by number
    std::deque<Seen> seen_;       // by number; the last is the newest that arrived whole
    WorldState first_;            // of the match, before any other
    uint32_t taken_ = 0;
    uint64_t told_ = 0; // the last tick whose events arrived
    Playback playback_;
    bool joined_ = false;
    Ending ending_ = Ending::None;
};

} // namespace nr::net
