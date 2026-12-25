#include "game/sim/bot.h"

#include "core/log.h"
#include "game/sim/buttons.h"
#include "game/sim/components.h"
#include "game/sim/match.h"
#include "game/sim/players.h"
#include "physics/physics.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <utility>
#include <vector>

namespace game {

namespace {

nr::Vec3 flat(const nr::Vec3& v) {
    return {v.x, 0.f, v.z};
}

nr::Vec3 direction(const nr::Vec3& v) {
    const float length = glm::length(v);
    return length > 0.01f ? v / length : nr::kForward;
}

bool blocked(const nr::World& world, const nr::Vec3& from, const nr::Vec3& way, float distance) {
    return nr::physics::free_path(world, from, from + way * distance, 0.25f) < 1.f;
}

bool floor_ahead(const nr::World& world, const nr::Vec3& from, const nr::Vec3& way) {
    const nr::Vec3 ahead = from + way * 1.5f;
    return nr::physics::free_path(world, ahead, ahead - nr::kUp * 3.f, 0.2f) < 1.f;
}

nr::nav::Walker walker_of(const nr::physics::Character& body) {
    return {.radius = body.radius,
            .height = body.height,
            .step_height = body.step_height,
            .max_slope_deg = body.max_slope_deg};
}

// The doors, where they are when closed, in entity order. Returns a bit for each one that is not open.
uint32_t find_gates(const nr::World& world, std::vector<nr::nav::Gate>& gates) {
    std::array<nr::Entity, nr::nav::kMaxGates> doors{};
    size_t count = 0;
    const auto view = world.registry.view<const Door, const nr::Transform, const nr::physics::Collider>();
    for (const nr::Entity entity : view) {
        if (count < doors.size()) {
            doors[count++] = entity;
        }
    }
    std::sort(doors.begin(), doors.begin() + static_cast<ptrdiff_t>(count));
    gates.clear();
    uint32_t closed = 0;
    for (size_t i = 0; i < count; ++i) {
        const auto& [door, transform, collider] = view.get(doors[i]);
        const nr::Mat3 turn = glm::mat3_cast(transform.rotation);
        const nr::Vec3 size = collider.half_extents * transform.scale;
        gates.push_back(
            {.center = door.state == DoorState::Closed ? transform.position : door.closed_position,
             .half_extents =
                 glm::abs(turn[0]) * size.x + glm::abs(turn[1]) * size.y + glm::abs(turn[2]) * size.z});
        closed |= door.state == DoorState::Open ? 0u : 1u << i;
    }
    return closed;
}

} // namespace

nr::Result<nr::nav::Mesh> walking_mesh(const nr::World& world) {
    std::vector<nr::nav::Gate> gates;
    find_gates(world, gates);
    const auto walkers = world.registry.view<const nr::physics::Character>();
    const nr::physics::Character body = walkers.begin() != walkers.end()
                                            ? walkers.get<const nr::physics::Character>(*walkers.begin())
                                            : nr::physics::Character{};
    return nr::nav::Mesh::build(world, walker_of(body), gates);
}

bool Bots::walk(const nr::World& world, const nr::nav::Walker& walker, const nr::Vec3& here,
                const nr::Vec3& goal, nr::Vec3& way) {
    const uint32_t closed = find_gates(world, gates_);
    if (!mesh_.fits(world, walker, gates_)) {
        nr::Result<nr::nav::Mesh> mesh = nr::nav::Mesh::build(world, walker, gates_);
        if (!mesh) {
            nr::log::warn("bots", "{}", mesh.error().to_string());
            return false;
        }
        mesh_ = std::move(*mesh);
    }
    if (mesh_.path(here, goal, closed, corners_) == nr::nav::Reach::Nowhere) {
        return false;
    }
    for (const nr::Vec3& corner : corners_) {
        const nr::Vec3 ahead = flat(corner - here);
        if (glm::length(ahead) > 0.3f) { // the nearer ones are already turned
            way = direction(ahead);
            return true;
        }
    }
    return false;
}

nr::PlayerCommand Bots::command(const nr::World& world, uint8_t slot, bool starts) {
    const std::array<nr::Entity, nr::kMaxPlayers> players = players_by_slot(world);
    const auto crowns = world.registry.view<const Crown, const nr::Transform>();
    if (crowns.begin() == crowns.end()) {
        return nr::scripted_command(slot, world.tick + 1);
    }
    const Match* match = find_match(world);
    nr::PlayerInput input;
    if (starts && match != nullptr && match->state == MatchState::Waiting && world.tick % 60 == 59) {
        input.buttons |= kStart;
    }
    const nr::Entity me = players[slot];
    if (me == nr::kNoEntity || (match != nullptr && match->state == MatchState::Finished)) {
        return nr::quantize(input);
    }
    const nr::Entity item = *crowns.begin();
    const auto& crown = crowns.get<const Crown>(item);
    const nr::Vec3 here = world.registry.get<nr::Transform>(me).position;
    const Home* home = world.registry.try_get<Home>(item);
    const nr::Vec3 center = home != nullptr ? home->position : nr::Vec3(0.f);

    nr::Entity rival = nr::kNoEntity;
    float rival_distance = std::numeric_limits<float>::max();
    for (const nr::Entity other : players) {
        if (other != nr::kNoEntity && other != me) {
            const float distance = glm::length(world.registry.get<nr::Transform>(other).position - here);
            if (distance < rival_distance) {
                rival_distance = distance;
                rival = other;
            }
        }
    }

    const bool holding = crown.holder == me;
    nr::Vec3 target = crowns.get<const nr::Transform>(item).position;
    nr::Vec3 way = direction(flat(target - here));
    if (holding && rival != nr::kNoEntity) {
        // Away from the nearest, turning to the center as the edge comes closer.
        const nr::Vec3 away = direction(flat(here - world.registry.get<nr::Transform>(rival).position));
        const nr::Vec3 inside = flat(center - here);
        const float edge = std::min(1.f, glm::length(inside) / 11.f);
        way = direction(away + direction(inside) * (2.f * edge * edge * edge));
        target = here;
    }
    bool walking = false;
    if (!holding) {
        // To where the crown is, or to the feet of who has it.
        const auto& body = world.registry.get<nr::physics::Character>(me);
        const nr::Vec3 feet = nr::kUp * (body.height * 0.5f);
        const bool held = crown.holder != nr::kNoEntity;
        const nr::Vec3 goal = held ? world.registry.get<nr::Transform>(crown.holder).position - feet : target;
        walking = walk(world, walker_of(body), here - feet, goal, way);
    }
    const bool stuck = !walking && blocked(world, here, way, 1.f);
    if (stuck) {
        // Around it, by one side and then by the other.
        const float side = (world.tick / 120 + slot) % 2 == 0 ? 1.f : -1.f;
        way = nr::quat_from_axis_angle(nr::kUp, side * 1.1f) * way;
    }
    if (!walking && !floor_ahead(world, here, way)) {
        way = direction(flat(center - here));
    }
    input.move = {0.f, 1.f};
    input.yaw = std::atan2(-way.x, -way.z);
    if (!holding) {
        input.buttons |= kRun;
    }
    const bool beat = (world.tick + uint64_t{slot} * 5u) % 20 == 0; // buttons count when they go down
    if (beat && (stuck || (target.y - here.y > 0.5f && glm::length(flat(target - here)) < 3.f &&
                           crown.holder == nr::kNoEntity))) {
        input.buttons |= kJump;
    }
    // Reacts now and then, each at its own time: with perfect reflexes the crown would stay with nobody.
    const bool reacts = (world.tick + uint64_t{slot} * 17u) % 50 == 0;
    const auto& player = world.registry.get<PlayerControlled>(me);
    if (rival != nr::kNoEntity && rival_distance < player.push_reach && player.push_wait == 0 && reacts &&
        (holding || crown.holder == rival)) {
        const nr::Vec3 at = direction(flat(world.registry.get<nr::Transform>(rival).position - here));
        input.yaw = std::atan2(-at.x, -at.z);
        input.buttons |= kPush;
    }
    return nr::quantize(input);
}

} // namespace game
