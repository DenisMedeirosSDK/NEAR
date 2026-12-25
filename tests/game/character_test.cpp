#include "core/jobs.h"
#include "game/present/camera.h"
#include "game/sim/buttons.h"
#include "game/sim/components.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "physics/physics.h"
#include "sim/assets.h"
#include "sim/scene.h"
#include "sim/world.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <format>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

using namespace nr;

namespace {

// The floor's top is at 0, so someone 1.8 m tall stands at 0.9. Walking forward goes to -Z.
constexpr float kStanding = 0.9f;

constexpr std::string_view kBlock =
    R"("{}": {{"transform": {{"position": {}, "rotation": {}}}, "rigid_body": {{"motion": "static"}},
       "collider": {{"half_extents": {}}}}},)";

std::string block(std::string_view name, std::string_view position, std::string_view half_extents,
                  std::string_view rotation = "[0, 0, 0, 1]") {
    return std::vformat(kBlock, std::make_format_args(name, position, rotation, half_extents));
}

struct Course {
    JobSystem jobs;
    World world{game::make_schema()};
    Assets assets{std::filesystem::path(NEAR_SOURCE_DIR) / "assets"};

    // `extra` are entities, each followed by a comma.
    explicit Course(const std::string& extra = "", uint32_t workers = 1)
        : jobs(workers) {
        physics::initialize();
        physics::attach(world, jobs);
        world.assets = &assets;
        const std::string scene = R"({"version": 1, "entities": {)" +
                                  block("floor", "[0, -0.5, 0]", "[30, 0.5, 30]") + extra +
                                  R"("player": {"prefab": "prefabs/player.json",
                                                "transform": {"position": [0, 0.9, 0]}}}})";
        const Result<void> loaded = load_scene_text(world, scene, "course.json");
        REQUIRE_MESSAGE(loaded, (loaded ? "" : loaded.error().to_string()));
        run(30, {});
    }

    void run(int ticks, const PlayerInput& input) {
        const std::vector<SlotCommand> commands{{0, quantize(input)}};
        for (int i = 0; i < ticks; ++i) {
            game::tick(world, commands);
        }
    }

    const Vec3& at(std::string_view name = "player") {
        return world.registry.get<Transform>(world.find(name)).position;
    }

    const physics::Character& character() {
        return world.registry.get<physics::Character>(world.find("player"));
    }
};

const PlayerInput kWalk{.move = {0.f, 1.f}};

} // namespace

TEST_CASE("character: stands, walks, runs and stops") {
    Course course;
    CHECK(course.character().on_ground);
    CHECK(course.at().y == doctest::Approx(kStanding).epsilon(0.01));

    course.run(60, kWalk);
    CHECK(course.at().z == doctest::Approx(-4.f).epsilon(0.05)); // 4 m/s for 1 s, less the start
    CHECK(course.at().x == doctest::Approx(0.f));
    course.run(30, {});
    const Vec3 stopped = course.at();
    course.run(30, {});
    CHECK(course.at() == stopped);

    course.run(60, {.move = {0.f, 1.f}, .buttons = game::kRun});
    CHECK(stopped.z - course.at().z == doctest::Approx(7.f).epsilon(0.08));
    course.run(30, {});

    // To the left of the camera: forward follows the yaw. A diagonal is not faster.
    const Vec3 before = course.at();
    course.run(60, {.move = {1.f, 1.f}, .yaw = kPi / 2.f});
    const Vec3 moved = course.at() - before;
    CHECK(moved.x < -2.f);
    CHECK(moved.z < -2.f);
    CHECK(glm::length(moved) == doctest::Approx(4.f).epsilon(0.05));
}

TEST_CASE("character: jumps once per press, and lands") {
    Course course;
    const PlayerInput jump{.buttons = game::kJump};
    float highest = 0.f;
    int air = 0;
    for (int i = 0; i < 120; ++i) {
        course.run(1, jump); // held down
        highest = std::max(highest, course.at().y);
        air += course.character().on_ground ? 0 : 1;
    }
    CHECK(highest - kStanding == doctest::Approx(1.25f).epsilon(0.05)); // v^2 / 2g with 5 m/s
    CHECK(air == doctest::Approx(61).epsilon(0.05));                    // 2v / g, in ticks: only one jump
    CHECK(course.character().on_ground);
    CHECK(course.at().y == doctest::Approx(kStanding).epsilon(0.01));
}

