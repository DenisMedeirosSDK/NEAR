#include "render/clusters.h"

#include "core/assert.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace nr::render {

namespace {

float slices_per_doubling() {
    return static_cast<float>(kClusterSlices) / std::log2(kClusterFar / kClusterNear);
}

// Where a slice starts; the first one starts at the eye.
float slice_start(uint32_t slice) {
    if (slice == 0) {
        return 0.f;
    }
    return slice < kClusterSlices
               ? kClusterNear * std::exp2(static_cast<float>(slice) / slices_per_doubling())
               : std::numeric_limits<float>::infinity();
}

// The cells of a side of the screen touched by [low, high], in meters on a slab between two depths. False
// when none is.
struct Cells {
    uint32_t first = 0;
    uint32_t last = 0;
};

bool cells(float low, float high, float near_depth, float far_depth, float scale, uint32_t count,
           Cells& out) {
    // Seen from the eye, a point goes toward the middle of the screen with the distance.
    const float from = low * scale / (low < 0.f ? near_depth : far_depth);
    const float to = high * scale / (high > 0.f ? near_depth : far_depth);
    if (to < -1.f || from > 1.f) {
        return false;
    }
    const auto cell = [&](float at) {
        return static_cast<uint32_t>(
            std::clamp((at * 0.5f + 0.5f) * static_cast<float>(count), 0.f, static_cast<float>(count - 1)));
    };
    out = {.first = cell(from), .last = cell(to)};
    return true;
}

} // namespace

uint32_t slice_at(float depth) {
    const float slice = std::log2(std::max(depth, 1e-6f) / kClusterNear) * slices_per_doubling();
    return static_cast<uint32_t>(std::clamp(slice, 0.f, static_cast<float>(kClusterSlices - 1)));
}

assets::Sphere bounds_of(const Light& light) {
    if (light.cos_outer <= 0.f) {
        return {.center = light.position, .radius = light.range};
    }
    const float cosine = light.cos_outer;
    // Around the whole cone: a wide one ends in a disk larger than the rest of it.
    if (cosine < std::sqrt(0.5f)) {
        return {.center = light.position + light.direction * (light.range * cosine),
                .radius = light.range * std::sqrt(1.f - cosine * cosine)};
    }
    const float radius = light.range / (2.f * cosine);
    return {.center = light.position + light.direction * radius, .radius = radius};
}

void LightClusters::build(const Camera& camera, float aspect, std::span<const Light> lights) {
    NR_ASSERT(lights.size() <= kMaxLights, "{} lights, and there is room for {}", lights.size(), kMaxLights);
    const Quat to_view = glm::conjugate(camera.rotation);
    const float scale_y = 1.f / std::tan(camera.fov_y * 0.5f);
    const float scale_x = scale_y / aspect;
    clusters_.assign(kClusters, 0);
    pairs_.clear();
    for (uint32_t i = 0; i < lights.size(); ++i) {
        const assets::Sphere sphere = bounds_of(lights[i]);
        const Vec3 center = to_view * (sphere.center - camera.position);
        const float right = center.x;
        const float down = -center.y;
        const float depth = -center.z;
        const float radius = sphere.radius;
        if (depth + radius <= camera.z_near) {
            continue;
        }
        const float nearest = std::max(depth - radius, camera.z_near);
        const uint32_t last_slice = slice_at(depth + radius);
        for (uint32_t slice = slice_at(nearest); slice <= last_slice; ++slice) {
            const float from = std::max(slice_start(slice), nearest);
            const float to = std::max(from, std::min(slice_start(slice + 1), depth + radius));
            // The sphere cut at the depth of the slice where it is widest is a circle.
            const float off = std::max({0.f, from - depth, depth - to});
            const float circle = radius * radius - off * off;
            const float reach = std::sqrt(std::max(circle, 0.f));
            Cells rows;
            if (!cells(down - reach, down + reach, from, to, scale_y, kClusterRows, rows)) {
                continue;
            }
            for (uint32_t row = rows.first; row <= rows.last; ++row) {
                // The same again with the part of the circle that is in this row.
                const float top = (2.f * static_cast<float>(row) / kClusterRows - 1.f) / scale_y;
                const float bottom = (2.f * static_cast<float>(row + 1) / kClusterRows - 1.f) / scale_y;
                const float above = std::min(top * from, top * to) - down;
                const float below = down - std::max(bottom * from, bottom * to);
                const float away = std::max({0.f, above, below});
                const float half = std::sqrt(std::max(circle - away * away, 0.f));
                Cells columns;
                if (!cells(right - half, right + half, from, to, scale_x, kClusterColumns, columns)) {
                    continue;
                }
                const uint32_t first = (slice * kClusterRows + row) * kClusterColumns;
                for (uint32_t column = columns.first; column <= columns.last; ++column) {
                    pairs_.push_back({.cluster = first + column, .light = i});
                    ++clusters_[first + column];
                }
            }
        }
    }
    // From counts to places, and then each light to its place.
    indices_.resize(pairs_.size());
    uint32_t next = 0;
    for (uint32_t& cluster : clusters_) {
        const uint32_t count = cluster;
        cluster = next << kLightCountBits;
        next += count;
    }
    for (const Pair& pair : pairs_) {
        uint32_t& cluster = clusters_[pair.cluster];
        constexpr uint32_t kCount = (1u << kLightCountBits) - 1;
        indices_[(cluster >> kLightCountBits) + (cluster & kCount)] = pair.light;
        ++cluster;
    }
}

} // namespace nr::render
