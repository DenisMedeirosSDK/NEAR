#include "core/jobs.h"
#include "game/present/extract.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "sim/scene.h"

#include <doctest/doctest.h>

#include <ostream>
#include <string>
#include <string_view>
#include <vector>

using namespace nr;

namespace {

constexpr std::string_view kScene = R"({
  "version": 1,
  "entities": {
    "box": {
      "transform": {"position": [0, 1, 0]},
      "mover": {"velocity": [60, 0, 0]},
      "visual": {"shape": "box", "size": [1, 2, 3], "color": [1, 0, 0]}
    },
    "brief": {"transform": {}, "lifetime": {"ticks": 2}, "visual": {}},
    "hidden": {"transform": {}},
    "pill": {
      "transform": {"position": [9, 0, 0]},
      "collider": {"shape": "capsule", "radius": 0.25, "half_height": 0.5},
      "visual": {}
    },
    "player": {"transform": {"position": [0, 0, 8]}, "player_controlled": {"slot": 1}},
    "view_a": {"transform": {"position": [0, 0, 10]}, "viewpoint": {"target": [0, 0, 0], "fov_y_deg": 40}},
    "view_b": {"transform": {"position": [0, 10, 0]}, "viewpoint": {}}
  }
})";

struct Fixture {
    World world{game::make_schema()};
    std::vector<std::string> loaded;
    game::Extractor extractor{[this](std::string_view name, const render::MeshData& mesh) {
        CHECK_FALSE(mesh.indices.empty());
        loaded.emplace_back(name);
        return Result<render::MeshId>(render::MeshId{static_cast<uint32_t>(loaded.size() - 1)});
    }};
    render::Frame frame;

    Fixture() {
        REQUIRE(load_scene_text(world, kScene, "test.json"));
        extractor.capture(world);
    }

    void tick() {
        game::tick(world);
        extractor.capture(world);
    }

    // Where the red box is drawn.
    float box_x(float alpha) {
        extractor.extract(alpha, frame);
        for (const render::Instance& instance : frame.instances) {
            if (instance.tint == Vec4(1.f, 0.f, 0.f, 1.f)) {
                return instance.transform[3].x;
            }
        }
        FAIL("the box is not drawn");
        return 0.f;
    }
};

} // namespace

TEST_CASE("extract: draws what has a visual, with the collider's shape or its own") {
    Fixture f;
    f.extractor.extract(1.f, f.frame);
    CHECK(f.frame.instances.size() == 3);
    CHECK(f.loaded.size() == 2); // one box for two entities, and the capsule
    CHECK(f.box_x(1.f) == 0.f);
    for (const render::Instance& instance : f.frame.instances) {
        if (instance.tint == Vec4(1.f, 0.f, 0.f, 1.f)) {
            CHECK(instance.transform[1].y == 2.f);
            CHECK(instance.transform[2].z == 3.f);
        }
    }
}

TEST_CASE("extract: interpolates between the last two ticks") {
    Fixture f;
    f.tick(); // 1 m per tick
    CHECK(f.box_x(0.f) == doctest::Approx(0.f));
    CHECK(f.box_x(0.25f) == doctest::Approx(0.25f));
    CHECK(f.box_x(1.f) == doctest::Approx(1.f));
    f.tick();
    CHECK(f.box_x(0.5f) == doctest::Approx(1.5f));
}

TEST_CASE("extract: what was destroyed is gone, and a reused entity does not slide from the old place") {
    Fixture f;
    f.tick();
    f.tick(); // "brief" expired
    f.extractor.extract(0.5f, f.frame);
    CHECK(f.frame.instances.size() == 2);

    const Entity entity = f.world.create("late"); // takes the freed index
    f.world.registry.emplace<Transform>(entity, Transform{.position = {100.f, 0.f, 0.f}});
    f.world.registry.emplace<Visual>(entity, Visual{.color = {0.f, 0.f, 1.f}});
    f.extractor.capture(f.world);
    f.extractor.extract(0.5f, f.frame);
    REQUIRE(f.frame.instances.size() == 3);
    bool found = false;
    for (const render::Instance& instance : f.frame.instances) {
        if (instance.tint == Vec4(0.f, 0.f, 1.f, 1.f)) {
            found = true;
            CHECK(instance.transform[3].x == 100.f);
        }
    }
    CHECK(found);
}

TEST_CASE("extract: watching the World does not change it") {
    Fixture f;
    World alone{game::make_schema()};
    REQUIRE(load_scene_text(alone, kScene, "test.json"));
    Snapshot watched;
    Snapshot unwatched;
    for (int i = 0; i < 5; ++i) {
        f.tick();
        f.extractor.extract(0.3f, f.frame);
        game::tick(alone);
        f.world.save(watched);
        alone.save(unwatched);
        CHECK(hash_snapshot(watched) == hash_snapshot(unwatched));
    }
}

TEST_CASE("extract: cameras by name, the default one, and behind a player") {
    Fixture f;
    const Result<render::Camera> first = f.extractor.camera();
    REQUIRE(first);
    CHECK(first->position == Vec3(0.f, 0.f, 10.f));
    CHECK(first->fov_y == doctest::Approx(deg_to_rad(40.f)));
    const Result<render::Camera> second = f.extractor.camera("view_b");
    REQUIRE(second);
    CHECK(second->position == Vec3(0.f, 10.f, 0.f));
    const Result<render::Camera> unknown = f.extractor.camera("view_c");
    REQUIRE_FALSE(unknown);
    CHECK(unknown.error().message.find("view_a, view_b") != std::string::npos);

    const Result<render::Camera> player = f.extractor.follow(1, 1.f);
    REQUIRE(player);
    CHECK(player->position.z > 8.f); // it faces -Z
    CHECK((player->rotation * kForward).z < -0.5f);
    CHECK_FALSE(f.extractor.follow(0, 1.f));
}

TEST_CASE("extract: visuals and viewpoints are validated") {
    World world{game::make_schema()};
    const Result<void> color = load_scene_text(
        world, R"({"version": 1, "entities": {"a": {"visual": {"color": [2, 0, 0]}}}})", "test.json");
    REQUIRE_FALSE(color);
    CHECK(color.error().to_string().find("color goes from 0 to 1") != std::string::npos);
}
