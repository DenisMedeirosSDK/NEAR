// The screen as 1 to 4 players see it, from the simulation to the pixels.

#include "core/jobs.h"
#include "game/present/camera.h"
#include "game/present/extract.h"
#include "game/present/hud.h"
#include "game/sim/components.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "physics/physics.h"
#include "render/renderer.h"
#include "sim/assets.h"
#include "sim/scene.h"
#include "sim/world.h"
#include "support/cooked.h"
#include "support/gpu.h"
#include "support/reference.h"
#include "ui/ui.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace nr;

namespace {

// Everyone looks to -Z, from a place that no other has. Nothing falls, so every machine draws the same.
constexpr std::string_view kScene = R"({
  "version": 1,
  "entities": {
    "floor": {
      "transform": {"position": [0, -0.5, 0]},
      "rigid_body": {"motion": "static"},
      "collider": {"half_extents": [10, 0.5, 10]},
      "visual": {"color": [0.45, 0.5, 0.45]}
    },
    "post": {
      "transform": {"position": [-2, 1, -5]},
      "visual": {"shape": "box", "size": [0.5, 2, 0.5], "color": [0.8, 0.2, 0.2]}
    },
    "start_0": {
      "transform": {"position": [-3, 0.9, 3]},
      "player_start": {"slot": 0, "prefab": "prefabs/player.json", "color": [0.3, 0.55, 0.9]}
    },
    "start_1": {
      "transform": {"position": [3, 0.9, 3]},
      "player_start": {"slot": 1, "prefab": "prefabs/player.json", "color": [0.9, 0.55, 0.3]}
    },
    "start_2": {
      "transform": {"position": [-3, 0.9, -2]},
      "player_start": {"slot": 2, "prefab": "prefabs/player.json", "color": [0.35, 0.75, 0.4]}
    },
    "start_3": {
      "transform": {"position": [3, 0.9, -2]},
      "player_start": {"slot": 3, "prefab": "prefabs/player.json", "color": [0.85, 0.4, 0.7]}
    }
  }
})";

template <class T>
T must(Result<T> result) {
    REQUIRE_MESSAGE(result, (result ? "" : result.error().to_string()));
    return *std::move(result);
}

} // namespace

TEST_CASE("image: the screen of 1, 2, 3 and 4 players") {
    std::optional<render::Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    JobSystem jobs(1);
    physics::initialize();
    for (const uint8_t count : {uint8_t{1}, uint8_t{2}, uint8_t{3}, uint8_t{4}}) {
        World world(game::make_schema());
        physics::attach(world, jobs);
        Assets assets(std::filesystem::path(NEAR_SOURCE_DIR) / "assets");
        world.assets = &assets;
        REQUIRE(load_scene_text(world, kScene, "split.json"));
        std::vector<SlotCommand> commands;
        std::vector<game::PlayerLook> looks;
        for (uint8_t slot = 0; slot < count; ++slot) {
            commands.push_back({slot, {}});
            looks.push_back({.slot = slot, .yaw = 0.f, .pitch = game::kStartPitch});
        }
        for (int i = 0; i < 30; ++i) {
            game::tick(world, commands);
        }
        game::Extractor extractor(game::loader_for(*renderer), asset_folders());
        REQUIRE(extractor.capture(world));
        render::Frame frame;
        extractor.extract(1.f, frame);
        frame.views = game::player_views(world, extractor, looks, 1.f);
        frame.quality = extractor.quality(frame.views.size());
        REQUIRE(frame.views.size() == count);
        const assets::Picture picture = must(renderer->capture(frame, {.width = 320, .height = 180}));
        if (count > 1) {
            CHECK(picture.at(160, 10) == picture.at(159, 100)); // the line between the halves
            CHECK(picture.at(160, 10) != picture.at(158, 10));
        }
        check_reference(std::format("players_{}", count), picture, renderer->gpu());
    }
}

