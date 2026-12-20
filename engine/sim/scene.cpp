#include "sim/scene.h"

#include <algorithm>
#include <format>
#include <utility>
#include <vector>

namespace nr {

namespace {

constexpr int64_t kSceneVersion = 1;

} // namespace

Result<void> load_scene(World& world, const json::Value& scene, std::string_view source) {
    const data::ReadContext context{source, &world};
    if (!scene.is(json::Type::Object)) {
        return data::expected(context, scene, "a scene object");
    }
    for (const json::Member& member : scene.members) {
        if (member.key != "version" && member.key != "entities") {
            return data::error_at(
                context, member.at,
                std::format("unknown field '{}' in scene; accepted: version, entities", member.key));
        }
    }
    const json::Value* version = scene.find("version");
    if (version == nullptr || !version->integer || version->whole != kSceneVersion) {
        return data::error_at(context, version ? version->at : scene.at,
                              std::format("scene needs \"version\": {}", kSceneVersion));
    }
    const json::Value* entities = scene.find("entities");
    if (entities == nullptr || !entities->is(json::Type::Object)) {
        return data::error_at(context, entities ? entities->at : scene.at,
                              "scene needs \"entities\": an object of name -> components");
    }
    // Every entity first, then the components, so references can name entities defined further down.
    for (const json::Member& entity : entities->members) {
        if (world.find(entity.key) != kNoEntity) {
            return data::error_at(context, entity.at, std::format("entity '{}' already exists", entity.key));
        }
        world.create(entity.key);
    }
    for (const json::Member& entity : entities->members) {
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

json::Value dump_world(const World& world) {
    std::vector<std::pair<const std::string*, Entity>> named;
    for (const auto [entity, name] : world.registry.view<Name>().each()) {
        named.emplace_back(&name.value, entity);
    }
    std::ranges::sort(named, [](const auto& a, const auto& b) { return *a.first < *b.first; });

    const data::WriteContext context{&world};
    json::Value entities = json::Value::object();
    for (const auto& [name, entity] : named) {
        json::Value components = json::Value::object();
        for (const ComponentType& type : world.components().types()) {
            if (type.has(world.registry, entity)) {
                components.add(type.name, type.write(world.registry, entity, context));
            }
        }
        entities.add(*name, std::move(components));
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
