#include "core/math.h"
#include "game/net/prediction.h"
#include "game/sim/buttons.h"
#include "game/sim/components.h"
#include "game/sim/events.h"
#include "game/sim/match.h"
#include "game/sim/players.h"
#include "net/client.h"
#include "net/host.h"
#include "net/loopback.h"
#include "physics/physics.h"
#include "support/machine.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <ostream> // doctest prints std::string_view with operator<<
#include <vector>

using namespace nr;
using game::Prediction;
using net::Client;
using net::Host;
using net::Loopback;

namespace {

constexpr double kStep = 1.0 / 60.0;
constexpr uint8_t kSlot = 1; // of the client

// A host with a player of its own and a client with another.
struct Online {
    Loopback network;
    Machine here;
    Machine there;
    Host host{network.host(), {.data = 1}};
    Client client{network.join(), {.data = 1, .players = 1}};
    Prediction prediction{there.jobs, there.assets};
    double now = 0.0;
    PlayerCommand mine;              // the host's own player
    std::map<uint32_t, Vec3> places; // on the host, after each command of the client
    std::vector<SlotCommand> commands;

    explicit Online(const Loopback::Conditions& conditions)
        : network(conditions) {
        here.load_arena();
    }

    void host_tick() {
        now += kStep;
        host.update(now, here.world, 0b1110);
        commands.assign({{0, mine}});
        host.commands(commands);
        here.tick(commands);
        host.after_tick(here.world);
        if (const Entity player = game::players_by_slot(here.world)[kSlot]; player != kNoEntity) {
            places[host.guests()[0].commands.taken()] = here.world.registry.get<Transform>(player).position;
        }
    }

    // False until it is in the game.
    bool client_tick(const PlayerCommand& wanted) {
        client.update(now, there.world);
        REQUIRE(client.ending() == net::Ending::None);
        if (!client.joined()) {
            return false;
        }
        client.send({&wanted, 1});
        client.tick(there.world);
        REQUIRE(prediction.tick(client, {&wanted, 1}, there.world));
        return true;
    }

    Entity player() const { return game::players_by_slot(there.world)[kSlot]; }

    Vec3 place() const { return there.world.registry.get<Transform>(player()).position; }

    // In the game, standing, with nothing left to correct.
    void settle() {
        for (int i = 0; i < 240; ++i) {
            host_tick();
            client_tick({});
        }
        REQUIRE(player() != kNoEntity);
    }
};

} // namespace

TEST_CASE("prediction: walking moves at once, and the host agrees") {
    Online online({.delay_s = 0.1, .jitter_s = 0.02, .loss = 0.05f});
    online.here.world.destroy(online.here.world.find("crate_05")); // it would be in the way
    online.settle();
    const uint64_t landing = online.prediction.counts().corrections; // it fell to the floor when it entered
    const Vec3 start = online.place();
    std::map<uint32_t, Vec3> shown;
    for (int i = 0; i < 600; ++i) {
        // In circles, and jumping now and then.
        const PlayerCommand wanted = quantize({.move = {0.f, 1.f},
                                               .yaw = static_cast<float>(i) * 0.03f,
                                               .buttons = i % 90 == 50 ? uint32_t{game::kJump} : 0u});
        online.host_tick();
        REQUIRE(online.client_tick(wanted));
        shown[online.client.sent()] = online.place();
        if (i == 5) {
            CHECK(glm::distance(online.place(), start) > 0.05f);
            CHECK(glm::distance(online.places.rbegin()->second, start) < 0.01f); // it did not hear yet
        }
    }
    CHECK(online.host.guests()[0].commands.missed() == 0);
    float farthest = 0.f;
    int compared = 0;
    for (const auto& [number, place] : shown) {
        if (const auto there = online.places.find(number); there != online.places.end()) {
            farthest = std::max(farthest, glm::distance(there->second, place));
            ++compared;
        }
    }
    MESSAGE(compared, " places, the farthest ", farthest, " m, ", landing, " corrections before");
    CHECK(compared > 500);
    CHECK(farthest < 0.003f);
    CHECK(online.prediction.counts().corrections == landing);
}

