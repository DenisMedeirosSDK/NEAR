// Lamps, which of them reach a pixel, and what is in the way. Included, never compiled alone. The structures mirror
// the ones in engine/render/scene.cpp, the clusters engine/render/clusters.h and the tiles engine/render/shadows.h.

struct SceneLight
{
    float3 position;
    float range;
    float3 color;
    float cos_outer;
    float3 direction;
    float cos_inner;
    uint first_tile; // of its shadow
    uint tiles; // 0 without one, 1 for a cone and 6 for the faces of a cube
    uint2 unused;
};

// The scene as the light sees it, in a part of the atlas.
struct ShadowTile
{
    float4x4 world_to_clip;
    float2 corner; // in fractions of the atlas
    float size;
    float texel; // the width of one, one meter away
};

static const uint3 kClusters = uint3(16, 9, 24); // columns, rows, slices
static const float kClusterFar = 128.0; // and the near one is 1 meter
static const uint kLightCountBits = 10;

struct LightList
{
    SceneLight* lights;
    uint* clusters;
    uint* indices;
    ShadowTile* tiles;
    float2 corner; // of the view, in pixels
    float2 cells_per_pixel;
    float z_near;
    uint count;
    uint atlas; // index in textures
    float pixel; // how wide one is, one meter away from the camera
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

// How much of the light gets to a point: 0 in the shadow of something, 1 in the open. `offset` goes from the light to
// the point, and `pixel` is how wide the pixel is there, in meters.
float lit(LightList list, Texture2D atlas, SamplerComparisonState shadows, SceneLight light, float3 world, float3 offset,
          float3 normal, float pixel)
{
    if (light.tiles == 0)
    {
        return 1.0;
    }
    uint tile_index = light.first_tile;
    float3 sizes = abs(offset);
    float away = max(sizes.x, max(sizes.y, sizes.z));
    if (light.tiles == 6)
    {
        if (away == sizes.x)
        {
            tile_index += offset.x > 0.0 ? 0 : 1;
        }
        else if (away == sizes.y)
        {
            tile_index += offset.y > 0.0 ? 2 : 3;
        }
        else
        {
            tile_index += offset.z > 0.0 ? 4 : 5;
        }
    }
    ShadowTile tile = list.tiles[tile_index];
    // A texel of the atlas covers a piece of the surface, so the surface would shade itself in stripes. Moving the
    // point out of it, more where the light comes from the side, avoids that.
    // Also, the camera and the light draw the mesh with different details. The surface of the one that the camera sees
    // may be up to a pixel inside the other (choose_lod in engine/render/frame.h).
    float distance = length(offset);
    float cosine = saturate(-dot(offset, normal) / distance);
    world += normal * (tile.texel * distance * (0.5 + 2.0 * sqrt(1.0 - cosine * cosine)) + pixel);
    float4 clip = mul(tile.world_to_clip, float4(world, 1.0));
    float2 at = clip.xy / clip.w * float2(0.5, -0.5) + 0.5;
    float depth = clip.z / clip.w * 1.001;
    // Four places, each a mix of four texels: a soft edge of three.
    const float step = 0.75 / 4096.0;
    float2 middle = tile.corner + at * tile.size;
    float sum = 0.0;
    sum += atlas.SampleCmpLevelZero(shadows, middle + float2(-step, -step), depth);
    sum += atlas.SampleCmpLevelZero(shadows, middle + float2(step, -step), depth);
    sum += atlas.SampleCmpLevelZero(shadows, middle + float2(-step, step), depth);
    sum += atlas.SampleCmpLevelZero(shadows, middle + float2(step, step), depth);
    return sum * 0.25;
}
