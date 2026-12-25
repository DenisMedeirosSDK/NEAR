// A game of two machines from one match to the next, as apps/near_game plays it.

#include "data/serialize.h"
#include "game/config/settings.h"
#include "game/flow/flow.h"
#include "game/input/controls.h"
#include "game/input/players.h"
#include "game/net/online.h"
#include "game/sim/components.h"
#include "game/sim/match.h"
#include "game/sim/tick.h"
#include "net/enet.h"
#include "net/loopback.h"
#include "sim/scene.h"
#include "support/machine.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <memory>
#include <ostream> // doctest prints std::string_view with operator<<
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using namespace nr;
using game::Item;
using game::Online;
using game::Screen;
using game::Side;
using net::Ending;

namespace {

// A match that is over in two seconds.
constexpr std::string_view kScene = R"({"version": 1, "entities": {
    "floor": {"transform": {"position": [0, -0.5, 0]}, "rigid_body": {"motion": "static"},
              "collider": {"half_extents": [10, 0.5, 10]}},
    "crown": {"transform": {"position": [-3, 0.9, 0]}, "crown": {}, "home": {}},
    "match": {"match": {"points_to_win": 1, "countdown_s": 1, "result_s": 1}},
    "start_0": {"transform": {"position": [-3, 0.9, 0]},
                "player_start": {"slot": 0, "prefab": "prefabs/player.json"}},
    "start_1": {"transform": {"position": [3, 0.9, 0]},
                "player_start": {"slot": 1, "prefab": "prefabs/player.json"}}
}})";

constexpr uint32_t kKeyboard = 0;

struct Program {
    explicit Program(net::Loopback& wires, Screen first)
        : loopback(&wires)
        , flow(first, 0, {}) {
        REQUIRE(load_scene_text(machine.world, kScene, "online.json"));
        machine.world.save(scene);
    }

    net::Loopback* loopback;
    std::unique_ptr<Online> online;
    game::Network network;
    game::Network::Game joined; // the last one asked for
    Snapshot scene;
    Machine machine;
    game::LocalPlayers players{game::Controls{}};
    game::Flow flow;
    input::Devices devices;
    std::vector<SlotCommand> commands;

    void frame(double seconds) {
        World& world = machine.world;
        if (online) {
            online->update(seconds, world, flow.free_slots(players));
        }
        network.side = !online ? Side::Alone : online->hosts() ? Side::Host : Side::Guest;
        network.elsewhere = online ? online->elsewhere() : 0;
        network.in_game = online && online->in_game();
        const Ending ending = online ? online->ending() : Ending::None;
        network.problem = ending == Ending::None ? "" : data::write(ending).text;
        flow.set_network(network);
        const game::Flow::Outcome outcome = flow.update(devices, kTickSeconds, false, world, players);
        devices.keyboard.pressed.reset();
        if (outcome.leave_network) {
            online.reset();
        }
        if (outcome.new_session) {
            REQUIRE(world.restore(scene.bytes));
            if (online) {
                online->replaced(world);
            }
        }
        if (outcome.host) {
            online = Online::host(loopback->host(), 1);
        }
        if (outcome.join) {
            joined = *outcome.join;
            online = Online::join(loopback->join(), 1, static_cast<uint8_t>(players.players().size()),
                                  machine.jobs, machine.assets);
        }
        if ((online && !online->in_game()) || !flow.simulates()) {
            return;
        }
        flow.commands(world, players, commands);
        if (!online || online->hosts()) {
            if (online) {
                online->add_commands(commands);
            }
            game::tick(world, commands);
            if (online) {
                online->after_tick(world);
            }
        } else {
            REQUIRE(online->follow(world, commands));
        }
    }

    void press(input::Key key) { devices.keyboard.pressed.set(static_cast<size_t>(key)); }

    // Its key goes down for one frame, and up in the next.
    template <class Frames>
    void press(Frames& frames, input::Key key) {
        devices.keyboard.held.set(static_cast<size_t>(key));
        press(key);
        frames.frame();
        devices.keyboard.held.reset();
        frames.frame();
    }

    template <class Frames>
    void choose(Frames& frames, game::Item item) {
        for (int i = 0; i < 10 && flow.item() != item; ++i) {
            press(frames, input::Key::S);
        }
        REQUIRE(flow.item() == item);
        press(frames, input::Key::Enter);
    }

    std::string describe(std::string_view name) const {
        return flow.describe(machine.world, players).find(name)->text;
    }

    std::string who(size_t slot) const {
        return flow.describe(machine.world, players).find("players")->items.at(slot).find("who")->text;
    }

    game::MatchState match() const { return game::find_match(machine.world)->state; }
};

struct Two {
    net::Loopback network{{.delay_s = 0.03, .jitter_s = 0.01, .loss = 0.02f}};
    Program here;
    Program there;
    double now = 0.0;

    // Already in a game together, unless they begin at the title.
    explicit Two(Screen first = Screen::Playing)
        : here(network, first)
        , there(network, first) {
        if (first == Screen::Playing) {
            here.online = Online::host(network.host(), 1);
            there.online = Online::join(network.join(), 1, 1, there.machine.jobs, there.machine.assets);
        }
    }