TEST_CASE("prediction: who is pushed goes there without a jump, and once") {
    Online online({.delay_s = 0.1, .jitter_s = 0.02});
    online.settle();
    // The other one, on the host, stands right behind.
    const Entity mine = game::players_by_slot(online.here.world)[0];
    const Entity other = game::players_by_slot(online.here.world)[kSlot];
    const auto& at = online.here.world.registry.get<Transform>(other);
    const Vec3 start = at.position;
    const float yaw = game::yaw_of(at.rotation);
    physics::place(online.here.world, mine, at.position - at.rotation * kForward * 1.2f, at.rotation);
    int pushes = 0;
    float fastest = 0.f;
    Vec3 last = online.place();
    for (int i = 0; i < 180; ++i) {
        online.mine = quantize({.yaw = yaw, .buttons = i == 30 ? uint32_t{game::kPush} : 0u});
        online.host_tick();
        REQUIRE(online.client_tick(quantize({.yaw = yaw})));
        fastest = std::max(fastest, glm::distance(online.place(), last));
        last = online.place();
        pushes += static_cast<int>(events<game::PlayerPushed>(online.there.world).size());
    }
    CHECK(pushes == 1);
    CHECK(online.prediction.counts().corrections > 0);
    CHECK(glm::distance(online.place(), start) > 1.f);
    CHECK(glm::distance(online.place(), online.here.world.registry.get<Transform>(other).position) < 0.01f);
    MESSAGE("largest correction ", online.prediction.counts().largest, " m, fastest ", fastest * 60.f,
            " m/s");
    CHECK(fastest * 60.f < 30.f);
}

TEST_CASE("prediction: a match with everything in it, and each jump of one's own is seen once") {
    Online online({.delay_s = 0.05, .jitter_s = 0.02, .loss = 0.05f});
    online.settle();
    int jumps_there = 0;
    int jumps_here = 0;
    int crowned = 0;
    const auto jumps_in = [](const World& world) {
        const Entity player = game::players_by_slot(world)[kSlot];
        return static_cast<int>(std::ranges::count_if(
            events<game::PlayerJumped>(world), [&](const auto& jump) { return jump.data.player == player; }));
    };
    for (int i = 0; i < 3600; ++i) {
        const bool last_ones = i >= 3540; // time for the last jumps to arrive
        online.mine = online.here.bots.command(online.here.world, 0, true);
        PlayerCommand wanted = online.there.bots.command(online.there.world, kSlot, false);
        wanted.buttons &= last_ones ? ~uint32_t{game::kJump} : ~0u;
        online.host_tick();
        REQUIRE(online.client_tick(wanted));
        jumps_here += jumps_in(online.here.world);
        jumps_there += jumps_in(online.there.world);
        const World& world = online.there.world;
        for (const auto [entity, crown, at] :
             world.registry.view<const game::Crown, const Transform>().each()) {
            if (crown.holder == online.player()) { // on the head, however far ahead the player is
                ++crowned;
                CHECK(glm::distance(at.position, online.place() + kUp * crown.carry_height) < 0.001f);
            }
        }
    }
    const Prediction::Counts& counts = online.prediction.counts();
    MESSAGE(jumps_here, " jumps on the host and ", jumps_there, " seen, crowned for ", crowned, " ticks, ",
            counts.corrections, " corrections, the largest ", counts.largest, " m");
    CHECK(game::find_match(online.there.world)->state != game::MatchState::Waiting);
    CHECK(jumps_here > 0);
    // One may be foreseen and not happen, such as when a push arrives in the same tick.
    CHECK(std::abs(jumps_here - jumps_there) <= 1 + jumps_here / 10);
    CHECK(crowned > 0);
}
