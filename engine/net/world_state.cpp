#include "net/world_state.h"

#include "core/assert.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <utility>

namespace nr::net {

namespace {

constexpr uint8_t kNamePart = 0;
constexpr uint8_t kPrefabPart = 1;
constexpr uint8_t kFirstComponent = 2;
// In a difference, the part of an item says what happened to it. After the last item of an entity comes kEnd,
// and after the last entity, kNoEntity.
constexpr uint8_t kRemoved = 0x80; // added to the part
constexpr uint8_t kEnd = 0x7F;
constexpr uint8_t kGone = 0xFF; // the whole entity

using Item = WorldState::Item;

// In one number, by entity and then by part.
uint64_t place_of(const Item& item) {
    return (uint64_t{entt::to_integral(item.entity)} << 8) | item.part;
}

bool same(const WorldState& a, const Item& x, const WorldState& b, const Item& y) {
    return x.size == y.size && (x.size == 0 || std::memcmp(a.of(x).data(), b.of(y).data(), x.size) == 0);
}

// Most components have less than 128 bytes.
void write_size(data::BinaryWriter& out, uint32_t size) {
    NR_ASSERT(size < 0x8000, "a component has {} bytes, and at most 32767 travel", size);
    if (size < 0x80) {
        out.pod(static_cast<uint8_t>(size));
    } else {
        out.pod(static_cast<uint8_t>(0x80 | (size >> 8)));
        out.pod(static_cast<uint8_t>(size));
    }
}

uint32_t read_size(data::BinaryReader& in) {
    const uint32_t first = in.pod<uint8_t>();
    return first < 0x80 ? first : ((first & 0x7F) << 8) | in.pod<uint8_t>();
}

// Calls f(before, after) for each place in either list, in order; the one that lacks it is null.
template <class F>
void walk(std::span<const Item> from, std::span<const Item> to, F&& f) {
    size_t a = 0;
    size_t b = 0;
    while (a < from.size() || b < to.size()) {
        const uint64_t before = a < from.size() ? place_of(from[a]) : UINT64_MAX;
        const uint64_t after = b < to.size() ? place_of(to[b]) : UINT64_MAX;
        if (before < after) {
            f(&from[a++], nullptr);
        } else if (after < before) {
            f(nullptr, &to[b++]);
        } else {
            f(&from[a++], &to[b++]);
        }
    }
}

} // namespace

void WorldState::clear() {
    tick = 0;
    active = 0;
    items.clear();
    bytes.clear();
}

void WorldState::add(Entity entity, uint8_t part, std::span<const std::byte> data) {
    items.push_back({.entity = entity,
                     .part = part,
                     .begin = static_cast<uint32_t>(bytes.size()),
                     .size = static_cast<uint32_t>(data.size())});
    bytes.insert(bytes.end(), data.begin(), data.end());
}

void capture(const World& world, WorldState& out) {
    out.clear();
    out.tick = world.tick;
    out.active = world.players.active;
    data::BinaryWriter writer;
    writer.bytes.swap(out.bytes);
    const std::vector<ComponentType>& types = world.components().types();
    NR_ASSERT(types.size() + kFirstComponent < kEnd, "{} kinds of components are too many to number",
              types.size());
    const auto item = [&](Entity entity, uint8_t part, auto&& write) {
        const size_t begin = writer.bytes.size();
        write();
        out.items.push_back({.entity = entity,
                             .part = part,
                             .begin = static_cast<uint32_t>(begin),
                             .size = static_cast<uint32_t>(writer.bytes.size() - begin)});
    };
    for (const Entity entity : world.registry.view<Name>()) {
        item(entity, kNamePart, [&] { data::save(writer, world.registry.get<Name>(entity)); });
    }
    for (const Entity entity : world.registry.view<PrefabRef>()) {
        item(entity, kPrefabPart, [&] { data::save(writer, world.registry.get<PrefabRef>(entity)); });
    }
    const size_t names = world.registry.view<Name>().size();
    for (size_t i = 0; i < types.size(); ++i) {
        for (size_t n = 0; n < names; ++n) {
            const Entity entity = out.items[n].entity;
            if (types[i].has(world.registry, entity)) {
                item(entity, static_cast<uint8_t>(i + kFirstComponent),
                     [&] { types[i].send(world.registry, entity, writer); });
            }
        }
    }
    std::ranges::sort(out.items, {}, place_of);
    out.bytes.swap(writer.bytes);
}

void write_difference(const WorldState& from, const WorldState& to, data::BinaryWriter& out) {
    Entity open = kNoEntity; // whose items are being written
    const auto begin = [&](Entity entity) {
        if (open == entity) {
            return;
        }
        if (open != kNoEntity) {
            out.pod(kEnd);
        }
        out.pod(entity);
        open = entity;
    };
    Entity gone = kNoEntity;
    walk(from.items, to.items, [&](const Item* before, const Item* after) {
        if (after == nullptr) {
            if (before->entity == gone) {
                return;
            }
            begin(before->entity);
            if (before->part == kNamePart) { // every entity has one, so without it there is no entity
                gone = before->entity;
                out.pod(kGone);
                open = kNoEntity;
                return;
            }
            out.pod(static_cast<uint8_t>(before->part | kRemoved));
        } else if (before == nullptr || !same(from, *before, to, *after)) {
            begin(after->entity);
            out.pod(after->part);
            write_size(out, after->size);
            out.raw(to.of(*after).data(), after->size);
        }
    });
    if (open != kNoEntity) {
        out.pod(kEnd);
    }
    out.pod(kNoEntity);
}

bool read_difference(const WorldState& from, data::BinaryReader& in, WorldState& to) {
    // As a state of its own: the items that changed, with their bytes or, when they are gone, without.
    struct Change {
        Item item;
        bool removed = false;
    };

    std::vector<Change> changes;
    std::vector<Entity> gone;
    std::vector<std::byte> bytes;
    for (Entity entity = in.pod<Entity>(); entity != kNoEntity && !in.failed(); entity = in.pod<Entity>()) {
        for (auto part = in.pod<uint8_t>(); part != kEnd && !in.failed(); part = in.pod<uint8_t>()) {
            if (part == kGone) {
                gone.push_back(entity);
                break;
            }
            if ((part & kRemoved) != 0) {
                changes.push_back({.item = {.entity = entity, .part = static_cast<uint8_t>(part & ~kRemoved)},
                                   .removed = true});
                continue;
            }
            const uint32_t size = read_size(in);
            if (size > in.remaining()) {
                in.fail();
                break;
            }
            const size_t begin = bytes.size();
            bytes.resize(begin + size);
            in.raw(bytes.data() + begin, size);
            changes.push_back(
                {.item = {
                     .entity = entity, .part = part, .begin = static_cast<uint32_t>(begin), .size = size}});
        }
    }
    const auto place = [](const Change& change) { return place_of(change.item); };
    if (in.failed() || !std::ranges::is_sorted(changes, {}, place) || !std::ranges::is_sorted(gone)) {
        return false;
    }
    to.items.clear();
    to.bytes.clear();
    const auto put = [&](const Change& change) {
        if (!change.removed) {
            const Item& item = change.item;
            to.add(item.entity, item.part, std::span(bytes).subspan(item.begin, item.size));
        }
    };
    size_t next = 0;
    for (const Item& item : from.items) {
        for (; next < changes.size() && place(changes[next]) < place_of(item); ++next) {
            put(changes[next]);
        }
        if (next < changes.size() && place(changes[next]) == place_of(item)) {
            put(changes[next]);
            ++next;
        } else if (!std::ranges::binary_search(gone, item.entity)) {
            to.add(item.entity, item.part, from.of(item));
        }
    }
    std::ranges::for_each(changes.begin() + static_cast<std::ptrdiff_t>(next), changes.end(), put);
    return true;
}

std::vector<std::pair<Entity, Transform>> changed_transforms(const World& world, const WorldState& from,
                                                             const WorldState& to) {
    const std::vector<ComponentType>& types = world.components().types();
    const auto found = std::ranges::find(types, "transform", &ComponentType::name);
    NR_ASSERT(found != types.end(), "the World has no transforms");
    const int part = static_cast<int>(found - types.begin()) + kFirstComponent;
    std::vector<std::pair<Entity, Transform>> changed;
    walk(from.items, to.items, [&](const Item* before, const Item* after) {
        if (before != nullptr && after != nullptr && before->part == part &&
            !same(from, *before, to, *after)) {
            changed.emplace_back(before->entity, world.registry.get<Transform>(before->entity));
        }
    });
    return changed;
}

void show_again(World& world, const WorldState& state, Entity entity) {
    const std::vector<ComponentType>& types = world.components().types();
    for (const Item& item : std::ranges::equal_range(state.items, entity, {}, &Item::entity)) {
        if (item.part >= kFirstComponent) {
            data::BinaryReader in(state.of(item));
            types[item.part - kFirstComponent].receive(world.registry, entity, in);
        }
    }
}

Result<void> show(World& world, const WorldState& from, const WorldState& to) {
    const std::vector<ComponentType>& types = world.components().types();
    bool good = true;
    // Who is gone leaves first: the new ones may use their names and their places.
    walk(from.items, to.items, [&](const Item* before, const Item* after) {
        if (after == nullptr && before->part == kNamePart && world.registry.valid(before->entity)) {
            world.destroy(before->entity);
        }
    });
    walk(from.items, to.items, [&](const Item* before, const Item* after) {
        if (!good || (before != nullptr && after != nullptr && same(from, *before, to, *after))) {
            return;
        }
        const Item& item = after != nullptr ? *after : *before;
        if (after == nullptr) {
            if (world.registry.valid(item.entity)) {
                if (item.part == kPrefabPart) {
                    world.registry.remove<PrefabRef>(item.entity);
                } else if (item.part >= kFirstComponent) {
                    types[item.part - kFirstComponent].remove(world.registry, item.entity);
                }
            }
            return;
        }
        data::BinaryReader in(to.of(item));
        if (item.part == kNamePart) {
            Name name;
            data::load(in, name);
            // The name of an entity never changes.
            good = before == nullptr && !in.failed() && world.copy_entity(item.entity, std::move(name.value));
        } else if (!world.registry.valid(item.entity) ||
                   item.part - kFirstComponent >= static_cast<int>(types.size())) {
            good = false;
        } else if (item.part == kPrefabPart) {
            PrefabRef prefab;
            data::load(in, prefab);
            world.registry.emplace_or_replace<PrefabRef>(item.entity, std::move(prefab));
        } else {
            types[item.part - kFirstComponent].receive(world.registry, item.entity, in);
        }
        good = good && !in.failed() && in.remaining() == 0;
    });
    if (!good) {
        return fail("the state of tick {} does not fit this World", to.tick);
    }
    return {};
}

} // namespace nr::net