    void frame() {
        now += kTickSeconds;
        here.frame(now);
        there.frame(now);
    }

    template <class F>
    bool until(double seconds, F&& done) {
        for (const double end = now + seconds; now < end;) {
            frame();
            if (done()) {
                return true;
            }
        }
        return false;
    }
};

} // namespace

TEST_CASE("online: one match after another, which only the host starts") {
    Two two;
    Program& here = two.here;
    Program& there = two.there;
    here.press(input::Key::Space);
    two.frame();
    REQUIRE(here.players.slots() == 0b01);
    CHECK(there.players.slots() == 0); // there is no place until it is let in
    REQUIRE(two.until(2.0, [&] { return there.online->in_game(); }));
    CHECK(here.online->elsewhere() == 0b10);
    CHECK(here.flow.free_slots(here.players) == 0b1100);
    there.press(input::Key::Space);
    two.frame();
    REQUIRE(there.players.slots() == 0b10); // its slot is that of the host's World
    REQUIRE(there.players.find(1) != nullptr);
    CHECK(there.players.find(1)->device == kKeyboard);

    // Somebody stops to look at the menu, and the game goes on.
    REQUIRE(two.until(3.0, [&] { return here.match() == game::MatchState::Playing; }));
    there.press(input::Key::Escape);
    two.frame();
    CHECK(there.flow.screen() == Screen::Paused);
    const uint64_t tick = here.machine.world.tick;
    REQUIRE(two.until(10.0, [&] { return here.flow.screen() == Screen::Results; }));
    CHECK(here.machine.world.tick > tick + 60);
    there.press(input::Key::Escape);
    REQUIRE(two.until(2.0, [&] { return there.flow.screen() == Screen::Results; }));
    CHECK(there.match() == game::MatchState::Finished);

    // Who joined can only leave, and waits.
    CHECK(there.flow.item() == game::Item::Leave);
    CHECK(here.flow.item() == game::Item::Again);
    CHECK_FALSE(two.until(1.0, [&] { return there.flow.screen() != Screen::Results; }));
    here.press(input::Key::Enter);
    REQUIRE(two.until(2.0, [&] { return there.flow.screen() == Screen::Playing; }));
    CHECK(there.match() == game::MatchState::Countdown);
    REQUIRE(two.until(10.0, [&] { return there.flow.screen() == Screen::Results; }));

    here.online.reset();
    for (int i = 0; i < 600 && there.flow.screen() != Screen::Problem; ++i) {
        two.now += kTickSeconds;
        there.frame(two.now);
    }
    CHECK(there.flow.screen() == Screen::Problem);
    CHECK(there.describe("problem") == "lost");
}

TEST_CASE("online: two machines from the title to the result and back, all through the menus") {
    Two two(Screen::Title);
    Program& here = two.here;
    Program& there = two.there;

    // Here a game is created.
    here.choose(two, Item::Network);
    REQUIRE(here.flow.screen() == Screen::Network);
    CHECK(here.players.slots() == 0b1);
    here.choose(two, Item::Create);
    REQUIRE(here.flow.screen() == Screen::Lobby);
    REQUIRE(here.online);
    CHECK(here.who(1) == "free");

    // There it is on the list, and stays chosen when another one appears before it.
    there.choose(two, Item::Network);
    there.network.games = {{.name = "Sala", .address = "10.0.0.2", .port = 47600, .players = 1, .room = 3}};
    two.frame();
    there.press(two, input::Key::S);
    REQUIRE(there.flow.item() == Item::Game);
    there.network.games.insert(there.network.games.begin(), {.name = "Quarto", .address = "10.0.0.3"});
    two.frame();
    REQUIRE(there.flow.item() == Item::Game);
    there.press(two, input::Key::Enter);
    CHECK(there.joined.address == "10.0.0.2");
    REQUIRE(two.until(2.0, [&] { return there.flow.screen() == Screen::Lobby; }));
    CHECK(there.players.slots() == 0b10); // the slot that the host gave
    CHECK(there.flow.item() == Item::Back);
    REQUIRE(two.until(2.0, [&] { return there.who(0) == "network"; }));
    REQUIRE(two.until(2.0, [&] { return here.who(1) == "network"; }));

    // Only the host starts.
    there.press(two, input::Key::Escape);
    REQUIRE(there.flow.screen() == Screen::Title);
    REQUIRE(two.until(6.0, [&] { return here.who(1) == "free"; })); // Loopback takes a silence for it
    there.choose(two, Item::Network);
    there.network.games = {{.name = "Sala", .address = "10.0.0.2", .port = 47600}};
    two.frame();
    there.choose(two, Item::Game);
    REQUIRE(two.until(2.0, [&] { return there.flow.screen() == Screen::Lobby; }));
    CHECK_FALSE(two.until(0.5, [&] { return there.match() != game::MatchState::Waiting; }));
    CHECK(here.flow.item() == Item::Start);
    here.press(two, input::Key::Enter);
    REQUIRE(here.flow.screen() == Screen::Playing);
    REQUIRE(two.until(2.0, [&] { return there.flow.screen() == Screen::Playing; }));
    REQUIRE(two.until(10.0, [&] { return there.flow.screen() == Screen::Results; }));
    REQUIRE(two.until(2.0, [&] { return here.flow.screen() == Screen::Results; }));

    here.choose(two, Item::Again);
    REQUIRE(two.until(2.0, [&] { return there.flow.screen() == Screen::Playing; }));
    REQUIRE(two.until(10.0, [&] { return here.flow.screen() == Screen::Results; }));
    here.choose(two, Item::Leave);
    CHECK(here.flow.screen() == Screen::Title);
    CHECK_FALSE(here.online);
    REQUIRE(two.until(6.0, [&] { return there.flow.screen() == Screen::Problem; }));
    CHECK(there.describe("problem") == "lost");
    CHECK_FALSE(there.online);

    // Back to the list, with the same people.
    there.press(two, input::Key::Enter);
    CHECK(there.flow.screen() == Screen::Network);
    CHECK(there.players.slots() == 0b1);
}

