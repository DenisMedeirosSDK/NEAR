#include "net/loopback.h"

#include "core/assert.h"
#include "sim/rng.h"

#include <algorithm>
#include <map>
#include <utility>

namespace nr::net {

namespace {

constexpr float kMostLoss = 0.9f;

struct Packet {
    double at = 0.0;
    uint64_t order = 0; // of sending, among everything in the network
    bool reliable = true;
    Incoming incoming;
};

// One direction of a connection.
struct Pipe {
    std::vector<Packet> on_the_way;
    double open_from = 0.0;     // nothing arrives before the news that the connection exists
    double reliable_from = 0.0; // nor a reliable message before the previous one
    uint64_t newest = 0;        // order of the last unreliable message delivered
    bool closed = false;        // to the receiver: it asked to close, or was told that it closed
};

struct Link {
    Pipe to_host;
    Pipe to_client;
};

} // namespace

struct Loopback::State {
    Conditions conditions;
    Rng rng;
    uint64_t sent = 0;
    Peer next_peer = 1;
    std::map<Peer, Link> links; // in order, so that deliveries are too
    End* host = nullptr;

    double travel() {
        return conditions.delay_s + conditions.jitter_s * static_cast<double>(rng.next_float());
    }

    bool lost() { return rng.next_float() < conditions.loss; }

    // Reliable messages wait for the ones before them, and each loss costs the time to notice it.
    void push_reliable(Pipe& pipe, double now, Incoming incoming) {
        double at = now + travel();
        while (lost()) {
            at += 2.0 * conditions.delay_s + kResendSeconds;
        }
        at = std::max({at, pipe.open_from, pipe.reliable_from});
        pipe.reliable_from = at;
        pipe.on_the_way.push_back(
            {.at = at, .order = ++sent, .reliable = true, .incoming = std::move(incoming)});
    }

    void push_unreliable(Pipe& pipe, double now, Incoming incoming) {
        const double at = std::max(now + travel(), pipe.open_from);
        if (!lost()) {
            pipe.on_the_way.push_back(
                {.at = at, .order = ++sent, .reliable = false, .incoming = std::move(incoming)});
        }
    }

    static constexpr double kResendSeconds = 0.02;
};

class Loopback::End final : public ITransport {
public:
    // `link` is 0 for the host, which has all of them.
    End(State& state, Peer link)
        : state_(state)
        , link_(link) {}

    End(const End&) = delete;
    End& operator=(const End&) = delete;
    End(End&&) = delete;
    End& operator=(End&&) = delete;

    ~End() override {
        for (auto& [peer, link] : state_.links) {
            if (!mine(peer)) {
                continue;
            }
            incoming(link).closed = true;
            // What was already on the way still arrives, and then nothing, until the other side gives up.
            Pipe& out = outgoing(link);
            out.on_the_way.push_back({.at = std::max(now_ + state_.conditions.timeout_s, out.reliable_from),
                                      .order = ++state_.sent,
                                      .reliable = true,
                                      .incoming = {.kind = Incoming::Kind::Disconnected, .peer = peer}});
        }
        if (is_host()) {
            state_.host = nullptr;
        }
    }

    void send(Peer peer, Delivery delivery, std::span<const std::byte> bytes) override {
        NR_ASSERT(delivery == Delivery::Reliable || bytes.size() <= kLargestUnreliable,
                  "an unreliable message has {} bytes, and at most {} fit in a datagram", bytes.size(),
                  kLargestUnreliable);
        const auto found = state_.links.find(peer);
        if (found == state_.links.end() || !mine(peer) || incoming(found->second).closed) {
            return;
        }
        Incoming message{
            .kind = Incoming::Kind::Message, .peer = peer, .bytes = {bytes.begin(), bytes.end()}};
        Pipe& out = outgoing(found->second);
        if (delivery == Delivery::Reliable) {
            state_.push_reliable(out, now_, std::move(message));
        } else {
            state_.push_unreliable(out, now_, std::move(message));
        }
    }

