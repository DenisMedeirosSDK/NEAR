#include "net/loopback.h"
#include "net/transport.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <ostream> // doctest prints std::string_view with operator<<
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace nr;
using net::Delivery;
using net::Incoming;
using net::ITransport;
using net::Loopback;
using net::Peer;

namespace {

constexpr double kStep = 1.0 / 60.0;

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

struct Pair {
    Loopback network;
    Side host;
    Side client;
    double now = 0.0;

    explicit Pair(const Loopback::Conditions& conditions, uint64_t seed = 1)
        : network(conditions, seed) {
        host.transport = network.host();
        client.transport = network.join();
    }

    void run(double seconds) {
        const double end = now + seconds;
        while (now < end) {
            now += kStep;
            host.update(now);
            client.update(now);
        }
    }

    void connect() {
        run(2.0);
        REQUIRE(host.peer());
        REQUIRE(client.peer());
    }
};

} // namespace

TEST_CASE("net: both sides know of a connection, and messages take the time of the way") {
    Pair pair({.delay_s = 0.1});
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
    Pair pair({.delay_s = 0.05, .jitter_s = 0.1, .loss = 0.3f});
    pair.connect();
    std::vector<std::string> sent;
    for (int i = 0; i < 300; ++i) {
        sent.push_back(std::to_string(i));
        pair.host.transport->send(*pair.host.peer(), Delivery::Reliable, bytes_of(sent.back()));
        pair.run(kStep);
    }
    const std::string large(100'000, 'x');
    sent.push_back(large);
    pair.host.transport->send(*pair.host.peer(), Delivery::Reliable, bytes_of(large));
    pair.run(5.0);
    CHECK(pair.client.texts() == sent);
}

TEST_CASE("net: what is unreliable is lost sometimes, and an old one never comes after a new one") {
    Pair pair({.delay_s = 0.05, .jitter_s = 0.1, .loss = 0.1f});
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
    CHECK(std::ranges::adjacent_find(numbers, std::ranges::greater_equal{}) == numbers.end());
    CHECK(numbers.size() < kCount * 9 / 10); // those that arrive late are lost too
    CHECK(numbers.size() > kCount / 4);
}

TEST_CASE("net: the same seed gives the same deliveries") {
    const auto play = [](uint64_t seed) {
        Pair pair({.delay_s = 0.03, .jitter_s = 0.05, .loss = 0.2f}, seed);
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
    Pair pair({.delay_s = 0.05, .loss = 0.3f});
    pair.connect();
    const Peer client = *pair.host.peer();
    pair.host.transport->send(client, Delivery::Reliable, bytes_of("the host is closing"));
    pair.host.transport->disconnect(client);
    pair.host.transport->send(client, Delivery::Reliable, bytes_of("too late"));
    pair.client.transport->send(*pair.client.peer(), Delivery::Reliable, bytes_of("nobody hears"));
    pair.run(3.0);
    CHECK(pair.client.texts() == std::vector<std::string>{"the host is closing"});
    CHECK(pair.client.received.back().kind == Incoming::Kind::Disconnected);
    CHECK(pair.client.count(Incoming::Kind::Disconnected) == 1);
    CHECK(pair.host.texts().empty());
    CHECK(pair.host.count(Incoming::Kind::Disconnected) == 0); // it was the one who asked
}

TEST_CASE("net: who vanishes is gone after the timeout") {
    Pair pair({.delay_s = 0.01, .timeout_s = 1.0});
    pair.connect();
    pair.client.transport.reset();
    pair.host.update(pair.now + 0.9);
    CHECK(pair.host.count(Incoming::Kind::Disconnected) == 0);
    pair.host.update(pair.now + 1.1);
    CHECK(pair.host.count(Incoming::Kind::Disconnected) == 1);
}

TEST_CASE("net: without a host, an attempt to join ends after the timeout") {
    Loopback network({.timeout_s = 1.0});
    Side client{.transport = network.join(), .received = {}};
    client.update(10.0);
    client.update(10.9);
    CHECK(client.received.empty());
    client.update(11.1);
    REQUIRE(client.received.size() == 1);
    CHECK(client.received.front().kind == Incoming::Kind::Disconnected);
}

TEST_CASE("net: clients come and go without mixing") {
    Loopback network({.delay_s = 0.02});
    Side host{.transport = network.host(), .received = {}};
    std::vector<Side> clients(3);
    double now = 0.0;
    const auto run = [&](double seconds) {
        const double end = now + seconds;
        while (now < end) {
            now += kStep;
            host.update(now);
            for (Side& client : clients) {
                client.update(now);
            }
        }
    };
    for (Side& client : clients) {
        client.transport = network.join();
    }
    run(0.2);
    for (const Incoming& incoming : std::vector(host.received)) {
        host.transport->send(incoming.peer, Delivery::Reliable, bytes_of(std::to_string(incoming.peer)));
    }
    run(0.2);
    for (const Side& client : clients) {
        REQUIRE(client.peer());
        CHECK(client.texts() == std::vector{std::to_string(*client.peer())});
    }
    const Peer first = *clients[0].peer();
    clients[0].transport->disconnect(first);
    run(0.2);
    CHECK(host.received.back().kind == Incoming::Kind::Disconnected);
    CHECK(host.received.back().peer == first);
    clients.push_back({.transport = network.join(), .received = {}});
    run(0.2);
    REQUIRE(clients.back().peer());
    CHECK(*clients.back().peer() != first);
}
