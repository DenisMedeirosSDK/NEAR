#include "core/math.h"
#include "data/binary.h"
#include "game/sim/components.h"
#include "net/client.h"
#include "net/host.h"
#include "net/loopback.h"
#include "net/world_state.h"
#include "sim/components.h"
#include "sim/rng.h"
#include "sim/wire.h"
#include "support/machine.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <ostream> // doctest prints std::string_view with operator<<
#include <set>
#include <span>
#include <string>
#include <vector>

using namespace nr;
using net::Client;
using net::Host;
using net::Loopback;
using net::WorldState;

namespace {

constexpr double kStep = 1.0 / 60.0;

Transform through_the_wire(const Transform& value) {
    data::BinaryWriter out;
    Wire<Transform>::write(out, value);
    CHECK(out.bytes.size() == (value.scale == Vec3(1.f) ? 15 : 27));
    data::BinaryReader in(out.bytes);
    Transform back{.position = Vec3(9.f), .rotation = {}, .scale = Vec3(9.f)};
    Wire<Transform>::read(in, back);
    CHECK_FALSE(in.failed());
    CHECK(in.remaining() == 0);
    return back;
}

bool same(const WorldState& a, const WorldState& b) {
    const auto equal = [&](const WorldState::Item& x, const WorldState::Item& y) {
        return x.entity == y.entity && x.part == y.part && std::ranges::equal(a.of(x), b.of(y));
    };
    return std::ranges::equal(a.items, b.items, equal);
}

// Of `state`, as it comes out on the other side of a difference from `from`.
WorldState sent(const WorldState& from, const WorldState& state, size_t* size = nullptr) {
    data::BinaryWriter out;
    net::write_difference(from, state, out);
    if (size != nullptr) {
        *size = out.bytes.size();
    }
    data::BinaryReader in(out.bytes);
    WorldState back;
    CHECK(net::read_difference(from, in, back));
    CHECK(in.remaining() == 0);
    return back;
}

} // namespace

TEST_CASE("wire: a transform keeps its millimeters and its angles") {
    Rng rng(3);
    float farthest = 0.f;
    float most_turned = 0.f;
    for (int i = 0; i < 2000; ++i) {
        const Vec3 axis = glm::normalize(
            Vec3(rng.range(-1.f, 1.f), rng.range(-1.f, 1.f), rng.range(-1.f, 1.f)) + Vec3(0.001f));
        const Transform value{
            .position = {rng.range(-900.f, 900.f), rng.range(-50.f, 50.f), rng.range(-2.f, 2.f)},
            .rotation = quat_from_axis_angle(axis, rng.range(-kPi, kPi)),
            .scale = i % 5 == 0 ? Vec3(rng.range(0.1f, 3.f)) : Vec3(1.f)};
        const Transform back = through_the_wire(value);
        farthest = std::max(farthest, glm::length(back.position - value.position));
        most_turned = std::max(most_turned, glm::length(back.rotation * axis - value.rotation * axis));
        const Vec3 side = glm::normalize(glm::cross(axis, Vec3(0.3f, 0.7f, 0.2f)));
        most_turned = std::max(most_turned, glm::length(back.rotation * side - value.rotation * side));
        CHECK(back.scale == value.scale);
    }
    CHECK(farthest < 0.001f);
    CHECK(most_turned < 0.0003f);

    const Transform still = through_the_wire({});
    CHECK(still.position == Vec3(0.f));
    CHECK(glm::length(still.rotation * kForward - kForward) < 0.0001f);
    CHECK(through_the_wire({.position = {1e9f, -1e9f, NAN}}).position == Vec3(8388.607f, -8388.607f, 0.f));
}

TEST_CASE("net: a difference gives the other state back, whatever changed") {
    Machine machine;
    machine.load_arena();
    machine.play(2);
    WorldState first;
    net::capture(machine.world, first);
    size_t whole = 0;
    CHECK(same(sent({}, first, &whole), first));
    size_t none = 0;
    CHECK(same(sent(first, first, &none), first));
    CHECK(none == sizeof(Entity));

    World& world = machine.world;
    const Entity crown = world.find("crown");
    REQUIRE(crown != kNoEntity);
    world.registry.get<Transform>(crown).position.y += 1.f; // changed
    world.registry.remove<Visual>(crown);                   // removed
    world.registry.emplace<game::Lifetime>(crown, 5);       // added
    const Entity player = world.find("player_1");
    REQUIRE(player != kNoEntity);
    world.destroy(player);                         // gone
    const Entity next = world.create("a new one"); // in the place that was left
    world.registry.emplace<Transform>(next);
    WorldState second;
    net::capture(world, second);
    size_t some = 0;
    CHECK(same(sent(first, second, &some), second));
    CHECK(same(sent(second, first), first)); // and all of it the other way around
    CHECK(some < whole / 10);
    MESSAGE("whole ", whole, " bytes, some ", some);
}

