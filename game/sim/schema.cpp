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
    schema.components.add<Match>();
    schema.components.add<Crown>();
    schema.components.add<Home>();
    schema.components.add<Door>();
    schema.components.add<FloorButton>();
    schema.components.add<nr::physics::RigidBody>();
    schema.components.add<nr::physics::Collider>();
    schema.components.add<nr::physics::Character>();
    schema.components.add<nr::Visual>();
    schema.components.add<nr::Light>();
    schema.components.add<nr::Emitter>();
    schema.components.add<nr::Environment>();
    schema.components.add<nr::Viewpoint>();

    schema.events.add<Spawned>();
    schema.events.add<Expired>();
    schema.events.add<PlayerPlaced>();
    schema.events.add<PlayerJumped>();
    schema.events.add<PlayerPushed>();
    schema.events.add<PlayerFell>();
    schema.events.add<CrownTaken>();
    schema.events.add<CrownDropped>();
    schema.events.add<PointScored>();
    schema.events.add<MatchChanged>();
    schema.events.add<ButtonPressed>();
    schema.events.add<DoorChanged>();
    schema.events.add<nr::physics::CollisionBegan>();
    schema.events.add<nr::physics::CollisionEnded>();
    return schema;
}

} // namespace game
