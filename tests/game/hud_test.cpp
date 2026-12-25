// The scoreboard without a GPU: what its documents are told, and changing them with the game open.

#include "core/file.h"
#include "game/present/hud.h"
#include "game/sim/match.h"
#include "game/sim/schema.h"
#include "sim/scene.h"
#include "sim/world.h"
#include "support/cooked.h"
#include "support/temp_dir.h"
#include "ui/ui.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

using namespace nr;

namespace {

constexpr std::string_view kScene = R"({"version": 1, "entities": {
    "crown": {"transform": {}, "crown": {"holder": "b"}},
    "match": {"match": {"state": "playing", "ticks": 3000}},
    "a": {"transform": {}, "player_controlled": {"slot": 0, "respawn_wait": 61}, "score": {"points": 7},
          "visual": {"shape": "box", "size": [1, 1, 1], "color": [1, 0, 0.5]}},
    "b": {"transform": {}, "player_controlled": {"slot": 2}, "score": {"points": 42}}}})";

} // namespace

TEST_CASE("hud: the data says what is going on for each player") {
    World world(game::make_schema());
    REQUIRE(load_scene_text(world, kScene, "hud.json"));
    json::Value data = game::hud_data(world, 0);
    CHECK(data.find("clock")->text == "2:10");
    CHECK(data.find("respawn")->whole == 2);
    REQUIRE(data.find("players")->items.size() == 2);
    const json::Value& first = data.find("players")->items[0];
    CHECK(first.find("color")->text == "#ff0080");
    CHECK(first.find("points")->whole == 7);
    CHECK(first.find("own")->boolean);
    CHECK_FALSE(first.find("crown")->boolean);
    CHECK(data.find("players")->items[1].find("crown")->boolean);
    CHECK_FALSE(game::hud_data(world, 2).find("players")->items[0].find("own")->boolean);

    auto& match = world.registry.get<game::Match>(world.find("match"));
    match.state = game::MatchState::Finished;
    match.winner = world.find("b");
    data = game::hud_data(world, 0);
    CHECK_FALSE(data.find("won")->boolean);
    CHECK(data.find("winner")->whole == 3);
    CHECK(data.find("clock")->text.empty());
    CHECK(game::hud_data(world, 2).find("won")->boolean);
}

TEST_CASE("hud: its documents change with the game open, and a mistake keeps the ones before") {
    const TempDir dir;
    std::filesystem::copy(asset_folders().assets / "ui", dir / "ui",
                          std::filesystem::copy_options::recursive);
    World world(game::make_schema());
    REQUIRE(load_scene_text(world, kScene, "hud.json"));
    const Result<std::unique_ptr<ui::Ui>> screen =
        ui::Ui::create({.assets = dir / "", .cooked = asset_folders().cooked});
    REQUIRE(screen);
    Result<game::Hud> hud = game::Hud::open(**screen);
    REQUIRE_MESSAGE(hud, (hud ? "" : hud.error().to_string()));
    // Where the first thing drawn starts, which is the clock.
    const auto top = [&] {
        (*screen)->begin_frame(1.f / 60.f);
        render::UiLayer layer;
        const std::vector<render::View> views{{.camera = {}, .rect = {}, .slot = 0}};
        hud->draw(world, views, {.width = 1920, .height = 1080}, layer);
        REQUIRE_FALSE(layer.vertices.empty());
        return std::ranges::min(layer.vertices, {}, [](const render::UiVertex& v) { return v.position.y; })
            .position.y;
    };
    const float before = top();

    const std::filesystem::path style = dir / "ui" / "hud.rcss";
    const Result<std::string> text = read_text(style);
    REQUIRE(text);
    const size_t at = text->find("top: 20dp;");
    REQUIRE(at != std::string::npos);
    REQUIRE(write_text_atomic(style, std::string(*text).replace(at, 10, "top: 50dp;")));
    CHECK(hud->reload("ui/hud.rcss") == true);
    CHECK(top() == doctest::Approx(before + 30.f));

    REQUIRE(write_text_atomic(style, std::string(*text).replace(at, 10, "tpo: 70dp;")));
    const Result<bool> broken = hud->reload("ui/hud.rcss");
    REQUIRE_FALSE(broken);
    CHECK(broken.error().message.contains("ui/hud.rcss:"));
    CHECK(top() == doctest::Approx(before + 30.f));

    CHECK(hud->reload("textures/crown.png") == true);
    CHECK(hud->reload("textures/tiles.png") == false);
    CHECK(hud->reload("materials/gold.json") == false);
}

TEST_CASE("hud: no letters are drawn in the middle of a match") {
    World world(game::make_schema());
    REQUIRE(load_scene_text(world, kScene, "hud.json"));
    const Result<std::unique_ptr<ui::Ui>> screen =
        ui::Ui::create({.assets = asset_folders().assets, .cooked = asset_folders().cooked});
    REQUIRE(screen);
    Result<game::Hud> hud = game::Hud::open(**screen);
    REQUIRE_MESSAGE(hud, (hud ? "" : hud.error().to_string()));
    const std::vector<render::View> views{{.camera = {}, .rect = {}, .slot = 0},
                                          {.camera = {}, .rect = {}, .slot = 2}};
    // How many alphabets exist after drawing what the World says now.
    const auto letters = [&] {
        render::UiLayer layer;
        for (int frame = 0; frame < 2; ++frame) {
            (*screen)->begin_frame(1.f / 60.f);
            layer.clear();
            hud->draw(world, views, {.width = 1920, .height = 1080}, layer);
        }
        CHECK_FALSE(layer.vertices.empty());
        return (*screen)->letters();
    };
    const uint64_t ready = letters();
    CHECK(ready > 0);

    auto& match = world.registry.get<game::Match>(world.find("match"));
    auto& respawning = world.registry.get<game::PlayerControlled>(world.find("a"));
    for (const game::MatchState state : {game::MatchState::Waiting, game::MatchState::Countdown,
                                         game::MatchState::Playing, game::MatchState::Finished}) {
        CAPTURE(static_cast<int>(state));
        match.state = state;
        match.winner = state == game::MatchState::Finished ? world.find("a") : kNoEntity;
        for (const int32_t wait : {0, 100}) {
            for (const int32_t ticks : {0, 70, 130, 4000}) {
                respawning.respawn_wait = wait;
                match.ticks = ticks;
                CHECK(letters() == ready);
            }
        }
    }
    world.registry.destroy(world.find("b")); // alone, with a word of advice
    match.state = game::MatchState::Waiting;
    CHECK(letters() == ready);
}
