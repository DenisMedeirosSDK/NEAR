#pragma once

// ITransport over UDP, with ENet. It keeps its own time: the one given to update() is not used.

#include "core/error.h"
#include "net/transport.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace nr::net {

class Enet final : public ITransport {
public:
    struct HostDesc {
        // The machine's address to answer at, or empty for all of them. With "127.0.0.1" only this machine
        // reaches it, and the Windows firewall does not ask anything.
        std::string address;
        uint16_t port = 0; // 0 for any that is free; see port()
        // Whoever comes after these many gets no answer at all. To refuse someone with a reason, leave room.
        size_t most_peers = 16;
        double timeout_s = 5.0;
    };

    struct JoinDesc {
        std::string address; // "192.168.0.10", or the name of a machine, which may take a while to find
        uint16_t port = 0;
        double timeout_s = 5.0;
    };

    static Result<std::unique_ptr<Enet>> host(const HostDesc& desc);
    // The connection opens, or not, in the next updates.
    static Result<std::unique_ptr<Enet>> join(const JoinDesc& desc);

    ~Enet() override;
    Enet(const Enet&) = delete;
    Enet& operator=(const Enet&) = delete;
    Enet(Enet&&) = delete;
    Enet& operator=(Enet&&) = delete;

    // Where the host answers.
    uint16_t port() const;

    void send(Peer peer, Delivery delivery, std::span<const std::byte> bytes) override;
    void update(double seconds, std::vector<Incoming>& out) override;
    void disconnect(Peer peer) override;

private:
    struct State;
    explicit Enet(std::unique_ptr<State> state);

    std::unique_ptr<State> state_;
};

} // namespace nr::net
