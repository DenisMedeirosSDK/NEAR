#include "core/time.h"
#include "net/enet.h"
#include "net/loopback.h"
#include "net/transport.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <ostream> // doctest prints std::string_view with operator<<
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using namespace nr;
using net::Delivery;
using net::Enet;
using net::Incoming;
using net::ITransport;
using net::Loopback;
using net::Peer;

namespace {

constexpr double kStep = 1.0 / 60.0;
constexpr double kTooLong = 20.0;

std::span<const std::byte> bytes_of(std::string_view text) {
    return std::as_bytes(std::span(text));
}

std::string text_of(const Incoming& message) {
    return {reinterpret_cast<const char*>(message.bytes.data()), message.bytes.size()};
}

// One side of the network and everything that it ever received.
struct Side {
    std::unique_ptr<ITransport> transport;
    std::vector<Incoming> received;

    void update(double now) { transport->update(now, received); }

    // The only peer that connected.
    std::optional<Peer> peer() const {
        const auto found = std::ranges::find(received, Incoming::Kind::Connected, &Incoming::kind);
        return found == received.end() ? std::nullopt : std::optional(found->peer);
    }

    std::vector<std::string> texts() const {
        std::vector<std::string> out;
        for (const Incoming& incoming : received) {
            if (incoming.kind == Incoming::Kind::Message) {
                out.push_back(text_of(incoming));
            }
        }
        return out;
    }

    size_t count(Incoming::Kind kind) const {
        return static_cast<size_t>(std::ranges::count(received, kind, &Incoming::kind));
    }
};

// In the place of a transport that is gone.
class Silence final : public ITransport {
public:
    void send(Peer /*peer*/, Delivery /*delivery*/, std::span<const std::byte> /*bytes*/) override {}

    void update(double /*seconds*/, std::vector<Incoming>& /*out*/) override {}

    void disconnect(Peer /*peer*/) override {}
};

// The same tests for both implementations.
class Network {
public:
    Network() = default;
    virtual ~Network() = default;
    Network(const Network&) = delete;
    Network& operator=(const Network&) = delete;
    Network(Network&&) = delete;
    Network& operator=(Network&&) = delete;

    virtual std::unique_ptr<ITransport> host() = 0;
    virtual std::unique_ptr<ITransport> join() = 0;

    // Lets a step of time pass.
    virtual void wait() { now += kStep; }

    double now = 0.0;
};

class InMemory final : public Network {
public:
    explicit InMemory(const Loopback::Conditions& conditions, uint64_t seed = 1)
        : loopback(conditions, seed) {}

    std::unique_ptr<ITransport> host() override { return loopback.host(); }

    std::unique_ptr<ITransport> join() override { return loopback.join(); }

    Loopback loopback;
};

// Real sockets, that only this machine reaches, in real time.
class OnSockets final : public Network {
public:
    explicit OnSockets(double timeout_s)
        : timeout_s_(timeout_s) {}

    std::unique_ptr<ITransport> host() override {
        Result<std::unique_ptr<Enet>> made =
            Enet::host({.address = "127.0.0.1", .port = 0, .most_peers = 8, .timeout_s = timeout_s_});
        REQUIRE_MESSAGE(made, (made ? "" : made.error().to_string()));
        port_ = (*made)->port();
        return std::move(*made);
    }

    std::unique_ptr<ITransport> join() override {
        Result<std::unique_ptr<Enet>> made =
            Enet::join({.address = "127.0.0.1", .port = port_, .timeout_s = timeout_s_});
        REQUIRE_MESSAGE(made, (made ? "" : made.error().to_string()));
        return std::move(*made);
    }

    void wait() override {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        now = clock_.seconds();
    }

private:
    double timeout_s_;
    uint16_t port_ = 9; // where nobody answers, until there is a host
    Stopwatch clock_;
};

// Inside a doctest SUBCASE for each one.
std::unique_ptr<Network> each_network(const Loopback::Conditions& conditions) {
    std::unique_ptr<Network> network;
    SUBCASE("in memory") {
        network = std::make_unique<InMemory>(conditions);
    }
    SUBCASE("on sockets") {
        network = std::make_unique<OnSockets>(conditions.timeout_s);
    }
    return network;
}

struct Pair {
    std::unique_ptr<Network> network;
    Side host;
    Side client;

    explicit Pair(std::unique_ptr<Network> on)
        : network(std::move(on)) {
        host.transport = network->host();
        client.transport = network->join();
    }

    void step() {
        network->wait();
        host.update(network->now);
        client.update(network->now);
    }

    void run(double seconds) {
        const double end = network->now + seconds;
        while (network->now < end) {
            step();
        }
    }

