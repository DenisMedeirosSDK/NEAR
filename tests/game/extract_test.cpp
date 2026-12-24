#include "core/jobs.h"
#include "game/present/camera.h"
#include "game/present/extract.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "sim/scene.h"
#include "support/cooked.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <format>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>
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
    uint32_t next_mesh = 0;
    std::vector<render::Material> materials;
    game::Extractor extractor{{.model =
                                   [this](std::string_view name, const assets::Model& model) {
                                       loaded.emplace_back(name);
                                       std::vector<render::Part> parts;
                                       for (const assets::ModelPart& part : model.parts) {
                                           CHECK_FALSE(part.mesh.indices.empty());
                                           parts.push_back(
                                               {.mesh = {next_mesh++}, .material = {part.material}});
                                       }
                                       return Result<std::vector<render::Part>>(std::move(parts));
                                   },
                               .texture =
                                   [this](std::string_view name, const assets::Texture&) {
                                       loaded.emplace_back(name);
                                       return Result<render::TextureId>(render::TextureId{7});
                                   },
                               .material =
                                   [this](const render::Material& material) {
                                       materials.push_back(material);
                                       return Result<render::MaterialId>(
                                           render::MaterialId{100 + static_cast<uint32_t>(materials.size())});
                                   }},
                              asset_folders()};
    render::Frame frame;

    Fixture() {
        REQUIRE(load_scene_text(world, kScene, "test.json"));
        REQUIRE(extractor.capture(world));
    }

    void tick() {
        game::tick(world);
        REQUIRE(extractor.capture(world));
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
    REQUIRE(f.extractor.capture(f.world));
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

TEST_CASE("extract: cameras by name, the default one, and where a player is") {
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

    const Result<Transform> player = f.extractor.player(1, 1.f);
    REQUIRE(player);
    CHECK(player->position == Vec3(0.f, 0.f, 8.f));
    CHECK_FALSE(f.extractor.player(0, 1.f));

    const render::Camera behind = game::third_person(f.world, player->position, 0.f, 0.f);
    CHECK(behind.position.z > 12.f); // it looks to -Z
    CHECK((behind.rotation * kForward).z == doctest::Approx(-1.f));
    const render::Camera left_and_up = game::third_person(f.world, player->position, kPi / 2.f, 0.5f);
    CHECK((left_and_up.rotation * kForward).x < -0.8f);
    CHECK((left_and_up.rotation * kForward).y > 0.4f);
}

TEST_CASE("extract: a model is loaded once and drawn part by part") {
    Fixture f;
    const auto add = [&](const char* name, const char* model, float x) {
        const Entity entity = f.world.create(name);
        f.world.registry.emplace<Transform>(entity, Transform{.position = {x, 0.f, 0.f}});
        f.world.registry.emplace<Visual>(entity, Visual{.model = {model}});
    };
    f.extractor.extract(1.f, f.frame);
    const size_t before = f.frame.instances.size();
    add("one", "models/axes.glb", 50.f);
    // Of 4 parts each.
    add("two", "models/axes.glb", 60.f);
    f.tick();
    f.tick(); // "brief" is gone
    f.extractor.extract(1.f, f.frame);
    CHECK(f.frame.instances.size() == before - 1 + 8);
    CHECK(std::ranges::count(f.loaded, "models/axes.glb") == 1);

    add("broken", "models/none.glb", 0.f);
    const Result<void> missing = f.extractor.capture(f.world);
    REQUIRE_FALSE(missing);
    CHECK(missing.error().to_string().find("drawing entity 'broken'") != std::string::npos);
    CHECK(missing.error().to_string().contains("near.py cook"));
}

TEST_CASE("extract: lights follow the entity, and a spot turns with it") {
    Fixture f;
    const Entity lamp = f.world.create("lamp");
    // A quarter of a turn around X takes down to the back.
    f.world.registry.emplace<Transform>(
        lamp, Transform{.position = {2.f, 3.f, 0.f},
                        .rotation = glm::angleAxis(deg_to_rad(90.f), Vec3(1.f, 0.f, 0.f))});
    f.world.registry.emplace<Light>(lamp, Light{.shape = LightShape::Spot,
                                                .color = {1.f, 0.f, 0.f},
                                                .intensity = 4.f,
                                                .range = 6.f,
                                                .angle_deg = 120.f,
                                                .inner_angle_deg = 60.f});
    REQUIRE(f.extractor.capture(f.world));
    f.world.registry.get<Transform>(lamp).position.x = 4.f;
    REQUIRE(f.extractor.capture(f.world));
    f.extractor.extract(0.5f, f.frame);
    REQUIRE(f.frame.lights.size() == 1);
    const render::Light& light = f.frame.lights[0];
    CHECK(light.position.x == doctest::Approx(3.f));
    CHECK(light.color == Vec3(4.f, 0.f, 0.f));
    CHECK(light.direction.z == doctest::Approx(-1.f));
    CHECK(light.cos_outer == doctest::Approx(0.5f));
    CHECK(light.cos_inner == doctest::Approx(0.8660254f));

    // What is still gives the same bits at any moment between ticks, or its shadow would be drawn again.
    f.world.registry.get<Light>(lamp).shadow = true;
    f.world.registry.emplace<Visual>(lamp, Visual{.color = {0.f, 1.f, 1.f}});
    REQUIRE(f.extractor.capture(f.world));
    REQUIRE(f.extractor.capture(f.world));
    f.extractor.extract(0.1f, f.frame);
    const render::Light early = f.frame.lights[0];
    const Mat4 early_place = f.frame.instances.back().transform;
    f.extractor.extract(0.7f, f.frame);
    CHECK(f.frame.lights[0].direction == early.direction);
    CHECK(f.frame.instances.back().transform == early_place);
    CHECK(early.shadow);
    // The lamp does not hide its own light, and everything else does.
    for (const render::Instance& instance : f.frame.instances) {
        CHECK(instance.shadow == (instance.tint != Vec4(0.f, 1.f, 1.f, 1.f)));
    }

    f.world.registry.get<Light>(lamp).shape = LightShape::Point;
    REQUIRE(f.extractor.capture(f.world));
    f.extractor.extract(1.f, f.frame);
    CHECK(f.frame.lights[0].cos_inner < -1.f); // everywhere
}

TEST_CASE("extract: the environment of the scene, or a plain day without one") {
    Fixture f;
    const render::Frame plain;
    REQUIRE(f.extractor.capture(f.world));
    f.extractor.extract(1.f, f.frame);
    CHECK(f.frame.sun.color == plain.sun.color);

    const Entity evening = f.world.create("evening");
    f.world.registry.emplace<Environment>(evening, Environment{.sun_direction = {0.f, -1.f, 0.f},
                                                               .sun_color = {1.f, 0.f, 0.f},
                                                               .sun_strength = 3.f,
                                                               .ambient_color = {0.f, 0.f, 1.f},
                                                               .ambient_strength = 0.5f,
                                                               .sky_color = {0.f, 1.f, 0.f},
                                                               .exposure = 2.f});
    REQUIRE(f.extractor.capture(f.world));
    f.extractor.extract(1.f, f.frame);
    CHECK(f.frame.sun.direction == Vec3(0.f, -1.f, 0.f));
    CHECK(f.frame.sun.color == Vec3(3.f, 0.f, 0.f));
    CHECK(f.frame.sun.ambient == Vec3(0.f, 0.f, 0.5f));
    CHECK(f.frame.sky == Vec3(0.f, 1.f, 0.f));
    CHECK(f.frame.exposure == 2.f);

    f.world.registry.remove<Environment>(evening);
    REQUIRE(f.extractor.capture(f.world));
    f.extractor.extract(1.f, f.frame);
    CHECK(f.frame.sun.color == plain.sun.color);
    CHECK(f.frame.sky == plain.sky);
    CHECK(f.frame.exposure == plain.exposure);

    f.world.registry.emplace<Environment>(evening);
    f.world.registry.emplace<Environment>(f.world.create("morning"));
    const Result<void> two = f.extractor.capture(f.world);
    REQUIRE_FALSE(two);
    CHECK(two.error().to_string().contains("a scene has one environment"));
}

TEST_CASE("extract: lights, visuals and viewpoints are validated") {
    Assets assets(std::filesystem::path(NEAR_SOURCE_DIR) / "assets");
    const auto error = [&](std::string_view visual, std::string_view component = "visual") {
        World world{game::make_schema()};
        world.assets = &assets;
        const Result<void> loaded = load_scene_text(
            world, std::format(R"({{"version": 1, "entities": {{"a": {{"{}": {}}}}}}})", component, visual),
            "test.json");
        return loaded ? std::string("no error") : loaded.error().to_string();
    };
    CHECK(error(R"({"range": 5})", "light") == "no error");
    CHECK(error("{}", "light").find("a light needs range") != std::string::npos);
    CHECK(error(R"({"range": 5, "angle_deg": 20})", "light").find("inner_angle_deg up to angle_deg") !=
          std::string::npos);
    CHECK(error("{}", "environment") == "no error");
    CHECK(error(R"({"sky_color": [0, 0, 3]})", "environment").contains("colors go from 0 to 1"));
    CHECK(error(R"({"sun_direction": [0, 0, 0]})", "environment").contains("has no length"));
    CHECK(error(R"({"sun_strength": -1})", "environment").contains("go from 0 to 100"));
    CHECK(error(R"({"exposure": 0})", "environment").contains("exposure is above 0"));
    CHECK(error(R"({"color": [2, 0, 0]})").find("color goes from 0 to 1") != std::string::npos);
    CHECK(error(R"({"model": "models/crate.glb"})") == "no error");
    CHECK(error(R"({"model": "models/none.glb"})")
              .starts_with("test.json:1:55: asset 'models/none.glb' not found"));
    CHECK(error(R"({"model": "models/crate.glb", "shape": "box"})").find("its own shape") !=
          std::string::npos);
}

TEST_CASE("extract: a material of a file replaces the one of the model, and is loaded once") {
    Fixture f;
    World world{game::make_schema()};
    REQUIRE(load_scene_text(world, R"({"version": 1, "entities": {
        "a": {"transform": {}, "visual": {"material": "materials/gold.json"}},
        "b": {"transform": {}, "visual": {"model": "models/crown.glb", "material": "materials/gold.json"}},
        "c": {"transform": {}, "visual": {"material": "materials/tiles.json"}}}})",
                            "t.json"));
    REQUIRE(f.extractor.capture(world));
    REQUIRE(f.extractor.capture(world));
    f.extractor.extract(1.f, f.frame);
    REQUIRE(f.materials.size() == 2);
    size_t golden = 0;
    for (const render::Instance& instance : f.frame.instances) {
        golden += f.materials.at(instance.material.index - 101).normal_texture.index == 0 ? 1 : 0;
    }
    CHECK(golden == f.frame.instances.size() - 1);
    const auto tiles = std::ranges::find(f.materials, 1.f, &render::Material::roughness);
    REQUIRE(tiles != f.materials.end());
    CHECK(tiles->normal_texture.index == 7);

    REQUIRE(load_scene_text(world, R"({"version": 1, "entities": {
        "d": {"transform": {}, "visual": {"material": "materials/unknown.json"}}}})",
                            "t.json"));
    const Result<void> missing = f.extractor.capture(world);
    REQUIRE_FALSE(missing);
    CHECK(missing.error().to_string().find("'d'") != std::string::npos);
}
