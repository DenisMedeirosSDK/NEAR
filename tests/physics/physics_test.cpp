#include "core/jobs.h"
#include "core/time.h"
#include "data/serialize.h"
#include "game/sim/components.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "physics/physics.h"
#include "sim/scene.h"
#include "sim/world.h"

#include <doctest/doctest.h>

#include <cmath>
#include <cstddef>
#include <format>
#include <ostream> // doctest prints std::string_view with operator<<
#include <string>
#include <string_view>
#include <thread>
#include <vector>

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

TEST_CASE("physics: debug lines are the colliders where the bodies are") {
    Run run(2);
    std::vector<nr::physics::DebugLine> lines;
    nr::physics::debug_lines(run.world, lines);
    CHECK(lines.empty()); // no body before the first tick
    run.ticks(300);
    nr::physics::debug_lines(run.world, lines);
    CHECK(lines.size() > 2 * 12 * 3); // two boxes and a sphere

    const float crate_y = run.transform("crate").position.y;
    nr::Vec3 low{1e9f};
    nr::Vec3 high{-1e9f};
    size_t floor_lines = 0;
    for (const nr::physics::DebugLine& line : lines) {
        floor_lines += line.kind == nr::physics::DebugKind::Static ? 1 : 0;
        CHECK(line.kind != nr::physics::DebugKind::Awake); // at rest by now
        if (line.kind == nr::physics::DebugKind::Asleep && line.from.x < 2.f) {
            low = glm::min(low, line.from);
            high = glm::max(high, line.from);
        }
    }
    CHECK(floor_lines == 12 * 3);
    CHECK(low.y == doctest::Approx(crate_y - 0.5f).epsilon(0.001));
    CHECK(high.y == doctest::Approx(crate_y + 0.5f).epsilon(0.001));
}

// The thread that steps the physics runs jobs itself while it waits, and their copies stay queued for the
// workers. Busy workers get to them only after the World is gone.
TEST_CASE("physics: a World can be destroyed while its jobs are still queued") {
    nr::JobSystem jobs(2);
    nr::physics::initialize();
    for (int i = 0; i < 3; ++i) {
        nr::Stopwatch busy;
        for (int worker = 0; worker < 2; ++worker) {
            jobs.submit(
                [](void* clock) {
                    while (static_cast<nr::Stopwatch*>(clock)->seconds() < 0.05) {
                        std::this_thread::yield();
                    }
                },
                &busy);
        }
        {
            nr::World world(game::make_schema());
            nr::physics::attach(world, jobs);
            REQUIRE(nr::load_scene_text(world, kScene, "test.json"));
            game::tick(world);
            CHECK(nr::physics::body_count(world) == 3);
        }
        while (busy.seconds() < 0.06) { // `busy` outlives the jobs that read it
            std::this_thread::yield();
        }
    }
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

namespace {

// Sixty bodies falling in a pile, plus a ball spawned every 9 ticks that lives 50: bodies come and go.
std::string pile_scene() {
    std::string entities = R"("floor": {"transform": {}, "collider": {"half_extents": [10, 0.5, 10]},
                               "rigid_body": {"motion": "static"}})";
    for (int i = 0; i < 60; ++i) {
        const float x = static_cast<float>(i % 4) * 0.9f - 1.3f;
        const float z = static_cast<float>((i / 4) % 3) * 0.9f - 0.9f;
        const int level = i / 12;
        const float y = 1.f + static_cast<float>(level) * 1.1f;
        const char* collider =
            i % 3 == 0 ? R"({"shape": "sphere", "radius": 0.4})" : R"({"half_extents": [0.4, 0.4, 0.4]})";
        entities +=
            std::format(R"(, "body_{:02}": {{"transform": {{"position": [{}, {}, {}]}}, "collider": {},
                                    "rigid_body": {{}}}})",
                        i, x, y, z, collider);
    }
    return R"({"version": 1, "entities": {)" + entities + "}}";
}

struct Pile {
    nr::JobSystem jobs;
    nr::World world{game::make_schema()};

    explicit Pile(uint32_t workers)
        : jobs(workers) {
        nr::physics::initialize();
        nr::physics::attach(world, jobs);
    }

    void ticks(uint64_t until) {
        while (world.tick < until) {
            if (world.tick % 9 == 0) {
                nr::json::Value components = nr::json::Value::object();
                nr::Transform transform;
                transform.position = {0.1f * static_cast<float>(world.tick % 5), 6.f, 0.f};
                components.add("transform", nr::data::write(transform));
                components.add("collider", nr::data::write(nr::physics::Collider{
                                               .shape = nr::physics::Shape::Sphere, .radius = 0.3f}));
                components.add("rigid_body", nr::data::write(nr::physics::RigidBody{.restitution = 0.3f}));
                components.add("lifetime", nr::data::write(game::Lifetime{50}));
                world.spawn_later("ball", std::move(components));
            }
            game::tick(world);
        }
    }

    std::vector<std::byte> state() const {
        nr::Snapshot snapshot;
        world.save(snapshot);
        return snapshot.bytes;
    }
};

} // namespace

TEST_CASE("physics: a restored snapshot continues exactly like the original") {
    Pile original(3);
    REQUIRE(nr::load_scene_text(original.world, pile_scene(), "pile.json"));
    original.ticks(100);
    nr::Snapshot at_100;
    original.world.save(at_100);
    original.ticks(260);

    SUBCASE("in a new World") {
        Pile copy(0);
        REQUIRE(copy.world.restore(at_100.bytes));
        CHECK(copy.state().size() == at_100.bytes.size());
        copy.ticks(260);
        CHECK(copy.state() == original.state());
    }
    SUBCASE("in the same World, after bodies were created and removed") {
        const std::vector<std::byte> at_260 = original.state();
        REQUIRE(original.world.restore(at_100.bytes));
        original.ticks(260);
        CHECK(original.state() == at_260);
    }
}

TEST_CASE("physics: the hash of every tick is the same with 1 and 6 threads") {
    Pile single(0);
    Pile many(6);
    REQUIRE(nr::load_scene_text(single.world, pile_scene(), "pile.json"));
    REQUIRE(nr::load_scene_text(many.world, pile_scene(), "pile.json"));
    for (uint64_t tick = 10; tick <= 200; tick += 10) {
        single.ticks(tick);
        many.ticks(tick);
        REQUIRE(single.state() == many.state());
    }
    CHECK(nr::physics::body_count(single.world) > 60);
}

TEST_CASE("physics: a snapshot without physics does not load into a World with it") {
    nr::World plain(game::make_schema());
    nr::Snapshot snapshot;
    plain.save(snapshot);
    Pile pile(0);
    auto restored = pile.world.restore(snapshot.bytes);
    REQUIRE_FALSE(restored);
    CHECK(restored.error().message.contains("other components"));
}
