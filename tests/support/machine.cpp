#include "support/machine.h"

#include "core/file.h"
#include "game/sim/schema.h"
#include "game/sim/tick.h"
#include "physics/physics.h"
#include "sim/scene.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <string>

Machine::Machine()
    : assets(std::filesystem::path(NEAR_SOURCE_DIR) / "assets")
    , world(game::make_schema()) {
    nr::physics::initialize();
    nr::physics::attach(world, jobs);
    world.assets = &assets;
}

void Machine::load_arena() {
    const nr::Result<std::string> scene = nr::read_text(assets.root() / "scenes" / "arena.json");
    REQUIRE(scene);
    const nr::Result<void> loaded = nr::load_scene_text(world, *scene, "arena.json");
    REQUIRE_MESSAGE(loaded, (loaded ? "" : loaded.error().to_string()));
}

void Machine::tick(std::span<const nr::SlotCommand> of_all) {
    game::tick(world, of_all);
}

void Machine::play(uint8_t players) {
    commands.clear();
    for (uint8_t slot = 0; slot < players; ++slot) {
        commands.push_back({slot, bots.command(world, slot, true)});
    }
    tick(commands);
}

uint64_t Machine::hash() const {
    nr::Snapshot snapshot;
    world.save(snapshot);
    return nr::hash_snapshot(snapshot);
}
