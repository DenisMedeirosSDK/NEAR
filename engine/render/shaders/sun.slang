// The shadow of the sun. Included, never compiled alone. The structures mirror the ones in engine/render/scene.cpp,
// and the cascades engine/render/sun.h.

struct SunCascade
{
    float4x4 world_to_clip;
    float2 corner; // in fractions of the atlas
    float2 size;
    float texel; // meters
    float3 unused;
};

struct SunShadow
{
    SunCascade* cascades;
    float2 atlas_texel;
    uint count;
    uint atlas; // index in textures
};

// How much of the sun gets to a point: 0 in the shadow of something, 1 in the open. `cosine` is between the normal and
// the direction to the sun, and `pixel` is how wide the pixel is there, in meters.
float sunlit(SunShadow sun, Texture2D atlas, SamplerComparisonState shadows, float3 world, float3 normal, float cosine,
             float pixel)
{
    // The part that has no answer yet. Near the edge of a picture the next one takes over little by little, and past
    // the last one everything is in the open.
    float rest = 1.0;
    float sum = 0.0;
    float away = 0.5 + 2.0 * sqrt(1.0 - cosine * cosine);
    for (uint i = 0; i < sun.count && rest > 0.0; ++i)
    {
        SunCascade cascade = sun.cascades[i];
        // Out of the surface, for the reasons in lights.slang.
        float4 clip = mul(cascade.world_to_clip, float4(world + normal * max(cascade.texel * away, pixel), 1.0));
        float inside = 0.98 - max(abs(clip.x), abs(clip.y));
        // Farther from the sun than this picture goes, there is no answer either.
        if (inside <= 0.0 || clip.z <= 0.0)
        {
            continue;
        }
        float depth = clip.z + 2e-5;
        float2 middle = cascade.corner + (clip.xy * float2(0.5, -0.5) + 0.5) * cascade.size;
        float2 step = sun.atlas_texel * 0.75;
        float share = 0.0;
        share += atlas.SampleCmpLevelZero(shadows, middle + float2(-step.x, -step.y), depth);
        share += atlas.SampleCmpLevelZero(shadows, middle + float2(step.x, -step.y), depth);
        share += atlas.SampleCmpLevelZero(shadows, middle + float2(-step.x, step.y), depth);
        share += atlas.SampleCmpLevelZero(shadows, middle + float2(step.x, step.y), depth);
        float weight = rest * saturate(inside * 10.0);
        sum += weight * share * 0.25;
        rest -= weight;
    }
    return sum + rest;
}
