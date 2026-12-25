#pragma once

// Rigid body physics with Jolt (docs/ARQUITETURA.md, section 7). The rest of the engine sees only these
// functions and the components in physics/components.h.

#include "core/error.h"
#include "core/math.h"
#include "physics/components.h"

#include <cstdint>
#include <vector>

namespace nr {
class JobSystem;
class World;
} // namespace nr

namespace nr::physics {

// Registers Jolt's types and allocator once per process. Call before attach; calling again does nothing.
void initialize();

// Fixed limits of one World. Going over them is an error with the number to raise, never a silent drop.
struct Limits {
    uint32_t max_bodies = 16384;
    uint32_t max_body_pairs = 16384;
    uint32_t max_contact_constraints = 8192;
    uint32_t temp_memory_mb = 16;
};

// Gives the World a physics system that runs its jobs on `jobs`, which must outlive the World. Stored in the
// registry's context, so it goes away with the World.
void attach(World& world, JobSystem& jobs, const Limits& limits = {});

// One fixed step: creates bodies for new entities (in entity order) and removes those of destroyed ones,
// moves kinematic bodies to their Transform and characters by their velocity, steps Jolt, writes dynamic
// bodies back to their Transform, and emits CollisionBegan and CollisionEnded in a fixed order.
void step(World& world);

// For a World that is a copy and does not step: puts every body and character where the components say,
// still, and creates and removes the ones that changed.
void follow(World& world);

// One tick of one character, as in step(), with the rest of the World still. After follow() or step().
void move_alone(World& world, Entity character);

// The colliders as Jolt has them, as the edges of their triangles: what `near shot --physics` draws.
enum class DebugKind : uint8_t { Static, Kinematic, Awake, Asleep, Sensor };

struct DebugLine {
    Vec3 from{0.f};
    Vec3 to{0.f};
    DebugKind kind = DebugKind::Static;
};

// Adds to `lines`. Bodies exist after the first step.
void debug_lines(const World& world, std::vector<DebugLine>& lines);

// Puts an entity somewhere else at once, with this velocity, whatever it was doing: its Transform, and its
// body or character if it has one. Not in the middle of step().
void place(World& world, Entity entity, const Vec3& position, const Quat& rotation,
           const Vec3& velocity = Vec3(0.f));

// How far a ball gets from `from` towards `to` before it touches a static body: 1 when nothing is in the way,
// 0 when it already touches at the start.
float free_path(const World& world, const Vec3& from, const Vec3& to, float radius);

// The static bodies that stop someone (sensors do not), as triangles: three corners each, counter-clockwise
// seen from outside, in entity order. Adds to `corners`. Bodies exist after the first step.
void static_triangles(const World& world, std::vector<Vec3>& corners);

// A number that is another one when static_triangles would give something else.
uint64_t static_signature(const World& world);

// Bodies in the World, for tests and dumps.
uint32_t body_count(const World& world);

} // namespace nr::physics
