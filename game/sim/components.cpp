#include "game/sim/components.h"

namespace game {

nr::ComponentTable make_component_table() {
    nr::ComponentTable table;
    table.add<nr::Transform>();
    table.add<Mover>();
    table.add<Lifetime>();
    table.add<Spawner>();
    table.add<PlayerControlled>();
    return table;
}

} // namespace game
