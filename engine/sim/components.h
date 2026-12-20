#pragma once

// Components every game has. Game components live in game/sim; all of them are listed in the component table
// the game builds (game/sim/components.cpp).

#include "core/math.h"
#include "data/reflect.h"

#include <entt/entity/entity.hpp>

#include <string>

namespace nr {

using Entity = entt::entity;
inline constexpr Entity kNoEntity = entt::null;

struct Transform {
    Vec3 position{0.f};
    Quat rotation = quat_from_xyzw(0.f, 0.f, 0.f, 1.f);
    Vec3 scale{1.f};
};
NR_REFLECT(Transform, position, rotation, scale)

// The entity's id in files, dumps and logs: unique in the World. Not in the component table because files
// write it as the entity's key, not as a component.
struct Name {
    std::string value;
};
NR_REFLECT(Name, value)

} // namespace nr
