// Particles: a square for each, turned to the camera. The structures mirror the ones in engine/render/particles.cpp.

#include "lights.slang"
#include "sun.slang"
#include "view.slang"

struct Particle
{
    float3 position;
    float size; // meters across
    float3 color;
    float opacity;
    float3 stretch; // meters longer, in this direction
    float glow; // 0 covers what is behind, 1 only adds light
    float angle;
    float strength; // of its own light; 0 is lit by the scene
    uint shape;
    uint unused;
};

static const uint kSoft = 0;
static const uint kDisc = 1;
static const uint kPaper = 2;

struct Constants
{
    SceneView* view;
    Particle* particles;
    uint* visible; // the farthest first
};

[[vk::push_constant]] ConstantBuffer<Constants> constants;
[[vk::binding(0, 0)]] Texture2D textures[];
[[vk::binding(3, 0)]] SamplerComparisonState shadow_sampler;

struct Varyings
{
    float4 position : SV_Position;
    float2 place; // -1 to 1 on each side
    nointerpolation float4 color; // already multiplied by the opacity, which is in w
    nointerpolation float glow;
    nointerpolation uint shape;
};

static const float2 kCorners[6] = { float2(-1, -1), float2(1, -1), float2(1, 1), float2(-1, -1), float2(1, 1), float2(-1, 1) };

// What gets to the middle of a particle, which has no side of its own: as if half of it faced each light. Once for the
// whole square, so shadows and lamps cost by the particle and not by the pixel.
float3 arriving_at(float3 world)
{
    SceneView* view = constants.view;
    const float share = 0.5 / 3.14159265;
    float3 light = view->ambient.rgb * 0.75;
    float3 to_sun = view->to_sun.xyz;
    SunShadow sun = view->sun_shadow;
    if (any(view->sun_color.rgb > 0.0))
    {
        light += view->sun_color.rgb * (share * sunlit(sun, textures[sun.atlas], shadow_sampler, world, to_sun, 1.0, 0.0));
    }
    LightList lamps = view->lamps;
    if (lamps.count == 0)
    {
        return light;
    }
    // Where it is on the screen, to find the lamps near it; one that is half outside takes the ones at the edge.
    float4 clip = mul(view->world_to_clip, float4(world, 1.0));
    float3 at = clip.xyz / max(clip.w, 1e-4);
    float2 cells = float2(kClusters.xy);
    float2 cell = clamp((at.xy * float2(0.5, -0.5) + 0.5) * cells, 0.0, cells - 0.5);
    uint2 range = lights_near(lamps, float4(lamps.corner + cell / lamps.cells_per_pixel, saturate(at.z), 1.0));
    for (uint i = 0; i < range.y; ++i)
    {
        SceneLight lamp = lamps.lights[lamps.indices[range.x + i]];
        float3 to_lamp;
        float3 arrives = arriving(lamp, world, to_lamp);
        if (any(arrives > 0.0))
        {
            light += arrives * (share * lit(lamps, textures[lamps.atlas], shadow_sampler, lamp, world, world - lamp.position,
                                            to_lamp, 0.0));
        }
    }
    return light;
}

[shader("vertex")]
Varyings vertex_main(uint vertex_index : SV_VulkanVertexID)
{
    Particle particle = constants.particles[constants.visible[vertex_index / 6]];
    SceneView* view = constants.view;
    float2 corner = kCorners[vertex_index % 6];

    float3 from_eye = particle.position - view->eye.xyz;
    float away = max(length(from_eye), 1e-4);
    float3 forward = from_eye / away;
    float half_size = particle.size * 0.5;
    float brightness = 1.0;
    float3 right = normalize(view->world_to_clip[0].xyz);
    float3 up = normalize(view->world_to_clip[1].xyz);
    float2 half_sizes = float2(half_size);
    float3 along = particle.stretch - forward * dot(particle.stretch, forward);
    float length_along = length(along);
    if (length_along > 1e-4)
    {
        up = along / length_along;
        right = cross(forward, up);
        half_sizes.y += length_along * 0.5;
    }
    else
    {
        float2 turn = float2(cos(particle.angle), sin(particle.angle));
        float3 turned = right * turn.x + up * turn.y;
        up = up * turn.x - right * turn.y;
        right = turned;
        if (particle.shape == kPaper)
        {
            // Seen from the side now and then, and darker there.
            float facing = cos(particle.angle * 1.7);
            half_sizes.x *= max(abs(facing), 0.08);
            brightness = 0.55 + 0.45 * abs(facing);
        }
    }

    Varyings result;
    float3 world = particle.position + right * (corner.x * half_sizes.x) + up * (corner.y * half_sizes.y);
    if (particle.shape == kSoft)
    {
        // At the same place of the screen, but as near as the front of a ball: the ground under a puff would otherwise
        // cut it in a straight line.
        world = view->eye.xyz + (world - view->eye.xyz) * max(1.0 - half_size / away, 0.1);
    }
    result.position = mul(view->world_to_clip, float4(world, 1.0));
    result.place = corner;
    // One that is about to go through the camera would cover the screen.
    float opacity = particle.opacity * saturate((away - 0.3) / 0.7);
    float3 light = particle.strength > 0.0 ? float3(particle.strength) : arriving_at(particle.position);
    result.color = float4(particle.color * light * (brightness * opacity), opacity);
    result.glow = particle.glow;
    result.shape = particle.shape;
    return result;
}

[shader("fragment")]
float4 fragment_main(Varyings varyings) : SV_Target
{
    float inside = 1.0;
    float squared = dot(varyings.place, varyings.place);
    if (varyings.shape == kSoft)
    {
        inside = saturate(1.0 - squared);
        inside *= inside;
    }
    else if (varyings.shape == kDisc)
    {
        float distance = sqrt(squared);
        inside = saturate((1.0 - distance) / max(fwidth(distance), 1e-4));
    }
    // What it covers and what it adds are apart, so fire and smoke are drawn together, in order.
    return float4(varyings.color.rgb * inside, varyings.color.a * inside * (1.0 - varyings.glow));
}
