#include "net/discovery.h"
#include "net/enet.h"
#include "support/temp_dir.h"

#include <doctest/doctest.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ostream> // doctest prints std::string_view with operator<<
#include <string>
#include <thread>
#include <vector>

using namespace nr;
using net::Announcement;
using net::Beacon;
using net::Finder;

namespace {

// Not the game's, so that a game open on this machine is not in the way, and others in each process, because
// the tests of two presets run at the same time. `which` goes from 0 to 7.
uint16_t port(int which) {
    return static_cast<uint16_t>(20000 + process_id() % 1500 * 8 + which);
}

constexpr uint64_t kData = 77;

// The time is made up; the network is the system's, inside this machine.
struct Network {
    std::vector<Beacon> beacons;
    std::vector<Announcement> said;
    Finder finder;
    double now = 0.0;

    explicit Network(uint16_t port)
        : finder(Finder::open({.ask = {"127.0.0.1"}, .port = port}, kData).value()) {}

    void run(double seconds) {
        for (const double end = now + seconds; now < end; now += 0.05) {
            finder.update(now);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            for (size_t i = 0; i < beacons.size(); ++i) {
                beacons[i].update(said[i]);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }
};

} // namespace

TEST_CASE("discovery: a game is on the list in less than two seconds, and leaves it when it closes") {
    Network network(port(0));
    network.run(0.5);
    CHECK(network.finder.games().empty());
    network.beacons.push_back(Beacon::open({.address = "127.0.0.1", .port = port(0)}).value());
    network.said.push_back({.name = "Sala", .port = 47600, .players = 1, .room = 3, .data = kData});
    network.run(1.5);
    REQUIRE(network.finder.games().size() == 1);
    Finder::Found found = network.finder.games()[0];
    CHECK(found.address == "127.0.0.1");
    CHECK(found.game.name == "Sala");
    CHECK(found.game.port == 47600);
    CHECK(found.game.room == 3);
    CHECK(found.fits);

    // What it says changes, and it is still one game.
    network.said[0].players = 4;
    network.said[0].room = 0;
    network.said[0].data = kData + 1;
    network.run(1.0);
    REQUIRE(network.finder.games().size() == 1);
    found = network.finder.games()[0];
    CHECK(found.game.players == 4);
    CHECK_FALSE(found.fits);

    network.beacons.clear();
    network.said.clear();
    network.run(1.9);
    CHECK(network.finder.games().empty());
}

TEST_CASE("discovery: a name that does not fit on the screen is changed, and one that is not an address is "
          "refused") {
    Network network(port(1));
    network.beacons.push_back(Beacon::open({.address = "127.0.0.1", .port = port(1)}).value());
    network.said.push_back({.name = '\n' + std::string(300, 'a'), .port = 1});
    network.run(1.0);
    REQUIRE(network.finder.games().size() == 1);
    CHECK(network.finder.games()[0].game.name.size() == net::kLongestName);
    CHECK(network.finder.games()[0].game.name.starts_with("?aaa"));
    CHECK_FALSE(Finder::open({.ask = {"here"}}, kData));
    CHECK_FALSE(Beacon::open({.address = "here"}));
}

TEST_CASE("discovery: packets of other programs are ignored on both sides") {
    // A host of ENet is another program for both: it answers nothing of theirs, and sends its own.
    const uint16_t other = port(2);
    auto stranger = net::Enet::host({.address = "127.0.0.1", .port = other}).value();
    Network network(other);
    std::vector<net::Incoming> incoming;
    for (int i = 0; i < 20; ++i) {
        stranger->update(0.0, incoming);
        network.run(0.1);
    }
    CHECK(incoming.empty());
    CHECK(network.finder.games().empty());
    stranger.reset();

    // And here the beacon hears somebody who wants to join with ENet.
    Beacon beacon = Beacon::open({.address = "127.0.0.1", .port = port(3)}).value();
    auto lost = net::Enet::join({.address = "127.0.0.1", .port = port(3), .timeout_s = 0.3}).value();
    for (int i = 0; i < 200 && incoming.empty(); ++i) {
        lost->update(0.0, incoming);
        beacon.update({.name = "Sala", .port = 1});
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    for (const net::Incoming& what : incoming) {
        CHECK(what.kind == net::Incoming::Kind::Disconnected);
    }
}

#ifndef _WIN32 // there, the firewall asks the person in front of the machine
TEST_CASE("discovery: a game is found without knowing any address") {
    if (net::local_addresses().empty()) {
        MESSAGE("skipped, no network");
        return;
    }
    Network network(port(5));
    network.finder = Finder::open({.port = port(5)}, kData).value();
    network.beacons.push_back(Beacon::open({.port = port(5)}).value());
    network.said.push_back({.name = "Sala", .port = 47600, .data = kData});
    network.run(1.5);
    REQUIRE_FALSE(network.finder.games().empty());
    CHECK(network.finder.games()[0].address != "127.0.0.1");
    CHECK(network.finder.games()[0].fits);
}
#endif

TEST_CASE("discovery: every machine asks on its own networks") {
    for (const std::string& address : net::local_addresses()) {
        CAPTURE(address);
        CHECK(address != "127.0.0.1");
        CHECK(address.find_first_not_of("0123456789.") == std::string::npos);
    }
    // Without a network there is nobody to ask, and that is said.
    std::optional<Finder> finder;
    if (Result<Finder> opened = Finder::open({.port = port(4)}, kData)) {
        finder = std::move(*opened);
        finder->update(0.0);
        CHECK(finder->games().empty());
    } else {
        CHECK(net::local_addresses().empty());
    }
}
