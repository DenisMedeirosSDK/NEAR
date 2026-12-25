#pragma once

// What host and clients say to each other. Every message is a byte with its type, and then its fields.
// Private to engine/net: whoever uses it sees Host and Client.

#include "data/binary.h"
#include "data/reflect.h"
#include "net/client.h"
#include "net/transport.h"

#include <cstddef>
#include <cstdint>

namespace nr::net {

// Goes up with any change to the messages. Older and newer games then refuse each other instead of
// misreading.
inline constexpr uint32_t kProtocol = 1;
// First thing a host reads, so a stranger's packet is not taken for a player.
inline constexpr uint32_t kGreeting = 0x4E45524E; // "NREN"

enum class MessageType : uint8_t {
    Hello,    // client: who wants to play
    Welcome,  // host: the slots given; the State comes right after
    Refusal,  // host: why not, and it closes
    State,    // host: a whole World, as a snapshot, to go on from
    Commands, // client, unreliable: what its players want in the last ticks
    Snapshot  // host, unreliable: a piece of what changed in the World
};

// These four fields never change place, so any two versions can compare them.
struct Hello {
    uint32_t greeting = kGreeting;
    uint32_t protocol = kProtocol;
    uint64_t layout = 0; // World::layout_hash()
    uint64_t data = 0;   // data_hash()
    uint8_t players = 1; // on that machine
};
NR_REFLECT(Hello, greeting, protocol, layout, data, players)

struct Welcome {
    uint32_t slots = 0; // one bit for each
};
NR_REFLECT(Welcome, slots)

struct Refusal {
    Ending why = Ending::None;
};
NR_REFLECT(Refusal, why)

// Followed by the commands: for each tick, from the oldest to `newest`, one for each player of the machine,
// in the order of their slots. Most of them were sent before, in case that message was lost.
struct Commands {
    uint32_t newest = 0; // ticks of the client since it joined, from 1
    uint8_t ticks = 0;
    uint32_t seen = 0; // number of the last snapshot that arrived whole, 0 before the first
};
NR_REFLECT(Commands, newest, ticks, seen)

inline constexpr uint8_t kMostRepeated = 8;

// Goes before the bytes of the World in a State.
struct StateHeader {
    uint32_t match = 0; // goes up with each State sent to everyone: snapshots of another one do not count
    uint32_t taken = 0; // as in SnapshotHeader
};
NR_REFLECT(StateHeader, match, taken)

// Before each piece. All of them are needed to read any.
struct PieceHeader {
    uint32_t match = 0;
    uint32_t number = 0; // of the snapshot, from 1 and never repeated
    uint8_t piece = 0;
    uint8_t pieces = 1;
};
NR_REFLECT(PieceHeader, match, number, piece, pieces)

// At the start of the pieces put together. Then come the ticks after `from` in which something happened, each
// with its events, and at last the difference (net/world_state.h). So who has this has every event before it.
struct SnapshotHeader {
    uint32_t from = 0; // number of the snapshot it is a difference from; 0 is a World with nothing
    uint64_t tick = 0;
    uint32_t active = 0;
    uint32_t taken = 0;   // the last tick of the client's commands that is in it
    uint8_t happened = 0; // how many EventsHeader come next
};
NR_REFLECT(SnapshotHeader, from, tick, active, taken, happened)

// Before the events of a tick, as nr::write_events() gives them.
struct EventsHeader {
    uint8_t before = 0; // the tick of the snapshot, by how much
    uint16_t size = 0;
};
NR_REFLECT(EventsHeader, before, size)

// The type, the header of the piece and these bytes fill one unreliable message.
inline constexpr size_t kPieceBytes = kLargestUnreliable - 11;
// Both sides keep this many snapshots, two seconds of them, to make and read differences.
inline constexpr uint32_t kSnapshotsKept = 64;
inline constexpr uint64_t kTicksPerSnapshot = 2; // 30 a second
inline constexpr uint64_t kTicksKept = kSnapshotsKept * kTicksPerSnapshot;
static_assert(kTicksKept <= UINT8_MAX);

template <class T>
data::BinaryWriter write_message(MessageType type, const T& message) {
    data::BinaryWriter out;
    out.pod(type);
    data::save(out, message);
    return out;
}

} // namespace nr::net
