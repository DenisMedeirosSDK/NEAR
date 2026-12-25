// The program from the title to the result and back, moved only by what people press.

#include "core/jobs.h"
#include "game/config/settings.h"
#include "game/flow/flow.h"
#include "game/input/controls.h"
#include "game/input/players.h"
#include "game/sim/buttons.h"
#include "game/sim/components.h"
#include "game/sim/match.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "physics/physics.h"
#include "sim/assets.h"
#include "sim/recorder.h"
#include "sim/scene.h"
#include "sim/world.h"
#include "support/cooked.h"
#include "support/temp_dir.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

using namespace nr;
using game::Item;
using game::Screen;
using input::Key;
using input::Pad;

namespace {

// A match that is over in two seconds.
constexpr std::string_view kScene = R"({"version": 1, "entities": {
    "floor": {"transform": {"position": [0, -0.5, 0]}, "rigid_body": {"motion": "static"},
              "collider": {"half_extents": [10, 0.5, 10]}},
    "crown": {"transform": {"position": [-3, 0.9, 0]}, "crown": {}, "home": {}},
    "match": {"match": {"points_to_win": 1, "countdown_s": 1, "result_s": 1}},
    "start_0": {"transform": {"position": [-3, 0.9, 0]},
                "player_start": {"slot": 0, "prefab": "prefabs/player.json", "color": [1, 0, 0]}},
    "start_1": {"transform": {"position": [3, 0.9, 0]},
                "player_start": {"slot": 1, "prefab": "prefabs/player.json"}},
    "start_3": {"transform": {"position": [3, 0.9, 5]},
                "player_start": {"slot": 3, "prefab": "prefabs/player.json"}}
}})";

// What apps/near_game does with the flow, without a window.
struct Program {
    explicit Program(uint8_t bots = 0, Screen first = Screen::Title)
        : assets(asset_folders().assets)
        , flow(first, bots, {}) {
        physics::initialize();
        restart();
    }

    void restart() {
        world.reset();
        world = std::make_unique<World>(game::make_schema(), 1);
        physics::attach(*world, jobs);
        world->assets = &assets;
        REQUIRE(load_scene_text(*world, kScene, "flow.json"));
        recorder = std::make_unique<Recorder>(Replay{"flow.json", 0, 1, {}});
        ++sessions;
    }

    void frame() {
        const game::Flow::Outcome outcome = flow.update(devices, kTickSeconds, false, *world, players);
        quit |= outcome.quit;
        settings_changed |= outcome.settings_changed;
        if (outcome.new_session) {
            restart();
        }
        if (flow.simulates()) {
            flow.commands(*world, players, commands);
            recorder->before_tick(*world, commands);
            game::tick(*world, commands);
            recorder->after_tick(*world);
        }
        devices.keyboard.pressed.reset();
        for (input::Gamepad& gamepad : devices.gamepads) {
            gamepad.pressed.reset();
        }
    }

    // Down for one frame, and up in the next.
    void press(Key key) {
        devices.keyboard.held.set(static_cast<size_t>(key));
        devices.keyboard.pressed.set(static_cast<size_t>(key));
        frame();
        devices.keyboard.held.reset();
        frame();
    }

    void press(size_t gamepad, Pad pad) {
        devices.gamepads[gamepad].held.set(static_cast<size_t>(pad));
        devices.gamepads[gamepad].pressed.set(static_cast<size_t>(pad));
        frame();
        if (gamepad < devices.gamepads.size()) {
            devices.gamepads[gamepad].held.reset();
        }
        frame();
    }

    void connect(uint32_t id) {
        input::Gamepad gamepad;
        gamepad.id = id;
        devices.gamepads.push_back(gamepad);
    }

    bool until(Screen screen, int frames) {
        for (int i = 0; i < frames && flow.screen() != screen; ++i) {
            frame();
        }
        return flow.screen() == screen;
    }

