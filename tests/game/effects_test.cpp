// What the particles of the game do, from what happens in the simulation to the numbers given to the
// renderer.

#include "core/file.h"
#include "core/jobs.h"
#include "game/present/effects.h"
#include "game/present/extract.h"
#include "game/sim/bot.h"
#include "game/sim/events.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "physics/physics.h"
#include "sim/assets.h"
#include "sim/scene.h"
#include "sim/world.h"
#include "support/temp_dir.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

using namespace nr;

namespace {

template <class T>
T must(Result<T> result) {
    REQUIRE_MESSAGE(result, (result ? "" : result.error().to_string()));
    return *std::move(result);
}

void must(const Result<void>& result) {
    REQUIRE_MESSAGE(result, (result ? "" : result.error().to_string()));
}

std::string error(std::string_view text) {
    const Result<assets::Effect> effect = assets::read_effect(text, "test.json");
    return effect ? std::string("no error") : effect.error().to_string();
}

// A World where the test says what happens and where, and a folder with the effects that it writes.
struct Stage {
    TempDir folder;
    World world{game::make_schema()};
    game::Effects effects{folder / "assets"};
    std::vector<render::Particle> particles;

    explicit Stage(std::string_view jump, std::string_view smoke = R"({"rate": 60, "life": 0.5})") {
        std::filesystem::create_directories(folder / "assets" / "effects");
        std::filesystem::create_directories(folder / "assets" / "config");
        write("effects/jump.json", jump);
        write("effects/smoke.json", smoke);
        must(write_text_atomic(folder / "assets" / "config/effects.json",
                               R"({"version": 1, "player_jumped": "effects/jump.json"})"));
        watch();
    }

    void write(std::string_view path, std::string_view emitter) const {
        must(write_text_atomic(folder / "assets" / path,
                               R"({"version": 1, "emitters": [)" + std::string(emitter) + "]}"));
    }

    Entity at(std::string name, Vec3 position) {
        const Entity entity = world.create(std::move(name));
        world.registry.emplace<Transform>(entity, Transform{.position = position});
        return entity;
    }

    void watch() { must(effects.update(world)); }

    void tick(int count = 1) {
        for (int i = 0; i < count; ++i) {
            world.begin_tick({});
            watch();
        }
    }

    const std::vector<render::Particle>& seen(float alpha = 1.f) {
        effects.extract(alpha, particles);
        return particles;
    }
};

} // namespace

TEST_CASE("effects: what happened starts its particles, where it was, and they fly as thrown") {
    Stage stage(R"({"count": 40, "offset": [0, 1, 0], "speed": 3, "gravity": 10, "life": 0.5})");
    const Entity jumper = stage.at("jumper", {5.f, 0.f, 0.f});
    stage.world.begin_tick({});
    emit(stage.world, game::PlayerJumped{jumper});
    stage.watch();
    REQUIRE(stage.seen().size() == 40);
    for (const render::Particle& particle : stage.particles) {
        CHECK(glm::distance(particle.position, Vec3(5.f, 1.f, 0.f)) < 1e-4f);
    }
    CHECK(stage.seen(0.5f).empty()); // not before it happened
    stage.tick(15);
    REQUIRE(stage.seen().size() == 40);
    Vec3 middle(0.f);
    for (const render::Particle& particle : stage.particles) {
        // Without the fall, all are on a ball around where they began.
        const Vec3 thrown = particle.position + Vec3(0.f, 0.5f * 10.f * 0.25f * 0.25f, 0.f);
        CHECK(glm::distance(thrown, Vec3(5.f, 1.f, 0.f)) == doctest::Approx(0.75f).epsilon(0.001));
        middle += (thrown - Vec3(5.f, 1.f, 0.f)) / 40.f;
    }
    CHECK(glm::length(middle) < 0.3f); // to every side
    stage.tick(16);
    CHECK(stage.seen().empty());
    stage.tick(10);
    CHECK(stage.seen().empty()); // the event is of one tick only
}

