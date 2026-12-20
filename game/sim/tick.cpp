#include "game/sim/tick.h"

#include "data/serialize.h"
#include "game/sim/components.h"

#include <cmath>

namespace game {

namespace {

void apply_commands(nr::World& world) {
    for (const auto [entity, player, transform] :
         world.registry.view<PlayerControlled, nr::Transform>().each()) {
        const nr::PlayerCommand& command = world.players.current[player.slot % nr::kMaxPlayers];
        const float yaw = nr::yaw_of(command);
        const nr::Vec2 move = nr::move_of(command);
        // Yaw turns counterclockwise around +Y, starting at -Z (forward).
        const nr::Vec3 forward{-std::sin(yaw), 0.f, -std::cos(yaw)};
        const nr::Vec3 right{std::cos(yaw), 0.f, -std::sin(yaw)};
        transform.position += (right * move.x + forward * move.y) * player.speed * nr::kTickSeconds;
        transform.rotation = nr::quat_from_axis_angle(nr::kUp, yaw);
    }
}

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
        world.spawn_later("mover", std::move(components));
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
            world.destroy_later(entity);
        }
    }
}

} // namespace

void tick(nr::World& world, std::span<const nr::SlotCommand> commands) {
    nr::begin_tick(world, commands);
    apply_commands(world);
    run_spawners(world);
    move(world);
    expire(world);
    world.flush();
}

} // namespace game
