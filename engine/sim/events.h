#pragma once

// Events say what already happened (docs/ARQUITETURA.md, section 4.4): one typed queue per event, inside the
// World. Producers push during the tick; consumers read at a fixed point of it; presentation reads them after
// the tick. The queues are emptied when the next tick begins. No callbacks, no virtual base class.

#include "data/binary.h"
#include "data/json.h"
#include "data/reflect.h"
#include "data/serialize.h"

#include <entt/entity/registry.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace nr {

template <class T>
struct Event {
    uint32_t sequence = 0; // order of emission within the tick, across all event types
    T data;
};

inline constexpr size_t kUsualEvents = 64; // of one type in a tick

template <class T>
struct EventQueue {
    std::vector<Event<T>> items;
};

struct EventLine {
    uint32_t sequence = 0;
    std::string_view type;
    json::Value data;
};

struct EventType {
    std::string name; // Expired -> "expired"
    void (*create)(entt::registry& registry) = nullptr;
    void (*clear)(entt::registry& registry) = nullptr;
    void (*collect)(const entt::registry& registry, const data::WriteContext& context, std::string_view name,
                    std::vector<EventLine>& out) = nullptr;
    // The network: all of them, one after the other. receive() reads one more, and `first` is what the first
    // of its tick has as its order here.
    uint32_t (*send)(const entt::registry& registry, data::BinaryWriter& out) = nullptr; // how many
    void (*receive)(entt::registry& registry, data::BinaryReader& in, uint32_t first) = nullptr;
};

// The list of events, like the component table: explicit, built by the game.
class EventTable {
public:
    template <reflect::Reflected T>
    void add() {
        EventType type;
        type.name = reflect::snake_case(reflect::info<T>().name);
        type.create = [](entt::registry& registry) {
            // Room for more than a tick usually has, so that a busy one does not touch the heap.
            registry.ctx().emplace<EventQueue<T>>().items.reserve(kUsualEvents);
        };
        type.clear = [](entt::registry& registry) { registry.ctx().get<EventQueue<T>>().items.clear(); };
        type.collect = [](const entt::registry& registry, const data::WriteContext& context,
                          std::string_view name, std::vector<EventLine>& out) {
            for (const Event<T>& event : registry.ctx().get<EventQueue<T>>().items) {
                out.push_back({event.sequence, name, data::write(event.data, nullptr, context)});
            }
        };
        type.send = [](const entt::registry& registry, data::BinaryWriter& out) {
            const std::vector<Event<T>>& items = registry.ctx().get<EventQueue<T>>().items;
            for (const Event<T>& event : items) {
                data::save(out, event.sequence);
                data::save(out, event.data);
            }
            return static_cast<uint32_t>(items.size());
        };
        type.receive = [](entt::registry& registry, data::BinaryReader& in, uint32_t first) {
            Event<T> event;
            data::load(in, event.sequence);
            data::load(in, event.data);
            event.sequence += first;
            if (!in.failed()) {
                registry.ctx().get<EventQueue<T>>().items.push_back(std::move(event));
            }
        };
        add(std::move(type));
    }

    void add(EventType type);

    const std::vector<EventType>& types() const { return types_; }

private:
    std::vector<EventType> types_;
};

} // namespace nr
