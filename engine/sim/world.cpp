#include "sim/world.h"

#include "core/assert.h"

#include <format>
#include <utility>

namespace nr {

World::World(ComponentTable components, uint64_t seed)
    : rng(seed)
    , components_(std::move(components)) {}

Entity World::create(std::string name) {
    NR_ASSERT(!name.empty(), "entities need a name");
    NR_ASSERT(!names_.contains(name), "entity name '{}' already exists", name);
    const Entity entity = registry.create();
    names_.emplace(name, entity);
    registry.emplace<Name>(entity, std::move(name));
    return entity;
}

Entity World::find(std::string_view name) const {
    const auto it = names_.find(name);
    return it == names_.end() ? kNoEntity : it->second;
}

const std::string& World::name_of(Entity entity) const {
    return registry.get<Name>(entity).value;
}

void World::destroy_later(Entity entity) {
    pending_destroy_.push_back(entity);
}

void World::spawn_later(std::string_view prefix, json::Value components) {
    pending_spawn_.push_back({std::string(prefix), std::move(components)});
}

void World::flush() {
    for (const Entity entity : pending_destroy_) {
        if (registry.valid(entity)) { // destroyed twice in the same tick is fine
            names_.erase(registry.get<Name>(entity).value);
            registry.destroy(entity);
        }
    }
    pending_destroy_.clear();

    // Swapped out: a component read here could, in a later version, spawn again.
    std::vector<PendingSpawn> spawns;
    spawns.swap(pending_spawn_);
    for (PendingSpawn& spawn : spawns) {
        const Entity entity = create(std::format("{}_{}", spawn.prefix, spawn_count_++));
        const Result<void> read = read_components(*this, entity, spawn.components, {"spawn_later"});
        NR_ASSERT(read, "spawn of '{}' has invalid components: {}", spawn.prefix,
                  read ? std::string() : read.error().to_string());
    }
}

void begin_tick(World& world, std::span<const SlotCommand> commands) {
    world.tick += 1;
    world.players.previous = world.players.current;
    world.players.current = {};
    for (const SlotCommand& command : commands) {
        NR_ASSERT(command.slot < kMaxPlayers, "player slot {} is out of 0..{}", command.slot,
                  kMaxPlayers - 1);
        world.players.current[command.slot] = command.command;
    }
}

Result<void> read_components(World& world, Entity entity, const json::Value& components,
                             const data::ReadContext& context) {
    if (!components.is(json::Type::Object)) {
        return data::expected(context, components, "an object with components");
    }
    for (const json::Member& member : components.members) {
        const ComponentType* type = world.components().find(member.key);
        if (type == nullptr) {
            return data::error_at(
                context, member.at,
                std::format("unknown component '{}'; accepted: {}", member.key, world.components().names()));
        }
        if (Result<void> read = type->read(world.registry, entity, member.value, context); !read) {
            return read;
        }
    }
    return {};
}

} // namespace nr
