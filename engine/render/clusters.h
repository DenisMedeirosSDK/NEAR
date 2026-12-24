#pragma once

// Internal to engine/render: which lights reach each part of a view, so that a pixel only adds the ones near
// it (Forward+). A view is cut in columns and rows of the screen, and in slices of depth that get thicker
// with the distance. The shader finds its cluster the same way (shaders/lights.slang).

#include "render/frame.h"

#include <cstdint>
#include <span>
#include <vector>

namespace nr::render {

inline constexpr uint32_t kClusterColumns = 16;
inline constexpr uint32_t kClusterRows = 9;
inline constexpr uint32_t kClusterSlices = 24;
inline constexpr uint32_t kClusters = kClusterColumns * kClusterRows * kClusterSlices;
// The first slice ends about here, and the last one starts near kClusterFar and has no end. Meters.
inline constexpr float kClusterNear = 1.f;
inline constexpr float kClusterFar = 128.f;
// A cluster is a place in the list of indices and how many follow, in the low bits. There is room for every
// light in every cluster.
inline constexpr uint32_t kLightCountBits = 10;
inline constexpr uint32_t kMaxLights = (1u << kLightCountBits) - 1;
static_assert(uint64_t{kMaxLights} * kClusters <= (uint64_t{1} << (32 - kLightCountBits)));

// What a light can reach: a sphere, smaller than its range for a narrow spot.
assets::Sphere bounds_of(const Light& light);

class LightClusters {
public:
    // Replaces what was there. Never leaves a light out of a cluster it reaches; it may be in some it does
    // not.
    void build(const Camera& camera, float aspect, std::span<const Light> lights);

    // One for each cluster: by slice, then row from the top, then column.
    std::span<const uint32_t> clusters() const { return clusters_; }

    // The lights of all clusters, one after the other.
    std::span<const uint32_t> indices() const { return indices_; }

private:
    struct Pair {
        uint32_t cluster = 0;
        uint32_t light = 0;
    };

    std::vector<Pair> pairs_;
    std::vector<uint32_t> clusters_;
    std::vector<uint32_t> indices_;
};

// The slice at this distance along the view's axis.
uint32_t slice_at(float depth);

} // namespace nr::render
