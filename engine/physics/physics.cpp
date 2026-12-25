#include "physics/physics.h"

#include "core/assert.h"
#include "core/hash.h"
#include "core/jobs.h"
#include "core/log.h"
#include "data/binary.h"
#include "physics/jolt.h"
#include "physics/jolt_jobs.h"
#include "sim/world.h"

#include <algorithm>
#include <array>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <memory_resource>
#include <mutex>
#include <set>
#include <span>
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
    ContactRecorder() {
        constexpr size_t kUsualChanges = 1024;
        changes_.reserve(kUsualChanges);
        taken_.reserve(kUsualChanges);
    }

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

    // This step's changes, sorted, so the result does not depend on which thread ran first. Valid until the
    // next call.
    std::span<const Change> take() {
        taken_.clear();
        taken_.swap(changes_);
        std::ranges::sort(taken_);
        return taken_;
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
    std::vector<Change> taken_; // keeps its memory for the next step
};

JPH::Vec3 to_jolt(const Vec3& v) {
    return {v.x, v.y, v.z};
}

JPH::Quat to_jolt(const Quat& q) {
    const std::array<float, 4> xyzw = to_xyzw(q);
    return {xyzw[0], xyzw[1], xyzw[2], xyzw[3]};
}

Vec3 horizontal(const Vec3& v) {
    return {v.x, 0.f, v.z};
}

// Characters slide down any slope under gravity, however gentle: this holds the ones that want to stand.
class StandStill final : public JPH::CharacterContactListener {
public:
    bool standing = false; // the character being moved

    void OnContactSolve(const JPH::CharacterVirtual* character, const JPH::BodyID&, const JPH::SubShapeID&,
                        JPH::RVec3Arg, JPH::Vec3Arg normal, JPH::Vec3Arg contact_velocity,
                        const JPH::PhysicsMaterial*, JPH::Vec3Arg, JPH::Vec3& velocity) override {
        if (standing && contact_velocity.IsNearZero() && !character->IsSlopeTooSteep(normal)) {
            velocity = JPH::Vec3::sZero();
        }
    }
};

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

// A body as it was created. Later changes to the components do not reach the body, so recreating it after a
// snapshot uses these, not the components.
struct BodyRecord {
    JPH::BodyID id;
    RigidBody body;
    Collider collider;
    Vec3 scale{1.f, 1.f, 1.f};
};

// A character as it was created, like BodyRecord. `id` is its body in the world, which only follows it.
struct CharacterRecord {
    JPH::BodyID id;
    Character settings;
    JPH::Ref<JPH::CharacterVirtual> character;
};

// Everything Jolt keeps for one World. Lives in the registry's context. One per World, so its padding does
// not matter; the fields stay in the order that reads best.
struct PhysicsWorld { // NOLINT(clang-analyzer-optin.performance.Padding)

    PhysicsWorld(JobSystem& pool, const Limits& bounds)
        : engine_jobs(pool)
        , limits(bounds)
        , jobs(pool, JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers)
        , temp(size_t{bounds.temp_memory_mb} * 1024 * 1024) {
        system.Init(bounds.max_bodies, 0, bounds.max_body_pairs, bounds.max_contact_constraints, trees,
                    layer_vs_tree, layer_vs_layer);
        system.SetContactListener(&contacts);
    }

    JobSystem& engine_jobs;
    Limits limits;
    JoltJobs jobs;
    JPH::TempAllocatorImpl temp;
    Trees trees;
    LayerVsTree layer_vs_tree;
    LayerVsLayer layer_vs_layer;
    ContactRecorder contacts;
    JPH::PhysicsSystem system;