TEST_CASE("net: a World follows another from one state to the next") {
    Machine here;
    Machine there;
    here.load_arena();
    there.load_arena();
    WorldState shown;
    net::capture(there.world, shown);
    WorldState now;
    WorldState check;
    for (int i = 0; i < 900; ++i) {
        here.play(i < 300 ? 2 : 4); // two more enter
        if (i % 7 != 0) {
            continue;
        }
        if (i == 700) {
            here.world.destroy(here.world.find("player_2"));
        }
        net::capture(here.world, now);
        there.world.begin_copied_tick(now.tick, now.active);
        const Result<void> done = net::show(there.world, shown, now);
        REQUIRE_MESSAGE(done, (done ? "" : done.error().to_string()));
        shown = now;
        net::capture(there.world, check);
        REQUIRE(same(check, now));
        REQUIRE(there.world.tick == here.world.tick);
        REQUIRE(there.world.players.active == here.world.players.active);
    }
    CHECK(there.world.find("player_2") == here.world.find("player_2"));
    CHECK(there.world.find("player_3") != kNoEntity);
    const WorldState wrong = sent({}, now); // the World is not empty, so its entities cannot be created again
    CHECK_FALSE(net::show(there.world, {}, wrong));
}

TEST_CASE("net: a damaged difference is refused or read, and nothing worse") {
    Machine machine;
    machine.load_arena();
    machine.play(4);
    WorldState first;
    net::capture(machine.world, first);
    for (int i = 0; i < 30; ++i) {
        machine.play(4);
    }
    WorldState second;
    net::capture(machine.world, second);
    data::BinaryWriter out;
    net::write_difference(first, second, out);
    Rng rng(5);
    int refused = 0;
    for (int i = 0; i < 3000; ++i) {
        std::vector<std::byte> bytes = out.bytes;
        if (i % 2 == 0) {
            bytes.resize(static_cast<size_t>(rng.range(0, static_cast<int32_t>(bytes.size()) - 1)));
        } else {
            for (int n = 0; n < 3; ++n) {
                bytes[static_cast<size_t>(rng.range(0, static_cast<int32_t>(bytes.size()) - 1))] =
                    static_cast<std::byte>(rng.next_u32());
            }
        }
        data::BinaryReader in(bytes);
        WorldState back;
        refused += net::read_difference(first, in, back) && in.remaining() == 0 ? 0 : 1;
    }
    CHECK(refused >= 1500); // all the short ones
}

TEST_CASE("net: the World of a client is the host's, through a bad network and within the budget") {
    Loopback network({.delay_s = 0.05, .jitter_s = 0.02, .loss = 0.05f});
    Machine here;
    here.load_arena();
    Machine there;
    Host host(network.host(), {.data = 1});
    Client client(network.join(), {.data = 1, .players = 1});
    constexpr int kTicks = 1800;
    std::vector<WorldState> history(kTicks + 1); // by tick
    std::vector<SlotCommand> commands;
    WorldState shown;
    std::set<uint64_t> arrived;
    int new_ones = 0;
    int longest_wait = 0;
    int wait = 0;
    uint64_t joining = 0;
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
        net::capture(here.world, history[here.world.tick]);
        client.update(now, there.world);
        REQUIRE(client.ending() == net::Ending::None);
        if (!client.joined()) {
            continue;
        }
        const PlayerCommand wanted = there.bots.command(there.world, 3, false);
        client.send({&wanted, 1});
        if (joining == 0 && i > 120) {
            joining = host.guests()[0].sent_bytes;
        }
        arrived.insert(client.playback().newest());
        for (uint32_t due = client.due(there.world); due > 0; --due) {
            if (!client.tick(there.world)) {
                longest_wait = std::max(longest_wait, ++wait);
                continue;
            }
            wait = 0;
            if (arrived.contains(there.world.tick)) { // the others are in between two that did
                ++new_ones;
                net::capture(there.world, shown);
                REQUIRE(same(shown, history[there.world.tick]));
            }
        }
    }
    REQUIRE(client.joined());
    CHECK(new_ones > 700); // of the 900 that were sent; late ones do not count
    CHECK(longest_wait < 15);
    CHECK(there.world.find("player_3") != kNoEntity);
    const double seconds = (kTicks - 120) * kStep;
    const double rate = static_cast<double>(host.guests()[0].sent_bytes - joining) / seconds / 1000.0;
    MESSAGE(new_ones, " states shown, ", longest_wait, " ticks without a new one, ", rate, " KB/s");
    CHECK(rate < 100.0);

    // Another match: what was on its way from the other does not count.
    Machine next;
    next.load_arena();
    host.send_state(next.world);
    for (int i = kTicks + 1; i <= kTicks + 60; ++i) {
        host.update(i * kStep, next.world, 0b1000);
        next.play(2);
        host.after_tick(next.world);
        client.update(i * kStep, there.world);
        for (uint32_t due = client.due(there.world); due > 0; --due) {
            client.tick(there.world);
        }
        REQUIRE(client.ending() == net::Ending::None);
    }
    CHECK(there.world.tick > 40);
    CHECK(there.world.tick <= 60);
}