TEST_CASE("online: an address is typed with the keyboard or with a gamepad, and kept") {
    Two two(Screen::Title);
    Program& there = two.there;
    there.network.address = "192.168.0.10";
    there.choose(two, Item::Network);
    there.choose(two, Item::Address);
    REQUIRE(there.flow.screen() == Screen::Address);
    // What the machines of a network share is there already.
    for (const input::Key key : {input::Key::Digit2, input::Key::Digit9, input::Key::Digit9}) {
        there.press(two, key);
    }
    there.press(two, input::Key::Enter);
    CHECK(there.joined.address == "192.168.0.255"); // none is higher
    CHECK(there.flow.settings().address == "192.168.0.255");
    CHECK(there.flow.screen() == Screen::Connecting);
    there.press(two, input::Key::Escape);
    CHECK(there.flow.screen() == Screen::Network);
    CHECK_FALSE(there.online);

    there.choose(two, Item::Address);
    there.press(two, input::Key::W); // 1 becomes 2, and 292 is too much
    there.press(two, input::Key::D);
    there.press(two, input::Key::S);
    there.press(two, input::Key::Enter);
    CHECK(there.joined.address == "245.168.0.255");
}

TEST_CASE("online: who is refused reads why") {
    Two two(Screen::Title);
    Program& there = two.there;
    there.choose(two, Item::Network);
    there.network.games = {{.name = "Sala", .address = "10.0.0.2"}};
    two.frame();
    there.choose(two, Item::Game); // and nobody hosts
    REQUIRE(there.flow.screen() == Screen::Connecting);
    REQUIRE(two.until(15.0, [&] { return there.flow.screen() == Screen::Problem; }));
    CHECK(there.describe("problem") == "unreachable");
}

TEST_CASE("online: another scene on the host replaces the World of who joined") {
    Two two;
    two.here.press(input::Key::Space);
    REQUIRE(two.until(2.0, [&] { return two.there.online->in_game(); }));
    REQUIRE(two.until(1.0, [&] { return two.there.machine.world.tick > 20; }));
    const uint32_t match = two.there.online->match();
    Snapshot begin;
    Machine fresh;
    REQUIRE(load_scene_text(fresh.world, kScene, "online.json"));
    fresh.world.save(begin);
    REQUIRE(two.here.machine.world.restore(begin.bytes));
    two.here.online->replaced(two.here.machine.world);
    REQUIRE(two.until(2.0, [&] { return two.there.online->match() != match; }));
    CHECK(two.there.machine.world.tick < 20);
}

TEST_CASE("online: an address says the machine, the port or both") {
    const auto read = [](std::string_view text) { return game::read_endpoint(text).value(); };
    CHECK(read("192.168.0.10").address == "192.168.0.10");
    CHECK(read("192.168.0.10").port == game::kPort);
    CHECK(read("sala:5000").address == "sala");
    CHECK(read("sala:5000").port == 5000);
    CHECK(read("5000").address.empty());
    CHECK(read("5000").port == 5000);
    CHECK(read("").address.empty());
    for (const char* wrong : {"a:", "a:0", "a:70000", "a:1x", "70000", "::1:5", "http://a", "a b"}) {
        CAPTURE(wrong);
        CHECK_FALSE(game::read_endpoint(wrong));
    }
}

TEST_CASE("enet: who closes the game is missed at once, and not after a silence") {
    auto host = net::Enet::host({.address = "127.0.0.1", .timeout_s = 30.0}).value();
    auto guest = net::Enet::join({.address = "127.0.0.1", .port = host->port(), .timeout_s = 30.0}).value();
    std::vector<net::Incoming> incoming;
    const auto wait_for = [&](net::Incoming::Kind kind) {
        for (int i = 0; i < 2000; ++i) {
            if (host) {
                host->update(0.0, incoming);
            }
            incoming.clear();
            guest->update(0.0, incoming);
            if (std::ranges::contains(incoming, kind, &net::Incoming::kind)) {
                return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return false;
    };
    REQUIRE(wait_for(net::Incoming::Kind::Connected));
    host.reset();
    CHECK(wait_for(net::Incoming::Kind::Disconnected));
}
