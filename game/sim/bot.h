#pragma once

#include "core/error.h"
#include "core/math.h"
#include "nav/nav.h"
#include "sim/world.h"

#include <vector>

namespace game {

// Where players can walk, with the doors as gates.
nr::Result<nr::nav::Mesh> walking_mesh(const nr::World& world);

// Plays for slots from what it sees in the World: goes after the crown, around what is in the way, pushes who
// has it, and runs away with it. Without a crown in the scene it is nr::scripted_command. The same World
// gives the same command, whatever this one did before: it only keeps the navigation mesh, which it makes
// again when the static bodies change.
class Bots {
public:
    // `starts` also presses the button that starts the match, for when nobody else will.
    nr::PlayerCommand command(const nr::World& world, uint8_t slot, bool starts);

private:
    // Towards `goal`, both on the ground; false when there is no way.
    bool walk(const nr::World& world, const nr::nav::Walker& walker, const nr::Vec3& here,
              const nr::Vec3& goal, nr::Vec3& way);

    nr::nav::Mesh mesh_;
    std::vector<nr::nav::Gate> gates_;
    std::vector<nr::Vec3> corners_;
};

} // namespace game
