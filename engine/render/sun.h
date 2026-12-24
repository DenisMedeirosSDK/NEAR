#pragma once

// Internal to engine/render: where to draw the shadow of the sun from. What a camera sees, up to some
// distance, is cut in stretches, and the sun looks at each with a picture of its own, so what is near gets
// more detail.

#include "render/frame.h"

#include <vector>

namespace nr::render {

// Pixels around the edge that are not used: for soft edges, and for moving in whole pixels.
inline constexpr uint32_t kCascadeBorder = 4;

// One row for each view, with its cascades side by side.
inline glm::uvec2 sun_atlas_extent(size_t views, const assets::Quality& quality) {
    return {quality.sun_cascades * quality.sun_shadow_size,
            static_cast<uint32_t>(views) * quality.sun_shadow_size};
}

struct Cascade {
    Mat4 world_to_clip{1.f}; // no perspective; reverse-Z, 1 toward the sun
    assets::Sphere covers;   // everything of the stretch
    float texel = 0.f;       // meters on the side of a pixel
};

// From near to far. A pixel covers the same piece of the world wherever the camera goes and however it turns,
// or the edges of still shadows would shimmer.
void sun_cascades(const Camera& camera, float aspect, const Vec3& direction, const assets::Quality& quality,
                  std::vector<Cascade>& out);

} // namespace nr::render
