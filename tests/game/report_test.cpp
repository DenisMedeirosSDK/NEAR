// What F8 and crashes leave must be enough to see the same thing again.

#include "core/file.h"
#include "core/hash.h"
#include "core/jobs.h"
#include "core/log.h"
#include "game/present/report.h"
#include "game/sim/bot.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "physics/physics.h"
#include "sim/assets.h"
#include "sim/recorder.h"
#include "sim/replay.h"
#include "sim/scene.h"
#include "sim/world.h"
#include "support/death.h"
#include "support/temp_dir.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

using namespace nr;

namespace {

struct Arena {
    JobSystem jobs{1};
    World world{game::make_schema()};
    Assets assets{std::filesystem::path(NEAR_SOURCE_DIR) / "assets"};

    Arena() {
        physics::initialize();
        physics::attach(world, jobs);
        world.assets = &assets;
        const Result<std::string> scene =
            read_text(std::filesystem::path(NEAR_SOURCE_DIR) / "assets/scenes/arena.json");
        REQUIRE(scene);
        REQUIRE(load_scene_text(world, *scene, "arena.json"));
    }

    game::Bots bots;

    void play(Recorder& recorder, int ticks) {
        for (int i = 0; i < ticks; ++i) {
            const std::vector<SlotCommand> commands{{0, bots.command(world, 0, true)},
                                                    {1, bots.command(world, 1, false)}};
            recorder.before_tick(world, commands);
            game::tick(world, commands);
            recorder.after_tick(world);
        }
    }

    std::vector<std::byte> state() const {
        Snapshot snapshot;
        world.save(snapshot);
        return snapshot.bytes;
    }
};

Replay read(const std::filesystem::path& path) {
    const Result<std::string> text = read_text(path);
    REQUIRE(text);
    Result<Replay> replay = read_replay(*text, "input.replay");
    REQUIRE_MESSAGE(replay, (replay ? "" : replay.error().to_string()));
    return *replay;
}

} // namespace

TEST_CASE("report: the replay reaches the state it was made in, and so does the saved state") {
    const TempDir temp;
    Arena played;
    Recorder recorder({"arena.json", 0, 1, {}});
    played.play(recorder, 303);
    recorder.hash_last(played.world);
    log::set_tick(303);
    log::info("test", "before the report");
    const Result<std::filesystem::path> folder =
        game::write_report(temp / "reports", {.replay = &recorder.replay(), .world = &played.world});
    REQUIRE_MESSAGE(folder, (folder ? "" : folder.error().to_string()));

    const Replay replay = read(*folder / "input.replay");
    CHECK(replay.ticks.size() == 303);
    // One in ten, and the last.
    CHECK(std::ranges::count_if(replay.ticks, [](const ReplayTick& tick) { return tick.hash.has_value(); }) ==
          31);
    CHECK(replay.ticks.back().hash);
    Arena again;
    const std::optional<Divergence> divergence =
        play_replay(again.world, game::tick, replay, replay.ticks.size(), true);
    CHECK_MESSAGE(!divergence, (divergence ? divergence->describe() : ""));
    CHECK(again.state() == played.state());

    Arena loaded;
    REQUIRE(load_state(loaded.world, *folder / "now.state"));
    CHECK(loaded.state() == played.state());

    const Result<std::string> info = read_text(*folder / "info.json");
    REQUIRE(info);
    CHECK(info->contains(R"("reason": "asked")"));
    CHECK(info->contains(R"("tick": 303)"));
    const Result<std::string> log = read_text(*folder / "log.jsonl");
    REQUIRE(log);
    CHECK(log->contains(R"("tick":303,"level":"info","module":"test","msg":"before the report"})"));
    CHECK(std::filesystem::exists(*folder / "state.json"));
    CHECK_FALSE(std::filesystem::exists(*folder / "crash.txt"));

    // Another one in the same second does not replace it.
    const Result<std::filesystem::path> second =
        game::write_report(temp / "reports", {.replay = &recorder.replay(), .world = &played.world});
    REQUIRE(second);
    CHECK(*second != *folder);
}

