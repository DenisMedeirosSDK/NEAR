#pragma once

// assets/config/quality.json: what the picture gives up as the screen is divided, since each view repeats
// part of the work (docs/OTIMIZACOES.md, section 6).

#include "core/error.h"
#include "data/reflect.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace nr::assets {

inline constexpr std::string_view kQualityPath = "config/quality.json";

struct Quality {
    uint32_t samples = 4; // per pixel, which smooths the edges: 1, 2, 4 or 8, or the nearest the GPU has
    // The shadow of the sun is drawn once for each stretch of distance from the camera, near ones in more
    // detail.
    uint32_t sun_cascades = 4;        // up to 4; 0 for no shadow
    uint32_t sun_shadow_size = 2048;  // pixels on the side of each
    float sun_shadow_distance = 60.f; // meters; nothing farther is in shadow
    float particles = 1.f;            // the share of them that appears, from 0 to 1
};
NR_REFLECT(Quality, samples, sun_cascades, sun_shadow_size, sun_shadow_distance, particles)
Result<void> nr_validate(const Quality& quality);

struct QualityProfile {
    uint32_t version = 1;
    Quality one_view;
    Quality two_views{
        .sun_cascades = 3, .sun_shadow_size = 1536, .sun_shadow_distance = 50.f, .particles = 0.75f};
    Quality four_views{.samples = 2,
                       .sun_cascades = 2,
                       .sun_shadow_size = 1024,
                       .sun_shadow_distance = 40.f,
                       .particles = 0.5f};

    // Three views are as small as four.
    const Quality& of(size_t views) const {
        return views > 2 ? four_views : views == 2 ? two_views : one_view;
    }
};
NR_REFLECT(QualityProfile, version, one_view, two_views, four_views)
Result<void> nr_validate(const QualityProfile& profile);

// `source` names the text in errors.
Result<QualityProfile> read_quality(std::string_view text, std::string_view source);

// The text in canonical form.
Result<std::string> format_quality(std::string_view text, std::string_view source);

} // namespace nr::assets
