#include "physics/physics.h"

#include "core/assert.h"
#include "core/jobs.h"
#include "core/log.h"
#include "physics/jolt.h"
#include "physics/jolt_jobs.h"
#include "sim/world.h"

#include <algorithm>
#include <array>
#include <cstdarg>
#include <cstdio>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <utility>
#include <vector>

namespace nr::physics {

namespace {

// Object layers, and which pairs touch (docs/ARQUITETURA.md, section 7). Debris skips debris and characters;
// projectiles skip projectiles; sensors only notice what moves.
enum ObjectLayer : JPH::ObjectLayer {
    LayerStatic,
    LayerDynamic,
    LayerCharacter,
    LayerProjectile,
    LayerSensor,
    LayerDebris,
    LayerCount
};

constexpr std::array<std::array<bool, LayerCount>, LayerCount> kTouches = {{
    // static dynamic character projectile sensor debris
    {false, true, true, true, false, true},   // static
    {true, true, true, true, true, true},     // dynamic
    {true, true, true, true, true, false},    // character
    {true, true, true, false, false, false},  // projectile
    {false, true, true, false, false, false}, // sensor
    {true, true, false, false, false, false}, // debris
}};

static_assert(
    [] {
        for (size_t a = 0; a < LayerCount; ++a) {
            for (size_t b = 0; b < LayerCount; ++b) {
                if (kTouches[a][b] != kTouches[b][a]) {
                    return false;
                }
            }
        }
        return true;
    }(),
    "the layer table must be symmetric");

// Broad phase trees: what never moves, what moves, and debris on its own.
constexpr std::array<JPH::BroadPhaseLayer, LayerCount> kTree = {
    JPH::BroadPhaseLayer(0), JPH::BroadPhaseLayer(1), JPH::BroadPhaseLayer(1),
    JPH::BroadPhaseLayer(1), JPH::BroadPhaseLayer(1), JPH::BroadPhaseLayer(2),
};
constexpr JPH::uint kTreeCount = 3;

class Trees final : public JPH::BroadPhaseLayerInterface {
public:
    JPH::uint GetNumBroadPhaseLayers() const override { return kTreeCount; }

    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override { return kTree.at(layer); }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer tree) const override {
        constexpr std::array<const char*, kTreeCount> kNames = {"static", "moving", "debris"};
        return kNames.at(static_cast<JPH::BroadPhaseLayer::Type>(tree));
    }
#endif
};

class LayerVsTree final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer tree) const override {
        for (size_t other = 0; other < LayerCount; ++other) {
            if (kTree.at(other) == tree && kTouches.at(layer).at(other)) {
                return true;
            }
        }
        return false;
    }
};

class LayerVsLayer final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override { return kTouches.at(a).at(b); }
};

using BodyPair = std::pair<JPH::uint32, JPH::uint32>;

// One touching pair of sub-shapes, by body id (index and sequence) and sub-shape id; body1 < body2.
struct SubPair {
    JPH::uint32 body1;
    JPH::uint32 sub1;
    JPH::uint32 body2;
    JPH::uint32 sub2;

    BodyPair bodies() const { return {body1, body2}; }

    auto operator<=>(const SubPair&) const = default;
};

// Contact callbacks come from several threads in any order: they only record, and step() sorts.
class ContactRecorder final : public JPH::ContactListener {
public:
    struct Change {
        SubPair pair;
        bool added;
        auto operator<=>(const Change&) const = default;
    };

    void OnContactAdded(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold& manifold,
                        JPH::ContactSettings&) override {
        record(JPH::SubShapeIDPair(a.GetID(), manifold.mSubShapeID1, b.GetID(), manifold.mSubShapeID2), true);
    }

    void OnContactRemoved(const JPH::SubShapeIDPair& pair) override { record(pair, false); }

