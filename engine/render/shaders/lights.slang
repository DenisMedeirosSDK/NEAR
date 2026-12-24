// Lamps, and which of them reach a pixel. Included, never compiled alone. The structures mirror the ones in
// engine/render/scene.cpp, and the clusters engine/render/clusters.h.

struct SceneLight
{
    float3 position;
    float range;
    float3 color;
    float cos_outer;
    float3 direction;
    float cos_inner;
};

static const uint3 kClusters = uint3(16, 9, 24); // columns, rows, slices
static const float kClusterFar = 128.0; // and the near one is 1 meter
static const uint kLightCountBits = 10;

struct LightList
{
    SceneLight* lights;
    uint* clusters;
    uint* indices;
    float2 corner; // of the view, in pixels
    float2 cells_per_pixel;
    float z_near;
    uint count;
};

// The first index and how many. `position` is SV_Position.
uint2 lights_near(LightList list, float4 position)
{
    if (list.count == 0)
    {
        return uint2(0);
    }
    uint2 cell = min(uint2((position.xy - list.corner) * list.cells_per_pixel), kClusters.xy - 1);
    // Reverse-Z without a far plane. At the edge of a triangle, the middle of the pixel may be past the horizon.
    float depth = list.z_near / max(position.z, 1e-7);
    float slice = log2(depth) * (float(kClusters.z) / log2(kClusterFar));
    uint3 at = uint3(cell, uint(clamp(slice, 0.0, float(kClusters.z - 1))));
    uint cluster = list.clusters[(at.z * kClusters.y + at.y) * kClusters.x + at.x];
    return uint2(cluster >> kLightCountBits, cluster & ((1u << kLightCountBits) - 1));
}

// What arrives at a point, and where from.
float3 arriving(SceneLight light, float3 world, out float3 to_light)
{
    float3 offset = light.position - world;
    float squared = max(dot(offset, offset), 1e-4);
    to_light = offset * rsqrt(squared);
    // The square of the distance, made to end at the range (Karis).
    float share = squared / (light.range * light.range);
    float window = saturate(1.0 - share * share);
    float cone = saturate((dot(-to_light, light.direction) - light.cos_outer) / (light.cos_inner - light.cos_outer));
    return light.color * (window * window / max(squared, 0.01) * cone * cone);
}
