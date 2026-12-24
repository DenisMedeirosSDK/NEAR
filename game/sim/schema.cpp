#include "game/sim/schema.h"

#include "game/sim/components.h"
#include "game/sim/events.h"
#include "physics/components.h"

namespace game {

nr::Schema make_schema() {
    nr::Schema schema;
    schema.components.add<nr::Transform>();
    schema.components.add<Mover>();
    schema.components.add<Lifetime>();
    schema.components.add<Spawner>();
    schema.components.add<PlayerControlled>();
    schema.components.add<PlayerStart>();
    schema.components.add<Score>();
    schema.components.add<Door>();
    schema.components.add<FloorButton>();
    schema.components.add<nr::physics::RigidBody>();
    schema.components.add<nr::physics::Collider>();
    schema.components.add<nr::physics::Character>();
    schema.components.add<nr::Visual>();
    schema.components.add<nr::Viewpoint>();

    schema.events.add<Spawned>();
    schema.events.add<Expired>();
    schema.events.add<PlayerAction>();
    schema.events.add<ButtonPressed>();
    schema.events.add<DoorChanged>();
    schema.events.add<nr::physics::CollisionBegan>();
    schema.events.add<nr::physics::CollisionEnded>();
    return schema;
}

} // namespace game