    // This step's changes, sorted, so the result does not depend on which thread ran first.
    std::vector<Change> take() {
        std::vector<Change> taken;
        taken.swap(changes_);
        std::ranges::sort(taken);
        return taken;
    }

private:
    void record(const JPH::SubShapeIDPair& pair, bool added) {
        SubPair key{pair.GetBody1ID().GetIndexAndSequenceNumber(), pair.GetSubShapeID1().GetValue(),
                    pair.GetBody2ID().GetIndexAndSequenceNumber(), pair.GetSubShapeID2().GetValue()};
        if (key.body2 < key.body1) {
            key = {key.body2, key.sub2, key.body1, key.sub1};
        }
        const std::scoped_lock lock(mutex_);
        changes_.push_back({key, added});
    }

    std::mutex mutex_;
    std::vector<Change> changes_;
};

JPH::Vec3 to_jolt(const Vec3& v) {
    return {v.x, v.y, v.z};
}

JPH::Quat to_jolt(const Quat& q) {
    const std::array<float, 4> xyzw = to_xyzw(q);
    return {xyzw[0], xyzw[1], xyzw[2], xyzw[3]};
}

Vec3 from_jolt(JPH::Vec3Arg v) {
    return {v.GetX(), v.GetY(), v.GetZ()};
}

Quat from_jolt(JPH::QuatArg q) {
    return quat_from_xyzw(q.GetX(), q.GetY(), q.GetZ(), q.GetW());
}

ObjectLayer object_layer(const RigidBody& body) {
    switch (body.layer) {
    case Layer::Default:
        return body.motion == Motion::Static ? LayerStatic : LayerDynamic;
    case Layer::Character:
        return LayerCharacter;
    case Layer::Projectile:
        return LayerProjectile;
    case Layer::Sensor:
        return LayerSensor;
    case Layer::Debris:
        return LayerDebris;
    }
    return LayerDynamic;
}

JPH::EMotionType motion_type(Motion motion) {
    switch (motion) {
    case Motion::Static:
        return JPH::EMotionType::Static;
    case Motion::Kinematic:
        return JPH::EMotionType::Kinematic;
    case Motion::Dynamic:
        return JPH::EMotionType::Dynamic;
    }
    return JPH::EMotionType::Dynamic;
}

void trace(const char* format, ...) {
    std::array<char, 1024> text{};
    va_list args;
    va_start(args, format);
    std::vsnprintf(text.data(), text.size(), format, args);
    va_end(args);
    log::info("physics", "jolt: {}", text.data());
}

#ifdef JPH_ENABLE_ASSERTS
bool jolt_assert(const char* expression, const char* message, const char* file, JPH::uint line) {
    NR_ASSERT(false, "Jolt assert {} at {}:{}: {}", expression, file, line,
              message != nullptr ? message : "");
    return true;
}
#endif

} // namespace

// Everything Jolt keeps for one World. Lives in the registry's context.
struct PhysicsWorld {
    PhysicsWorld(JobSystem& jobs, const Limits& limits)
        : jobs(jobs, JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers)
        , temp(size_t{limits.temp_memory_mb} * 1024 * 1024) {
        system.Init(limits.max_bodies, 0, limits.max_body_pairs, limits.max_contact_constraints, trees,
                    layer_vs_tree, layer_vs_layer);
        system.SetContactListener(&contacts);
        this->limits = limits;
    }

    JoltJobs jobs;
    JPH::TempAllocatorImpl temp;
    Trees trees;
    LayerVsTree layer_vs_tree;
    LayerVsLayer layer_vs_layer;
    ContactRecorder contacts;
    JPH::PhysicsSystem system;
    Limits limits;

