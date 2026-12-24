#include "game/sim/events.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "sim/scene.h"
#include "sim/world.h"

#include <doctest/doctest.h>

#include <ostream> // doctest prints std::string_view with operator<<
#include <string>
#include <string_view>

namespace test_events {

struct Target {
    nr::Entity entity = nr::kNoEntity;
};
NR_REFLECT(Target, entity)

} // namespace test_events

namespace {

constexpr std::string_view kScene = R"({
  "version": 1,
  "entities": {
    "fountain": {"transform": {"position": [0, 1, 0]}, "spawner": {"interval": 4, "speed": 2, "lifetime": 9}}
  }
})";

// Every event line of every tick.
std::string run_events(nr::World& world, int ticks) {
    REQUIRE(nr::load_scene_text(world, kScene, "test.json"));
    std::string lines;
    for (int i = 0; i < ticks; ++i) {
        game::tick(world, {});
        lines += nr::write_events(world);
    }
    return lines;
}

} // namespace

TEST_CASE("events: same order and content in every run") {
    nr::World a(game::make_schema());
    nr::World b(game::make_schema());
    const std::string first = run_events(a, 300);
    CHECK(first == run_events(b, 300));
    CHECK(first.contains(R"({"tick":4,"seq":0,"type":"spawned","data":{"spawner":"fountain"}})"));
    // Names survive the destruction at the end of the tick: mover_0 lived ticks 5 to 13.
    CHECK(first.contains(R"({"tick":13,"seq":0,"type":"expired","data":{"entity":"mover_0"}})"));
}

TEST_CASE("events: queues hold one tick, in emission order") {
    nr::World world(game::make_schema());
    run_events(world, 241); // one went out of 60: every 4 ticks, for 9
    CHECK(nr::events<game::Expired>(world).size() == 1);
    uint32_t last = 0;
    for (const auto& event : nr::events<game::Expired>(world)) {
        CHECK(event.sequence >= last);
        last = event.sequence;
    }
    world.begin_tick({});
    CHECK(nr::events<game::Expired>(world).empty());
    CHECK(nr::write_events(world).empty());
}

TEST_CASE("scene: entity references are names, resolved after every entity exists") {
    nr::Schema schema;
    schema.components.add<nr::Transform>();
    schema.components.add<test_events::Target>();
    nr::World world(std::move(schema));
    REQUIRE(nr::load_scene_text(world, R"({
      "version": 1,
      "entities": {
        "turret": {"target": {"entity": "crate"}},
        "crate": {"transform": {}},
        "idle": {"target": {"entity": null}}
      }
    })",
                                "refs.json"));
    CHECK(world.registry.get<test_events::Target>(world.find("turret")).entity == world.find("crate"));
    CHECK(world.registry.get<test_events::Target>(world.find("idle")).entity == nr::kNoEntity);
    const std::string dump = nr::json::write(nr::dump_world(world));
    CHECK(dump.contains(R"("entity": "crate")"));

    nr::Schema again;
    again.components.add<test_events::Target>();
    nr::World broken(std::move(again));
    auto missing = nr::load_scene_text(
        broken, R"({"version": 1, "entities": {"turret": {"target": {"entity": "crat"}}}})", "refs.json");
    REQUIRE_FALSE(missing);
    CHECK(missing.error().message == "refs.json:1:61: no entity named 'crat'");
}
