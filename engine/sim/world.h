#pragma once

// All simulation state lives here (docs/ARQUITETURA.md, section 4.1): entities, tick, RNG and, as the next
// steps arrive, events and physics. Nothing of the simulation is global, so two Worlds can share a process.

#include "data/json.h"
#include "sim/component_table.h"
#include "sim/components.h"
#include "sim/input.h"
#include "sim/rng.h"

#include <entt/entity/registry.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace nr {

inline constexpr uint32_t kTickRate = 60;

struct SnapshotSection {
    std::string name;
    size_t begin = 0;
    size_t end = 0;
};

struct Snapshot {
    std::vector<std::byte> bytes;
    std::vector<SnapshotSection> sections;
};

inline constexpr float kTickSeconds = 1.f / static_cast<float>(kTickRate);

class World {
public:
    explicit World(ComponentTable components, uint64_t seed = 1);
    World(const World&) = delete;
    World& operator=(const World&) = delete;

    // EnTT, used directly. Creating or destroying entities during a tick goes through the *_later functions.
    entt::registry registry;
    Rng rng;
    // Ticks simulated so far. The state after loading is tick 0.
    uint64_t tick = 0;
    // Set by begin_tick; the only way players reach the simulation.
    PlayerCommands players;

    const ComponentTable& components() const { return components_; }

    // Immediately, outside a tick (loading). The name must be new.
    Entity create(std::string name);
    // kNoEntity when there is none.
    Entity find(std::string_view name) const;
    const std::string& name_of(Entity entity) const;

    // Applied by flush(), in the order requested: destructions first, then spawns.
    void destroy_later(Entity entity);
    // `components` is an object as in scene files: {"transform": {...}, "mover": {...}}. The entity is named
    // "<prefix>_<n>", with n counting every spawn of the World.
    void spawn_later(std::string_view prefix, json::Value components);
    void flush();

    // Number of spawns so far; part of the state, because it picks the next name.
    uint64_t spawn_count() const { return spawn_count_; }

    // Snapshot: the whole state in bytes, only between ticks. `out` is reused to avoid allocating every tick.
    // Each section ("world", "entities", "name", then one per component) is recorded so its hash can point
    // at what diverged.
    void save(Snapshot& out) const;
    // Replaces the whole state. Fails, without a partial state, if the snapshot is from another build.
    Result<void> restore(std::span<const std::byte> bytes);

private:
    struct StringHash {
        using is_transparent = void;

        size_t operator()(std::string_view text) const { return std::hash<std::string_view>{}(text); }
    };

    struct PendingSpawn {
        std::string prefix;
        json::Value components;
    };

    ComponentTable components_;
    // Lookup only, never iterated, so its order cannot leak into the simulation.
    std::unordered_map<std::string, Entity, StringHash, std::equal_to<>> names_;
    std::vector<Entity> pending_destroy_;
    std::vector<PendingSpawn> pending_spawn_;
    uint64_t spawn_count_ = 0;
};

// Starts a tick: advances the counter and installs the commands. Slots without a command get a neutral one.
void begin_tick(World& world, std::span<const SlotCommand> commands);

uint64_t hash_snapshot(const Snapshot& snapshot);
uint64_t hash_section(const Snapshot& snapshot, const SnapshotSection& section);

// Reads {"transform": {...}, ...} into the entity. Unknown component names are errors.
Result<void> read_components(World& world, Entity entity, const json::Value& components,
                             const data::ReadContext& context);

} // namespace nr
