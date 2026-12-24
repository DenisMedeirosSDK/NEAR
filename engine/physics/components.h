#pragma once

// Physics components and events. Plain data, written in scenes; the Jolt bodies behind them live in
// engine/physics and never leave it (docs/ARQUITETURA.md, section 7).

#include "core/error.h"
#include "core/math.h"
#include "data/reflect.h"
#include "sim/components.h"

#include <cstdint>

namespace nr::physics {

enum class Motion : uint8_t { Static, Kinematic, Dynamic };
NR_ENUM(Motion, Static, Kinematic, Dynamic)

// The collision layers (docs/ARQUITETURA.md, section 7). Default is "static" for static bodies and "dynamic"
// for the others; the table of which layers touch is in physics.cpp.
enum class Layer : uint8_t { Default, Character, Projectile, Sensor, Debris };
NR_ENUM(Layer, Default, Character, Projectile, Sensor, Debris)

enum class Shape : uint8_t { Box, Sphere, Capsule };
NR_ENUM(Shape, Box, Sphere, Capsule)

// The body's shape, centered on the entity and scaled by its Transform. A capsule stands along Y.
struct Collider {
    Shape shape = Shape::Box;
    Vec3 half_extents{0.5f, 0.5f, 0.5f}; // box
    float radius = 0.5f;                 // sphere and capsule
    float half_height = 0.5f;            // capsule: half the length of the straight part
};
NR_REFLECT(Collider, shape, half_extents, radius, half_height)
Result<void> nr_validate(const Collider& collider);

// An entity with RigidBody, Collider and Transform gets a body on the next physics step. Dynamic bodies write
// their position and rotation back to the Transform; kinematic ones follow it. Changing these fields after
// the body exists has no effect yet.
struct RigidBody {
    Motion motion = Motion::Dynamic;
    Layer layer = Layer::Default;
    float mass = 0.f; // kg; 0 computes it from the shape with the density of water
    float friction = 0.2f;
    float restitution = 0.f;
    float gravity_factor = 1.f;
};
NR_REFLECT(RigidBody, motion, layer, mass, friction, restitution, gravity_factor)
Result<void> nr_validate(const RigidBody& body);

// Someone who walks: a standing capsule that goes where `velocity` says instead of being thrown around by
// forces. It climbs steps and slopes, slides along walls, falls, and pushes dynamic bodies. Rays, sensors
// and other characters see it as a body of the character layer. An entity with Character and Transform gets
// one on the next physics step; it must not have a RigidBody too.
struct Character {
    // As created; changing these later has no effect yet. The Transform's scale does not apply.
    float radius = 0.3f;
    float height = 1.8f;        // meters in all, centered on the entity
    float mass = 70.f;          // kg, felt by what it stands on
    float strength = 300.f;     // newtons at most, against what it walks into
    float max_slope_deg = 50.f; // steeper ground is slid down
    float step_height = 0.4f;   // climbed and descended without jumping
    // Changes all the time. The game writes the velocity it wants before the step, in meters per second:
    // relative to the ground while standing on it, with y > 0 to jump. The step adds gravity and what stops
    // a rise or a fall; walls leave it as it is.
    Vec3 velocity{0.f};
    bool on_ground = false; // written by the step
};
NR_REFLECT(Character, radius, height, mass, strength, max_slope_deg, step_height, velocity, on_ground)
Result<void> nr_validate(const Character& character);

// Two bodies started or stopped touching during the physics step. `a` is the body created first.
struct CollisionBegan {
    Entity a = kNoEntity;
    Entity b = kNoEntity;
};
NR_REFLECT(CollisionBegan, a, b)

struct CollisionEnded {
    Entity a = kNoEntity;
    Entity b = kNoEntity;
};
NR_REFLECT(CollisionEnded, a, b)

} // namespace nr::physics