    void update(double seconds, std::vector<Incoming>& out) override {
        now_ = std::max(now_, seconds);
        if (!is_host() && !asked_) {
            ask();
        }
        for (auto& [peer, link] : state_.links) {
            if (mine(peer)) {
                deliver(peer, link, out);
            }
        }
        std::erase_if(state_.links, [](const auto& entry) {
            return entry.second.to_host.closed && entry.second.to_client.closed;
        });
    }

    void disconnect(Peer peer) override {
        const auto found = state_.links.find(peer);
        if (found == state_.links.end() || !mine(peer) || incoming(found->second).closed) {
            return;
        }
        incoming(found->second).closed = true;
        state_.push_reliable(outgoing(found->second), now_,
                             {.kind = Incoming::Kind::Disconnected, .peer = peer});
    }

private:
    bool is_host() const { return link_ == 0; }

    bool mine(Peer peer) const { return is_host() || peer == link_; }

    Pipe& incoming(Link& link) const { return is_host() ? link.to_host : link.to_client; }

    Pipe& outgoing(Link& link) const { return is_host() ? link.to_client : link.to_host; }

    // The first update of a client knows what time it is, so the connection starts there.
    void ask() {
        asked_ = true;
        Link& link = state_.links[link_];
        if (state_.host == nullptr) {
            link.to_host.closed = true;
            link.to_client.on_the_way.push_back(
                {.at = now_ + state_.conditions.timeout_s,
                 .order = ++state_.sent,
                 .reliable = true,
                 .incoming = {.kind = Incoming::Kind::Disconnected, .peer = link_}});
            return;
        }
        state_.push_reliable(link.to_host, now_, {.kind = Incoming::Kind::Connected, .peer = link_});
        link.to_host.open_from = link.to_host.reliable_from;
        state_.push_reliable(link.to_client, link.to_host.open_from,
                             {.kind = Incoming::Kind::Connected, .peer = link_});
        link.to_client.open_from = link.to_client.reliable_from;
    }

    void deliver(Peer peer, Link& link, std::vector<Incoming>& out) const {
        Pipe& pipe = incoming(link);
        const auto arrived =
            std::ranges::stable_partition(pipe.on_the_way, [&](const Packet& p) { return p.at > now_; });
        std::ranges::sort(arrived, {}, [](const Packet& p) { return std::pair(p.at, p.order); });
        for (Packet& packet : arrived) {
            if (pipe.closed) {
                break;
            }
            if (!packet.reliable) {
                if (packet.order < pipe.newest) {
                    continue;
                }
                pipe.newest = packet.order;
            }
            if (packet.incoming.kind == Incoming::Kind::Disconnected) {
                pipe.closed = true;
                outgoing(link).closed = true; // nobody is there to receive
            }
            packet.incoming.peer = peer;
            out.push_back(std::move(packet.incoming));
        }
        pipe.on_the_way.erase(arrived.begin(), arrived.end());
    }

    State& state_;
    Peer link_;
    double now_ = 0.0;
    bool asked_ = false;
};

Loopback::Loopback(const Conditions& conditions, uint64_t seed)
    : state_(std::make_unique<State>()) {
    state_->rng = Rng(seed);
    set_conditions(conditions);
}

Loopback::~Loopback() = default;

void Loopback::set_conditions(const Conditions& conditions) {
    NR_ASSERT(conditions.loss >= 0.f && conditions.loss <= kMostLoss, "loss must be 0..{}, got {}", kMostLoss,
              conditions.loss);
    NR_ASSERT(conditions.delay_s >= 0.0 && conditions.jitter_s >= 0.0,
              "delay and jitter cannot be negative, got {} and {}", conditions.delay_s, conditions.jitter_s);
    state_->conditions = conditions;
}

std::unique_ptr<ITransport> Loopback::host() {
    NR_ASSERT(state_->host == nullptr, "this network already has a host");
    auto end = std::make_unique<End>(*state_, 0);
    state_->host = end.get();
    return end;
}

std::unique_ptr<ITransport> Loopback::join() {
    return std::make_unique<End>(*state_, state_->next_peer++);
}

} // namespace nr::net