    game::MatchState match() const { return game::find_match(*world)->state; }

    JobSystem jobs{1};
    Assets assets;
    std::unique_ptr<World> world;
    std::unique_ptr<Recorder> recorder;
    game::LocalPlayers players{game::Controls{}};
    game::Flow flow;
    input::Devices devices;
    std::vector<SlotCommand> commands;
    int sessions = 0;
    bool quit = false;
    bool settings_changed = false;
};

} // namespace

TEST_CASE("flow: from the title to the result, again and back, only with input") {
    Program program;
    program.connect(7);
    CHECK(program.flow.screen() == Screen::Title);
    CHECK(program.flow.item() == Item::Play);
    program.press(Key::Space);
    CHECK(program.flow.screen() == Screen::Lobby);
    REQUIRE(program.players.players().size() == 1); // who chose to play is in
    CHECK(program.world->players.active == 0);      // but not in the arena yet

    program.press(0, Pad::South);
    CHECK(program.players.players().size() == 2);
    CHECK(program.flow.screen() == Screen::Lobby); // the press that joins chooses nothing
    const int sessions = program.sessions;
    program.press(0, Pad::South);
    CHECK(program.flow.screen() == Screen::Playing);
    CHECK(program.sessions == sessions + 1);

    // The match starts by itself, and who is on the crown wins.
    for (int i = 0; i < 10; ++i) {
        program.frame();
    }
    CHECK(program.match() == game::MatchState::Countdown);
    REQUIRE(program.until(Screen::Results, 400));
    CHECK(program.match() == game::MatchState::Finished);
    CHECK(
        program.world->registry.get<game::PlayerControlled>(game::find_match(*program.world)->winner).slot ==
        0);

    CHECK(program.flow.item() == Item::Again);
    program.press(Key::Enter);
    CHECK(program.flow.screen() == Screen::Playing);
    CHECK(program.match() == game::MatchState::Countdown);
    REQUIRE(program.until(Screen::Results, 400));

    program.press(Key::S);
    CHECK(program.flow.item() == Item::Leave);
    program.press(Key::Enter);
    CHECK(program.flow.screen() == Screen::Title);
    CHECK(program.players.players().empty());
    CHECK(program.world->players.active == 0);
    CHECK_FALSE(program.quit);

    program.press(0, Pad::DpadUp); // from the first line to the last
    CHECK(program.flow.item() == Item::Quit);
    program.press(0, Pad::South);
    CHECK(program.quit);
}

TEST_CASE("flow: a pause belongs to who asked for it, and time stops") {
    Program program;
    program.connect(7);
    program.press(Key::Space);
    program.press(0, Pad::South);
    program.press(0, Pad::Start);
    REQUIRE(program.flow.screen() == Screen::Playing);
    program.press(0, Pad::Start);
    CHECK(program.flow.screen() == Screen::Paused);
    CHECK(program.flow.owner() == 1);
    const uint64_t tick = program.world->tick;
    program.press(Key::Escape); // not theirs
    program.press(Key::Enter);
    CHECK(program.flow.screen() == Screen::Paused);
    CHECK(program.world->tick == tick);

    program.press(0, Pad::South);
    CHECK(program.flow.screen() == Screen::Playing);
    CHECK(program.world->tick > tick);
    // The button that went on with the game does not make them jump.
    CHECK((program.world->players.current[1].buttons & game::kJump) == 0);
    CHECK((program.world->players.previous[1].buttons & game::kJump) == 0);
}