TEST_CASE("character: a ceiling ends the jump") {
    Course course(block("ceiling", "[0, 2.6, 0]", "[2, 0.5, 2]")); // its bottom is at 2.1
    course.run(1, {.buttons = game::kJump});
    float highest = 0.f;
    int air = 0;
    for (int i = 0; i < 60; ++i) {
        course.run(1, {});
        highest = std::max(highest, course.at().y);
        air += course.character().on_ground ? 0 : 1;
    }
    CHECK(highest < kStanding + 0.31f);
    CHECK(air < 25); // it does not hang there
}

TEST_CASE("character: climbs a step and not a wall") {
    SUBCASE("a step of 30 cm, up and down") {
        Course course(block("step", "[0, 0, -3]", "[2, 0.3, 1]")); // from z -2 to -4, top at 0.3
        course.run(45, kWalk);
        CHECK(course.at().z < -2.3f);
        CHECK(course.at().y == doctest::Approx(kStanding + 0.3f).epsilon(0.01));
        course.run(60, kWalk);
        CHECK(course.at().z < -5.f);
        CHECK(course.at().y == doctest::Approx(kStanding).epsilon(0.01));
        CHECK(course.character().on_ground);
    }
    SUBCASE("a wall, walking and running, straight and at an angle") {
        Course course(block("wall", "[0, 1, -3]", "[10, 1, 0.1]")); // its face is at z -2.9
        const uint32_t buttons = 0;
        course.run(120, {.move = {0.f, 1.f}, .buttons = buttons});
        CHECK(course.at().z > -2.9f + 0.3f);
        CHECK(course.at().z < -2.5f);
        course.run(60, {.move = {0.f, 1.f}, .yaw = 0.7f, .buttons = game::kRun});
        CHECK(course.at().z > -2.9f + 0.29f);
        CHECK(course.at().x < -2.f); // slides along it
        course.run(60, {.move = {0.f, 1.f}, .buttons = game::kRun | game::kJump});
        CHECK(course.at().z > -2.9f + 0.29f);
    }
}

TEST_CASE("character: stands still on a ramp and walks up it, but not up a steep one") {
    // Turned around X: they rise towards -Z.
    SUBCASE("20 degrees") {
        Course course(block("ramp", "[0, 0, -6]", "[2, 0.1, 5]", "[0.17365, 0, 0, 0.98481]"));
        course.run(150, kWalk);
        CHECK(course.at().y > kStanding + 1.f);
        CHECK(course.character().on_ground);
        course.run(20, {});
        const Vec3 stopped = course.at();
        course.run(60, {});
        CHECK(glm::length(course.at() - stopped) < 0.001f);
    }
    SUBCASE("60 degrees") {
        Course course(block("ramp", "[0, 0, -4]", "[2, 0.1, 5]", "[0.5, 0, 0, 0.86603]"));
        course.run(240, kWalk);
        CHECK(course.at().y < kStanding + 0.5f);
    }
}

TEST_CASE("character: pushes crates, and is stopped by another character") {
    const std::string other = R"("other": {"transform": {"position": [0, 0.9, -5]}, "character": {}},)";
    SUBCASE("a crate, which shoves whoever is behind it") {
        Course course(R"("crate": {"prefab": "prefabs/crate.json",
                                   "transform": {"position": [0, 0.5, -2]}},)" +
                      other);
        course.run(180, kWalk);
        CHECK(course.at("crate").z < -5.f);
        CHECK(course.at("other").z < course.at("crate").z - 0.7f);
        CHECK(course.at("other").y == doctest::Approx(kStanding).epsilon(0.01));
    }
    SUBCASE("nothing in between") {
        Course course(other);
        course.run(120, kWalk);
        CHECK(course.at().z > -5.f + 0.6f);
        CHECK(course.at().z < -5.f + 0.7f);
        CHECK(course.at("other").z == -5.f);
    }
}

TEST_CASE("character: falls off the edge, and is gone with its body") {
    Course course;
    const uint32_t bodies = physics::body_count(course.world);
    course.world.registry.get<Transform>(course.world.find("player")).position = {0.f, 0.9f,
                                                                                  -29.f}; // put there
    course.run(90, kWalk);
    CHECK(course.at().y < 0.f);
    CHECK_FALSE(course.character().on_ground);
    CHECK(course.character().velocity.y < -3.f);
    course.world.destroy_later(course.world.find("player"));
    course.run(2, {});
    CHECK(physics::body_count(course.world) == bodies - 1);
}

