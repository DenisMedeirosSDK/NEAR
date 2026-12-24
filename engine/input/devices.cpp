#include "input/devices.h"

#include <algorithm>

namespace nr::input {

const Gamepad* Devices::find(uint32_t id) const {
    const auto found = std::ranges::find(gamepads, id, &Gamepad::id);
    return found == gamepads.end() ? nullptr : &*found;
}

Vec2 apply_dead_zone(const Vec2& stick, float radius) {
    const float length = glm::length(stick);
    if (length <= radius || length <= 0.f) {
        return Vec2(0.f);
    }
    return stick / length * std::min((length - radius) / (1.f - radius), 1.f);
}

} // namespace nr::input