    // Bodies by entity, in entity order, and the reverse for contacts. Bodies removed in this step stay in
    // `entities` until it ends, since Jolt reports their lost contacts during the update.
    std::map<Entity, BodyRecord> bodies;
    std::map<JPH::uint32, Entity> entities;
    std::vector<JPH::uint32> removed;
    // Body ids are chosen here, not by Jolt, so a snapshot can recreate the same ones: free indices (last
    // freed first) and the sequence number each index is at.
    std::vector<JPH::uint32> free_indices;
    std::vector<JPH::uint8> sequences;
    // Contacts come and go every step: their nodes are reused instead of going back to the heap.
    std::pmr::monotonic_buffer_resource contact_memory{size_t{64} * 1024};
    std::pmr::unsynchronized_pool_resource contact_nodes{&contact_memory};
    // Touching sub-shape pairs, and how many per body pair: a body pair begins at 1 and ends at 0. Jolt
    // reports contacts of bodies that fall asleep as removed; those stay in `touching` and also go to
    // `dormant` until the body wakes up (the contact comes back) or is removed.
    std::pmr::set<SubPair> touching{&contact_nodes};
    std::pmr::set<SubPair> dormant{&contact_nodes};
    std::pmr::map<BodyPair, int> counts{&contact_nodes};
    // Equal shapes are shared (docs/OTIMIZACOES.md, section 4).
    std::map<std::array<float, 8>, JPH::RefConst<JPH::Shape>> shapes;
    StandStill stand_still;
    // In entity order, which is the order they move in. After `system`, because they remove their bodies.
    std::map<Entity, CharacterRecord> characters;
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

JPH::BodyID allocate_id(PhysicsWorld& physics, const World& world, Entity entity) {
    JPH::uint32 index = 0;
    if (!physics.free_indices.empty()) {
        index = physics.free_indices.back();
        physics.free_indices.pop_back();
    } else {
        index = static_cast<JPH::uint32>(physics.sequences.size());
        NR_ASSERT(index < physics.limits.max_bodies,
                  "more than {} bodies; raise physics::Limits::max_bodies (entity '{}')",
                  physics.limits.max_bodies, world.name_of(entity));
        physics.sequences.push_back(0);
    }
    return JPH::BodyID(index, physics.sequences[index]);
}

void release_id(PhysicsWorld& physics, JPH::BodyID id) {
    const JPH::uint32 index = id.GetIndex();
    physics.sequences[index] = static_cast<JPH::uint8>(physics.sequences[index] + 1);
    physics.free_indices.push_back(index);
}

JPH::BodyCreationSettings settings_of(PhysicsWorld& physics, Entity entity, const BodyRecord& record,
                                      const Transform& transform) {
    const RigidBody& body = record.body;
    JPH::BodyCreationSettings settings(shape_of(physics, record.collider, record.scale),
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
    return settings;
}

// Creates and adds the bodies of `records`, with their ids, in one batch: adding bodies one by one degrades
// the broad phase (docs/OTIMIZACOES.md, section 4).
void add_bodies(World& world, PhysicsWorld& physics, std::span<const std::pair<Entity, BodyRecord>> records,
                JPH::EActivation activation) {
    if (records.empty()) {
        return;
    }
    JPH::BodyInterface& bodies = physics.system.GetBodyInterface();
    std::vector<JPH::BodyID> ids;
    ids.reserve(records.size());
    for (const auto& [entity, record] : records) {
        const JPH::Body* created = bodies.CreateBodyWithID(
            record.id, settings_of(physics, entity, record, world.registry.get<Transform>(entity)));
        NR_ASSERT(created != nullptr, "Jolt refused body {} of entity '{}'",
                  record.id.GetIndexAndSequenceNumber(), world.name_of(entity));
        ids.push_back(record.id);
        physics.entities[record.id.GetIndexAndSequenceNumber()] = entity;
    }
    const int count = static_cast<int>(ids.size());
    JPH::BodyInterface::AddState state = bodies.AddBodiesPrepare(ids.data(), count);
    bodies.AddBodiesFinalize(ids.data(), count, state, activation);
    if (count >= 64) {
        physics.system.OptimizeBroadPhase();
    }
}

void make_character(World& world, PhysicsWorld& physics, Entity entity, CharacterRecord& record) {
    const Character& from = record.settings;
    const float half_height = from.height / 2.f - from.radius;
    const JPH::Shape* shape = shape_of(
        physics, {.shape = Shape::Capsule, .radius = from.radius, .half_height = half_height}, Vec3(1.f));
    JPH::CharacterVirtualSettings settings;
    settings.mID = JPH::CharacterID(record.id.GetIndexAndSequenceNumber()); // Jolt would count globally
    settings.mShape = shape;
    settings.mMass = from.mass;
    settings.mMaxStrength = from.strength;
    settings.mMaxSlopeAngle = deg_to_rad(from.max_slope_deg);
    // Only what touches the lower round end can hold it up.
    settings.mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), half_height);
    settings.mInnerBodyShape = shape;
    settings.mInnerBodyIDOverride = record.id;
    settings.mInnerBodyLayer = LayerCharacter;
    record.character = new JPH::CharacterVirtual(
        &settings, to_jolt(world.registry.get<Transform>(entity).position), JPH::Quat::sIdentity(),
        static_cast<JPH::uint64>(entt::to_integral(entity)), &physics.system);
    NR_ASSERT(record.character->GetInnerBodyID() == record.id, "Jolt refused the body of character '{}'",
              world.name_of(entity));
    record.character->SetListener(&physics.stand_still);
    physics.entities[record.id.GetIndexAndSequenceNumber()] = entity;
}

