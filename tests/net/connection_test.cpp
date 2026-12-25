#include "core/file.h"
#include "core/jobs.h"
#include "game/sim/bot.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "net/client.h"
#include "net/data_hash.h"
#include "net/host.h"
#include "net/loopback.h"
#include "net/protocol.h"
#include "physics/physics.h"
#include "sim/assets.h"
#include "sim/scene.h"
#include "sim/world.h"
#include "support/temp_dir.h"

#include <doctest/doctest.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <ostream> // doctest prints std::string_view with operator<<
#include <span>
#include <string>
#include <utility>
#include <vector>

using namespace nr;
using net::Client;
using net::Delivery;
using net::Ending;
using net::Host;
using net::Incoming;
using net::ITransport;
using net::Loopback;

namespace {

constexpr double kStep = 1.0 / 60.0;
constexpr uint64_t kData = 77;
constexpr uint32_t kFourSlots = 0b1111;

std::filesystem::path assets_folder() {
    return std::filesystem::path(NEAR_SOURCE_DIR) / "assets";
}

// A computer with the game open.
struct Machine {
    JobSystem jobs{1};
    Assets assets{assets_folder()};
    World world{game::make_schema()};
    game::Bots bots;
    std::vector<SlotCommand> commands;

    Machine() {
        physics::initialize();
        physics::attach(world, jobs);
        world.assets = &assets;
    }

    void load_arena() {
        const Result<std::string> scene = read_text(assets_folder() / "scenes" / "arena.json");
        REQUIRE(scene);
        const Result<void> loaded = load_scene_text(world, *scene, "arena.json");
        REQUIRE_MESSAGE(loaded, (loaded ? "" : loaded.error().to_string()));
    }

    void tick(uint8_t players) {
        commands.clear();
        for (uint8_t slot = 0; slot < players; ++slot) {
            commands.push_back({slot, bots.command(world, slot, true)});
        }
        game::tick(world, commands);
    }

    uint64_t hash() const {
        Snapshot snapshot;
        world.save(snapshot);
        return hash_snapshot(snapshot);
    }
};

struct Table {
    Loopback network{{.delay_s = 0.05, .jitter_s = 0.02, .loss = 0.05f}};
    Machine here;
    Host host{network.host(), {.data = kData}};
    double now = 0.0;

    void run(double seconds, std::span<const std::pair<Client*, Machine*>> clients,
             uint32_t open = kFourSlots) {
        const double end = now + seconds;
        while (now < end) {
            now += kStep;
            host.update(now, here.world, open);
            for (const auto& [client, machine] : clients) {
                client->update(now, machine->world);
            }
        }
    }

    void run(double seconds, Client& client, Machine& machine, uint32_t open = kFourSlots) {
        const std::pair<Client*, Machine*> one{&client, &machine};
        run(seconds, {&one, 1}, open);
    }
};

// Speaks for itself instead of through a Client.
struct Stranger {
    std::unique_ptr<ITransport> transport;
    std::vector<Incoming> received;

    std::vector<Ending> refusals() const {
        std::vector<Ending> out;
        for (const Incoming& incoming : received) {
            data::BinaryReader in(incoming.bytes);
            if (incoming.kind == Incoming::Kind::Message &&
                in.pod<net::MessageType>() == net::MessageType::Refusal) {
                net::Refusal refusal;
                data::load(in, refusal);
                out.push_back(refusal.why);
            }
        }
        return out;
    }

    void run(Table& table, double seconds) {
        const double end = table.now + seconds;
        while (table.now < end) {
            table.now += kStep;
            table.host.update(table.now, table.here.world, kFourSlots);
            transport->update(table.now, received);
        }
    }

    void say(std::span<const std::byte> bytes) const {
        transport->send(received.front().peer, Delivery::Reliable, bytes);
    }
};

} // namespace

TEST_CASE("net: who joins in the middle of a match has the same World as the host") {
    Table table;
    table.here.load_arena();
    for (int i = 0; i < 600; ++i) {
        table.here.tick(2);
    }
    Machine there; // not even the scene is loaded
    Client client(table.network.join(), {.data = kData, .players = 2});
    CHECK_FALSE(client.joined());
    table.run(1.0, client, there, 0b1100);
    REQUIRE(client.joined());
    CHECK(client.slots() == 0b1100);
    CHECK(table.host.taken() == 0b1100);
    CHECK(there.world.tick == 600);
    CHECK(there.hash() == table.here.hash());

    // Also what does not show, such as the caches of the physics.
    for (int i = 0; i < 300; ++i) {
        table.here.tick(4);
        there.tick(4);
    }
    CHECK(there.hash() == table.here.hash());

    // Another match on the host.
    Machine next;
    next.load_arena();
    table.host.send_state(next.world);
    table.run(0.5, client, there);
    CHECK(client.joined());
    CHECK(there.hash() == next.hash());
}

TEST_CASE("net: each machine gets free slots, and leaving gives them back") {
    Table table;
    table.here.load_arena();
    Machine a;
    Machine b;
    Machine c;
    Client one(table.network.join(), {.data = kData, .players = 1});
    table.run(0.5, one, a, 0b1110); // someone plays on the host
    auto two = std::make_unique<Client>(table.network.join(), Client::Desc{.data = kData, .players = 2});
    std::vector<std::pair<Client*, Machine*>> clients{{&one, &a}, {two.get(), &b}};
    table.run(0.5, clients, 0b1110);
    CHECK(one.slots() == 0b0010);
    CHECK(two->slots() == 0b1100);

    Client three(table.network.join(), {.data = kData, .players = 1});
    clients.emplace_back(&three, &c);
    table.run(0.5, clients, 0b1110);
    CHECK_FALSE(three.joined());
    CHECK(three.ending() == Ending::Full);
    CHECK(one.joined());

    clients = {{&one, &a}};
    two.reset(); // its cable is pulled
    table.run(6.0, clients, 0b1110);
    CHECK(table.host.taken() == 0b0010);
    CHECK(table.host.guests().size() == 1);
    Client four(table.network.join(), {.data = kData, .players = 2});
    clients.emplace_back(&four, &c);
    table.run(0.5, clients, 0b1110);
    CHECK(four.slots() == 0b1100);
}

