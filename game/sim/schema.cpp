#include "game/sim/schema.h"

#include "game/sim/components.h"
#include "game/sim/events.h"

namespace game {

nr::Schema make_schema() {
    nr::Schema schema;
    schema.components.add<nr::Transform>();
    schema.components.add<Mover>();
    schema.components.add<Lifetime>();
    schema.components.add<Spawner>();
    schema.components.add<PlayerControlled>();
    schema.components.add<Score>();

    schema.events.add<Spawned>();
    schema.events.add<Expired>();
    schema.events.add<PlayerAction>();
    return schema;
}

} // namespace game