TEST_CASE("effects: the air holds the particles, and the formula agrees with small steps") {
    Stage stage(R"({"count": 1, "speed": 8, "gravity": 6, "drag": 2.5, "life": 2, "direction": [1, 1, 0],
                    "angle_deg": 0, "stretch": 1})");
    stage.world.begin_tick({});
    emit(stage.world, game::PlayerJumped{stage.at("jumper", Vec3(0.f))});
    stage.watch();
    Vec3 position(0.f);
    Vec3 velocity = glm::normalize(Vec3(1.f, 1.f, 0.f)) * 8.f;
    constexpr int kSteps = 100; // in a tick
    for (int tick = 1; tick <= 60; ++tick) {
        stage.tick();
        for (int i = 0; i < kSteps; ++i) {
            velocity += (Vec3(0.f, -6.f, 0.f) - velocity * 2.5f) * (kTickSeconds / kSteps);
            position += velocity * (kTickSeconds / kSteps);
        }
        REQUIRE(stage.seen().size() == 1);
        CHECK(glm::distance(stage.particles[0].position, position) < 0.005f);
        CHECK(glm::distance(stage.particles[0].stretch, velocity) < 0.02f);
    }
}

TEST_CASE("effects: an entity with an emitter has one while it lives, spread along its way") {
    Stage stage(R"({"count": 1})");
    const Entity torch = stage.at("torch", {0.f, 0.f, 0.f});
    stage.world.registry.emplace<Emitter>(torch, Emitter{.effect = {"effects/smoke.json"}});
    stage.tick(60);
    // 60 per second that live half a second.
    CHECK(stage.seen().size() >= 29);
    CHECK(stage.particles.size() <= 31);
    // Twelve per tick, from where it was to where it is.
    stage.write("effects/smoke.json", R"({"rate": 720, "life": 0.5})");
    CHECK(must(stage.effects.reload("effects/smoke.json")));
    CHECK(stage.seen().empty());
    stage.world.registry.get<Transform>(torch).position.x = 1.2f;
    stage.tick();
    REQUIRE(stage.seen().size() >= 11);
    std::ranges::sort(stage.particles, {}, [](const render::Particle& p) { return p.position.x; });
    for (size_t i = 1; i < stage.particles.size(); ++i) {
        CHECK(stage.particles[i].position.x - stage.particles[i - 1].position.x ==
              doctest::Approx(0.1f).epsilon(0.01));
    }
    stage.world.registry.remove<Emitter>(torch);
    stage.tick(40);
    CHECK(stage.seen().empty());
}

TEST_CASE("effects: after something happened, a rate goes on for its seconds and follows who made it") {
    Stage stage(R"({"rate": 60, "seconds": 0.5, "life": 10, "entity_color": true})");
    const Entity winner = stage.at("winner", {0.f, 0.f, 0.f});
    stage.world.registry.emplace<Visual>(winner, Visual{.color = {1.f, 0.f, 0.f}});
    stage.world.begin_tick({});
    emit(stage.world, game::PlayerJumped{winner});
    stage.watch();
    stage.tick(15);
    stage.world.registry.get<Transform>(winner).position.y = 7.f;
    stage.tick(100);
    CHECK(stage.seen().size() >= 29);
    CHECK(stage.particles.size() <= 31);
    CHECK(stage.particles.back().position.y == 7.f);
    CHECK(stage.particles.back().color == Vec3(1.f, 0.f, 0.f));
}

