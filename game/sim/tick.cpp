#include "game/sim/tick.h"

#include "data/serialize.h"
#include "game/sim/buttons.h"
#include "game/sim/components.h"
#include "game/sim/doors.h"
#include "game/sim/events.h"
#include "physics/physics.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace game {

namespace {

void apply_commands(nr::World& world) {
    for (const auto [entity, player, transform] :
         world.registry.view<PlayerControlled, nr::Transform>().each()) {
        const nr::PlayerCommand& command = world.players.current[player.slot];
        const bool jump = world.players.pressed(player.slot, kJump);
        const float yaw = nr::yaw_of(command);
        const nr::Vec2 move = nr::move_of(command);
        // Yaw turns counterclockwise around +Y, starting at -Z (forward).
        const nr::Vec3 forward{-std::sin(yaw), 0.f, -std::cos(yaw)};
        const nr::Vec3 right{std::cos(yaw), 0.f, -std::sin(yaw)};
        transform.rotation = nr::quat_from_axis_angle(nr::kUp, yaw);
        if (jump) {
            nr::emit(world, PlayerAction{player.slot, entity});
        }
        auto* character = world.registry.try_get<nr::physics::Character>(entity);
        if (character == nullptr) {
            continue;
        }
        nr::Vec3 wanted = right * move.x + forward * move.y;
        wanted /= std::max(1.f, glm::length(wanted)); // diagonals are not faster
        wanted *= (command.buttons & kRun) != 0 ? player.run_speed : player.walk_speed;
        const nr::Vec3 walking{character->velocity.x, 0.f, character->velocity.z};
        const float most =
            (character->on_ground ? player.acceleration : player.air_acceleration) * nr::kTickSeconds;
        const nr::Vec3 change = wanted - walking;
        const float size = glm::length(change);
        const nr::Vec3 now = size <= most ? wanted : walking + change * (most / size);
        character->velocity.x = now.x;
        character->velocity.z = now.z;
        if (jump && character->on_ground) {
            character->velocity.y = player.jump_speed;
        }
    }
}

// Whoever starts to play appears at the end of this tick, at the start point of the slot.
void spawn_players(nr::World& world) {
    uint32_t present = 0;
    for (const auto [entity, player] : world.registry.view<PlayerControlled>().each()) {
        present |= 1u << player.slot;
    }
    for (const auto [entity, start, transform] : world.registry.view<PlayerStart, nr::Transform>().each()) {
        if (!world.players.plays(start.slot) || ((present >> start.slot) & 1u) != 0) {
            continue;
        }
        present |= 1u << start.slot; // a second start point of the slot is not a second player
        nr::json::Value player = nr::json::Value::object();
        player.add("slot", nr::json::Value::from_int(start.slot));
        nr::json::Value visual = nr::json::Value::object();
        visual.add("color", nr::data::write(start.color));
        nr::json::Value components = nr::json::Value::object();
        components.add("prefab", nr::json::Value::from_string(start.prefab.path));
        components.add("transform", nr::data::write(transform));
        components.add("player_controlled", std::move(player));
        components.add("visual", std::move(visual));
        world.spawn_named_later(std::format("player_{}", start.slot), std::move(components));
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

// Consumer: reads this tick's actions, never reacts in the middle of another system.
void count_actions(nr::World& world) {
    for (const nr::Event<PlayerAction>& action : nr::events<PlayerAction>(world)) {
        if (auto* score = world.registry.try_get<Score>(action.data.player)) {
            score->actions += 1;
        }
    }
}

} // namespace

void tick(nr::World& world, std::span<const nr::SlotCommand> commands) {
    world.begin_tick(commands);
    spawn_players(world);
    apply_commands(world);
    run_spawners(world);
    move(world);
    nr::physics::step(world);
    press_buttons(world);
    update_doors(world);
    expire(world);
    count_actions(world);
    world.flush();
}

} // namespace game
