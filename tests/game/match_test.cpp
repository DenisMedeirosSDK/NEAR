// The rules of docs/JOGO.md, on a small arena and on the real one.

#include "core/allocation_counter.h"
#include "core/file.h"
#include "core/jobs.h"
#include "game/sim/bot.h"
#include "game/sim/buttons.h"
#include "game/sim/components.h"
#include "game/sim/events.h"
#include "game/sim/match.h"
#include "game/sim/players.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "physics/physics.h"
#include "sim/assets.h"
#include "sim/replay.h"
#include "sim/scene.h"
#include "sim/world.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

using namespace nr;
using game::MatchState;

namespace {

// Two players, 1.5 m apart and facing each other. The crown is out of reach, at the side.
constexpr std::string_view kSmall = R"({
  "version": 1,
  "entities": {
    "floor": {"transform": {"position": [0, -0.5, 0]}, "rigid_body": {"motion": "static"},
              "collider": {"half_extents": [8, 0.5, 8]}},
    "crown": {"prefab": "prefabs/crown.json", "transform": {"position": [4, 0.2, 0]}},
    "match": {"match": {"points_to_win": 3, "time_limit_s": 20, "countdown_s": 1, "respawn_s": 1, "result_s": 1}},
    "start_0": {"transform": {"position": [0, 0.92, 0]},
                "player_start": {"slot": 0, "prefab": "prefabs/player.json"}},
    "start_1": {"transform": {"position": [0, 0.92, -1.5], "rotation": [0, 1, 0, 0]},
                "player_start": {"slot": 1, "prefab": "prefabs/player.json"}}
  }
})";

struct Arena {
    JobSystem jobs{1};
    World world{game::make_schema()};
    Assets assets{std::filesystem::path(NEAR_SOURCE_DIR) / "assets"};
    std::vector<SlotCommand> commands;
    std::string events;

    explicit Arena(std::string_view scene, uint8_t players = 2) {
        physics::initialize();
        physics::attach(world, jobs);
        world.assets = &assets;
        const Result<void> loaded = load_scene_text(world, scene, "arena.json");
        REQUIRE_MESSAGE(loaded, (loaded ? "" : loaded.error().to_string()));
        for (uint8_t slot = 0; slot < players; ++slot) {
            commands.push_back({slot, {}});
        }
    }

    void run(int ticks) {
        for (int i = 0; i < ticks; ++i) {
            game::tick(world, commands);
            events += write_events(world);
            for (const Event<game::PlayerPlaced>& placed : nr::events<game::PlayerPlaced>(world)) {
                commands[placed.data.slot].command = quantize({.yaw = placed.data.yaw});
            }
        }
    }

    // Down for one tick and up for another.
    void press(uint8_t slot, uint32_t button) {
        commands[slot].command.buttons = button;
        run(1);
        commands[slot].command.buttons = 0;
        run(1);
    }

    // Joined, counted down, and playing.
    void start() {
        run(5);
        press(0, game::kStart);
        run(60);
        REQUIRE(match().state == MatchState::Playing);
    }

    Entity player(int slot) { return world.find(slot == 0 ? "player_0" : "player_1"); }

    Vec3 position(Entity entity) { return world.registry.get<Transform>(entity).position; }

    void put(Entity entity, const Vec3& at) { physics::place(world, entity, at, Quat(1.f, 0.f, 0.f, 0.f)); }

    void give_crown(int slot) { put(world.find("crown"), position(player(slot))); }

    game::Match& match() { return world.registry.get<game::Match>(world.find("match")); }

    game::Crown& crown() { return world.registry.get<game::Crown>(world.find("crown")); }

    int32_t points(int slot) { return world.registry.get<game::Score>(player(slot)).points; }
};

} // namespace

