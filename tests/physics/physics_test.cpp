#include "core/jobs.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "physics/physics.h"
#include "sim/scene.h"
#include "sim/world.h"

#include <doctest/doctest.h>

#include <cmath>
#include <ostream> // doctest prints std::string_view with operator<<
#include <string>
#include <string_view>

namespace {

constexpr std::string_view kScene = R"({
  "version": 1,
  "entities": {
    "floor": {
      "transform": {"position": [0, 0, 0]},
      "collider": {"half_extents": [20, 0.5, 20]},
      "rigid_body": {"motion": "static"}
    },
    "crate": {
      "transform": {"position": [0.3, 4, -0.2]},
      "collider": {},
      "rigid_body": {}
    },
    "ball": {
      "transform": {"position": [3, 2, 0]},
      "collider": {"shape": "sphere", "radius": 0.25},
      "rigid_body": {"restitution": 0.5}
    }
  }
})";

struct Run {
    nr::JobSystem jobs;
    nr::World world{game::make_schema()};
    std::string events;

    explicit Run(uint32_t workers)
        : jobs(workers) {
        nr::physics::initialize();
        nr::physics::attach(world, jobs);
        REQUIRE(nr::load_scene_text(world, kScene, "test.json"));
    }

    void ticks(int count) {
        for (int i = 0; i < count; ++i) {
            game::tick(world);
            events += nr::write_events(world);
        }
    }

    const nr::Transform& transform(std::string_view name) {
        return world.registry.get<nr::Transform>(world.find(name));
    }
};

} // namespace

TEST_CASE("physics: a box falls and rests on the floor") {
    Run run(2);
    run.ticks(30);
    CHECK(run.transform("crate").position.y < 4.f);
    run.ticks(270); // 5 s in all
    const nr::Transform& crate = run.transform("crate");
    // Floor top at 0.5 and the crate half a meter tall, less Jolt's penetration slop of 2 cm.
    CHECK(crate.position.y == doctest::Approx(0.98).epsilon(0.002));
    CHECK(crate.position.x == doctest::Approx(0.3).epsilon(0.01));
    CHECK(run.transform("floor").position.y == 0.f);
    CHECK(nr::physics::body_count(run.world) == 3);

    CHECK(run.events.contains(R"("type":"collision_began","data":{"a":"floor","b":"crate"}})"));
    CHECK(run.events.contains(R"("type":"collision_began","data":{"a":"floor","b":"ball"}})"));
    // Bodies at rest fall asleep, and Jolt reports their contacts as removed: still touching for the game.
    CHECK_FALSE(run.events.contains(R"("type":"collision_ended","data":{"a":"floor","b":"crate"}})"));
}

TEST_CASE("physics: destroyed entities lose their body and end their contacts") {
    Run run(2);
    run.ticks(120);
    run.world.destroy_later(run.world.find("crate"));
    run.world.flush();
    run.events.clear();
    run.ticks(1);
    CHECK(nr::physics::body_count(run.world) == 2);
    run.ticks(1);
    CHECK(run.events.contains(R"("type":"collision_ended","data":{"a":"floor","b":"crate"}})"));
}

TEST_CASE("physics: the same result with any number of threads") {
    Run single(0);
    Run many(5);
    single.ticks(240);
    many.ticks(240);
    CHECK(nr::json::write(nr::dump_world(single.world)) == nr::json::write(nr::dump_world(many.world)));
    CHECK(single.events == many.events);
}

TEST_CASE("physics: colliders and bodies are checked on load") {
    nr::World world(game::make_schema());
    auto bad = nr::load_scene_text(
        world, R"({"version": 1, "entities": {"a": {"collider": {"shape": "sphere", "radius": 0}}}})",
        "t.json");
    REQUIRE_FALSE(bad);
    CHECK(bad.error().message == "t.json:1:47: invalid Collider: a sphere needs radius above 0, got 0");
}