    // Bodies by entity, in entity order, and the reverse for contacts. Removed bodies stay in `entities` for
    // one more step, since Jolt reports their lost contacts during the next update.
    std::map<Entity, JPH::BodyID> bodies;
    std::map<JPH::uint32, Entity> entities;
    std::vector<JPH::uint32> removed;
    // Touching sub-shape pairs, and how many per body pair: a body pair begins at 1 and ends at 0. Jolt
    // reports contacts of bodies that fall asleep as removed; those stay in `touching` and also go to
    // `dormant` until the body wakes up (the contact comes back) or is removed.
    std::set<SubPair> touching;
    std::set<SubPair> dormant;
    std::map<BodyPair, int> counts;
    // Equal shapes are shared (docs/OTIMIZACOES.md, section 4).
    std::map<std::array<float, 8>, JPH::RefConst<JPH::Shape>> shapes;
};

namespace {

struct PhysicsContext {
    std::unique_ptr<PhysicsWorld> world;
};

PhysicsWorld* find_physics(World& world) {
    auto* context = world.registry.ctx().find<PhysicsContext>();
    return context != nullptr ? context->world.get() : nullptr;
}

const JPH::Shape* shape_of(PhysicsWorld& physics, const Collider& collider, const Vec3& scale) {
    const std::array<float, 8> key = {static_cast<float>(collider.shape),
                                      collider.half_extents.x,
                                      collider.half_extents.y,
                                      collider.half_extents.z,
                                      collider.shape == Shape::Box ? 0.f : collider.radius,
                                      collider.shape == Shape::Capsule ? collider.half_height : 0.f,
                                      scale.x,
                                      scale.y + 4.f * scale.z}; // distinct enough with the other 7
    if (const auto it = physics.shapes.find(key); it != physics.shapes.end()) {
        return it->second.GetPtr();
    }
    JPH::ShapeSettings::ShapeResult result;
    switch (collider.shape) {
    case Shape::Box: {
        const float convex = std::min({JPH::cDefaultConvexRadius, collider.half_extents.x,
                                       collider.half_extents.y, collider.half_extents.z});
        result = JPH::BoxShapeSettings(to_jolt(collider.half_extents), convex).Create();
        break;
    }
    case Shape::Sphere:
        result = JPH::SphereShapeSettings(collider.radius).Create();
        break;
    case Shape::Capsule:
        result = JPH::CapsuleShapeSettings(collider.half_height, collider.radius).Create();
        break;
    }
    if (result.IsValid() && scale != Vec3{1.f, 1.f, 1.f}) {
        result = JPH::ScaledShapeSettings(result.Get(), to_jolt(scale)).Create();
    }
    // Sizes are validated on load (nr_validate), so a failure here is a bug.
    NR_ASSERT(result.IsValid(), "Jolt rejected a shape: {}",
              result.HasError() ? result.GetError().c_str() : "");
    JPH::RefConst<JPH::Shape> shape = result.Get();
    return physics.shapes.emplace(key, std::move(shape)).first->second.GetPtr();
}

void remove_gone(World& world, PhysicsWorld& physics) {
    // Last step's removed bodies have had their update to report lost contacts.
    for (const JPH::uint32 id : physics.removed) {
        physics.entities.erase(id);
    }
    physics.removed.clear();
    std::vector<JPH::BodyID> gone;
    for (auto it = physics.bodies.begin(); it != physics.bodies.end();) {
        const Entity entity = it->first;
        if (world.registry.valid(entity) && world.registry.all_of<RigidBody, Collider, Transform>(entity)) {
            ++it;
            continue;
        }
        gone.push_back(it->second);
        physics.removed.push_back(it->second.GetIndexAndSequenceNumber());
        it = physics.bodies.erase(it);
    }
    if (!gone.empty()) {
        JPH::BodyInterface& bodies = physics.system.GetBodyInterface();
        bodies.RemoveBodies(gone.data(), static_cast<int>(gone.size()));
        bodies.DestroyBodies(gone.data(), static_cast<int>(gone.size()));
    }
}

void add_new(World& world, PhysicsWorld& physics) {
    std::vector<Entity> fresh;
    for (const Entity entity : world.registry.view<RigidBody, Collider, Transform>()) {
        if (!physics.bodies.contains(entity)) {
            fresh.push_back(entity);
        }
    }
    if (fresh.empty()) {
        return;
    }
    std::ranges::sort(fresh); // creation order decides body ids, so it must not depend on pool order
    JPH::BodyInterface& bodies = physics.system.GetBodyInterface();
    std::vector<JPH::BodyID> ids;
    ids.reserve(fresh.size());
    for (const Entity entity : fresh) {
        const auto& [body, collider, transform] = world.registry.get<RigidBody, Collider, Transform>(entity);
        JPH::BodyCreationSettings settings(shape_of(physics, collider, transform.scale),
                                           to_jolt(transform.position), to_jolt(transform.rotation),
                                           motion_type(body.motion), object_layer(body));
        settings.mFriction = body.friction;
        settings.mRestitution = body.restitution;
        settings.mGravityFactor = body.gravity_factor;
        settings.mIsSensor = body.layer == Layer::Sensor;
        settings.mAllowDynamicOrKinematic = body.motion != Motion::Static;
        if (body.mass > 0.f) {
            settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
            settings.mMassPropertiesOverride.mMass = body.mass;
        }
        settings.mUserData = static_cast<JPH::uint64>(entt::to_integral(entity));
        const JPH::Body* created = bodies.CreateBody(settings);
        NR_ASSERT(created != nullptr, "more than {} bodies; raise physics::Limits::max_bodies (entity '{}')",
                  physics.limits.max_bodies, world.name_of(entity));
        ids.push_back(created->GetID());
        physics.bodies.emplace(entity, created->GetID());
        physics.entities[created->GetID().GetIndexAndSequenceNumber()] = entity;
    }
    // In one batch: adding bodies one by one degrades the broad phase (docs/OTIMIZACOES.md, section 4).
    const int count = static_cast<int>(ids.size());
    JPH::BodyInterface::AddState state = bodies.AddBodiesPrepare(ids.data(), count);
    bodies.AddBodiesFinalize(ids.data(), count, state, JPH::EActivation::Activate);
    if (count >= 64) {
        physics.system.OptimizeBroadPhase();
    }
}

void move_kinematic(World& world, PhysicsWorld& physics) {
    JPH::BodyInterface& bodies = physics.system.GetBodyInterface();
    for (const auto& [entity, id] : physics.bodies) {
        const auto& body = world.registry.get<RigidBody>(entity);
        if (body.motion != Motion::Kinematic) {
            continue;
        }
        const auto& transform = world.registry.get<Transform>(entity);
        bodies.MoveKinematic(id, to_jolt(transform.position), to_jolt(transform.rotation), kTickSeconds);
    }
}

void write_back(World& world, PhysicsWorld& physics) {
    const JPH::BodyInterface& bodies = physics.system.GetBodyInterfaceNoLock();
    for (const auto& [entity, id] : physics.bodies) {
        if (world.registry.get<RigidBody>(entity).motion != Motion::Dynamic || !bodies.IsActive(id)) {
            continue;
        }
        JPH::RVec3 position;
        JPH::Quat rotation;
        bodies.GetPositionAndRotation(id, position, rotation);
        auto& transform = world.registry.get<Transform>(entity);
        transform.position = from_jolt(position);
        transform.rotation = from_jolt(rotation);
    }
}

void emit_contacts(World& world, PhysicsWorld& physics) {
    const JPH::BodyInterface& bodies = physics.system.GetBodyInterfaceNoLock();
    const auto exists = [&](JPH::uint32 id) { return bodies.IsAdded(JPH::BodyID(id)); };
    const auto awake = [&](JPH::uint32 id) { return exists(id) && bodies.IsActive(JPH::BodyID(id)); };
    const auto asleep = [&](const SubPair& pair) {
        return exists(pair.body1) && exists(pair.body2) && !awake(pair.body1) && !awake(pair.body2);
    };

    std::map<BodyPair, int> before; // counts of the body pairs this step changed
    const auto count = [&](BodyPair pair) {
        const auto it = physics.counts.find(pair);
        return it != physics.counts.end() ? it->second : 0;
    };
    const auto insert = [&](const SubPair& pair) {
        before.try_emplace(pair.bodies(), count(pair.bodies()));
        if (physics.touching.insert(pair).second) {
            ++physics.counts[pair.bodies()];
        }
    };
    const auto erase = [&](const SubPair& pair) {
        before.try_emplace(pair.bodies(), count(pair.bodies()));
        if (physics.touching.erase(pair) > 0 && --physics.counts[pair.bodies()] == 0) {
            physics.counts.erase(pair.bodies());
        }
    };

    std::set<SubPair> added;
    for (const ContactRecorder::Change& change : physics.contacts.take()) {
        if (change.added) {
            insert(change.pair);
            added.insert(change.pair);
            physics.dormant.erase(change.pair);
        } else if (asleep(change.pair)) {
            physics.dormant.insert(change.pair); // fell asleep touching: still touching
        } else {
            erase(change.pair);
            physics.dormant.erase(change.pair);
        }
    }
    // A body that woke up without the contact coming back, or that is gone, is no longer touching.
    for (auto it = physics.dormant.begin(); it != physics.dormant.end();) {
        if (asleep(*it)) {
            ++it;
            continue;
        }
        if (!added.contains(*it)) {
            erase(*it);
        }
        it = physics.dormant.erase(it);
    }

    for (const auto& [pair, was] : before) {
        const int now = count(pair);
        const auto a = physics.entities.find(pair.first);
        const auto b = physics.entities.find(pair.second);
        if (a == physics.entities.end() || b == physics.entities.end()) {
            continue;
        }
        if (was == 0 && now > 0) {
            emit(world, CollisionBegan{a->second, b->second});
        } else if (was > 0 && now == 0) {
            emit(world, CollisionEnded{a->second, b->second});
        }
    }
}

} // namespace