TEST_CASE("match: waits, counts down with everyone still, plays, ends and starts again") {
    Arena arena(kSmall);
    arena.run(5);
    CHECK(arena.match().state == MatchState::Waiting);
    arena.press(0, game::kJump); // only start starts the first one
    CHECK(arena.match().state == MatchState::Waiting);
    arena.run(90);
    arena.press(1, game::kStart);
    CHECK(arena.match().state == MatchState::Countdown);

    arena.commands[0].command.move_x = 127;
    const Vec3 before = arena.position(arena.player(0));
    arena.run(50);
    CHECK(arena.match().state == MatchState::Countdown);
    CHECK(glm::length(arena.position(arena.player(0)) - before) < 0.05f);
    arena.run(20);
    CHECK(arena.match().state == MatchState::Playing);
    CHECK(arena.position(arena.player(0)).x > before.x + 0.1f);
    arena.commands[0].command.move_x = 0;

    arena.give_crown(1);
    arena.run(2);
    CHECK(arena.crown().holder == arena.player(1));
    CHECK(arena.position(arena.world.find("crown")).y > arena.position(arena.player(1)).y + 1.f);
    arena.run(121);
    CHECK(arena.points(1) == 2);
    CHECK(arena.points(0) == 0);
    CHECK(arena.match().state == MatchState::Playing);
    arena.run(60);
    CHECK(arena.match().state == MatchState::Finished);
    CHECK(arena.match().winner == arena.player(1));

    arena.press(0, game::kJump); // too early: the result is still to be read
    CHECK(arena.match().state == MatchState::Finished);
    arena.run(60);
    CHECK(arena.points(1) == 3); // no more points after the end
    arena.press(0, game::kJump);
    CHECK(arena.match().state == MatchState::Countdown);
    CHECK(arena.match().winner == kNoEntity);
    CHECK(arena.points(1) == 0);
    CHECK(arena.crown().holder == kNoEntity);
    CHECK(glm::length(arena.position(arena.world.find("crown")) - Vec3(4.f, 0.2f, 0.f)) < 0.1f);
    CHECK(glm::length(arena.position(arena.player(0)) - Vec3(0.f, 0.92f, 0.f)) < 0.1f);

    for (const char* state : {"countdown", "playing", "finished"}) {
        CHECK(arena.events.contains(R"("type":"match_changed","data":{"state":")" + std::string(state)));
    }
    CHECK(arena.events.contains(R"("type":"point_scored","data":{"player":"player_1","points":3}})"));
}

TEST_CASE("match: with one player there is only free practice") {
    Arena arena(kSmall, 1);
    arena.run(5);
    arena.press(0, game::kStart);
    CHECK(arena.match().state == MatchState::Waiting);
    arena.give_crown(0);
    arena.run(130);
    CHECK(arena.crown().holder == arena.player(0));
    CHECK(arena.points(0) == 0);
    arena.commands[0].command.move_x = 127;
    arena.run(60);
    CHECK(arena.position(arena.player(0)).x > 2.f);
}

TEST_CASE("match: a push throws whoever is in front, takes the crown off and has to wait") {
    Arena arena(kSmall);
    arena.start();
    arena.give_crown(1);
    arena.run(2);
    REQUIRE(arena.crown().holder == arena.player(1));

    arena.press(0, game::kPush);
    CHECK(arena.crown().holder == kNoEntity);
    CHECK(arena.events.contains(R"("type":"player_pushed","data":{"by":"player_0","player":"player_1"}})"));
    CHECK(arena.events.contains(R"("type":"crown_dropped","data":{"player":"player_1"}})"));
    arena.run(20);
    CHECK(arena.position(arena.player(1)).z < -3.f);

    // Too soon for another, although there is somebody in front again.
    arena.put(arena.player(1), {0.f, 0.92f, -1.5f});
    arena.events.clear();
    arena.press(0, game::kPush);
    CHECK_FALSE(arena.events.contains("player_pushed"));
    arena.run(60);
    // From behind, nothing.
    arena.put(arena.player(1), {0.f, 0.92f, 1.5f});
    arena.press(0, game::kPush);
    CHECK_FALSE(arena.events.contains("player_pushed"));
}

TEST_CASE("match: nobody runs with the crown") {
    Arena arena(kSmall);
    arena.start();
    const auto speed = [&] {
        return glm::length(arena.world.registry.get<physics::Character>(arena.player(0)).velocity);
    };
    arena.commands[0].command.move_x = -127;
    arena.commands[0].command.buttons = game::kRun;
    arena.run(20);
    CHECK(speed() == doctest::Approx(7.f).epsilon(0.02));
    arena.give_crown(0);
    arena.run(20);
    REQUIRE(arena.crown().holder == arena.player(0));
    CHECK(speed() == doctest::Approx(4.f).epsilon(0.02));
}

TEST_CASE("match: who falls loses the crown, which goes home, and comes back at the start") {
    Arena arena(kSmall);
    arena.start();
    arena.give_crown(0);
    arena.run(2);
    arena.put(arena.player(0), {20.f, -7.f, 0.f});
    arena.run(1);
    CHECK(arena.crown().holder == kNoEntity);
    CHECK(glm::length(arena.position(arena.world.find("crown")) - Vec3(4.f, 0.2f, 0.f)) < 0.1f);
    arena.run(50);
    CHECK(arena.position(arena.player(0)).y < -7.f);
    arena.run(20);
    CHECK(glm::length(arena.position(arena.player(0)) - Vec3(0.f, 0.92f, 0.f)) < 0.1f);
    CHECK(arena.events.contains(R"("type":"player_fell","data":{"player":"player_0"}})"));

    // The crown alone, too.
    arena.put(arena.world.find("crown"), {20.f, -7.f, 0.f});
    arena.run(1);
    CHECK(glm::length(arena.position(arena.world.find("crown")) - Vec3(4.f, 0.2f, 0.f)) < 0.1f);
}

TEST_CASE("match: when the time is over, most points win, and a tie waits for the crown") {
    Arena arena(kSmall);
    arena.start();
    arena.world.registry.get<game::Score>(arena.player(0)).points = 2;
    arena.world.registry.get<game::Score>(arena.player(1)).points = 1;
    arena.match().ticks = 20 * 60 - 2;
    arena.run(1);
    CHECK(arena.match().state == MatchState::Playing);
    arena.run(1);
    CHECK(arena.match().state == MatchState::Finished);
    CHECK(arena.match().winner == arena.player(0));

    Arena tied(kSmall);
    tied.start();
    tied.match().ticks = 20 * 60;
    tied.run(30);
    CHECK(tied.match().state == MatchState::Playing);
    tied.give_crown(1);
    tied.run(3);
    CHECK(tied.match().state == MatchState::Finished);
    CHECK(tied.match().winner == tied.player(1));
}

TEST_CASE("replay: a whole match of two players in the arena, from joining to playing again") {
    const Result<std::string> scene =
        read_text(std::filesystem::path(NEAR_SOURCE_DIR) / "assets/scenes/arena.json");
    REQUIRE(scene);
    // Shorter, so that the test is; near sim runs the real one.
    const auto shorten = [](Arena& arena) { arena.match().points_to_win = 6; };
    Arena played(*scene);
    shorten(played);
    Replay replay{"arena.json", 0, 1, {}};
    Snapshot scratch;
    int finished = 0;
    std::array<bool, 2> moved{};
    game::Bots bots;
    // Ends inside the second match.
    for (int i = 0; i < 6000 && !(finished > 0 && played.match().state == MatchState::Playing); ++i) {
        const bool over = played.match().state == MatchState::Finished;
        for (SlotCommand& command : played.commands) {
            command.command = bots.command(played.world, command.slot, command.slot == 0);
            if (over && command.slot == 1 && i % 30 == 0) {
                command.command.buttons |= game::kJump;
            }
        }
        game::tick(played.world, played.commands);
        replay.ticks.push_back(capture_tick(played.world, played.commands, scratch));
        finished += !over && played.match().state == MatchState::Finished ? 1 : 0;
        for (int slot = 0; slot < 2; ++slot) {
            moved[static_cast<size_t>(slot)] |=
                i > 1 && glm::length(played.position(played.player(slot))) < 6.f;
        }
    }
    CHECK(finished == 1);
    CHECK(played.match().state == MatchState::Playing);
    CHECK(moved[0]);
    CHECK(moved[1]);

    Arena again(*scene);
    shorten(again);
    const std::optional<Divergence> divergence =
        play_replay(again.world, game::tick, replay, replay.ticks.size(), true);
    CHECK_MESSAGE(!divergence, (divergence ? divergence->describe() : ""));
}

#if NR_ALLOCATION_COUNTER
TEST_CASE("match: in the middle of the game, a tick does not touch the heap") {
    const Result<std::string> scene =
        read_text(std::filesystem::path(NEAR_SOURCE_DIR) / "assets/scenes/arena.json");
    REQUIRE(scene);
    // Different matches, because what grows is what sees more at once than ever before, which may take long.
    for (int match = 0; match < 6; ++match) {
        CAPTURE(match);
        Arena arena(*scene, 4);
        uint64_t allocations = 0;
        uint64_t last = 0;
        game::Bots bots;
        for (int i = 0; i < 4800; ++i) {
            for (SlotCommand& command : arena.commands) {
                command.command = bots.command(arena.world, command.slot, command.slot == 0);
            }
            if (i > 300 && i < 300 + match * 7) {
                arena.commands[1].command.move_x = 100; // strays, and from here on it is another match
            }
            const AllocationCounter counter;
            game::tick(arena.world, arena.commands);
            // The first seconds fill the containers that are kept between ticks.
            if (i >= 600 && counter.count() > 0) {
                allocations += counter.count();
                last = arena.world.tick;
            }
        }
        CHECK_MESSAGE(allocations == 0, allocations, " allocations, the last at tick ", last);
    }
}
#endif
