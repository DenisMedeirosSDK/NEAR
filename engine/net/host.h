#pragma once

// The side with authority. The game goes on in its World as if everybody were on this machine; this only
// lets others in and gives them slots (docs/ARQUITETURA.md, section 6.3).

#include "net/client.h"
#include "net/transport.h"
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
    };

    // Another machine in the game.
    struct Guest {
        Peer peer = 0;
        uint32_t slots = 0; // of its players, one bit each
    };

    Host(std::unique_ptr<ITransport> transport, const Desc& desc);

    // Reads what arrived and lets in who fits. Only between ticks: who enters receives `world` as it is.
    // `open` are the slots that nobody on this machine uses, one bit each.
    void update(double seconds, const World& world, uint32_t open);

    // The World was replaced, such as by another match: everybody goes on from this one.
    void send_state(const World& world);

    // In the order they came.
    std::span<const Guest> guests() const { return guests_; }

    // All slots of the guests.
    uint32_t taken() const;

private:
    // Connected, and did not say who it is yet.
    struct Stranger {
        Peer peer = 0;
        double since = 0.0;
    };

    void read(Peer peer, std::span<const std::byte> bytes, const World& world, uint32_t open);
    void welcome(Peer peer, uint8_t players, const World& world, uint32_t open);
    // Out, with the reason.
    void refuse(Peer peer, Ending why);
    void forget(Peer peer);
    void send_state(Peer peer, const World& world);

    std::unique_ptr<ITransport> transport_;
    Desc desc_;
    std::vector<Incoming> incoming_;
    std::vector<Guest> guests_;
    std::vector<Stranger> strangers_;
    Snapshot scratch_;
};

} // namespace nr::net