void initialize() {
    static std::once_flag once; // process-wide library setup, not simulation state
    std::call_once(once, [] {
        JPH::RegisterDefaultAllocator();
        JPH::Trace = trace;
        JPH_IF_ENABLE_ASSERTS(JPH::AssertFailed = jolt_assert;)
        JPH::Factory::sInstance = new JPH::Factory(); // NOLINT(cppcoreguidelines-owning-memory): Jolt owns it
        JPH::RegisterTypes();
    });
}

void attach(World& world, JobSystem& jobs, const Limits& limits) {
    NR_ASSERT(JPH::Factory::sInstance != nullptr, "call nr::physics::initialize() before attach");
    NR_ASSERT(find_physics(world) == nullptr, "the World already has physics");
    world.registry.ctx().emplace<PhysicsContext>(std::make_unique<PhysicsWorld>(jobs, limits));
}

void step(World& world) {
    PhysicsWorld* physics = find_physics(world);
    if (physics == nullptr) {
        NR_ASSERT(world.registry.view<RigidBody>().empty(),
                  "the World has rigid bodies but no physics; call nr::physics::attach after creating it");
        return;
    }
    remove_gone(world, *physics);
    add_new(world, *physics);
    move_kinematic(world, *physics);
    const JPH::EPhysicsUpdateError error =
        physics->system.Update(kTickSeconds, 1, &physics->temp, &physics->jobs);
    NR_ASSERT(error == JPH::EPhysicsUpdateError::None,
              "physics step ran out of room (error bits {:#x}); raise physics::Limits (max_body_pairs, "
              "max_contact_constraints)",
              static_cast<uint32_t>(error));
    write_back(world, *physics);
    emit_contacts(world, *physics);
}

uint32_t body_count(const World& world) {
    const auto* context = world.registry.ctx().find<PhysicsContext>();
    return context != nullptr ? context->world->system.GetNumBodies() : 0;
}

} // namespace nr::physics
