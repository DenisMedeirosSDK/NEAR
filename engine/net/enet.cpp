#include "net/enet.h"

#include "core/assert.h"

// Brings the socket headers of the system, and on Windows the macros `near` and `far`.
#include <enet/enet.h>

#include <algorithm>
#include <map>
#include <utility>

namespace nr::net {

namespace {

constexpr enet_uint8 kReliableChannel = 0;
constexpr enet_uint8 kUnreliableChannel = 1;
constexpr size_t kChannels = 2;
// Far above a whole state (15 KB), and far below what would let a stranger fill the memory.
constexpr size_t kLargestMessage = size_t{4} * 1024 * 1024;
constexpr enet_uint32 kThrottleMs = 1000;

void set_timeout(ENetPeer* peer, double seconds) {
    const auto ms = static_cast<enet_uint32>(seconds * 1000.0);
    enet_peer_timeout(peer, ENET_PEER_TIMEOUT_LIMIT, ms, ms);
}

} // namespace

struct Enet::State {
    bool initialized = false;
    ENetHost* host = nullptr;
    double timeout_s = 0.0;
    Peer next_peer = 1;
    std::map<Peer, ENetPeer*> peers; // the ones that can still be heard

    State() = default;
    State(const State&) = delete;
    State& operator=(const State&) = delete;
    State(State&&) = delete;
    State& operator=(State&&) = delete;

    ~State() {
        if (host != nullptr) {
            // The others know at once, instead of waiting for an answer that does not come.
            for (ENetPeer& peer : std::span(host->peers, host->peerCount)) {
                enet_peer_disconnect_now(&peer, 0);
            }
            enet_host_destroy(host);
        }
        if (initialized) {
            enet_deinitialize();
        }
    }

    // The system counts the calls, so each transport makes its own.
    Result<void> initialize() {
        if (enet_initialize() != 0) {
            return fail("the network of the system did not start");
        }
        initialized = true;
        return {};
    }

    Peer add(ENetPeer* peer) {
        const Peer id = next_peer++;
        peers[id] = peer;
        return id;
    }

    // 0 when it is not heard any more.
    Peer id_of(const ENetPeer* peer) const {
        const auto found = std::ranges::find(peers, peer, [](const auto& entry) { return entry.second; });
        return found == peers.end() ? 0 : found->first;
    }
};

Enet::Enet(std::unique_ptr<State> state)
    : state_(std::move(state)) {}

Enet::~Enet() = default;

Result<std::unique_ptr<Enet>> Enet::host(const HostDesc& desc) {
    auto state = std::make_unique<State>();
    if (Result<void> started = state->initialize(); !started) {
        return std::unexpected(std::move(started).error());
    }
    ENetAddress address{.host = ENET_HOST_ANY, .port = desc.port};
    if (!desc.address.empty() && enet_address_set_host_ip(&address, desc.address.c_str()) != 0) {
        return fail("'{}' is not an address, use one such as 192.168.0.10", desc.address);
    }
    state->host = enet_host_create(&address, desc.most_peers, kChannels, 0, 0);
    if (state->host == nullptr) {
        return fail("port {} cannot be used; another program, or another game, may be using it", desc.port);
    }
    state->host->maximumPacketSize = kLargestMessage;
    state->timeout_s = desc.timeout_s;
    return std::unique_ptr<Enet>(new Enet(std::move(state)));
}

Result<std::unique_ptr<Enet>> Enet::join(const JoinDesc& desc) {
    auto state = std::make_unique<State>();
    if (Result<void> started = state->initialize(); !started) {
        return std::unexpected(std::move(started).error());
    }
    ENetAddress address{.host = 0, .port = desc.port};
    if (desc.address.empty() || enet_address_set_host(&address, desc.address.c_str()) != 0) {
        return fail("no machine was found at '{}'", desc.address);
    }
    state->host = enet_host_create(nullptr, 1, kChannels, 0, 0);
    if (state->host == nullptr) {
        return fail("the system gave no port to connect from");
    }
    state->host->maximumPacketSize = kLargestMessage;
    state->timeout_s = desc.timeout_s;
    ENetPeer* peer = enet_host_connect(state->host, &address, kChannels, 0);
    NR_ASSERT(peer != nullptr, "a new ENet host has room for one peer");
    set_timeout(peer, desc.timeout_s);
    state->add(peer);
    return std::unique_ptr<Enet>(new Enet(std::move(state)));
}

uint16_t Enet::port() const {
    ENetAddress address{};
    const int got = enet_socket_get_address(state_->host->socket, &address);
    NR_ASSERT(got == 0, "a bound socket has an address");
    return address.port;
}

void Enet::send(Peer peer, Delivery delivery, std::span<const std::byte> bytes) {
    const bool reliable = delivery == Delivery::Reliable;
    NR_ASSERT(reliable || bytes.size() <= kLargestUnreliable,
              "an unreliable message has {} bytes, and at most {} fit in a datagram", bytes.size(),
              kLargestUnreliable);
    NR_ASSERT(bytes.size() <= kLargestMessage, "a message has {} bytes, and the largest is {}", bytes.size(),
              kLargestMessage);
    const auto found = state_->peers.find(peer);
    if (found == state_->peers.end()) {
        return;
    }
    const auto flag =
        static_cast<enet_uint32>(reliable ? ENET_PACKET_FLAG_RELIABLE : ENET_PACKET_FLAG_UNSEQUENCED);
    ENetPacket* packet = enet_packet_create(bytes.data(), bytes.size(), flag);
    NR_ASSERT(packet != nullptr, "ENet has no memory for {} bytes", bytes.size());
    if (enet_peer_send(found->second, reliable ? kReliableChannel : kUnreliableChannel, packet) != 0) {
        enet_packet_destroy(packet); // it is closing, which update() will tell
    }
}

void Enet::update(double /*seconds*/, std::vector<Incoming>& out) {
    ENetEvent event{};
    // Also sends what is waiting. An error of the socket is seen as silence, and ends in a timeout.
    while (enet_host_service(state_->host, &event, 0) > 0) {
        Peer peer = state_->id_of(event.peer);
        switch (event.type) {
        case ENET_EVENT_TYPE_CONNECT:
            if (peer == 0) { // a client added its own when it began to connect
                peer = state_->add(event.peer);
            }
            set_timeout(event.peer, state_->timeout_s);
            // Otherwise ENet itself drops unreliable messages when the time of the way varies.
            enet_peer_throttle_configure(event.peer, kThrottleMs, ENET_PEER_PACKET_THROTTLE_SCALE, 0);
            out.push_back({.kind = Incoming::Kind::Connected, .peer = peer, .bytes = {}});
            break;
        case ENET_EVENT_TYPE_RECEIVE: {
            const auto* data = reinterpret_cast<const std::byte*>(event.packet->data);
            if (peer != 0) {
                out.push_back({.kind = Incoming::Kind::Message,
                               .peer = peer,
                               .bytes = {data, data + event.packet->dataLength}});
            }
            enet_packet_destroy(event.packet);
            break;
        }
        case ENET_EVENT_TYPE_DISCONNECT:
            if (peer != 0) {
                state_->peers.erase(peer);
                out.push_back({.kind = Incoming::Kind::Disconnected, .peer = peer, .bytes = {}});
            }
            break;
        case ENET_EVENT_TYPE_NONE:
            break;
        }
    }
}

void Enet::disconnect(Peer peer) {
    if (const auto found = state_->peers.find(peer); found != state_->peers.end()) {
        enet_peer_disconnect_later(found->second, 0);
        state_->peers.erase(found);
    }
}

} // namespace nr::net
