#pragma once

// Colors in files are sRGB, as in any picture editor; light is added up in linear.

#include "core/math.h"

#include <cmath>

namespace game {

inline nr::Vec3 to_linear(const nr::Vec3& srgb) {
    const auto channel = [](float c) {
        return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
    };
    return {channel(srgb.x), channel(srgb.y), channel(srgb.z)};
}

} // namespace game