TEST_CASE("effects: they fade in and out, and grow") {
    Stage stage(R"({"count": 1, "life": 1, "size": 0.2, "grow": 3, "opacity": 0.8, "fade_in": 0.25,
                    "fade_out": 0.5})");
    stage.world.begin_tick({});
    emit(stage.world, game::PlayerJumped{stage.at("jumper", Vec3(0.f))});
    stage.watch();
    CHECK(stage.seen()[0].opacity == doctest::Approx(0.f));
    CHECK(stage.particles[0].size == doctest::Approx(0.2f));
    stage.tick(30);
    CHECK(stage.seen()[0].opacity == doctest::Approx(0.8f));
    CHECK(stage.particles[0].size == doctest::Approx(0.4f));
    stage.tick(15);
    CHECK(stage.seen()[0].opacity == doctest::Approx(0.4f));
}

TEST_CASE("effects: a file with a mistake keeps the one before, and restarting clears the air") {
    Stage stage(R"({"count": 5, "life": 5})");
    const Entity jumper = stage.at("jumper", Vec3(0.f));
    stage.world.begin_tick({});
    emit(stage.world, game::PlayerJumped{jumper});
    stage.watch();
    stage.write("effects/jump.json", R"({"count": 5, "life": -1})");
    const Result<bool> wrong = stage.effects.reload("effects/jump.json");
    REQUIRE(!wrong);
    CHECK(wrong.error().to_string().find("life goes from") != std::string::npos);
    CHECK(stage.seen().size() == 5);
    CHECK(!must(stage.effects.reload("effects/other.json")));
    stage.effects.restart();
    CHECK(stage.seen().empty());
    stage.watch(); // of the same World, which it now sees for the first time
    CHECK(stage.seen().empty());
}

TEST_CASE("effects: mistakes in a file are named") {
    CHECK(error(R"({"version": 1, "emitters": [{"count": 3}]})") == "no error");
    CHECK(error(R"({"version": 1, "emitters": [{}]})").find("needs a count") != std::string::npos);
    CHECK(error(R"({"version": 1})").find("from 1 to 4 emitters, got 0") != std::string::npos);
    CHECK(
        error(R"({"version": 1, "emitters": [{"count": 3, "colour": 1}]})").find("unknown field 'colour'") !=
        std::string::npos);
    CHECK(error(R"({"version": 1, "emitters": [{"count": 3, "shape": "star"}]})")
              .find("accepted: soft, disc, paper") != std::string::npos);
    // The same in canonical form, without what is as usual.
    const std::string text = must(assets::format_effect(
        R"({"emitters": [{"life": 1.0, "count": 3, "colors": [[1, 0, 0]]}], "version": 1})", "test.json"));
    CHECK(text.find("life") == std::string::npos);
    CHECK(must(assets::format_effect(text, "test.json")) == text);
}

TEST_CASE("effects: a match is the same with and without them, and gives every kind") {
    const std::filesystem::path root = std::filesystem::path(NEAR_SOURCE_DIR) / "assets";
    std::array<uint64_t, 2> hashes{};
    for (const bool watched : {true, false}) {
        JobSystem jobs(0);
        physics::initialize();
        World world(game::make_schema());
        physics::attach(world, jobs);
        Assets assets(root);
        world.assets = &assets;
        must(load_scene_text(world, must(read_text(root / "scenes/arena.json")), "arena.json"));
        game::Effects effects(root);
        std::vector<render::Particle> particles;
        size_t most = 0;
        game::Bots bots;
        for (int i = 0; i < 1500; ++i) {
            std::vector<SlotCommand> commands;
            commands.reserve(4);
            for (uint8_t slot = 0; slot < 4; ++slot) {
                commands.push_back({slot, bots.command(world, slot, slot == 0)});
            }
            game::tick(world, commands);
            if (watched) {
                must(effects.update(world));
                effects.extract(0.5f, particles);
                most = std::max(most, particles.size());
            }
        }
        if (watched) {
            CHECK(most > 40); // more than the glitter of the crown
            CHECK(most < 2000);
        }
        Snapshot snapshot;
        world.save(snapshot);
        hashes[watched ? 0 : 1] = hash_snapshot(snapshot);
    }
    CHECK(hashes[0] == hashes[1]);
}
