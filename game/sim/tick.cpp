#include "game/sim/tick.h"

#include "data/serialize.h"
#include "game/sim/components.h"
#include "game/sim/doors.h"
#include "game/sim/events.h"
#include "game/sim/match.h"
#include "game/sim/players.h"
#include "physics/physics.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace game {

namespace {

void run_spawners(nr::World& world) {
    for (const auto [entity, spawner, transform] : world.registry.view<Spawner, nr::Transform>().each()) {
        if (spawner.interval <= 0 || world.tick % static_cast<uint64_t>(spawner.interval) != 0) {
            continue;
        }
        const float angle = world.rng.range(0.f, 2.f * nr::kPi);
        nr::Transform spawned;
        spawned.position = transform.position;
        nr::json::Value components = nr::json::Value::object();
        components.add("transform", nr::data::write(spawned));
        components.add(
            "mover", nr::data::write(Mover{nr::Vec3{std::cos(angle), 0.f, std::sin(angle)} * spawner.speed}));
        components.add("lifetime", nr::data::write(Lifetime{spawner.lifetime}));
        components.add("visual", nr::data::write(nr::Visual{.shape = nr::VisualShape::Sphere,
                                                            .size = nr::Vec3(0.25f),
                                                            .color = {0.95f, 0.8f, 0.25f}}));
        world.spawn_later("mover", std::move(components));
        nr::emit(world, Spawned{entity});
    }
}

void move(nr::World& world) {
    for (const auto [entity, mover, transform] : world.registry.view<Mover, nr::Transform>().each()) {
        transform.position += mover.velocity * nr::kTickSeconds;
    }
}

void expire(nr::World& world) {
    for (const auto [entity, lifetime] : world.registry.view<Lifetime>().each()) {
        if (--lifetime.ticks <= 0) {
            nr::emit(world, Expired{entity});
            world.destroy_later(entity);
        }
    }
}

} // namespace

void tick(nr::World& world, std::span<const nr::SlotCommand> commands) {
    world.begin_tick(commands);
    spawn_players(world);
    update_match(world);
    walk_players(world);
    push_players(world);
    run_spawners(world);
    move(world);
    nr::physics::step(world);
    press_buttons(world);
    update_doors(world);
    update_falls(world);
    update_crown(world);
    expire(world);
    world.flush();
}

} // namespace game
