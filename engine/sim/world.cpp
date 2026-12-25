#include "sim/world.h"

#include "core/assert.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <utility>

namespace nr {

World::World(Schema schema, uint64_t seed)
    : rng(seed)
    , schema_(std::move(schema)) {
    for (const EventType& type : schema_.events.types()) {
        type.create(registry);
    }
}

Entity World::create(std::string name) {
    NR_ASSERT(!name.empty(), "entities need a name");
    NR_ASSERT(!names_.contains(name), "entity name '{}' already exists", name);
    const Entity entity = registry.create();
    names_.emplace(name, entity);
    registry.emplace<Name>(entity, std::move(name));
    return entity;
}

bool World::copy_entity(Entity entity, std::string name) {
    if (name.empty() || names_.contains(name) || registry.valid(entity)) {
        return false;
    }
    if (const Entity created = registry.create(entity); created != entity) {
        registry.destroy(created);
        return false;
    }
    names_.emplace(name, entity);
    registry.emplace<Name>(entity, std::move(name));
    return true;
}

void World::destroy(Entity entity) {
    std::string name = registry.get<Name>(entity).value;
    names_.erase(name);
    destroyed_this_tick_.emplace_back(entity, std::move(name));
    registry.destroy(entity);
}

Entity World::find(std::string_view name) const {
    const auto it = names_.find(name);
    return it == names_.end() ? kNoEntity : it->second;
}

std::string_view World::name_of(Entity entity) const {
    if (registry.valid(entity)) {
        if (const auto* name = registry.try_get<Name>(entity)) {
            return name->value;
        }
    }
    for (const auto* dead_names : {&destroyed_this_tick_, &destroyed_last_tick_}) {
        const auto dead = std::ranges::find(*dead_names, entity, &std::pair<Entity, std::string>::first);
        if (dead != dead_names->end()) {
            return dead->second;
        }
    }
    return {};
}

std::string_view World::name_of_handle(uint32_t handle) const {
    return name_of(Entity{handle});
}

std::optional<uint32_t> World::find_handle(std::string_view name) const {
    const Entity entity = find(name);
    return entity == kNoEntity ? std::nullopt : std::optional(entt::to_integral(entity));
}

void World::clear_events() {
    for (const EventType& type : schema_.events.types()) {
        type.clear(registry);
    }
    event_sequence_ = 0;
}

void World::add_state_part(StatePart part) {
    NR_ASSERT(part.save != nullptr && part.load != nullptr, "state part '{}' needs save and load", part.name);
    for (const StatePart& existing : parts_) {
        NR_ASSERT(existing.name != part.name, "state part '{}' added twice", part.name);
    }
    parts_.push_back(std::move(part));
}

void World::begin_tick(std::span<const SlotCommand> commands) {
    tick += 1;
    players.previous = players.current;
    players.current = {};
    players.active = 0;
    for (const SlotCommand& command : commands) {
        NR_ASSERT(command.slot < kMaxPlayers, "player slot {} is out of 0..{}", command.slot,
                  kMaxPlayers - 1);
        players.current[command.slot] = command.command;
        players.active |= 1u << command.slot;
    }
    turn_page();
}

void World::begin_copied_tick(uint64_t of, uint32_t active_players) {
    tick = of;
    players.active = active_players;
    turn_page();
}

void World::turn_page() {
    clear_events();
    destroyed_last_tick_.swap(destroyed_this_tick_);
    destroyed_this_tick_.clear();
}

void World::destroy_later(Entity entity) {
    pending_destroy_.push_back(entity);
}

void World::spawn_later(std::string_view prefix, json::Value components) {
    pending_spawn_.push_back({std::string(prefix), std::move(components), true});
}

void World::spawn_named_later(std::string_view name, json::Value components) {
    pending_spawn_.push_back({std::string(name), std::move(components), false});
}

void World::flush() {
    for (const Entity entity : pending_destroy_) {
        if (registry.valid(entity)) { // destroyed twice in the same tick is fine
            destroy(entity);
        }
    }
    pending_destroy_.clear();

    // Swapped out: a component read here could, in a later version, spawn again.
    std::vector<PendingSpawn> spawns;
    spawns.swap(pending_spawn_);
    for (PendingSpawn& spawn : spawns) {
        const Entity entity =
            create(spawn.numbered ? std::format("{}_{}", spawn.name, spawn_count_++) : spawn.name);
        const Result<void> read = read_components(*this, entity, spawn.components, {"spawn_later", this});
        NR_ASSERT(read, "spawn of '{}' has invalid components: {}", spawn.name,
                  read ? std::string() : read.error().to_string());
    }
}

Result<void> World::check_asset(std::string_view path) const {
    return assets != nullptr ? assets->check_file(path) : Result<void>{};
}

namespace {

Result<void> read_values(World& world, Entity entity, const json::Value& object,
                         const data::ReadContext& context, bool from_prefab) {
    for (const json::Member& member : object.members) {
        if (member.key == "prefab") {
            if (from_prefab) {
                return data::error_at(context, member.at, "a prefab cannot contain another prefab");
            }
            continue;
        }
        const ComponentType* type = world.components().find(member.key);
        if (type == nullptr) {
            return data::error_at(
                context, member.at,
                std::format("unknown component '{}'; accepted: {}", member.key, world.components().names()));
        }
        if (member.value.is(json::Type::Null)) {
            type->remove(world.registry, entity);
        } else if (Result<void> read = type->read(world.registry, entity, member.value, context); !read) {
            return read;
        }
    }
    return {};
}

} // namespace

Result<void> read_components(World& world, Entity entity, const json::Value& components,
                             const data::ReadContext& context) {
    if (!components.is(json::Type::Object)) {
        return data::expected(context, components, "an object with components");
    }
    // The prefab first, wherever it is in the object, so the entity's own values land on top of it.
    if (const json::Value* prefab = components.find("prefab")) {
        if (!prefab->is(json::Type::String)) {
            return data::expected(context, *prefab, "a prefab path such as \"prefabs/crate.json\"");
        }
        if (world.assets == nullptr) {
            return data::error_at(context, prefab->at,
                                  "prefabs need the assets folder (World::assets is null)");
        }
        Result<const json::Value*> base = world.assets->prefab_components(prefab->text);
        if (!base) {
            return data::error_at(context, prefab->at, base.error().to_string());
        }
        if (Result<void> read = read_values(world, entity, **base, {prefab->text, &world}, true); !read) {
            return read;
        }
        world.registry.emplace_or_replace<PrefabRef>(entity, prefab->text);
    }
    return read_values(world, entity, components, context, false);
}

void write_events(const World& world, data::BinaryWriter& out) {
    const std::vector<EventType>& types = world.event_types().types();
    NR_ASSERT(types.size() <= UINT8_MAX, "{} kinds of events are too many to number", types.size());
    for (size_t i = 0; i < types.size(); ++i) {
        const size_t begin = out.bytes.size();
        out.pod(static_cast<uint8_t>(i));
        out.pod(uint16_t{0});
        const uint32_t count = types[i].send(world.registry, out);
        if (count == 0) {
            out.bytes.resize(begin);
            continue;
        }
        NR_ASSERT(count <= UINT16_MAX, "{} events '{}' in a tick", count, types[i].name);
        const auto known = static_cast<uint16_t>(count);
        std::memcpy(out.bytes.data() + begin + 1, &known, sizeof(known));
    }
}

bool read_events(World& world, std::span<const std::byte> bytes) {
    // After the ones that are there, which may be of a tick before.
    const uint32_t first = world.next_event_sequence();
    const std::vector<EventType>& types = world.event_types().types();
    data::BinaryReader in(bytes);
    while (in.remaining() > 0 && !in.failed()) {
        const auto type = in.pod<uint8_t>();
        if (type >= types.size()) {
            return false;
        }
        for (auto left = in.pod<uint16_t>(); left > 0 && !in.failed(); --left) {
            types[type].receive(world.registry, in, first);
            world.next_event_sequence();
        }
    }
    return !in.failed();
}

std::string write_events(const World& world) {
    std::vector<EventLine> lines;
    const data::WriteContext context{&world};
    for (const EventType& type : world.event_types().types()) {
        type.collect(world.registry, context, type.name, lines);
    }
    std::ranges::sort(lines, {}, &EventLine::sequence);
    std::string text;
    for (EventLine& line : lines) {
        json::Value object = json::Value::object();
        object.add("tick", json::Value::from_int(static_cast<int64_t>(world.tick)));
        object.add("seq", json::Value::from_int(line.sequence));
        object.add("type", json::Value::from_string(std::string(line.type)));
        object.add("data", std::move(line.data));
        text += json::write(object, json::Style::Compact);
        text += '\n';
    }
    return text;
}

} // namespace nr
