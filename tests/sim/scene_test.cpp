#include "core/file.h"
#include "game/sim/components.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "sim/assets.h"
#include "sim/scene.h"
#include "sim/world.h"
#include "support/temp_dir.h"

#include <doctest/doctest.h>

#include <string>
#include <string_view>

namespace {

void write(const std::filesystem::path& path, std::string_view text) {
    REQUIRE(nr::write_text_atomic(path, text));
}

// A canonical scene: sorted entities, schema order, only differences from the prefab or the defaults.
constexpr std::string_view kCanonical = R"({
  "version": 1,
  "entities": {
    "drone": {
      "prefab": "prefabs/drone.json",
      "lifetime": null
    },
    "fast_drone": {
      "prefab": "prefabs/drone.json",
      "transform": {
        "position": [0, 3, 0]
      },
      "mover": {
        "velocity": [0, 0, -5]
      }
    },
    "post": {
      "transform": {}
    }
  }
}
)";

constexpr std::string_view kDrone = R"({
  "version": 1,
  "components": {
    "transform": {
      "position": [0, 2, 0]
    },
    "mover": {
      "velocity": [1, 0, 0]
    },
    "lifetime": {
      "ticks": 300
    }
  }
}
)";

struct Fixture {
    TempDir dir;
    nr::Assets assets{dir / "assets"};

    Fixture() { write(dir / "assets/prefabs/drone.json", kDrone); }

    std::string format(std::string_view scene) {
        auto text = nr::format_scene(game::make_schema(), assets, scene, "scenes/test.json");
        REQUIRE(text);
        return text.value_or("");
    }
};

} // namespace

TEST_CASE("scene: loading and saving a canonical file gives the same bytes") {
    Fixture f;
    CHECK(f.format(kCanonical) == kCanonical);
}

TEST_CASE("scene: prefab values with the scene's overrides on top") {
    Fixture f;
    nr::World world(game::make_schema());
    world.assets = &f.assets;
    REQUIRE(nr::load_scene_text(world, kCanonical, "scenes/test.json"));
    const nr::Entity drone = world.find("drone");
    const nr::Entity fast = world.find("fast_drone");
    CHECK(world.registry.get<nr::Transform>(drone).position.y == 2.f);
    CHECK_FALSE(world.registry.all_of<game::Lifetime>(drone)); // removed with null
    CHECK(world.registry.get<game::Lifetime>(fast).ticks == 300);
    CHECK(world.registry.get<game::Mover>(fast).velocity.z == -5.f);
    CHECK(world.registry.get<nr::PrefabRef>(fast).path == "prefabs/drone.json");

    // The prefab reference survives a snapshot, so the World saves the same scene after a restore.
    nr::Snapshot snapshot;
    world.save(snapshot);
    nr::World restored(game::make_schema());
    restored.assets = &f.assets;
    REQUIRE(restored.restore(snapshot.bytes));
    CHECK(nr::json::write(nr::save_scene(restored)) == kCanonical);
}

TEST_CASE("scene: a non-canonical file is rewritten once and then stays") {
    Fixture f;
    const std::string messy = R"({"entities": {"post": {"transform": {"scale": [1, 1, 1]}},
        "drone": {"lifetime": null, "prefab": "prefabs/drone.json", "mover": {"velocity": [1, 0, 0]}}},
        "version": 1})";
    const std::string once = f.format(messy);
    CHECK(once == f.format(once));
    CHECK(once.find("\"drone\"") < once.find("\"post\""));
    CHECK_FALSE(once.contains("velocity")); // equal to the prefab: nothing to write
}

TEST_CASE("scene: broken references and paths say where they are") {
    Fixture f;
    nr::World world(game::make_schema());
    world.assets = &f.assets;
    auto missing = nr::load_scene_text(
        world, R"({"version": 1, "entities": {"a": {"prefab": "prefabs/dron.json"}}})", "scenes/test.json");
    REQUIRE_FALSE(missing);
    CHECK(missing.error().message.starts_with(
        "scenes/test.json:1:45: prefab 'prefabs/dron.json' not found in "));

    nr::World other(game::make_schema());
    other.assets = &f.assets;
    auto outside = nr::load_scene_text(
        other, R"({"version": 1, "entities": {"a": {"prefab": "../secret.json"}}})", "scenes/test.json");
    REQUIRE_FALSE(outside);
    CHECK(outside.error().message.contains("'../secret.json' is not a logical asset path"));

    write(f.dir / "assets/prefabs/nested.json",
          R"({"version": 1, "components": {"prefab": "prefabs/drone.json"}})");
    nr::World nested(game::make_schema());
    nested.assets = &f.assets;
    auto inner =
        nr::load_scene_text(nested, R"({"version": 1, "entities": {"a": {"prefab": "prefabs/nested.json"}}})",
                            "scenes/test.json");
    REQUIRE_FALSE(inner);
    CHECK(inner.error().message == "prefabs/nested.json:1:31: a prefab cannot contain another prefab");
}

TEST_CASE("scene: prefabs have a canonical form too") {
    Fixture f;
    auto formatted =
        nr::format_prefab(game::make_schema(), f.assets,
                          R"({"components": {"lifetime": {"ticks": 300}, "transform": {"position": [0, 2, 0]},
                                          "mover": {"velocity": [1, 0, 0]}}, "version": 1})",
                          "prefabs/drone.json");
    REQUIRE(formatted);
    CHECK(formatted.value_or("") == kDrone);

    auto unknown = nr::format_prefab(game::make_schema(), f.assets,
                                     R"({"version": 1, "components": {"helth": {}}})", "p.json");
    REQUIRE_FALSE(unknown);
    CHECK(unknown.error().message.starts_with("p.json:1:31: unknown component 'helth'"));
}

TEST_CASE("scene: spawns can use prefabs") {
    Fixture f;
    nr::World world(game::make_schema());
    world.assets = &f.assets;
    nr::json::Value components = nr::json::Value::object();
    components.add("prefab", nr::json::Value::from_string("prefabs/drone.json"));
    world.spawn_later("drone", std::move(components));
    world.flush();
    const nr::Entity drone = world.find("drone_0");
    REQUIRE(drone != nr::kNoEntity);
    CHECK(world.registry.get<game::Lifetime>(drone).ticks == 300);
}