TEST_CASE("flow: a gamepad that is gone pauses for its slot, and another one takes it") {
    Program program;
    program.connect(7);
    program.press(0, Pad::South);
    program.press(Key::Space);
    program.press(Key::Enter);
    REQUIRE(program.flow.screen() == Screen::Playing);
    program.devices.gamepads.clear();
    program.frame();
    program.frame();
    CHECK(program.flow.screen() == Screen::Paused);
    CHECK(program.flow.owner() == 0);
    CHECK(program.flow.describe(*program.world, program.players).find("lost")->boolean);

    SUBCASE("with another gamepad") {
        program.connect(8);
        program.press(0, Pad::South); // takes the place, and does not end the pause
        CHECK(program.players.players()[0].device == 8);
        CHECK(program.flow.screen() == Screen::Paused);
        program.press(Key::Enter); // it is the owner's again
        CHECK(program.flow.screen() == Screen::Paused);
        program.press(0, Pad::South);
        CHECK(program.flow.screen() == Screen::Playing);
    }
    SUBCASE("without them") {
        program.press(Key::Enter);
        CHECK(program.flow.screen() == Screen::Playing);
        program.frame();
        CHECK(program.flow.screen() == Screen::Playing); // and it does not pause again
    }
}

TEST_CASE("flow: bots fill the slots that people leave") {
    Program program;
    for (uint32_t id = 1; id <= 3; ++id) {
        program.connect(id);
    }
    program.press(Key::Enter);
    program.press(Key::Down);
    REQUIRE(program.flow.item() == Item::Bots);
    for (int i = 0; i < 6; ++i) {
        program.press(Key::Right);
    }
    CHECK(program.flow.bots() == 3);
    program.press(0, Pad::South); // a person goes before a bot
    CHECK(program.flow.bots() == 2);
    CHECK(program.players.players().size() == 2);
    program.press(Key::Left);
    CHECK(program.flow.bots() == 1);

    program.press(0, Pad::Start);
    program.frame();
    CHECK(program.world->players.active == 0b1011);
    program.press(Key::Escape);
    program.press(Key::Up);
    program.press(Key::Enter);
    CHECK(program.flow.screen() == Screen::Title);
}

TEST_CASE("flow: the options change the volumes and go back to where they were opened") {
    Program program;
    program.press(Key::Down);
    program.press(Key::Down);
    program.press(Key::Enter);
    REQUIRE(program.flow.screen() == Screen::TitleOptions);
    program.press(Key::Down);
    program.press(Key::Left);
    program.press(Key::Left);
    program.press(Key::Down);
    program.press(Key::Right); // already the loudest
    CHECK_FALSE(program.settings_changed);
    program.press(Key::Escape);
    CHECK(program.flow.screen() == Screen::Title);
    CHECK(program.flow.item() == Item::Options);
    CHECK(program.settings_changed);
    CHECK(program.flow.settings() == game::Settings{.effects = 8});

    const TempDir dir;
    CHECK(game::load_settings(dir / "none.json") == game::Settings{});
    REQUIRE(game::save_settings(dir / "settings.json", program.flow.settings()));
    CHECK(game::load_settings(dir / "settings.json") == program.flow.settings());
}

TEST_CASE("flow: the menus around a match do not change its replay") {
    // The same presses, with and without a stop in the middle.
    const auto play = [](bool pause) {
        Program program(1);
        program.press(Key::Space);
        program.press(Key::Enter);
        for (int i = 0; i < 100; ++i) {
            program.frame();
        }
        if (pause) {
            program.press(Key::Escape);
            for (int i = 0; i < 30; ++i) {
                program.frame();
            }
            program.press(Key::Down);
            program.press(Key::Up);
            program.press(Key::Enter);
        } else {
            program.frame(); // the one that the pause ends in
        }
        while (program.world->tick < 200) {
            program.frame();
        }
        Snapshot scratch;
        program.world->save(scratch);
        return hash_snapshot(scratch);
    };
    CHECK(play(false) == play(true));

    // And what was recorded is the match alone, from its first tick.
    Program program(1);
    program.press(Key::Space);
    program.press(Key::Enter);
    REQUIRE(program.until(Screen::Results, 600));
    const Replay& replay = program.recorder->replay();
    REQUIRE(replay.ticks.size() == program.world->tick);
    CHECK(replay.ticks.front().commands.size() == 2);
}