TEST_CASE("image: points, time and messages over each player's view") {
    std::optional<render::Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    World world(game::make_schema());
    REQUIRE(load_scene_text(world, R"({"version": 1, "entities": {
        "crown": {"transform": {}, "crown": {"holder": "b"}},
        "match": {"match": {"state": "playing", "ticks": 3000}},
        "a": {"transform": {}, "player_controlled": {"slot": 0, "respawn_wait": 70}, "score": {"points": 7},
              "visual": {"shape": "box", "size": [1, 1, 1], "color": [0.3, 0.55, 0.9]}},
        "b": {"transform": {}, "player_controlled": {"slot": 1}, "score": {"points": 42},
              "visual": {"shape": "box", "size": [1, 1, 1], "color": [0.9, 0.55, 0.3]}}}})",
                            "hud.json"));
    constexpr platform::Extent kSize{.width = 480, .height = 270};
    const std::vector<render::Rect> rects = render::split_screen(2);
    render::Frame frame;
    frame.views = {{.camera = {}, .rect = rects[0], .slot = 0}, {.camera = {}, .rect = rects[1], .slot = 1}};
    const std::unique_ptr<ui::Ui> interface = must(ui::Ui::create(
        {.assets = asset_folders().assets, .cooked = asset_folders().cooked, .renderer = &*renderer}));
    game::Hud hud = must(game::Hud::open(*interface));
    const auto draw = [&](const World& shown) {
        interface->begin_frame(kTickSeconds);
        frame.ui.clear();
        hud.draw(shown, frame.views, kSize, frame.ui);
        return must(renderer->capture(frame, kSize));
    };
    check_reference("hud_playing", draw(world), renderer->gpu());

    auto& match = world.registry.get<game::Match>(world.find("match"));
    match.state = game::MatchState::Finished;
    match.ticks = 600;
    match.winner = world.find("b");
    check_reference("hud_finished", draw(world), renderer->gpu());

    World four(game::make_schema());
    REQUIRE(load_scene_text(four, R"({"version": 1, "entities": {
        "crown": {"transform": {}, "crown": {"holder": "d"}},
        "match": {"match": {"state": "countdown", "ticks": 70}},
        "a": {"transform": {}, "player_controlled": {"slot": 0}, "score": {"points": 7},
              "visual": {"shape": "box", "size": [1, 1, 1], "color": [0.3, 0.55, 0.9]}},
        "b": {"transform": {}, "player_controlled": {"slot": 1}, "score": {"points": 42},
              "visual": {"shape": "box", "size": [1, 1, 1], "color": [0.9, 0.55, 0.3]}},
        "c": {"transform": {}, "player_controlled": {"slot": 2}, "score": {},
              "visual": {"shape": "box", "size": [1, 1, 1], "color": [0.35, 0.75, 0.4]}},
        "d": {"transform": {}, "player_controlled": {"slot": 3}, "score": {"points": 18},
              "visual": {"shape": "box", "size": [1, 1, 1], "color": [0.85, 0.4, 0.7]}}}})",
                            "hud.json"));
    frame.views.clear();
    for (const render::Rect& rect : render::split_screen(4)) {
        frame.views.push_back({.camera = {}, .rect = rect, .slot = static_cast<uint8_t>(frame.views.size())});
    }
    check_reference("hud_4", draw(four), renderer->gpu());

    World alone(game::make_schema());
    REQUIRE(load_scene_text(alone, R"({"version": 1, "entities": {
        "match": {"match": {}},
        "a": {"transform": {}, "player_controlled": {}, "score": {},
              "visual": {"shape": "box", "size": [1, 1, 1], "color": [0.3, 0.55, 0.9]}}}})",
                            "hud.json"));
    frame.views = {{.camera = {}, .rect = {}, .slot = 0}};
    check_reference("hud_1", draw(alone), renderer->gpu());

    // The menus, from the example next to the document.
    json::Value menu = must(ui::example_data(asset_folders().assets, "ui/menu.rml"));
    REQUIRE(hud.open_menu(menu));
    const auto draw_menu = [&](std::string_view screen, std::string_view item) {
        *menu.find("screen") = json::Value::from_string(std::string(screen));
        *menu.find("item") = json::Value::from_string(std::string(item));
        interface->begin_frame(kTickSeconds);
        frame.ui.clear();
        hud.draw_menu(menu, kSize, frame.ui);
        return must(renderer->capture(frame, kSize));
    };
    check_reference("menu_title", draw_menu("title", "play"), renderer->gpu());
    check_reference("menu_lobby", draw_menu("lobby", "bots"), renderer->gpu());
    check_reference("menu_network", draw_menu("network", "game"), renderer->gpu());
    check_reference("menu_address", draw_menu("address", "none"), renderer->gpu());
    check_reference("menu_problem", draw_menu("problem", "back"), renderer->gpu());
    *menu.find("side") = json::Value::from_string("host");
    check_reference("menu_lobby_host", draw_menu("lobby", "start"), renderer->gpu());
    check_reference("menu_pause_options", draw_menu("pause_options", "music"), renderer->gpu());

    // A mistake in a file that was changed with the game open.
    interface->begin_frame(kTickSeconds);
    frame.ui.clear();
    hud.draw_notes("Relato gravado",
                   std::vector<std::string>{
                       "materials/gold.json:3:3: unknown field 'metalic' in MaterialFile; accepted: version, "
                       "color, color_texture, metallic, roughness",
                       "scene.slang:141: undefined identifier 'lihgt'"},
                   kSize, frame.ui);
    check_reference("problem", must(renderer->capture(frame, kSize)), renderer->gpu());
}

TEST_CASE("camera: the screen is divided only between who is in the scene") {
    World world(game::make_schema());
    REQUIRE(load_scene_text(world, R"({"version": 1, "entities": {
        "a": {"transform": {}, "player_controlled": {"slot": 1}},
        "b": {"transform": {}, "player_controlled": {"slot": 3}}}})",
                            "t.json"));
    game::Extractor extractor({}, asset_folders());
    REQUIRE(extractor.capture(world));
    const std::vector<game::PlayerLook> looks{{.slot = 0}, {.slot = 1}, {.slot = 3}};
    const std::vector<render::View> views = game::player_views(world, extractor, looks, 1.f);
    REQUIRE(views.size() == 2);
    CHECK(views[0].slot == 1);
    CHECK(views[1].slot == 3);
    CHECK(views[0].rect.width == 0.5f);
    CHECK(game::player_views(world, extractor, {}, 1.f).empty());
}