TEST_CASE("report: a game that started from a saved state is replayed from it") {
    const TempDir temp;
    Arena first;
    Recorder ignored({"arena.json", 0, 1, {}});
    first.play(ignored, 100);
    const std::vector<std::byte> start = first.state();

    Replay header{"arena.json", 0, 1, {}};
    header.state = game::kStartState;
    Recorder recorder(std::move(header));
    first.play(recorder, 45);
    const Result<std::filesystem::path> folder =
        game::write_report(temp / "reports", {.replay = &recorder.replay(), .start_state = start});
    REQUIRE(folder);
    CHECK_FALSE(std::filesystem::exists(*folder / "now.state"));

    const Replay replay = read(*folder / "input.replay");
    REQUIRE(replay.ticks.size() == 45);
    CHECK(replay.ticks.front().tick == 101);
    Arena again;
    REQUIRE(load_state(again.world, *folder / replay.state));
    CHECK_FALSE(play_replay(again.world, game::tick, replay, UINT64_MAX, true));
    CHECK(again.state() == first.state());
}

TEST_CASE("report: in somebody else's game there is the state, and no replay") {
    const TempDir temp;
    Arena played;
    Recorder ignored({"arena.json", 0, 1, {}});
    played.play(ignored, 20);
    const Result<std::filesystem::path> folder =
        game::write_report(temp / "reports", {.world = &played.world});
    REQUIRE(folder);
    CHECK_FALSE(std::filesystem::exists(*folder / "input.replay"));
    CHECK(read_text(*folder / "info.json")->contains(R"("tick": 20)"));
    Arena loaded;
    REQUIRE(load_state(loaded.world, *folder / "now.state"));
    CHECK(loaded.state() == played.state());
}

TEST_CASE("report: a damaged or missing state says which file it is") {
    const TempDir temp;
    Arena arena;
    const Result<void> missing = load_state(arena.world, temp / "none.state");
    REQUIRE_FALSE(missing);
    CHECK(missing.error().to_string().contains("none.state"));
    REQUIRE(write_text_atomic(temp / "bad.state", "not a state"));
    const Result<void> bad = load_state(arena.world, temp / "bad.state");
    REQUIRE_FALSE(bad);
    CHECK(bad.error().to_string().contains("bad.state"));
}

TEST_CASE("crash: a failure in the middle of a tick leaves a report with its commands and the stack") {
    const death::Outcome outcome = death::run("crash_report");
    CHECK(outcome.exit_code == (NR_ASSERTS ? kAssertExitCode : kCrashExitCode));
    const size_t at = outcome.output.find("report: ");
    REQUIRE_MESSAGE(at != std::string::npos, outcome.output);
    const std::string line = outcome.output.substr(at + 8, outcome.output.find_first_of("\r\n", at) - at - 8);
    const std::filesystem::path folder = path_from_utf8(line);
    const Replay replay = read(folder / "input.replay");
    REQUIRE(replay.ticks.size() == 3);
    CHECK(replay.ticks.back().tick == 3); // the one that did not finish
    CHECK_FALSE(replay.ticks.back().hash);
    const Result<std::string> crash = read_text(folder / "crash.txt");
    REQUIRE(crash);
    CHECK(crash->contains("planted in tick 3"));
    CHECK(crash->contains("call stack:"));
    std::filesystem::remove_all(folder.parent_path());
}

#if !NR_SANITIZER_ADDRESS && !NR_SANITIZER_THREAD
TEST_CASE("crash: an invalid access and an uncaught exception say what happened and end the process") {
    const death::Outcome access = death::run("invalid_access");
    CHECK(access.exit_code == kCrashExitCode);
#ifdef _WIN32
    CHECK(access.output.contains("access violation writing address"));
#else
    CHECK(access.output.contains("invalid memory access"));
#endif
    CHECK(access.output.contains("call stack:"));
    CHECK(access.output.contains("handler ran"));
#ifdef _WIN32
    // The stack is of who failed, also when there is no code where it went. ship has no names of functions.
    CHECK(access.output.contains(NR_ASSERTS ? "invalid_access" : "near_tests+"));
    const death::Outcome jump = death::run("jump_to_nowhere");
    CHECK(jump.exit_code == kCrashExitCode);
    CHECK(jump.output.contains("access violation executing address"));
    CHECK(jump.output.contains(NR_ASSERTS ? "jump_to_nowhere" : "near_tests+"));
#endif

    const death::Outcome exception = death::run("uncaught_exception");
    CHECK(exception.exit_code == kCrashExitCode);
    CHECK(exception.output.contains("uncaught exception: planted"));
}
#endif