    // Until something is true, or for too long.
    template <class Condition>
    bool run_until(Condition&& condition) {
        const double end = network->now + kTooLong;
        while (!condition() && network->now < end) {
            step();
        }
        return condition();
    }

    void connect() {
        REQUIRE(run_until([&] { return host.peer() && client.peer(); }));
    }
};

Pair in_memory(const Loopback::Conditions& conditions, uint64_t seed = 1) {
    return Pair(std::make_unique<InMemory>(conditions, seed));
}

} // namespace

TEST_CASE("net: both sides know of a connection, and messages take the time of the way") {
    Pair pair = in_memory({.delay_s = 0.1});
    pair.run(0.15);
    CHECK(pair.host.peer());
    CHECK_FALSE(pair.client.peer()); // the answer is still on its way
    pair.run(0.1);
    REQUIRE(pair.client.peer());

    pair.client.transport->send(*pair.client.peer(), Delivery::Unreliable, bytes_of("hello"));
    pair.run(0.08);
    CHECK(pair.host.texts().empty());
    pair.run(0.05);
    CHECK(pair.host.texts() == std::vector<std::string>{"hello"});
    pair.host.transport->send(*pair.host.peer(), Delivery::Reliable, {});
    pair.run(0.15);
    CHECK(pair.client.texts() == std::vector<std::string>{""}); // an empty message is a message
}

