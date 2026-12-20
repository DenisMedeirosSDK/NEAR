#pragma once

#include "core/error.h"
#include "data/json.h"
#include "data/serialize.h"
#include "sim/components.h"

#include <entt/entity/registry.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace nr {

// What the engine can do with one component type without knowing it: read and write it in files and dumps.
// Function pointers made by add<T>(), so adding a component is one line and nothing registers itself.
struct ComponentType {
    std::string name; // key in files: Transform -> "transform", RigidBody -> "rigid_body"
    bool (*has)(const entt::registry& registry, Entity entity) = nullptr;
    json::Value (*write)(const entt::registry& registry, Entity entity) = nullptr;
    // On top of the current value when the entity already has the component (prefab, then scene overrides).
    Result<void> (*read)(entt::registry& registry, Entity entity, const json::Value& json,
                         const data::ReadContext& context) = nullptr;
};

// The list of components, in a fixed order: dumps, snapshots and hashes follow it.
class ComponentTable {
public:
    template <reflect::Reflected T>
    void add() {
        ComponentType type;
        type.name = reflect::snake_case(reflect::info<T>().name);
        type.has = [](const entt::registry& registry, Entity entity) { return registry.all_of<T>(entity); };
        type.write = [](const entt::registry& registry, Entity entity) {
            return data::write(registry.get<T>(entity));
        };
        type.read = [](entt::registry& registry, Entity entity, const json::Value& json,
                       const data::ReadContext& context) -> Result<void> {
            T value = registry.all_of<T>(entity) ? registry.get<T>(entity) : T{};
            if (Result<void> read = data::read(json, value, context); !read) {
                return read;
            }
            registry.emplace_or_replace<T>(entity, std::move(value));
            return {};
        };
        add(std::move(type));
    }

    void add(ComponentType type);
    const ComponentType* find(std::string_view name) const;

    const std::vector<ComponentType>& types() const { return types_; }

    // "transform, mover, lifetime": for "unknown component" errors.
    std::string names() const;

private:
    std::vector<ComponentType> types_;
};

} // namespace nr
