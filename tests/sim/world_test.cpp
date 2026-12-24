#include "data/json.h"
#include "game/sim/components.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "sim/rng.h"
#include "sim/scene.h"
#include "sim/world.h"

#include <doctest/doctest.h>

#include <cstdint>
#include <ostream> // doctest prints std::string_view with operator<<
#include <string>

namespace {

constexpr std::string_view kScene = R"({
  "version": 1,
  "entities": {
    "fountain": {
      "transform": {"position": [0, 1, 0]},
      "spawner": {"interval": 5, "speed": 3, "lifetime": 20}
    },
    "walker": {
      "transform": {"position": [-5, 0, 2]},
      "mover": {"velocity": [1, 0, 0]}
    }
  }
})";

std::string run_scene(uint64_t ticks, uint64_t seed = 1) {
    nr::World world(game::make_schema(), seed);
    REQUIRE(nr::load_scene_text(world, kScene, "test.json"));
    for (uint64_t i = 0; i < ticks; ++i) {
        game::tick(world);
    }
    return nr::json::write(nr::dump_world(world));
}

} // namespace

TEST_CASE("rng: matches the PCG32 reference sequence") {
    nr::Rng rng(42, 54);
    CHECK(rng.next_u32() == 0xa15c02b7u);
    CHECK(rng.next_u32() == 0x7b47f409u);
    CHECK(rng.next_u32() == 0xba1d3330u);
    CHECK(rng.next_u32() == 0x83d2f293u);
}

TEST_CASE("rng: ranges stay inside their bounds") {
    nr::Rng rng;
    for (int i = 0; i < 1000; ++i) {
        const int32_t value = rng.range(-3, 3);
        CHECK((value >= -3 && value <= 3));
        const float real = rng.range(1.f, 2.f);
        CHECK((real >= 1.f && real < 2.f));
    }
    CHECK(rng.range(7, 7) == 7);
}

TEST_CASE("world: destruction and spawning wait for flush") {
    nr::World world(game::make_schema());
    const nr::Entity crate = world.create("crate");
    CHECK(world.find("crate") == crate);
    CHECK(world.name_of(crate) == std::string_view("crate"));

    world.destroy_later(crate);
    world.destroy_later(crate); // twice in a tick is harmless
    nr::json::Value components = nr::json::Value::object();
    components.add("mover", nr::json::Value::object());
    world.spawn_later("shot", std::move(components));
    CHECK(world.registry.valid(crate));
    CHECK(world.find("shot_0") == nr::kNoEntity);

    world.flush();
    CHECK_FALSE(world.registry.valid(crate));
    CHECK(world.find("crate") == nr::kNoEntity);
    const nr::Entity shot = world.find("shot_0");
    REQUIRE(shot != nr::kNoEntity);
    CHECK(world.registry.all_of<game::Mover>(shot));
    CHECK(world.spawn_count() == 1);
}

TEST_CASE("world: the same scene, seed and ticks give the same state") {
    const std::string first = run_scene(300);
    CHECK(first == run_scene(300));
    CHECK(first != run_scene(300, 2)); // the seed reaches the spawn directions
    CHECK(first != run_scene(301));
}

TEST_CASE("world: movers move at their velocity and expire") {
    nr::World world(game::make_schema());
    REQUIRE(nr::load_scene_text(world, kScene, "test.json"));
    for (int i = 0; i < 60; ++i) {
        game::tick(world);
    }
    CHECK(world.tick == 60);
    const auto& walker = world.registry.get<nr::Transform>(world.find("walker"));
    CHECK(walker.position.x == doctest::Approx(-4.f));
    // Spawns at ticks 5, 10, ... 60, each living 20 ticks: those from ticks 45 to 60 are alive.
    CHECK(world.registry.view<game::Mover>().size() == 1 + 4);
}

TEST_CASE("scene: errors name the file, the line and what is accepted") {
    nr::World world(game::make_schema());
    auto unknown =
        nr::load_scene_text(world, R"({"version": 1, "entities": {"a": {"helth": {}}}})", "s.json");
    REQUIRE_FALSE(unknown);
    CHECK(unknown.error().to_string() == "s.json:1:35: unknown component 'helth'; accepted: transform, "
                                         "mover, lifetime, spawner, player_controlled, player_start, score, "
                                         "match, crown, home, door, floor_button, "
                                         "rigid_body, collider, character, visual, light, viewpoint\n"
                                         "  in entity 'a'");

    nr::World other(game::make_schema());
    auto version = nr::load_scene_text(other, R"({"version": 2, "entities": {}})", "s.json");
    REQUIRE_FALSE(version);
    CHECK(version.error().message == "s.json:1:13: scene needs \"version\": 1");
}
