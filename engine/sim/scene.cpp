#include "sim/scene.h"

#include <algorithm>
#include <format>
#include <utility>
#include <vector>

namespace nr {

namespace {

constexpr int64_t kSceneVersion = 1;

std::vector<std::pair<std::string_view, Entity>> sorted_by_name(const World& world) {
    std::vector<std::pair<std::string_view, Entity>> named;
    for (const auto [entity, name] : world.registry.view<Name>().each()) {
        named.emplace_back(name.value, entity);
    }
    std::ranges::sort(named);
    return named;
}

Result<void> check_header(const json::Value& file, std::string_view kind, std::string_view body,
                          const data::ReadContext& context) {
    if (!file.is(json::Type::Object)) {
        return data::expected(context, file, "an object");
    }
    for (const json::Member& member : file.members) {
        if (member.key != "version" && member.key != body) {
            return data::error_at(
                context, member.at,
                std::format("unknown field '{}' in {}; accepted: version, {}", member.key, kind, body));
        }
    }
    const json::Value* version = file.find("version");
    if (version == nullptr || !version->integer || version->whole != kSceneVersion) {
        return data::error_at(context, version != nullptr ? version->at : file.at,
                              std::format("{} needs \"version\": {}", kind, kSceneVersion));
    }
    const json::Value* content = file.find(body);
    if (content == nullptr || !content->is(json::Type::Object)) {
        return data::error_at(context, content != nullptr ? content->at : file.at,
                              std::format("{} needs \"{}\": an object", kind, body));
    }
    return {};
}

} // namespace

Result<void> load_scene(World& world, const json::Value& scene, std::string_view source) {
    const data::ReadContext context{source, &world};
    if (Result<void> header = check_header(scene, "scene", "entities", context); !header) {
        return header;
    }
    const json::Value& entities = *scene.find("entities");
    // Every entity first, then the components, so references can name entities defined further down.
    for (const json::Member& entity : entities.members) {
        if (world.find(entity.key) != kNoEntity) {
            return data::error_at(context, entity.at, std::format("entity '{}' already exists", entity.key));
        }
        world.create(entity.key);
    }
    for (const json::Member& entity : entities.members) {
        if (Result<void> read = read_components(world, world.find(entity.key), entity.value, context);
            !read) {
            return std::unexpected(std::move(read).error().with(std::format("in entity '{}'", entity.key)));
        }
    }
    return {};
}

Result<void> load_scene_text(World& world, std::string_view text, std::string_view source) {
    Result<json::Value> scene = json::parse(text, source);
    if (!scene) {
        return std::unexpected(std::move(scene).error());
    }
    return load_scene(world, *scene, source);
}

json::Value save_scene(const World& world) {
    const data::WriteContext write_context{&world};
    json::Value entities = json::Value::object();
    for (const auto& [name, entity] : sorted_by_name(world)) {
        json::Value components = json::Value::object();
        const json::Value* prefab = nullptr;
        std::string prefab_path;
        if (const auto* ref = world.registry.try_get<PrefabRef>(entity)) {
            NR_ASSERT(world.assets != nullptr, "entity '{}' has a prefab but the World has no assets", name);
            const Result<const json::Value*> loaded = world.assets->prefab_components(ref->path);
            NR_ASSERT(loaded, "prefab of '{}' became unreadable: {}", name,
                      loaded ? "" : loaded.error().to_string());
            prefab = *loaded;
            prefab_path = ref->path;
            components.add("prefab", json::Value::from_string(ref->path));
        }
        const data::ReadContext read_context{prefab_path, &world};
        for (const ComponentType& type : world.components().types()) {
            const json::Value* base = prefab != nullptr ? prefab->find(type.name) : nullptr;
            if (!type.has(world.registry, entity)) {
                if (base != nullptr) {
                    components.add(type.name, json::Value::null()); // removed from what the prefab has
                }
                continue;
            }
            json::Value value =
                type.write_relative(world.registry, entity, base, write_context, read_context);
            // Same as the prefab: nothing to write. Same as the defaults without a prefab: still present, as
            // {}.
            if (base == nullptr || !value.is(json::Type::Object) || !value.members.empty()) {
                components.add(type.name, std::move(value));
            }
        }
        entities.add(std::string(name), std::move(components));
    }
    json::Value scene = json::Value::object();
    scene.add("version", json::Value::from_int(kSceneVersion));
    scene.add("entities", std::move(entities));
    return scene;
}

Result<std::string> format_scene(const Schema& schema, Assets& assets, std::string_view text,
                                 std::string_view source) {
    World world(schema);
    world.assets = &assets;
    if (Result<void> loaded = load_scene_text(world, text, source); !loaded) {
        return std::unexpected(std::move(loaded).error());
    }
    return json::write(save_scene(world));
}

Result<std::string> format_prefab(const Schema& schema, Assets& assets, std::string_view text,
                                  std::string_view source) {
    Result<json::Value> file = json::parse(text, source);
    if (!file) {
        return std::unexpected(std::move(file).error());
    }
    World world(schema);
    world.assets = &assets;
    const data::ReadContext context{source, &world};
    if (Result<void> header = check_header(*file, "prefab", "components", context); !header) {
        return std::unexpected(std::move(header).error());
    }
    const Entity entity = world.create("prefab");
    if (Result<void> read = read_components(world, entity, *file->find("components"), context); !read) {
        return std::unexpected(std::move(read).error());
    }
    json::Value scene = save_scene(world);
    json::Value prefab = json::Value::object();
    prefab.add("version", json::Value::from_int(kSceneVersion));
    prefab.add("components", std::move(scene.find("entities")->members.front().value));
    return json::write(prefab);
}

json::Value dump_world(const World& world) {
    const data::WriteContext context{&world};
    json::Value entities = json::Value::object();
    for (const auto& [name, entity] : sorted_by_name(world)) {
        json::Value components = json::Value::object();
        if (const auto* ref = world.registry.try_get<PrefabRef>(entity)) {
            components.add("prefab", json::Value::from_string(ref->path));
        }
        for (const ComponentType& type : world.components().types()) {
            if (type.has(world.registry, entity)) {
                components.add(type.name, type.write(world.registry, entity, context));
            }
        }
        entities.add(std::string(name), std::move(components));
    }
    Snapshot snapshot;
    world.save(snapshot);
    json::Value dump = json::Value::object();
    dump.add("tick", json::Value::from_int(static_cast<int64_t>(world.tick)));
    dump.add("hash", json::Value::from_string(std::format("{:016x}", hash_snapshot(snapshot))));
    dump.add("entities", std::move(entities));
    return dump;
}

} // namespace nr
