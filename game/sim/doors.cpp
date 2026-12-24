#include "game/sim/doors.h"

#include "game/sim/components.h"
#include "game/sim/events.h"
#include "physics/components.h"
#include "sim/fsm.h"

namespace game {

namespace {

enum class DoorTrigger : uint8_t { Use, Finished };

// A door in movement ignores its button.
constexpr nr::Transition<DoorState, DoorTrigger> kDoorTable[] = {
    {DoorState::Closed, DoorTrigger::Use, DoorState::Opening},
    {DoorState::Opening, DoorTrigger::Finished, DoorState::Open},
    {DoorState::Open, DoorTrigger::Use, DoorState::Closing},
    {DoorState::Closing, DoorTrigger::Finished, DoorState::Closed},
};
static_assert(nr::valid_table(kDoorTable));

void trigger(nr::World& world, nr::Entity entity, Door& door, DoorTrigger with) {
    if (nr::advance(kDoorTable, door.state, with)) {
        door.ticks = 0;
        nr::emit(world, DoorChanged{entity, door.state});
    }
}

void use(nr::World& world, nr::Entity entity) {
    // The door may be gone, and then the button does nothing.
    if (!world.registry.valid(entity) || !world.registry.all_of<Door, nr::Transform>(entity)) {
        return;
    }
    auto& door = world.registry.get<Door>(entity);
    if (door.state == DoorState::Closed) {
        door.closed_position = world.registry.get<nr::Transform>(entity).position;
    }
    trigger(world, entity, door, DoorTrigger::Use);
}

FloorButton* button_of(nr::World& world, nr::Entity entity) {
    return world.registry.valid(entity) ? world.registry.try_get<FloorButton>(entity) : nullptr;
}

} // namespace

void press_buttons(nr::World& world) {
    for (const auto& [sequence, contact] : nr::events<nr::physics::CollisionBegan>(world)) {
        for (const nr::Entity entity : {contact.a, contact.b}) {
            FloorButton* button = button_of(world, entity);
            if (button != nullptr && button->touching++ == 0) {
                nr::emit(world, ButtonPressed{entity});
                use(world, button->door);
            }
        }
    }
    for (const auto& [sequence, contact] : nr::events<nr::physics::CollisionEnded>(world)) {
        for (const nr::Entity entity : {contact.a, contact.b}) {
            if (FloorButton* button = button_of(world, entity)) {
                --button->touching;
            }
        }
    }
}

void update_doors(nr::World& world) {
    for (const auto [entity, door, transform] : world.registry.view<Door, nr::Transform>().each()) {
        ++door.ticks;
        if (door.state != DoorState::Opening && door.state != DoorState::Closing) {
            continue;
        }
        const float travelled = static_cast<float>(door.ticks) / static_cast<float>(door.travel_ticks);
        const float open = door.state == DoorState::Opening ? travelled : 1.f - travelled;
        transform.position = door.closed_position + door.open_offset * open;
        if (door.ticks >= door.travel_ticks) {
            trigger(world, entity, door, DoorTrigger::Finished);
        }
    }
}

} // namespace game
