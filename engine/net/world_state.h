#pragma once

// A World as it travels: every component of every entity, in its compact form (sim/wire.h). Two of them are
// compared byte by byte, so what did not change costs nothing, and nobody has to say what is worth sending.

#include "core/error.h"
#include "data/binary.h"
#include "sim/components.h"
#include "sim/world.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace nr::net {

struct WorldState {
    struct Item {
        Entity entity = kNoEntity;
        uint8_t part = 0; // 0 is the name, 1 the prefab, and then the components in the order of the table
        uint32_t begin = 0;
        uint32_t size = 0;
    };

    uint64_t tick = 0;
    uint32_t active = 0;     // PlayerCommands::active
    std::vector<Item> items; // by entity, and then by part
    std::vector<std::byte> bytes;

    std::span<const std::byte> of(const Item& item) const {
        return std::span(bytes).subspan(item.begin, item.size);
    }

    void clear();
    void add(Entity entity, uint8_t part, std::span<const std::byte> data);
};

// Between ticks. `out` is reused.
void capture(const World& world, WorldState& out);

// What turns `from` into `to`.
void write_difference(const WorldState& from, const WorldState& to, data::BinaryWriter& out);
// The other way around: `to` from `from` and the difference. False when the bytes make no sense.
bool read_difference(const WorldState& from, data::BinaryReader& in, WorldState& to);

// The transforms of the World that are not the same in both, as they are in it. Only of who is in both.
std::vector<std::pair<Entity, Transform>> changed_transforms(const World& world, const WorldState& from,
                                                             const WorldState& to);

// All components of an entity again, for who changed them. Nothing when it is not in the state.
void show_again(World& world, const WorldState& state, Entity entity);

// Makes the World, which is as in `from`, be as in `to`. Its tick and who plays are not touched.
Result<void> show(World& world, const WorldState& from, const WorldState& to);

} // namespace nr::net