TEST_CASE("net: what is reliable arrives once and in order, through a bad network") {
    Pair pair(each_network({.delay_s = 0.05, .jitter_s = 0.1, .loss = 0.3f}));
    pair.connect();
    std::vector<std::string> sent;
    for (int i = 0; i < 300; ++i) {
        sent.push_back(std::to_string(i));
        pair.host.transport->send(*pair.host.peer(), Delivery::Reliable, bytes_of(sent.back()));
        pair.step();
    }
    const std::string large(100'000, 'x');
    sent.push_back(large);
    pair.host.transport->send(*pair.host.peer(), Delivery::Reliable, bytes_of(large));
    pair.run_until([&] { return pair.client.texts().size() >= sent.size(); });
    CHECK(pair.client.texts() == sent);
}

TEST_CASE("net: what is unreliable is lost sometimes and comes in any order, but never twice") {
    Pair pair = in_memory({.delay_s = 0.05, .jitter_s = 0.1, .loss = 0.1f});
    pair.connect();
    constexpr int kCount = 2000;
    for (int i = 0; i < kCount; ++i) {
        pair.client.transport->send(*pair.client.peer(), Delivery::Unreliable, bytes_of(std::to_string(i)));
        pair.run(kStep);
    }
    pair.run(1.0);
    std::vector<int> numbers;
    for (const std::string& text : pair.host.texts()) {
        numbers.push_back(std::stoi(text));
    }
    CHECK_FALSE(std::ranges::is_sorted(numbers));
    std::ranges::sort(numbers);
    CHECK(std::ranges::adjacent_find(numbers) == numbers.end());
    CHECK(numbers.size() > kCount * 87 / 100);
    CHECK(numbers.size() < kCount * 93 / 100);
}

TEST_CASE("net: on sockets, the largest unreliable message arrives whole") {
    Pair pair(std::make_unique<OnSockets>(5.0));
    pair.connect();
    const std::string largest(net::kLargestUnreliable, 'x');
    pair.host.transport->send(*pair.host.peer(), Delivery::Unreliable, bytes_of(largest));
    pair.run_until([&] { return !pair.client.texts().empty(); });
    CHECK(pair.client.texts() == std::vector{largest});
}

TEST_CASE("net: the same seed gives the same deliveries") {
    const auto play = [](uint64_t seed) {
        Pair pair = in_memory({.delay_s = 0.03, .jitter_s = 0.05, .loss = 0.2f}, seed);
        pair.connect();
        for (int i = 0; i < 100; ++i) {
            const Delivery delivery = i % 3 == 0 ? Delivery::Reliable : Delivery::Unreliable;
            pair.host.transport->send(*pair.host.peer(), delivery, bytes_of(std::to_string(i)));
            pair.run(kStep);
        }
        pair.run(1.0);
        return pair.client.texts();
    };
    CHECK(play(7) == play(7));
    CHECK(play(7) != play(8));
}

TEST_CASE("net: closing delivers what was sent before, and then nothing more") {
    Pair pair(each_network({.delay_s = 0.05, .loss = 0.3f}));
    pair.connect();
    const Peer client = *pair.host.peer();
    pair.host.transport->send(client, Delivery::Reliable, bytes_of("the host is closing"));
    pair.host.transport->disconnect(client);
    pair.host.transport->send(client, Delivery::Reliable, bytes_of("too late"));
    pair.client.transport->send(*pair.client.peer(), Delivery::Reliable, bytes_of("nobody hears"));
    REQUIRE(pair.run_until([&] { return pair.client.count(Incoming::Kind::Disconnected) > 0; }));
    pair.run(0.2);
    CHECK(pair.client.texts() == std::vector<std::string>{"the host is closing"});
    CHECK(pair.client.received.back().kind == Incoming::Kind::Disconnected);
    CHECK(pair.client.count(Incoming::Kind::Disconnected) == 1);
    CHECK(pair.host.texts().empty());
    CHECK(pair.host.count(Incoming::Kind::Disconnected) == 0); // it was the one who asked
}

TEST_CASE("net: who vanishes is gone after the timeout") {
    Pair pair(each_network({.delay_s = 0.01, .timeout_s = 0.5}));
    pair.connect();
    // Closing ENet tells the others, and a machine without power does not: it stays open, and says nothing.
    std::unique_ptr<ITransport> quiet = std::exchange(pair.client.transport, std::make_unique<Silence>());
    if (dynamic_cast<net::Enet*>(quiet.get()) == nullptr) {
        quiet.reset(); // Loopback makes no difference between the two
    }
    const double gone = pair.network->now;
    REQUIRE(pair.run_until([&] { return pair.host.count(Incoming::Kind::Disconnected) > 0; }));
    CHECK(pair.network->now - gone > 0.45);
    CHECK(pair.network->now - gone <
          2.5); // ENet begins to count at its next message, up to half a second later
    pair.run(0.2);
    CHECK(pair.host.count(Incoming::Kind::Disconnected) == 1);
}

TEST_CASE("net: without a host, an attempt to join ends after the timeout") {
    const std::unique_ptr<Network> network = each_network({.timeout_s = 0.5});
    Side client{.transport = network->join(), .received = {}};
    client.update(network->now);
    const double end = network->now + kTooLong;
    while (client.received.empty() && network->now < end) {
        network->wait();
        client.update(network->now);
    }
    CHECK(network->now > 0.45);
    CHECK(network->now < 2.5);
    REQUIRE(client.received.size() == 1);
    CHECK(client.received.front().kind == Incoming::Kind::Disconnected);
}

TEST_CASE("net: clients come and go without mixing") {
    const std::unique_ptr<Network> network = each_network({.delay_s = 0.02});
    Side host{.transport = network->host(), .received = {}};
    std::vector<Side> clients(3);
    const auto run = [&](double seconds) {
        const double end = network->now + seconds;
        while (network->now < end) {
            network->wait();
            host.update(network->now);
            for (Side& client : clients) {
                client.update(network->now);
            }
        }
    };
    for (Side& client : clients) {
        client.transport = network->join();
    }
    run(0.2);
    for (const Incoming& incoming : std::vector(host.received)) {
        host.transport->send(incoming.peer, Delivery::Reliable, bytes_of(std::to_string(incoming.peer)));
    }
    run(0.2);
    std::vector<std::string> told;
    for (const Side& client : clients) {
        REQUIRE(client.texts().size() == 1);
        told.push_back(client.texts().front());
    }
    const std::string first = told.front();
    std::ranges::sort(told);
    CHECK(std::ranges::adjacent_find(told) == told.end());
    clients[0].transport->disconnect(*clients[0].peer());
    run(0.2);
    CHECK(host.received.back().kind == Incoming::Kind::Disconnected);
    CHECK(std::to_string(host.received.back().peer) == first);
    clients.push_back({.transport = network->join(), .received = {}});
    run(0.2);
    REQUIRE(clients.back().peer());
    CHECK(host.received.back().kind == Incoming::Kind::Connected);
    CHECK(std::ranges::find(told, std::to_string(host.received.back().peer)) == told.end());
}

TEST_CASE("net: a host that cannot open says why") {
    const Result<std::unique_ptr<Enet>> first = Enet::host({.address = "127.0.0.1"});
    REQUIRE(first);
    const Result<std::unique_ptr<Enet>> second =
        Enet::host({.address = "127.0.0.1", .port = (*first)->port()});
    REQUIRE_FALSE(second);
    CHECK(second.error().message.starts_with(std::format("port {} cannot be used", (*first)->port())));
    const Result<std::unique_ptr<Enet>> nowhere = Enet::host({.address = "my house"});
    REQUIRE_FALSE(nowhere);
    CHECK(nowhere.error().message == "'my house' is not an address, use one such as 192.168.0.10");
    CHECK_FALSE(Enet::join({.address = "", .port = 1}));
}
