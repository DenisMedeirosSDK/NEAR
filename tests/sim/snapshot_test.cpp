#include "game/sim/components.h"
#include "game/sim/tick.h"
#include "sim/scene.h"
#include "sim/world.h"

#include <doctest/doctest.h>

#include <cstdint>
#include <string_view>
#include <vector>

namespace {

// Spawns every 3 ticks, each mover lives 10: entities are destroyed and their ids recycled all the time.
constexpr std::string_view kScene = R"({
  "version": 1,
  "entities": {
    "fountain": {"transform": {"position": [0, 1, 0]}, "spawner": {"interval": 3, "speed": 2, "lifetime": 10}},
    "walker": {"transform": {"position": [-5, 0, 2]}, "mover": {"velocity": [1, 0, 0]}}
  }
})";

void load(nr::World& world) {
    REQUIRE(nr::load_scene_text(world, kScene, "test.json"));
}

uint64_t hash_of(const nr::World& world) {
    nr::Snapshot snapshot;
    world.save(snapshot);
    return nr::hash_snapshot(snapshot);
}

std::vector<uint64_t> run_hashes(nr::World& world, int ticks) {
    std::vector<uint64_t> hashes;
    for (int i = 0; i < ticks; ++i) {
        game::tick(world);
        hashes.push_back(hash_of(world));
    }
    return hashes;
}

} // namespace

TEST_CASE("snapshot: save, continue, restore and repeat give the same hashes") {
    nr::World world(game::make_component_table(), 7);
    load(world);
    run_hashes(world, 50);
    nr::Snapshot saved;
    world.save(saved);

    const std::vector<uint64_t> first = run_hashes(world, 200);
    REQUIRE(world.restore(saved.bytes));
    CHECK(world.tick == 50);
    CHECK(hash_of(world) == nr::hash_snapshot(saved));
    CHECK(run_hashes(world, 200) == first);

    // A fresh World restored from the bytes continues the same way.
    nr::World other(game::make_component_table());
    REQUIRE(other.restore(saved.bytes));
    nr::Snapshot again;
    other.save(again);
    CHECK(again.bytes == saved.bytes);
    CHECK(run_hashes(other, 200) == first);
    CHECK(other.find("fountain") != nr::kNoEntity);
}

TEST_CASE("snapshot: two Worlds in one process do not affect each other") {
    nr::World alone(game::make_component_table(), 3);
    load(alone);
    const std::vector<uint64_t> expected = run_hashes(alone, 120);

    nr::World a(game::make_component_table(), 3);
    nr::World b(game::make_component_table(), 4);
    load(a);
    load(b);
    std::vector<uint64_t> interleaved;
    for (int i = 0; i < 120; ++i) {
        game::tick(b);
        game::tick(a);
        game::tick(b);
        interleaved.push_back(hash_of(a));
    }
    CHECK(interleaved == expected);
}

TEST_CASE("snapshot: section hashes point at the component that changed") {
    nr::World world(game::make_component_table());
    load(world);
    run_hashes(world, 20);
    nr::Snapshot before;
    world.save(before);

    world.registry.get<game::Mover>(world.find("walker")).velocity.y = 1.f;
    nr::Snapshot after;
    world.save(after);
    REQUIRE(before.sections.size() == after.sections.size());
    std::vector<std::string> changed;
    for (size_t i = 0; i < before.sections.size(); ++i) {
        if (nr::hash_section(before, before.sections[i]) != nr::hash_section(after, after.sections[i])) {
            changed.push_back(after.sections[i].name);
        }
    }
    CHECK(changed == std::vector<std::string>{"mover"});
}

TEST_CASE("snapshot: damaged bytes and other builds are refused") {
    nr::World world(game::make_component_table());
    load(world);
    nr::Snapshot saved;
    world.save(saved);

    nr::World target(game::make_component_table());
    std::vector<std::byte> cut(saved.bytes.begin(), saved.bytes.end() - 3);
    auto damaged = target.restore(cut);
    REQUIRE_FALSE(damaged);
    CHECK(damaged.error().message.starts_with("snapshot is damaged"));
    CHECK(target.registry.view<nr::Name>().empty());

    nr::ComponentTable fewer;
    fewer.add<nr::Transform>();
    nr::World other_build(std::move(fewer));
    auto refused = other_build.restore(saved.bytes);
    REQUIRE_FALSE(refused);
    CHECK(refused.error().message.starts_with("snapshot made by a build with other components"));
}
