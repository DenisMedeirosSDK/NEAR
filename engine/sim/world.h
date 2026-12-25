#pragma once

// All simulation state lives here (docs/ARQUITETURA.md, section 4.1): entities, tick, RNG and, as the next
// steps arrive, events and physics. Nothing of the simulation is global, so two Worlds can share a process.

#include "core/assert.h"
#include "data/json.h"
#include "sim/assets.h"
#include "sim/component_table.h"
#include "sim/components.h"
#include "sim/events.h"
#include "sim/input.h"
#include "sim/rng.h"

#include <entt/entity/registry.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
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

class World;

// State that lives outside the registry, such as Jolt's bodies: saved after the components, as a snapshot
// section of its own, and loaded after them, so it can look entities up.
struct StatePart {
    std::string name;
    void (*save)(const World& world, data::BinaryWriter& out) = nullptr;
    Result<void> (*load)(World& world, data::BinaryReader& in) = nullptr;
};

// Everything a game declares: its components and its events, in the order dumps and snapshots follow.
struct Schema {
    ComponentTable components;
    EventTable events;
};

class World final : public data::References {
public:
    explicit World(Schema schema, uint64_t seed = 1);
    ~World() = default;
    World(World&&) = delete;
    World& operator=(World&&) = delete;
    World(const World&) = delete;
    World& operator=(const World&) = delete;

    // EnTT, used directly. Creating or destroying entities during a tick goes through the *_later functions.
    entt::registry registry;
    Rng rng;
    // Ticks simulated so far. The state after loading is tick 0.
    uint64_t tick = 0;
    // Set by begin_tick; the only way players reach the simulation.
    PlayerCommands players;
    // Where prefabs come from, for scenes and spawns. Not owned; null means "no prefabs".
    Assets* assets = nullptr;

    const ComponentTable& components() const { return schema_.components; }

    const EventTable& event_types() const { return schema_.events; }

    // Immediately, outside a tick (loading). The name must be new.
    Entity create(std::string name);
    // kNoEntity when there is none.
    Entity find(std::string_view name) const;
    // Also answers for entities destroyed in this tick and the previous one, so events about them can still
    // name them.
    std::string_view name_of(Entity entity) const;

    std::string_view name_of_handle(uint32_t handle) const override;
    std::optional<uint32_t> find_handle(std::string_view name) const override;
    Result<void> check_asset(std::string_view path) const override;

    // For a World that is a copy of another, over the network: the same entity as there, which must not exist
    // here. False when the identifier or the name is in use.
    bool copy_entity(Entity entity, std::string name);
    // Immediately, outside a tick. Its name is still known, like the ones of flush().
    void destroy(Entity entity);

    // Starts a tick: advances the counter, installs the commands (slots without one get a neutral command)
    // and empties the event queues.
    void begin_tick(std::span<const SlotCommand> commands);

    // The same for a copy, which does not simulate: whoever copies then sets what is different and what
    // happened. The tick may be the one it is in.
    void begin_copied_tick(uint64_t of, uint32_t active_players);

    // Order of the next event of this tick.
    uint32_t next_event_sequence() { return event_sequence_++; }

    // Applied by flush(), in the order requested: destructions first, then spawns.
    void destroy_later(Entity entity);
    // `components` is an object as in scene files: {"transform": {...}, "mover": {...}}. The entity is named
    // "<prefix>_<n>", with n counting every spawn of the World.
    void spawn_later(std::string_view prefix, json::Value components);
    // With exactly this name, which no entity left by this flush's destructions may have.
    void spawn_named_later(std::string_view name, json::Value components);
    void flush();

    // Number of spawns so far; part of the state, because it picks the next name.
    uint64_t spawn_count() const { return spawn_count_; }

    // Snapshot: the whole state in bytes, only between ticks. `out` is reused to avoid allocating every tick.
    // Each section ("world", "entities", "name", then one per component) is recorded so its hash can point
    // at what diverged.
    void save(Snapshot& out) const;
    // Replaces the whole state. Fails if the snapshot is from another build.
    Result<void> restore(std::span<const std::byte> bytes);
    // Changes with the components, their fields and the parts: two Worlds with the same one can load each
    // other's snapshots.
    uint64_t layout_hash() const;
    // Adds a part to every later snapshot. A snapshot loads only into a World with the same parts.
    void add_state_part(StatePart part);

private:
    struct StringHash {
        using is_transparent = void;

        size_t operator()(std::string_view text) const { return std::hash<std::string_view>{}(text); }
    };

    struct PendingSpawn {
        std::string name;
        json::Value components;
        bool numbered = true; // the name is a prefix
    };

    void clear_events();
    // Forgets what belongs to the tick before.
    void turn_page();

    Schema schema_;
    std::vector<StatePart> parts_;
    uint32_t event_sequence_ = 0;
    // Names of entities destroyed by this tick's flush and by the previous one: events about them, emitted
    // then or in the next tick (a physics body goes away one step later), still name them.
    std::vector<std::pair<Entity, std::string>> destroyed_this_tick_;
    std::vector<std::pair<Entity, std::string>> destroyed_last_tick_;
    // Lookup only, never iterated, so its order cannot leak into the simulation.
    std::unordered_map<std::string, Entity, StringHash, std::equal_to<>> names_;
    std::vector<Entity> pending_destroy_;
    std::vector<PendingSpawn> pending_spawn_;
    uint64_t spawn_count_ = 0;
};

template <reflect::Reflected T>
void emit(World& world, const T& event) {
    auto* queue = world.registry.ctx().find<EventQueue<T>>();
    NR_ASSERT(queue != nullptr, "event {} is not in the game's event table (game/sim/schema.cpp)",
              reflect::info<T>().name);
    queue->items.push_back({world.next_event_sequence(), event});
}

// Events of type T from the current tick, in emission order.
template <reflect::Reflected T>
const std::vector<Event<T>>& events(const World& world) {
    const auto* queue = world.registry.ctx().find<EventQueue<T>>();
    NR_ASSERT(queue != nullptr, "event {} is not in the game's event table (game/sim/schema.cpp)",
              reflect::info<T>().name);
    return queue->items;
}

// All events of the current tick as JSON lines: {"tick":5,"seq":0,"type":"expired","data":{...}}, in emission
// order. What --dump-events writes.
std::string write_events(const World& world);

// The same in bytes, for a copy of the World; nothing when nothing happened.
void write_events(const World& world, data::BinaryWriter& out);
// Adds them to the current tick. False when the bytes make no sense.
bool read_events(World& world, std::span<const std::byte> bytes);

// The whole state in a file, for the same build to continue from: --save-state and --load-state.
Result<void> save_state(const World& world, const std::filesystem::path& path);
Result<void> load_state(World& world, const std::filesystem::path& path);

uint64_t hash_snapshot(const Snapshot& snapshot);
uint64_t hash_section(const Snapshot& snapshot, const SnapshotSection& section);

// Reads {"prefab": "prefabs/x.json", "transform": {...}, "mover": null, ...} into the entity: the prefab's
// components first, then the entity's values on top of them; null removes a component the prefab has.
// Unknown component names are errors.
Result<void> read_components(World& world, Entity entity, const json::Value& components,
                             const data::ReadContext& context);

} // namespace nr
