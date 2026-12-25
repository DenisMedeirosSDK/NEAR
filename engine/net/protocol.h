#pragma once

// What host and clients say to each other. Every message is a byte with its type, and then its fields.
// Private to engine/net: whoever uses it sees Host and Client.

#include "data/binary.h"
#include "data/reflect.h"
#include "net/client.h"

#include <cstdint>

namespace nr::net {

// Goes up with any change to the messages. Older and newer games then refuse each other instead of
// misreading.
inline constexpr uint32_t kProtocol = 1;
// First thing a host reads, so a stranger's packet is not taken for a player.
inline constexpr uint32_t kGreeting = 0x4E45524E; // "NREN"

enum class MessageType : uint8_t {
    Hello,   // client: who wants to play
    Welcome, // host: the slots given; the State comes right after
    Refusal, // host: why not, and it closes
    State,   // host: a whole World, as a snapshot, to go on from
    Commands // client, unreliable: what its players want in the last ticks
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
};
NR_REFLECT(Commands, newest, ticks)

inline constexpr uint8_t kMostRepeated = 8;

template <class T>
data::BinaryWriter write_message(MessageType type, const T& message) {
    data::BinaryWriter out;
    out.pod(type);
    data::save(out, message);
    return out;
}

} // namespace nr::net