void remove_gone(World& world, PhysicsWorld& physics) {
    std::vector<JPH::BodyID> gone;
    for (auto it = physics.bodies.begin(); it != physics.bodies.end();) {
        const Entity entity = it->first;
        if (world.registry.valid(entity) && world.registry.all_of<RigidBody, Collider, Transform>(entity)) {
            ++it;
            continue;
        }
        gone.push_back(it->second.id);
        physics.removed.push_back(it->second.id.GetIndexAndSequenceNumber());
        it = physics.bodies.erase(it);
    }
    if (!gone.empty()) {
        JPH::BodyInterface& bodies = physics.system.GetBodyInterface();
        bodies.RemoveBodies(gone.data(), static_cast<int>(gone.size()));
        bodies.DestroyBodies(gone.data(), static_cast<int>(gone.size()));
        for (const JPH::BodyID id : gone) {
            release_id(physics, id);
        }
    }
    for (auto it = physics.characters.begin(); it != physics.characters.end();) {
        if (world.registry.valid(it->first) && world.registry.all_of<Character, Transform>(it->first)) {
            ++it;
            continue;
        }
        const JPH::BodyID id = it->second.id;
        it = physics.characters.erase(it); // and its body
        physics.removed.push_back(id.GetIndexAndSequenceNumber());
        release_id(physics, id);
    }
}

void add_new(World& world, PhysicsWorld& physics) {
    std::vector<std::pair<Entity, BodyRecord>> fresh;
    for (const auto [entity, body, collider, transform] :
         world.registry.view<RigidBody, Collider, Transform>().each()) {
        if (!physics.bodies.contains(entity)) {
            fresh.push_back({entity, BodyRecord{{}, body, collider, transform.scale}});
        }
    }
    // Creation order decides body ids, so it must not depend on the order of the pools.
    std::ranges::sort(fresh, {}, &std::pair<Entity, BodyRecord>::first);
    for (auto& [entity, record] : fresh) {
        record.id = allocate_id(physics, world, entity);
        physics.bodies.emplace(entity, record);
    }
    add_bodies(world, physics, fresh, JPH::EActivation::Activate);

    std::vector<Entity> walkers;
    for (const auto [entity, character, transform] : world.registry.view<Character, Transform>().each()) {
        if (!physics.characters.contains(entity)) {
            NR_ASSERT(!world.registry.all_of<RigidBody>(entity),
                      "entity '{}' has both character and rigid_body; keep one", world.name_of(entity));
            walkers.push_back(entity);
        }
    }
    std::ranges::sort(walkers);
    for (const Entity entity : walkers) {
        CharacterRecord& record = physics.characters[entity];
        record.id = allocate_id(physics, world, entity);
        record.settings = world.registry.get<Character>(entity);
        make_character(world, physics, entity, record);
    }
}

