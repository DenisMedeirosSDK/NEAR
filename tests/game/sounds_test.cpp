// What the players hear, from what happens in the simulation to the numbers given to the mixer.

#include "core/file.h"
#include "core/jobs.h"
#include "game/config/sounds.h"
#include "game/present/sounds.h"
#include "game/sim/bot.h"
#include "game/sim/events.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "physics/physics.h"
#include "sim/assets.h"
#include "sim/scene.h"
#include "sim/world.h"
#include "support/cooked.h"
#include "support/temp_dir.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

using namespace nr;

namespace {

// A World where the test says what happens and where.
struct Stage {
    World world{game::make_schema()};
    game::SoundBook book;
    std::vector<game::Ear> ears;
    std::vector<game::Heard> heard;

    Stage() {
        book.version = 1;
        book.player_jumped = {.sound = "sounds/jump.wav", .gain = 0.5f, .range = 20.f, .pitch_spread = 0.1f};
        book.match_started = {.sound = "sounds/start.wav", .gain = 0.8f};
        world.begin_tick({});
    }

    Entity at(std::string name, Vec3 position) {
        const Entity entity = world.create(std::move(name));
        world.registry.emplace<Transform>(entity, Transform{.position = position});
        return entity;
    }

    const std::vector<game::Heard>& listen() {
        game::hear(world, book, ears, heard);
        return heard;
    }
};

struct Match {
    JobSystem jobs{0};
    Assets assets{std::filesystem::path(NEAR_SOURCE_DIR) / "assets"};
    World world{game::make_schema()};

    Match() {
        physics::initialize();
        physics::attach(world, jobs);
        world.assets = &assets;
        const Result<std::string> scene =
            read_text(std::filesystem::path(NEAR_SOURCE_DIR) / "assets/scenes/arena.json");
        REQUIRE(scene);
        REQUIRE(load_scene_text(world, *scene, "arena.json"));
    }
};

} // namespace

TEST_CASE("sounds: with four players, what happens is heard once, by the closest") {
    Stage stage;
    for (uint8_t slot = 0; slot < 4; ++slot) {
        stage.ears.push_back({.position = {static_cast<float>(slot) * 4.f, 0.f, 0.f}, .slot = slot});
    }
    emit(stage.world, game::PlayerJumped{stage.at("jumper", {9.f, 0.f, 0.f})});
    const std::vector<game::Heard>& heard = stage.listen();
    REQUIRE(heard.size() == 1);
    CHECK(heard[0].event == "player_jumped");
    CHECK(heard[0].slot == 2); // at 8
    CHECK(heard[0].gain == doctest::Approx(0.5f * 0.95f * 0.95f));
    CHECK(heard[0].pan > 0.5f);
    CHECK(heard[0].pitch >= 0.9f);
    CHECK(heard[0].pitch <= 1.1f);
}

TEST_CASE("sounds: the side follows where the player looks, and distance makes them silent") {
    Stage stage;
    emit(stage.world, game::PlayerJumped{stage.at("jumper", {10.f, 0.f, 0.f})});
    stage.ears = {{}};
    CHECK(stage.listen().at(0).pan > 0.8f);
    CHECK(stage.heard[0].gain == doctest::Approx(0.125f));
    stage.ears = {{.right = -kRight}}; // turned around
    CHECK(stage.listen().at(0).pan < -0.8f);
    stage.ears = {{.right = Vec3(0.f, 0.f, 1.f)}}; // looks at it
    CHECK(stage.listen().at(0).pan == doctest::Approx(0.f));
    stage.ears = {{.position = {10.f, 0.f, 0.1f}}}; // the player itself
    CHECK(std::abs(stage.listen().at(0).pan) < 0.1f);
    stage.ears = {{.position = {-10.5f, 0.f, 0.f}}};
    CHECK(stage.listen().empty());
    stage.book.player_jumped.range = 0.f; // the same everywhere
    CHECK(stage.listen().at(0).gain == 0.5f);
    stage.book.player_jumped.sound.clear();
    CHECK(stage.listen().empty());
}

