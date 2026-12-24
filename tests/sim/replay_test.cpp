#include "core/jobs.h"
#include "game/sim/components.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "physics/physics.h"
#include "sim/input.h"
#include "sim/replay.h"
#include "sim/scene.h"
#include "sim/world.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kScene = R"({
  "version": 1,
  "entities": {
    "fountain": {"transform": {"position": [0, 1, 0]}, "spawner": {"interval": 7, "speed": 2, "lifetime": 30}},
    "floor": {"transform": {}, "rigid_body": {"motion": "static"}, "collider": {"half_extents": [50, 0.5, 50]}},
    "player_0": {"transform": {"position": [0, 1.4, 4]}, "player_controlled": {"slot": 0}, "character": {}},
    "player_1": {"transform": {"position": [4, 1.4, 4]}, "player_controlled": {"slot": 1}, "character": {}}
  }
})";

struct Match {
    nr::JobSystem jobs{1};
    nr::World world;

    explicit Match(uint64_t seed)
        : world(game::make_schema(), seed) {
        nr::physics::initialize();
        nr::physics::attach(world, jobs);
        REQUIRE(nr::load_scene_text(world, kScene, "test.json"));
    }
};

// Two scripted players for `ticks` ticks.
nr::Replay record(int ticks) {
    Match match(5);
    nr::World& world = match.world;
    nr::Replay replay{"test.json", 0, 5, {}};
    nr::Snapshot scratch;
    for (int i = 0; i < ticks; ++i) {
        const std::vector<nr::SlotCommand> commands{{0, nr::scripted_command(0, world.tick + 1)},
                                                    {1, nr::scripted_command(1, world.tick + 1)}};
        game::tick(world, commands);
        replay.ticks.push_back(nr::capture_tick(world, commands, scratch));
    }
    return replay;
}

} // namespace

TEST_CASE("input: quantization clamps, wraps and round-trips") {
    nr::PlayerInput input;
    input.move = {2.f, -0.5f};
    input.yaw = nr::kPi;
    input.pitch = 3.f;
    const nr::PlayerCommand command = nr::quantize(input);
    CHECK(command.move_x == 127);
    CHECK(command.move_y == -64);
    CHECK(command.yaw == -32768); // +pi and -pi are the same heading
    CHECK(command.pitch == 32767);

    input.yaw = 1.f + 4.f * nr::kPi;
    CHECK(nr::yaw_of(nr::quantize(input)) == doctest::Approx(1.f).epsilon(1e-4));
    // Quantizing what was quantized changes nothing: local play, replay and network see the same bits.
    nr::PlayerInput again;
    again.yaw = nr::yaw_of(command);
    again.move = nr::move_of(command);
    CHECK(nr::quantize(again).yaw == command.yaw);
    CHECK(nr::quantize(again).move_y == command.move_y);
}

TEST_CASE("input: pressed sees only the tick a button goes down") {
    nr::PlayerCommands players;
    players.current[1].buttons = 1;
    CHECK(players.pressed(1, 1));
    players.previous[1].buttons = 1;
    CHECK_FALSE(players.pressed(1, 1));
}

TEST_CASE("replay: two players, written, read and played, give the same hashes") {
    const nr::Replay recorded = record(400);
    const std::string text = nr::write_replay(recorded);
    auto read = nr::read_replay(text, "test.replay");
    REQUIRE(read);
    CHECK(nr::write_replay(*read) == text);

    Match match(read->seed);
    nr::World& world = match.world;
    CHECK_FALSE(nr::play_replay(world, game::tick, *read, 400, true));
    CHECK(world.tick == 400);
    // The players moved: the commands reached the simulation.
    CHECK(world.registry.get<nr::Transform>(world.find("player_1")).position.z != doctest::Approx(4.f));
}

TEST_CASE("replay: a changed command is reported with its tick and components") {
    nr::Replay replay = record(200);
    nr::PlayerCommand& command = replay.ticks[99].commands[1].command; // tick 100, slot 1
    command.move_x = static_cast<int8_t>(command.move_x == 0 ? 127 : 0);

    Match match(replay.seed);
    nr::World& world = match.world;
    const auto divergence = nr::play_replay(world, game::tick, replay, 200, true);
    REQUIRE(divergence);
    if (divergence) { // REQUIRE stops the test; this tells clang-tidy the optional is set
        const nr::Divergence& found = *divergence;
        CHECK(found.tick == 100);
        CHECK(found.sections == std::vector<std::string>{"players", "transform", "character", "physics"});
        CHECK(found.describe() ==
              "diverged at tick 100; sections that differ: players, transform, character, physics");
    }
}

TEST_CASE("replay: bad files say which line is wrong") {
    const std::string header =
        R"({"format":"near-replay","version":1,"scene":"s.json","scene_hash":"00","seed":1})";
    auto gap = nr::read_replay(header + "\n" + R"({"tick":2,"commands":[],"hash":"1","sections":{}})" + "\n",
                               "r.replay");
    REQUIRE_FALSE(gap);
    CHECK(gap.error().message == "r.replay:2: tick 2 where 1 was expected; lines must be consecutive");

    auto slot = nr::read_replay(
        header + "\n" + R"({"tick":1,"commands":[[9,0,0,0,0,0]],"hash":"1","sections":{}})", "r.replay");
    REQUIRE_FALSE(slot);
    CHECK(slot.error().message == "r.replay:2:23: slot 9 is out of 0..7");

    auto wrong = nr::read_replay(R"({"format":"other"})", "r.replay");
    REQUIRE_FALSE(wrong);
    CHECK(wrong.error().message.starts_with("r.replay:1: not a replay of version 1"));
}