void move_kinematic(World& world, PhysicsWorld& physics) {
    JPH::BodyInterface& bodies = physics.system.GetBodyInterface();
    for (const auto& [entity, record] : physics.bodies) {
        if (record.body.motion != Motion::Kinematic) {
            continue;
        }
        const auto& transform = world.registry.get<Transform>(entity);
        bodies.MoveKinematic(record.id, to_jolt(transform.position), to_jolt(transform.rotation),
                             kTickSeconds);
    }
}

void move_character(World& world, PhysicsWorld& physics, Entity entity, CharacterRecord& record) {
    const Vec3 fall = from_jolt(physics.system.GetGravity()) * kTickSeconds;
    JPH::CharacterVirtual& body = *record.character;
    auto& character = world.registry.get<Character>(entity);
    auto& transform = world.registry.get<Transform>(entity);
    const Vec3 start = transform.position;
    Vec3 ground{0.f};
    if (from_jolt(body.GetPosition()) != start) {
        body.SetPosition(to_jolt(start)); // the game put it somewhere else
    } else if (character.on_ground) {
        body.UpdateGroundVelocity();
        ground = from_jolt(body.GetGroundVelocity());
    }
    const Vec3 wanted = character.velocity + ground + fall;
    physics.stand_still.standing = horizontal(character.velocity) == Vec3(0.f);

    JPH::CharacterVirtual::ExtendedUpdateSettings steps;
    steps.mWalkStairsStepUp = {0.f, record.settings.step_height, 0.f};
    steps.mStickToFloorStepDown = {0.f, -record.settings.step_height, 0.f};
    body.SetLinearVelocity(to_jolt(wanted));
    body.ExtendedUpdate(kTickSeconds, physics.system.GetGravity(), steps,
                        physics.system.GetDefaultBroadPhaseLayerFilter(LayerCharacter),
                        physics.system.GetDefaultLayerFilter(LayerCharacter), {}, {}, physics.temp);
    transform.position = from_jolt(body.GetPosition());

    const bool stood = character.on_ground;
    const bool rising = wanted.y - ground.y > 0.1f; // a jump still touches the ground in its first tick
    character.on_ground = !rising && body.GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround;
    if (character.on_ground) {
        if (!stood) {
            character.velocity = wanted - from_jolt(body.GetGroundVelocity());
        }
        character.velocity.y = 0.f;
    } else {
        character.velocity = wanted;
        // A ceiling ends a jump, and what slows a fall slows it for good.
        const float climbed = (transform.position.y - start.y) / kTickSeconds;
        character.velocity.y =
            wanted.y > 0.f ? std::clamp(climbed, 0.f, wanted.y) : std::clamp(climbed, wanted.y, 0.f);
    }
}

// Before Jolt's step, so that what they push and stand on answers in the same tick.
void move_characters(World& world, PhysicsWorld& physics) {
    for (auto& [entity, record] : physics.characters) {
        move_character(world, physics, entity, record);
    }
}

void forget_removed(PhysicsWorld& physics) {
    for (const JPH::uint32 id : physics.removed) {
        physics.entities.erase(id);
    }
    physics.removed.clear();
}