TEST_CASE("sounds: a match counts down, begins, and gives everything it has a sound for") {
    Match match;
    const Result<std::string> text =
        read_text(std::filesystem::path(NEAR_SOURCE_DIR) / "assets" / game::kSoundsPath);
    REQUIRE(text);
    const Result<game::SoundBook> book =
        game::read_sound_book(std::filesystem::path(NEAR_SOURCE_DIR) / "assets", *text, game::kSoundsPath);
    REQUIRE_MESSAGE(book, (book ? "" : book.error().to_string()));
    std::vector<uint64_t> counted;
    uint64_t started = 0;
    std::vector<std::string> music;
    size_t pushes = 0;
    size_t pushes_heard = 0;
    std::vector<game::Heard> heard;
    std::vector<game::Ear> ears;
    std::vector<game::PlayerLook> looks;
    game::Bots bots;
    for (int i = 0; i < 3000; ++i) {
        std::vector<SlotCommand> commands;
        looks.clear();
        for (uint8_t slot = 0; slot < 4; ++slot) {
            commands.push_back({slot, bots.command(match.world, slot, slot == 0)});
            looks.push_back({.slot = slot, .yaw = yaw_of(commands.back().command)});
        }
        game::tick(match.world, commands);
        game::player_ears(match.world, looks, ears);
        game::hear(match.world, *book, ears, heard);
        pushes += events<game::PlayerPushed>(match.world).size();
        if (const std::string& now = game::music_of(match.world, *book).music;
            music.empty() || music.back() != now) {
            music.push_back(now);
        }
        for (const game::Heard& one : heard) {
            pushes_heard += one.event == "player_pushed" ? 1 : 0;
            if (one.event == "countdown") {
                counted.push_back(match.world.tick);
            } else if (one.event == "match_started") {
                started = match.world.tick;
            }
        }
    }
    REQUIRE(counted.size() == 3); // 3, 2, 1
    CHECK(counted[1] - counted[0] == 60);
    CHECK(counted[2] - counted[1] == 60);
    CHECK(started == counted[2] + 60);
    CHECK(music == std::vector<std::string>{"music/waiting.wav", "music/match.wav"});
    CHECK(pushes > 0);
    CHECK(pushes_heard == pushes); // each of them once
}

TEST_CASE("sounds: the file is checked, and errors say what is wrong") {
    const TempDir temp;
    const std::filesystem::path assets = temp / "assets";
    REQUIRE(write_text_atomic(assets / "sounds/jump.wav", "x"));
    const auto read = [&](std::string_view text) {
        return game::read_sound_book(assets, text, "sounds.json");
    };
    CHECK(read(R"({"version": 1, "player_jumped": {"sound": "sounds/jump.wav", "gain": 0.5}})"));
    const auto fails = [&](std::string_view text, std::string_view with) {
        const Result<game::SoundBook> book = read(text);
        REQUIRE_FALSE(book);
        CHECK_MESSAGE(book.error().to_string().contains(with), book.error().to_string());
    };
    fails(R"({"version": 1, "player_flew": {"sound": "sounds/jump.wav"}})", "player_flew");
    fails(R"({"version": 1, "player_fell": {"sound": "sounds/fall.wav"}})", "'sounds/fall.wav' not found");
    fails(R"({"version": 1, "player_fell": {"sound": "models/fall.glb"}})", ".wav in sounds/");
    fails(R"({"version": 1, "player_fell": {"gain": 9}})", "gain goes from 0 to 4");
    fails(R"({"version": 1, "player_fell": {"range": -1}})", "range goes from 0");
    fails(R"({"version": 1, "music_match": {"music": "sounds/jump.wav"}})", ".wav in music/");
    fails(R"({"version": 1, "music_match": {"music": "music/no.wav"}})", "'music/no.wav' not found");
    fails(R"({"player_fell": {}})", "version is 0");
}

TEST_CASE("sounds: the player loads them all, plays them, and reads a changed one again") {
    const game::Folders folders = asset_folders();
    audio::Music music(folders.cooked);
    audio::Sounds sounds(&music);
    Result<game::SoundPlayer> player = game::SoundPlayer::load(sounds, music, folders);
    REQUIRE_MESSAGE(player, (player ? "" : player.error().to_string()));
    const game::SoundBook& book = player->book();
    const std::vector<game::Heard> heard{{.event = "countdown", .cue = &book.countdown, .gain = 0.5f},
                                         {.event = "crown_taken", .cue = &book.crown_taken, .gain = 0.5f}};
    player->play(heard);
    std::vector<float> out(1600);
    sounds.render(out);
    CHECK(sounds.playing() == 2);
    CHECK(std::ranges::any_of(out, [](float sample) { return std::abs(sample) > 0.05f; }));

    CHECK(player->reload(book.countdown.sound).value_or(false));
    sounds.render(out);
    CHECK(sounds.playing() == 1); // the old one stopped
    CHECK(player->reload(game::kSoundsPath).value_or(false));
    CHECK_FALSE(player->reload("sounds/unknown.wav").value_or(true));

    // With no other sound, the music is what is left.
    player->play(book.music_match);
    music.fill();
    std::vector<float> longer(9600);
    sounds.render(longer);
    sounds.render(longer);
    CHECK(std::ranges::any_of(longer, [](float sample) { return std::abs(sample) > 0.01f; }));
    CHECK(player->reload(book.music_match.music).value_or(false));
}
