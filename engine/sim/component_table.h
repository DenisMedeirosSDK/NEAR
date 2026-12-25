#pragma once

#include "core/assert.h"
#include "core/error.h"
#include "data/binary.h"
#include "data/describe.h"
#include "data/json.h"
#include "data/serialize.h"
#include "sim/components.h"
#include "sim/wire.h"

#include <entt/entity/registry.hpp>

#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace nr {

// A component pool in its packed order, which is also the order views iterate. Restoring in the same order
// keeps iteration, and so the simulation, identical after a restore.
template <class T>
void save_pool(const entt::registry& registry, data::BinaryWriter& out) {
    const auto* storage = registry.storage<T>();
    const size_t count = storage != nullptr ? storage->size() : 0;
    out.pod(static_cast<uint32_t>(count));
    for (size_t i = 0; i < count; ++i) {
        const Entity entity = storage->data()[i];
        out.pod(entity);
        if constexpr (!std::is_empty_v<T>) {
            data::save(out, storage->get(entity));
        }
    }
}

// Entities must exist already. On bad data, marks the reader failed and stops.
template <class T>
void load_pool(entt::registry& registry, data::BinaryReader& in) {
    const auto count = in.pod<uint32_t>();
    for (uint32_t i = 0; i < count && !in.failed(); ++i) {
        const auto entity = in.pod<Entity>();
        T value{};
        if constexpr (!std::is_empty_v<T>) {
            data::load(in, value);
        }
        if (in.failed() || !registry.valid(entity) || registry.all_of<T>(entity)) {
            in.fail();
            return;
        }
        registry.emplace<T>(entity, std::move(value));
    }
}

// What the engine can do with one component type without knowing it: read and write it in files and dumps.
// Function pointers made by add<T>(), so adding a component is one line and nothing registers itself.
struct ComponentType {
    std::string name;                    // key in files: Transform -> "transform", RigidBody -> "rigid_body"
    std::vector<data::FieldType> fields; // in declaration order
    json::Value start;                   // for a new one: {}, or what nr_start(T&) says when {} is not valid
    bool (*has)(const entt::registry& registry, Entity entity) = nullptr;
    json::Value (*write)(const entt::registry& registry, Entity entity,
                         const data::WriteContext& context) = nullptr;
    // On top of the current value when the entity already has the component (prefab, then scene overrides).
    Result<void> (*read)(entt::registry& registry, Entity entity, const json::Value& json,
                         const data::ReadContext& context) = nullptr;
    // Saving scenes: only the fields that differ from `base` (a prefab's component, or the defaults when
    // null).
    json::Value (*write_relative)(const entt::registry& registry, Entity entity, const json::Value* base,
                                  const data::WriteContext& write_context,
                                  const data::ReadContext& read_context) = nullptr;
    // `"mover": null` in a scene removes a component the prefab has.
    void (*remove)(entt::registry& registry, Entity entity) = nullptr;
    // Snapshots: the whole pool, and the binary layout that must match to load it.
    std::string layout;
    void (*save)(const entt::registry& registry, data::BinaryWriter& out) = nullptr;
    void (*load)(entt::registry& registry, data::BinaryReader& in) = nullptr;
    // The network: the component of one entity, as in Wire. receive() creates or replaces it, and marks the
    // reader failed on bad data.
    void (*send)(const entt::registry& registry, Entity entity, data::BinaryWriter& out) = nullptr;
    void (*receive)(entt::registry& registry, Entity entity, data::BinaryReader& in) = nullptr;
};

// The list of components, in a fixed order: dumps, snapshots and hashes follow it.
class ComponentTable {
public:
    template <reflect::Reflected T>
    void add() {
        ComponentType type;
        type.name = reflect::snake_case(reflect::info<T>().name);
        type.fields = data::describe<T>();
        const T plain{};
        T start{};
        if constexpr (requires { nr_start(start); }) {
            nr_start(start);
        }
        type.start = data::write(start, &plain);
        type.has = [](const entt::registry& registry, Entity entity) { return registry.all_of<T>(entity); };
        type.write = [](const entt::registry& registry, Entity entity, const data::WriteContext& context) {
            return data::write(registry.get<T>(entity), nullptr, context);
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
        type.write_relative = [](const entt::registry& registry, Entity entity, const json::Value* base,
                                 const data::WriteContext& write_context,
                                 const data::ReadContext& read_context) {
            T defaults{};
            if (base != nullptr) {
                // The prefab was read once already when the entity was loaded, so it is valid here.
                const Result<void> read = data::read(*base, defaults, read_context);
                NR_ASSERT(read, "prefab component became unreadable: {}",
                          read ? "" : read.error().to_string());
            }
            return data::write(registry.get<T>(entity), &defaults, write_context);
        };
        type.remove = [](entt::registry& registry, Entity entity) { registry.remove<T>(entity); };
        type.layout = data::layout<T>();
        type.save = save_pool<T>;
        type.load = load_pool<T>;
        type.send = [](const entt::registry& registry, Entity entity, data::BinaryWriter& out) {
            Wire<T>::write(out, registry.get<T>(entity));
        };
        type.receive = [](entt::registry& registry, Entity entity, data::BinaryReader& in) {
            T value{};
            Wire<T>::read(in, value);
            if (!in.failed()) {
                registry.emplace_or_replace<T>(entity, std::move(value));
            }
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