TEST_CASE("character: a restored snapshot continues exactly like the original") {
    const std::string props = R"("crate": {"prefab": "prefabs/crate.json",
                                           "transform": {"position": [0.2, 0.5, -2]}},
                                 "other": {"transform": {"position": [2, 0.9, 1]}, "character": {},
                                           "player_controlled": {"slot": 1}},)" +
                              block("ramp", "[0, 0, -9]", "[4, 0.1, 5]", "[0.17365, 0, 0, 0.98481]");
    const auto play = [](Course& course, uint64_t until) {
        while (course.world.tick < until) {
            const std::vector<SlotCommand> commands{{0, quantize({.move = {0.1f, 1.f}})},
                                                    {1, scripted_command(1, course.world.tick + 1)}};
            game::tick(course.world, commands);
        }
    };
    const auto state = [](const Course& course) {
        Snapshot snapshot;
        course.world.save(snapshot);
        return snapshot.bytes;
    };
    Course original(props);
    for (const uint64_t at : {31u, 75u, 160u}) {
        play(original, at);
        const std::vector<std::byte> saved = state(original);
        play(original, at + 200);
        Course copy("", 3);
        REQUIRE(copy.world.restore(saved));
        CHECK(state(copy) == saved);
        play(copy, at + 200);
        CHECK(state(copy) == state(original));
        REQUIRE(original.world.restore(saved));
    }
}

TEST_CASE("character: a player appears when somebody starts to play in a slot") {
    Course course(R"("start_1": {"transform": {"position": [3, 0.9, 0]},
                                 "player_start": {"slot": 1, "prefab": "prefabs/player.json",
                                                  "color": [1, 0, 0]}},
                     "start_2": {"transform": {"position": [6, 0.9, 0]},
                                 "player_start": {"slot": 2, "prefab": "prefabs/player.json"}},)");
    CHECK(course.world.find("player_1") == kNoEntity);
    const std::vector<SlotCommand> both{{0, {}}, {1, {}}};
    game::tick(course.world, both);
    const Entity player = course.world.find("player_1");
    REQUIRE(player != kNoEntity);
    CHECK(course.at("player_1").x == 3.f);
    CHECK(course.world.registry.get<game::PlayerControlled>(player).slot == 1);
    CHECK(course.world.registry.get<Visual>(player).color == Vec3(1.f, 0.f, 0.f));
    CHECK(course.world.registry.get<Visual>(player).model.path == "models/player.glb"); // from the prefab
    for (int i = 0; i < 10; ++i) {
        game::tick(course.world, both);
    }
    CHECK(course.world.registry.view<game::PlayerControlled>().size() == 2); // once, and not slot 2
}

TEST_CASE("camera: comes closer instead of going through a wall") {
    Course course(block("wall", "[0, 2, 2]", "[5, 2, 0.1]")); // behind the player, from z 1.9
    const render::Camera camera = game::third_person(course.world, course.at(), 0.f, 0.f);
    CHECK(camera.position.z == doctest::Approx(1.7f).epsilon(0.01)); // 20 cm before it
    const render::Camera free = game::third_person(course.world, course.at(), kPi, 0.f);
    CHECK(free.position.z == doctest::Approx(-5.f).epsilon(0.01));
    // Looking up lowers the camera, and the floor stops it.
    CHECK(game::third_person(course.world, course.at(), kPi, 1.2f).position.y > 0.15f);
}

TEST_CASE("character: mistakes in the file are explained") {
    const auto error = [](std::string_view components) {
        World world(game::make_schema());
        const Result<void> loaded = load_scene_text(
            world, std::format(R"({{"version": 1, "entities": {{"a": {}}}}})", components), "t.json");
        return loaded ? std::string("loaded") : loaded.error().message;
    };
    CHECK(error(R"({"character": {"height": 0.5}})")
              .contains("height above twice the radius, got 0.3 and 0.5"));
    CHECK(error(R"({"player_controlled": {"slot": 8}})").contains("slot must be 0..7, got 8"));
    CHECK(error(R"({"player_start": {}})").contains("needs a prefab"));
}