void write_back(World& world, PhysicsWorld& physics) {
    const JPH::BodyInterface& bodies = physics.system.GetBodyInterfaceNoLock();
    for (const auto& [entity, record] : physics.bodies) {
        if (record.body.motion != Motion::Dynamic || !bodies.IsActive(record.id)) {
            continue;
        }
        JPH::RVec3 position;
        JPH::Quat rotation;
        bodies.GetPositionAndRotation(record.id, position, rotation);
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

    std::pmr::map<BodyPair, int> before(&physics.contact_nodes); // counts of the body pairs this step changed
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

    std::pmr::set<SubPair> added(&physics.contact_nodes);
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

// Jolt's state recorder over the snapshot's bytes, without the copies of its string stream.
class ByteRecorder final : public JPH::StateRecorder {
public:
    explicit ByteRecorder(data::BinaryWriter& out)
        : out_(&out) {}

    explicit ByteRecorder(std::span<const std::byte> in)
        : in_(in) {}

    void WriteBytes(const void* data, size_t size) override { out_->raw(data, size); }

    void ReadBytes(void* data, size_t size) override {
        if (failed_ || size > in_.size() - position_) {
            failed_ = true;
            std::memset(data, 0, size);
            return;
        }
        std::memcpy(data, in_.data() + position_, size);
        position_ += size;
    }

    bool IsEOF() const override { return position_ >= in_.size(); }

    bool IsFailed() const override { return failed_; }

private:
    data::BinaryWriter* out_ = nullptr;
    std::span<const std::byte> in_;
    size_t position_ = 0;
    bool failed_ = false;
};

void save_pair(data::BinaryWriter& out, const SubPair& pair) {
    out.pod(pair.body1);
    out.pod(pair.sub1);
    out.pod(pair.body2);
    out.pod(pair.sub2);
}

SubPair load_pair(data::BinaryReader& in) {
    SubPair pair{};
    pair.body1 = in.pod<JPH::uint32>();
    pair.sub1 = in.pod<JPH::uint32>();
    pair.body2 = in.pod<JPH::uint32>();
    pair.sub2 = in.pod<JPH::uint32>();
    return pair;
}

const PhysicsWorld& physics_of(const World& world) {
    const auto* context = world.registry.ctx().find<PhysicsContext>();
    NR_ASSERT(context != nullptr, "physics state part without physics");
    return *context->world;
}

// The "physics" snapshot section: the bodies as created, the id allocator, who touches whom, then Jolt's own
// state (positions, velocities, sleep, contact cache), prefixed by its size.
void save_part(const World& world, data::BinaryWriter& out) {
    const PhysicsWorld& physics = physics_of(world);
    NR_ASSERT(physics.removed.empty(), "snapshot in the middle of a physics step");
    out.pod(static_cast<uint32_t>(physics.bodies.size()));
    for (const auto& [entity, record] : physics.bodies) {
        out.pod(entity);
        out.pod(record.id.GetIndexAndSequenceNumber());
        data::save(out, record.body);
        data::save(out, record.collider);
        data::save(out, record.scale);
    }
    out.pod(static_cast<uint32_t>(physics.free_indices.size()));
    for (const JPH::uint32 index : physics.free_indices) {
        out.pod(index);
    }
    out.pod(static_cast<uint32_t>(physics.sequences.size()));
    out.raw(physics.sequences.data(), physics.sequences.size());
    for (const std::pmr::set<SubPair>* pairs : {&physics.touching, &physics.dormant}) {
        out.pod(static_cast<uint32_t>(pairs->size()));
        for (const SubPair& pair : *pairs) {
            save_pair(out, pair);
        }
    }
    out.pod(static_cast<uint32_t>(physics.characters.size()));
    for (const auto& [entity, record] : physics.characters) {
        out.pod(entity);
        out.pod(record.id.GetIndexAndSequenceNumber());
        data::save(out, record.settings);
    }
    const size_t size_at = out.bytes.size();
    out.pod(uint32_t{0});
    ByteRecorder recorder(out);
    physics.system.SaveState(recorder);
    for (const auto& [entity, record] : physics.characters) {
        record.character->SaveState(recorder);
    }
    const auto size = static_cast<uint32_t>(out.bytes.size() - size_at - sizeof(uint32_t));
    std::memcpy(out.bytes.data() + size_at, &size, sizeof(size));
}

// Jolt cannot undo bodies created or removed after the snapshot, and body ids must match: so a new physics
// system is built with the saved bodies and ids, and Jolt's state is restored into it.
Result<void> load_part(World& world, data::BinaryReader& in) {
    auto& context = world.registry.ctx().get<PhysicsContext>();
    auto physics = std::make_unique<PhysicsWorld>(context.world->engine_jobs, context.world->limits);

    const auto count = in.pod<uint32_t>();
    if (count > in.remaining()) {
        return fail("physics section is damaged");
    }
    std::vector<std::pair<Entity, BodyRecord>> records(count);
    for (auto& [entity, record] : records) {
        entity = in.pod<Entity>();
        record.id = JPH::BodyID(in.pod<JPH::uint32>());
        data::load(in, record.body);
        data::load(in, record.collider);
        data::load(in, record.scale);
        if (!in.failed() && !world.registry.all_of<Transform>(entity)) {
            return fail("physics body {} belongs to no entity with a transform",
                        record.id.GetIndexAndSequenceNumber());
        }
    }
    const auto free_count = in.pod<uint32_t>();
    if (free_count > in.remaining()) {
        return fail("physics section is damaged");
    }
    physics->free_indices.resize(free_count);
    for (JPH::uint32& index : physics->free_indices) {
        index = in.pod<JPH::uint32>();
    }
    const auto sequence_count = in.pod<uint32_t>();
    if (sequence_count > in.remaining() || sequence_count > physics->limits.max_bodies) {
        return fail("physics section is damaged");
    }
    physics->sequences.resize(sequence_count);
    in.raw(physics->sequences.data(), sequence_count);
    for (std::pmr::set<SubPair>* pairs : {&physics->touching, &physics->dormant}) {
        const auto pair_count = in.pod<uint32_t>();
        for (uint32_t i = 0; i < pair_count && !in.failed(); ++i) {
            pairs->insert(load_pair(in));
        }
    }
    for (const SubPair& pair : physics->touching) {
        ++physics->counts[pair.bodies()];
    }
    const auto character_count = in.pod<uint32_t>();
    if (character_count > in.remaining()) {
        return fail("physics section is damaged");
    }
    for (uint32_t i = 0; i < character_count && !in.failed(); ++i) {
        const auto entity = in.pod<Entity>();
        CharacterRecord& record = physics->characters[entity];
        record.id = JPH::BodyID(in.pod<JPH::uint32>());
        data::load(in, record.settings);
        if (!in.failed() && !world.registry.all_of<Character, Transform>(entity)) {
            return fail("physics character {} belongs to no entity with character and transform",
                        record.id.GetIndexAndSequenceNumber());
        }
    }
    const auto jolt_size = in.pod<uint32_t>();
    if (in.failed() || jolt_size > in.remaining()) {
        return fail("physics section is damaged");
    }
    std::vector<std::byte> jolt(jolt_size);
    in.raw(jolt.data(), jolt.size());

    add_bodies(world, *physics, records, JPH::EActivation::DontActivate);
    for (auto& [entity, record] : records) {
        physics->bodies.emplace(entity, record);
    }
    for (auto& [entity, record] : physics->characters) {
        make_character(world, *physics, entity, record);
    }
    ByteRecorder recorder(jolt);
    bool restored = physics->system.RestoreState(recorder);
    for (auto& [entity, record] : physics->characters) {
        record.character->RestoreState(recorder);
    }
    restored = restored && !recorder.IsFailed() && recorder.IsEOF();
    if (!restored) {
        return fail("Jolt could not restore its state; the snapshot is damaged or from another build");
    }
    context.world = std::move(physics);
    return {};
}

bool stops_someone(const RigidBody& body) {
    return body.motion == Motion::Static && body.layer != Layer::Sensor;
}

// The body's shape where it is now, three corners for each triangle.
void add_triangles(const JPH::BodyInterface& bodies, JPH::BodyID id, std::vector<Vec3>& corners) {
    constexpr int kBatch = 256;
    std::array<JPH::Float3, size_t{3} * kBatch> batch;
    const JPH::TransformedShape shape = bodies.GetTransformedShape(id);
    JPH::TransformedShape::GetTrianglesContext triangles;
    shape.GetTrianglesStart(triangles, JPH::AABox::sBiggest(), JPH::RVec3::sZero());
    for (int count = 0; (count = shape.GetTrianglesNext(triangles, kBatch, batch.data())) > 0;) {
        for (size_t i = 0; i < static_cast<size_t>(count) * 3; ++i) {
            corners.emplace_back(batch[i].x, batch[i].y, batch[i].z);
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
    world.add_state_part({"physics", save_part, load_part});
}

void step(World& world) {
    PhysicsWorld* physics = find_physics(world);
    if (physics == nullptr) {
        NR_ASSERT(
            world.registry.view<RigidBody>().empty() && world.registry.view<Character>().empty(),
            "the World has bodies or characters but no physics; call nr::physics::attach after creating "
            "it");
        return;
    }
    remove_gone(world, *physics);
    add_new(world, *physics);
    move_kinematic(world, *physics);
    move_characters(world, *physics);
    const JPH::EPhysicsUpdateError error =
        physics->system.Update(kTickSeconds, 1, &physics->temp, &physics->jobs);
    NR_ASSERT(error == JPH::EPhysicsUpdateError::None,
              "physics step ran out of room (error bits {:#x}); raise physics::Limits (max_body_pairs, "
              "max_contact_constraints)",
              static_cast<uint32_t>(error));
    write_back(world, *physics);
    emit_contacts(world, *physics);
    // Their lost contacts were reported in this update; nothing refers to them any more.
    forget_removed(*physics);
}

void follow(World& world) {
    PhysicsWorld* physics = find_physics(world);
    if (physics == nullptr) {
        return;
    }
    remove_gone(world, *physics);
    add_new(world, *physics);
    forget_removed(*physics);
    JPH::BodyInterface& bodies = physics->system.GetBodyInterface();
    for (const auto& [entity, record] : physics->bodies) {
        if (record.body.motion != Motion::Static) {
            const auto& transform = world.registry.get<Transform>(entity);
            bodies.SetPositionRotationAndVelocity(record.id, to_jolt(transform.position),
                                                  to_jolt(transform.rotation), JPH::Vec3::sZero(),
                                                  JPH::Vec3::sZero());
        }
    }
    for (auto& [entity, record] : physics->characters) {
        record.character->SetPosition(to_jolt(world.registry.get<Transform>(entity).position));
    }
    // What each one stands on, which its next move starts from. After all of them are in place.
    for (auto& [entity, record] : physics->characters) {
        record.character->RefreshContacts(physics->system.GetDefaultBroadPhaseLayerFilter(LayerCharacter),
                                          physics->system.GetDefaultLayerFilter(LayerCharacter), {}, {},
                                          physics->temp);
    }
}

void move_alone(World& world, Entity character) {
    PhysicsWorld* physics = find_physics(world);
    if (physics == nullptr) {
        return;
    }
    if (const auto found = physics->characters.find(character); found != physics->characters.end()) {
        move_character(world, *physics, character, found->second);
    }
}

void static_triangles(const World& world, std::vector<Vec3>& corners) {
    if (const auto* context = world.registry.ctx().find<PhysicsContext>()) {
        for (const auto& [entity, record] : context->world->bodies) {
            if (stops_someone(record.body)) {
                add_triangles(context->world->system.GetBodyInterface(), record.id, corners);
            }
        }
    }
}

uint64_t static_signature(const World& world) {
    const auto* context = world.registry.ctx().find<PhysicsContext>();
    uint64_t signature = 0;
    if (context == nullptr) {
        return signature;
    }
    const JPH::BodyInterface& bodies = context->world->system.GetBodyInterface();
    for (const auto& [entity, record] : context->world->bodies) {
        if (!stops_someone(record.body)) {
            continue;
        }
        JPH::RVec3 position;
        JPH::Quat rotation;
        bodies.GetPositionAndRotation(record.id, position, rotation);
        const Collider& collider = record.collider;
        const std::array<float, 16> numbers = {
            static_cast<float>(collider.shape),
            collider.half_extents.x,
            collider.half_extents.y,
            collider.half_extents.z,
            collider.radius,
            collider.half_height,
            record.scale.x,
            record.scale.y,
            record.scale.z,
            position.GetX(),
            position.GetY(),
            position.GetZ(),
            rotation.GetX(),
            rotation.GetY(),
            rotation.GetZ(),
            rotation.GetW(),
        };
        signature = hash_bytes(std::as_bytes(std::span(numbers)), signature);
    }
    return signature;
}

void debug_lines(const World& world, std::vector<DebugLine>& lines) {
    const auto* context = world.registry.ctx().find<PhysicsContext>();
    if (context == nullptr) {
        return;
    }
    const PhysicsWorld& physics = *context->world;
    const JPH::BodyInterface& bodies = physics.system.GetBodyInterface();
    std::vector<Vec3> corners;
    const auto add = [&](JPH::BodyID id, DebugKind kind) {
        corners.clear();
        add_triangles(bodies, id, corners);
        for (size_t i = 0; i < corners.size(); ++i) {
            lines.push_back({.from = corners[i], .to = corners[i % 3 == 2 ? i - 2 : i + 1], .kind = kind});
        }
    };
    for (const auto& [entity, record] : physics.bodies) {
        DebugKind kind = DebugKind::Static;
        if (record.body.layer == Layer::Sensor) {
            kind = DebugKind::Sensor;
        } else if (record.body.motion == Motion::Kinematic) {
            kind = DebugKind::Kinematic;
        } else if (record.body.motion == Motion::Dynamic) {
            kind = bodies.IsActive(record.id) ? DebugKind::Awake : DebugKind::Asleep;
        }
        add(record.id, kind);
    }
    for (const auto& [entity, record] : physics.characters) {
        add(record.id, DebugKind::Kinematic);
    }
}

void place(World& world, Entity entity, const Vec3& position, const Quat& rotation, const Vec3& velocity) {
    auto& transform = world.registry.get<Transform>(entity);
    transform.position = position;
    transform.rotation = rotation;
    if (auto* character = world.registry.try_get<Character>(entity)) {
        character->velocity = velocity; // the next step sees that it moved
        character->on_ground = false;
    }
    PhysicsWorld* physics = find_physics(world);
    if (physics == nullptr) {
        return;
    }
    const auto it = physics->bodies.find(entity);
    if (it != physics->bodies.end()) { // otherwise it is created where the Transform is
        JPH::BodyInterface& bodies = physics->system.GetBodyInterface();
        bodies.SetPositionRotationAndVelocity(it->second.id, to_jolt(position), to_jolt(rotation),
                                              to_jolt(velocity), JPH::Vec3::sZero());
        if (it->second.body.motion == Motion::Dynamic) {
            bodies.ActivateBody(it->second.id);
        }
    }
}

float free_path(const World& world, const Vec3& from, const Vec3& to, float radius) {
    const auto* context = world.registry.ctx().find<PhysicsContext>();
    if (context == nullptr || from == to) {
        return 1.f;
    }
    JPH::SphereShape ball(radius);
    ball.SetEmbedded(); // on the stack, not counted
    const JPH::RShapeCast cast(&ball, JPH::Vec3::sReplicate(1.f), JPH::RMat44::sTranslation(to_jolt(from)),
                               to_jolt(to - from));
    JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> closest;
    context->world->system.GetNarrowPhaseQuery().CastShape(
        cast, {}, JPH::RVec3::sZero(), closest, JPH::SpecifiedBroadPhaseLayerFilter(kTree[LayerStatic]),
        JPH::SpecifiedObjectLayerFilter(LayerStatic));
    return closest.HadHit() ? closest.mHit.mFraction : 1.f;
}

uint32_t body_count(const World& world) {
    const auto* context = world.registry.ctx().find<PhysicsContext>();
    return context != nullptr ? context->world->system.GetNumBodies() : 0;
}

} // namespace nr::physics
