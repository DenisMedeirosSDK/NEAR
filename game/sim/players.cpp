#include "game/sim/players.h"

#include "data/serialize.h"
#include "game/sim/buttons.h"
#include "game/sim/components.h"
#include "game/sim/events.h"
#include "game/sim/match.h"
#include "physics/physics.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace game {

namespace {

constexpr float kPushHalfAngleCos = 0.5f; // 60 degrees to each side

// Counterclockwise around +Y, starting at -Z.
nr::Vec3 forward_of(float yaw) {
    return {-std::sin(yaw), 0.f, -std::cos(yaw)};
}

} // namespace

std::array<nr::Entity, nr::kMaxPlayers> players_by_slot(const nr::World& world) {
    std::array<nr::Entity, nr::kMaxPlayers> players{};
    players.fill(nr::kNoEntity);
    for (const auto [entity, player] : world.registry.view<PlayerControlled>().each()) {
        players[player.slot] = entity;
    }
    return players;
}

float yaw_of(const nr::Quat& rotation) {
    const nr::Vec3 forward = rotation * nr::kForward;
    return std::atan2(-forward.x, -forward.z);
}

void spawn_players(nr::World& world) {
    std::array<nr::Entity, nr::kMaxPlayers> players = players_by_slot(world);
    for (const auto [entity, start, transform] : world.registry.view<PlayerStart, nr::Transform>().each()) {
        if (!world.players.plays(start.slot) || players[start.slot] != nr::kNoEntity) {
            continue;
        }
        players[start.slot] = entity; // a second start point of the slot is not a second player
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
        nr::emit(world, PlayerPlaced{start.slot, yaw_of(transform.rotation)});
    }
}

void place_at_start(nr::World& world, nr::Entity player) {
    const uint8_t slot = world.registry.get<PlayerControlled>(player).slot;
    nr::Transform at = world.registry.get<nr::Transform>(player);
    for (const auto [entity, start, transform] : world.registry.view<PlayerStart, nr::Transform>().each()) {
        if (start.slot == slot) {
            at = transform;
            break;
        }
    }
    nr::physics::place(world, player, at.position, at.rotation);
    nr::emit(world, PlayerPlaced{slot, yaw_of(at.rotation)});
}

void walk_player(nr::World& world, nr::Entity entity) {
    const auto& player = world.registry.get<PlayerControlled>(entity);
    auto& transform = world.registry.get<nr::Transform>(entity);
    const nr::PlayerCommand& command = world.players.current[player.slot];
    const float yaw = nr::yaw_of(command);
    transform.rotation = nr::quat_from_axis_angle(nr::kUp, yaw);
    auto* character = world.registry.try_get<nr::physics::Character>(entity);
    if (character == nullptr) {
        return;
    }
    const bool acts = can_act(world, player);
    nr::Vec3 wanted{0.f};
    if (acts) {
        const nr::Vec2 move = nr::move_of(command);
        const nr::Vec3 right{std::cos(yaw), 0.f, -std::sin(yaw)};
        wanted = right * move.x + forward_of(yaw) * move.y;
        wanted /= std::max(1.f, glm::length(wanted)); // diagonals are not faster
        const bool runs = (command.buttons & kRun) != 0 && !has_crown(world, entity);
        wanted *= runs ? player.run_speed : player.walk_speed;
    }
    const nr::Vec3 walking{character->velocity.x, 0.f, character->velocity.z};
    const float most =
        (character->on_ground ? player.acceleration : player.air_acceleration) * nr::kTickSeconds;
    const nr::Vec3 change = wanted - walking;
    const float size = glm::length(change);
    const nr::Vec3 now = size <= most ? wanted : walking + change * (most / size);
    character->velocity.x = now.x;
    character->velocity.z = now.z;
    if (acts && character->on_ground && world.players.pressed(player.slot, kJump)) {
        character->velocity.y = player.jump_speed;
        nr::emit(world, PlayerJumped{entity});
    }
}

void walk_players(nr::World& world) {
    for (const nr::Entity entity : world.registry.view<PlayerControlled, nr::Transform>()) {
        walk_player(world, entity);
    }
}

bool start_push(nr::World& world, nr::Entity entity) {
    auto& player = world.registry.get<PlayerControlled>(entity);
    player.push_wait = std::max(0, player.push_wait - 1);
    if (player.push_wait > 0 || !can_act(world, player) || !world.players.pressed(player.slot, kPush)) {
        return false;
    }
    player.push_wait = player.push_cooldown_ticks;
    return true;
}

void push_players(nr::World& world) {
    const std::array<nr::Entity, nr::kMaxPlayers> players = players_by_slot(world);
    for (const nr::Entity entity : players) {
        if (entity == nr::kNoEntity || !start_push(world, entity)) {
            continue;
        }
        const auto& player = world.registry.get<PlayerControlled>(entity);
        const nr::Vec3 from = world.registry.get<nr::Transform>(entity).position;
        const nr::Vec3 facing = forward_of(nr::yaw_of(world.players.current[player.slot]));
        for (const nr::Entity other : players) {
            if (other == nr::kNoEntity || other == entity ||
                !world.registry.all_of<nr::physics::Character>(other)) {
                continue;
            }
            const nr::Vec3 apart = world.registry.get<nr::Transform>(other).position - from;
            const nr::Vec3 flat{apart.x, 0.f, apart.z};
            const float distance = glm::length(flat);
            if (glm::length(apart) > player.push_reach ||
                glm::dot(flat, facing) < kPushHalfAngleCos * distance) {
                continue;
            }
            const nr::Vec3 away = distance > 0.01f ? flat / distance : facing;
            world.registry.get<nr::physics::Character>(other).velocity =
                away * player.push_speed + nr::kUp * player.push_lift;
            nr::emit(world, PlayerPushed{entity, other});
        }
    }
}

} // namespace game
