#pragma once

// Messages between machines, and nothing about what is in them (docs/ARQUITETURA.md, section 6.3). Two
// implementations with one contract: Loopback, in memory, with delay and loss made on purpose, and ENet.
//
// No thread and no clock: what arrived is given by update(), and the time comes from whoever calls it.

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace nr::net {

// One connection, from the moment it opens. Never used again after it closes. Each side has its own number
// for it.
using Peer = uint32_t;

enum class Delivery : uint8_t {
    Reliable,  // arrives once and in the order sent, however long that takes; any size
    Unreliable // may be lost, or arrive after a later one, but not twice; at most kLargestUnreliable bytes
};

// Fits in one datagram of any local network, so losing one never loses half a message.
inline constexpr size_t kLargestUnreliable = 1200;

struct Incoming {
    enum class Kind : uint8_t {
        Connected, // comes before anything else of the peer; from here on it can be sent to
        Message,
        Disconnected // the last of the peer: it left, stopped answering, or could not be reached at all
    };
    Kind kind = Kind::Message;
    Peer peer = 0;
    std::vector<std::byte> bytes; // of a message
};

class ITransport {
public:
    ITransport() = default;
    virtual ~ITransport() = default;
    ITransport(const ITransport&) = delete;
    ITransport& operator=(const ITransport&) = delete;
    ITransport(ITransport&&) = delete;
    ITransport& operator=(ITransport&&) = delete;

    // Leaves on the way at the time of the last update(). Ignored when the peer is gone: that may be known
    // here only after the next update().
    virtual void send(Peer peer, Delivery delivery, std::span<const std::byte> bytes) = 0;

    // Everything that arrived until `seconds`, added to `out`. The time only goes forward; where it starts
    // does not matter.
    virtual void update(double seconds, std::vector<Incoming>& out) = 0;

    // Closes after what was sent reliably arrives. Nothing else about this peer comes out of update().
    virtual void disconnect(Peer peer) = 0;
};

} // namespace nr::net
