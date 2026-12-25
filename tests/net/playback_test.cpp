#include "core/math.h"
#include "game/sim/components.h"
#include "game/sim/events.h"
#include "game/sim/players.h"
#include "net/client.h"
#include "net/host.h"
#include "net/loopback.h"
#include "sim/components.h"
#include "support/machine.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <map>
#include <ostream> // doctest prints std::string_view with operator<<
#include <string>
#include <vector>

using namespace nr;
using net::Client;
using net::Host;
using net::Loopback;

namespace {

constexpr double kStep = 1.0 / 60.0;

// The lines without the tick and the order in it, which are others when two ticks are shown at once.
std::string what_happened(const std::string& lines) {
    std::string out;
    for (size_t begin = 0; begin < lines.size();) {
        const size_t end = lines.find('\n', begin) + 1;
        out += lines.substr(lines.find("\"type\"", begin), end - lines.find("\"type\"", begin));
        begin = end;
    }
    return out;
}

} // namespace

TEST_CASE("net: the client sees every tick once, in order and with its events, through a bad network") {
    Loopback network({.delay_s = 0.1, .jitter_s = 0.02, .loss = 0.05f});
    Machine here;
    here.load_arena();
    Machine there;
    Host host(network.host(), {.data = 1});
    Client client(network.join(), {.data = 1, .players = 1});
    constexpr int kTicks = 3600;
    std::map<uint64_t, std::string> events; // of the host, by tick
    std::map<uint64_t, std::vector<Vec3>> places;
    const auto places_of = [](const World& world) {
        std::vector<Vec3> out;
        for (const Entity player : game::players_by_slot(world)) {
            out.push_back(player == kNoEntity ? Vec3(0.f) : world.registry.get<Transform>(player).position);
        }
        return out;
    };
    std::vector<SlotCommand> commands;
    uint64_t last = 0;
    int lines = 0;
    std::vector<float> errors;
    for (int i = 1; i <= kTicks; ++i) {
        const double now = i * kStep;
        host.update(now, here.world, 0b1000);
        commands.clear();
        for (uint8_t slot = 0; slot < 3; ++slot) {
            commands.push_back({slot, here.bots.command(here.world, slot, true)});
        }
        host.commands(commands);
        here.tick(commands);
        host.after_tick(here.world);
        events[here.world.tick] = what_happened(write_events(here.world));
        places[here.world.tick] = places_of(here.world);
        client.update(now, there.world);
        if (!client.joined()) {
            continue;
        }
        last = last == 0 ? there.world.tick : last;
        const PlayerCommand wanted = there.bots.command(there.world, 3, false);
        client.send({&wanted, 1});
        const bool moved = client.tick(there.world);
        REQUIRE(client.ending() == net::Ending::None);
        const std::string seen = what_happened(write_events(there.world));
        if (!moved) {
            CHECK(there.world.tick == last);
            CHECK(seen.empty()); // or they would happen twice
            continue;
        }
        REQUIRE(there.world.tick > last);
        REQUIRE(there.world.tick <= last + 2); // one more now and then, to be less late
        std::string expected;
        for (uint64_t tick = last + 1; tick <= there.world.tick; ++tick) {
            expected += events[tick];
        }
        REQUIRE(seen == expected);
        last = there.world.tick;
        lines += static_cast<int>(std::ranges::count(seen, '\n'));
        const std::vector<Vec3> now_there = places_of(there.world);
        for (size_t slot = 0; slot < now_there.size(); ++slot) {
            if (places[last][slot] != places[last - 1][slot]) {
                errors.push_back(glm::distance(now_there[slot], places[last][slot]));
            }
        }
    }
    std::ranges::sort(errors);
    REQUIRE(errors.size() > 1000);
    const float most = errors[errors.size() * 99 / 100]; // the others were put somewhere else
    const net::Playback::Counts& counts = client.playback().counts();
    MESSAGE(lines, " events, ", counts.waits, " waits, ", counts.extras, " extras, ",
            here.world.tick - there.world.tick, " ticks behind, 99% within ", most, " m");
    CHECK(lines > 100);
    CHECK(counts.waits < 60);
    CHECK(here.world.tick - there.world.tick < 20);
    CHECK(most < 0.1f);
}

TEST_CASE("net: what moves is in between, and what is put elsewhere is there at once") {
    Machine here;
    here.load_arena();
    here.play(2);
    const Entity crown = here.world.find("crown");
    const Entity player = here.world.find("player_0");
    REQUIRE(crown != kNoEntity);
    REQUIRE(player != kNoEntity);
    Machine there;
    Snapshot whole;
    here.world.save(whole);
    REQUIRE(there.world.restore(whole.bytes));
    net::Playback playback;
    playback.begin(there.world);
    const auto place = [&](Entity entity) { return there.world.registry.get<Transform>(entity).position; };
    // As it arrives: exact to the millimeter.
    const auto near_to = [](const Vec3& a, const Vec3& b) { return glm::distance(a, b) < 0.002f; };
    const Vec3 crown_before = here.world.registry.get<Transform>(crown).position;
    const Vec3 player_before = here.world.registry.get<Transform>(player).position;
    here.world.registry.get<Transform>(crown).position.x += 1.f;
    here.world.registry.get<Transform>(player).position.x += 10.f;
    here.world.tick += 4;
    net::WorldState state;
    net::capture(here.world, state);
    const uint64_t began = there.world.tick;
    CHECK_FALSE(playback.tick(there.world).value());
    CHECK(there.world.tick == began);
    playback.add(state);
    for (int i = 1; i <= 4; ++i) {
        REQUIRE(playback.tick(there.world).value());
        CHECK(there.world.tick == began + static_cast<uint64_t>(i));
        CHECK(near_to(place(crown), crown_before + Vec3(0.25f * static_cast<float>(i), 0.f, 0.f)));
        CHECK(near_to(place(player), player_before + Vec3(10.f, 0.f, 0.f)));
    }
    CHECK_FALSE(playback.tick(there.world).value());
    CHECK(near_to(place(crown), crown_before + Vec3(1.f, 0.f, 0.f)));
}

TEST_CASE("net: after a pause, the client goes back to a small delay without a jump") {
    Machine here;
    here.load_arena();
    here.play(2);
    Machine there;
    Snapshot whole;
    here.world.save(whole);
    REQUIRE(there.world.restore(whole.bytes));
    net::Playback playback;
    playback.begin(there.world);
    net::WorldState state;
    const auto host_tick = [&] {
        here.play(2);
        if (here.world.tick % 2 == 0) {
            net::capture(here.world, state);
            playback.add(state);
        }
    };
    for (int i = 0; i < 300; ++i) { // five seconds without showing anything
        host_tick();
    }
    uint64_t last = there.world.tick;
    for (int i = 0; i < 2400; ++i) {
        host_tick();
        const bool moved = playback.tick(there.world).value();
        REQUIRE(there.world.tick >= last + (moved ? 1 : 0));
        REQUIRE(there.world.tick <= last + 4);
        last = there.world.tick;
    }
    CHECK(here.world.tick - there.world.tick <= 5);
}