TEST_CASE("net: who has another game is refused, and told why") {
    Table table;
    Machine there;
    SUBCASE("other scenes") {
        Client client(table.network.join(), {.data = kData + 1, .players = 1});
        table.run(0.5, client, there);
        CHECK(client.ending() == Ending::OtherData);
        CHECK_FALSE(client.joined());
    }
    SUBCASE("other components") {
        World other(Schema{});
        Client client(table.network.join(), {.data = kData, .players = 1});
        for (int i = 0; i < 30; ++i) {
            table.now += kStep;
            table.host.update(table.now, table.here.world, kFourSlots);
            client.update(table.now, other);
        }
        CHECK(client.ending() == Ending::OtherVersion);
    }
    CHECK(table.host.guests().empty());
}

TEST_CASE("net: a client knows that nobody is there, and that the host is gone") {
    Machine there;
    SUBCASE("nobody") {
        Loopback empty({.timeout_s = 1.0});
        Client client(empty.join(), {.data = kData, .players = 1});
        client.update(0.0, there.world);
        CHECK(client.ending() == Ending::None);
        client.update(1.1, there.world);
        CHECK(client.ending() == Ending::Unreachable);
    }
    SUBCASE("gone") {
        Loopback network({.timeout_s = 1.0});
        Machine here;
        auto host = std::make_unique<Host>(network.host(), Host::Desc{.data = kData});
        Client client(network.join(), {.data = kData, .players = 1});
        for (int i = 0; i < 5; ++i) {
            host->update(i * kStep, here.world, kFourSlots);
            client.update(i * kStep, there.world);
        }
        REQUIRE(client.joined());
        host.reset();
        client.update(2.0, there.world);
        CHECK(client.ending() == Ending::Lost);
        CHECK_FALSE(client.joined());
    }
}

TEST_CASE("net: the host survives whatever a stranger sends") {
    Table table;
    Stranger stranger{.transport = table.network.join(), .received = {}};
    stranger.run(table, 0.5);
    REQUIRE(!stranger.received.empty());
    const net::Hello good{.layout = table.here.world.layout_hash(), .data = kData, .players = 1};
    std::vector<std::byte> bytes = write_message(net::MessageType::Hello, good).bytes;
    Ending expected = Ending::Misunderstood;
    SUBCASE("nothing at all") {
        bytes.clear();
    }
    SUBCASE("a greeting cut short") {
        bytes.resize(bytes.size() - 1);
    }
    SUBCASE("a greeting with more behind it") {
        bytes.push_back(std::byte{1});
    }
    SUBCASE("noise") {
        bytes.assign(500, std::byte{0xAB});
    }
    SUBCASE("a type that does not exist") {
        bytes[0] = std::byte{200};
    }
    SUBCASE("a message of the host") {
        bytes[0] = static_cast<std::byte>(net::MessageType::State);
    }
    SUBCASE("nobody to play") {
        bytes.back() = std::byte{0};
    }
    SUBCASE("a newer protocol, with other fields after the first") {
        net::Hello newer = good;
        newer.protocol = net::kProtocol + 1;
        bytes = write_message(net::MessageType::Hello, newer).bytes;
        bytes.insert(bytes.end(), 40, std::byte{7});
        expected = Ending::OtherVersion;
    }
    stranger.say(bytes);
    stranger.say(write_message(net::MessageType::Hello, good).bytes); // too late to correct itself
    stranger.run(table, 1.0);
    CHECK(stranger.refusals() == std::vector{expected});
    CHECK(stranger.received.back().kind == Incoming::Kind::Disconnected);
    CHECK(table.host.guests().empty());
}

TEST_CASE("net: who connects and says nothing does not stay") {
    Table table;
    Stranger stranger{.transport = table.network.join(), .received = {}};
    stranger.run(table, 4.0);
    CHECK(stranger.received.size() == 1);
    stranger.run(table, 2.0);
    CHECK(stranger.received.back().kind == Incoming::Kind::Disconnected);
}

TEST_CASE("net: the hash of the data is of the scenes and prefabs, by name and content") {
    const TempDir folder;
    const auto put = [&](const char* name, std::string_view text) {
        REQUIRE(write_text_atomic(folder / name, text));
    };
    put("scenes/a.json", "one");
    put("prefabs/b.json", "two");
    const Result<uint64_t> first = net::data_hash(folder / "");
    REQUIRE_MESSAGE(first, (first ? "" : first.error().to_string()));
    put("materials/c.json", "not part of it");
    CHECK(*net::data_hash(folder / "") == *first);
    put("scenes/a.json", "ONE");
    CHECK(*net::data_hash(folder / "") != *first);
    put("scenes/a.json", "one");
    CHECK(*net::data_hash(folder / "") == *first);
    put("scenes/more/d.json", "");
    CHECK(*net::data_hash(folder / "") != *first);
    CHECK_FALSE(net::data_hash(folder / "nowhere"));
}
