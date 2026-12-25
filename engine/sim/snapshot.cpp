#include "core/assert.h"
#include "core/file.h"
#include "core/hash.h"
#include "data/binary.h"
#include "sim/world.h"

#include <format>
#include <string>

namespace nr {

namespace {

constexpr uint32_t kMagic = 0x4E534E52; // "RNSN"
constexpr uint32_t kVersion = 4;

// Layout of the whole table, so a snapshot from another build is refused instead of misread.
uint64_t schema_hash(const ComponentTable& table, const std::vector<StatePart>& parts) {
    std::string text = data::layout<Name>() + data::layout<PrefabRef>();
    for (const ComponentType& type : table.types()) {
        text += "|" + type.name + "=" + type.layout;
    }
    for (const StatePart& part : parts) {
        text += "|part " + part.name;
    }
    return hash_string(text);
}

} // namespace

uint64_t World::layout_hash() const {
    return schema_hash(schema_.components, parts_);
}

void World::save(Snapshot& out) const {
    NR_ASSERT(pending_destroy_.empty() && pending_spawn_.empty(),
              "snapshot in the middle of a tick, before flush");
    data::BinaryWriter writer;
    writer.bytes.swap(out.bytes);
    writer.bytes.clear();
    out.sections.clear();
    auto section = [&](std::string name, auto&& write) {
        const size_t begin = writer.bytes.size();
        write();
        out.sections.push_back({std::move(name), begin, writer.bytes.size()});
    };

    section("world", [&] {
        writer.pod(kMagic);
        writer.pod(kVersion);
        writer.pod(layout_hash());
        writer.pod(tick);
        writer.pod(rng.state);
        writer.pod(rng.increment);
        writer.pod(spawn_count_);
    });
    section("players", [&] {
        for (const PlayerCommand& command : players.current) {
            data::save(writer, command);
        }
        for (const PlayerCommand& command : players.previous) {
            data::save(writer, command);
        }
        writer.pod(players.active);
    });
    // Every identifier ever made, live ones first, then the free list with its versions: restoring it makes
    // the next created entity the same as in the original.
    section("entities", [&] {
        const auto& storage = *registry.storage<Entity>(); // always exists
        writer.pod(static_cast<uint32_t>(storage.size()));
        writer.pod(static_cast<uint32_t>(storage.free_list()));
        for (size_t i = 0; i < storage.size(); ++i) {
            writer.pod(storage.data()[i]);
        }
    });
    section("name", [&] { save_pool<Name>(registry, writer); });
    section("prefab", [&] { save_pool<PrefabRef>(registry, writer); });
    for (const ComponentType& type : schema_.components.types()) {
        section(type.name, [&] { type.save(registry, writer); });
    }
    for (const StatePart& part : parts_) {
        section(part.name, [&] { part.save(*this, writer); });
    }
    out.bytes.swap(writer.bytes);
}

Result<void> World::restore(std::span<const std::byte> bytes) {
    data::BinaryReader reader(bytes);
    if (reader.pod<uint32_t>() != kMagic || reader.pod<uint32_t>() != kVersion) {
        return fail("not a NEAR snapshot, or from an older format");
    }
    if (reader.pod<uint64_t>() != layout_hash()) {
        return fail("snapshot made by a build with other components or fields; it can only be loaded by the "
                    "same build");
    }
    const auto saved_tick = reader.pod<uint64_t>();
    const auto rng_state = reader.pod<uint64_t>();
    const auto rng_increment = reader.pod<uint64_t>();
    const auto spawn_count = reader.pod<uint64_t>();
    PlayerCommands saved_players;
    for (PlayerCommand& command : saved_players.current) {
        data::load(reader, command);
    }
    for (PlayerCommand& command : saved_players.previous) {
        data::load(reader, command);
    }
    saved_players.active = reader.pod<uint32_t>();

    registry.clear();
    auto& entities = registry.storage<Entity>();
    entities.clear();
    names_.clear();
    pending_destroy_.clear();
    pending_spawn_.clear();
    destroyed_this_tick_.clear();
    destroyed_last_tick_.clear();
    clear_events(); // events never shape the next tick, so snapshots leave them out

    const auto size = reader.pod<uint32_t>();
    const auto in_use = reader.pod<uint32_t>();
    if (in_use > size || size > reader.remaining() / sizeof(Entity)) {
        reader.fail();
    }
    Entity highest = entt::null;
    for (uint32_t i = 0; i < size && !reader.failed(); ++i) {
        const auto entity = reader.pod<Entity>();
        entities.generate(entity);
        highest =
            highest == entt::null || entt::to_entity(entity) > entt::to_entity(highest) ? entity : highest;
    }
    if (!reader.failed()) {
        entities.free_list(in_use);
        if (highest != entt::null) {
            entities.start_from(entt::entt_traits<Entity>::next(highest));
        }
        load_pool<Name>(registry, reader);
        load_pool<PrefabRef>(registry, reader);
        for (const ComponentType& type : schema_.components.types()) {
            type.load(registry, reader);
        }
    }
    if (reader.failed()) {
        registry.clear();
        entities.clear();
        return fail("snapshot is damaged: {} of {} bytes read", reader.position(), bytes.size());
    }

    tick = saved_tick;
    rng.state = rng_state;
    rng.increment = rng_increment;
    spawn_count_ = spawn_count;
    players = saved_players;
    for (const auto [entity, name] : registry.view<Name>().each()) {
        names_.emplace(name.value, entity);
    }
    for (const StatePart& part : parts_) {
        if (Result<void> loaded = part.load(*this, reader); !loaded) {
            return std::unexpected(
                std::move(loaded).error().with(std::format("in snapshot part '{}'", part.name)));
        }
    }
    if (reader.failed() || reader.remaining() != 0) {
        return fail("snapshot is damaged: {} of {} bytes read", reader.position(), bytes.size());
    }
    return {};
}

Result<void> save_state(const World& world, const std::filesystem::path& path) {
    Snapshot snapshot;
    world.save(snapshot);
    return write_atomic(path, snapshot.bytes);
}

Result<void> load_state(World& world, const std::filesystem::path& path) {
    const Result<std::vector<std::byte>> bytes = read_bytes(path);
    if (!bytes) {
        return std::unexpected(bytes.error());
    }
    if (Result<void> restored = world.restore(*bytes); !restored) {
        return std::unexpected(std::move(restored).error().with("in " + path_to_utf8(path)));
    }
    return {};
}

uint64_t hash_section(const Snapshot& snapshot, const SnapshotSection& section) {
    return hash_bytes(std::span(snapshot.bytes).subspan(section.begin, section.end - section.begin));
}

uint64_t hash_snapshot(const Snapshot& snapshot) {
    return hash_bytes(snapshot.bytes);
}

} // namespace nr
