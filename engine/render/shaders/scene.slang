// Opaque meshes lit by the sun, the sky and lamps. Everything is read by address or by index: no per-draw bindings.
// The structures mirror the ones in engine/render/scene.cpp.

#include "brdf.slang"
#include "lights.slang"
#include "mesh.slang"
#include "sun.slang"

struct SceneMaterial
{
    float4 base_color;
    float3 emission;
    float metallic;
    float roughness;
    // Indices in textures; 0 is none.
    uint color_texture;
    uint surface_texture;
    uint normal_texture;
    uint emission_texture;
    float tiles_per_meter; // 0 to lay the textures as the mesh says
    uint2 unused;
};

struct SceneView
{
    float4x4 world_to_clip;
    float4 to_sun;
    float4 sun_color;
    float4 ambient; // from straight above; half of it from below
    float4 eye;
    LightList lamps;
    SunShadow sun_shadow;
};

struct Constants
{
    SceneView* view;
    MeshVertex* vertices;
    MeshInstance* instances;
    uint* visible; // instances that this view draws, grouped by mesh
    SceneMaterial* materials;
};

[[vk::push_constant]] ConstantBuffer<Constants> constants;
[[vk::binding(0, 0)]] Texture2D textures[];
[[vk::binding(1, 0)]] SamplerState texture_sampler;
[[vk::binding(3, 0)]] SamplerComparisonState shadow_sampler;

struct Varyings
{
    // It runs twice, for the depth and for the color, and both must give the same to the last bit. Slang ignores
    // `precise`, without a warning.
    [[vk::invariant]] float4 position : SV_Position;
    float3 world;
    float3 normal;
    float2 uv;
    float4 tint;
    nointerpolation uint material;
};

[shader("vertex")]
Varyings vertex_main(uint vertex_index : SV_VulkanVertexID, uint instance_index : SV_VulkanInstanceID)
{
    MeshInstance instance = constants.instances[constants.visible[instance_index]];
    MeshVertex vertex = constants.vertices[vertex_index + instance.vertex_shift];

    Varyings result;
    result.world = world_position(vertex, instance);
    result.position = mul(constants.view.world_to_clip, float4(result.world, 1.0));
    result.normal = world_normal(vertex, instance);
    float tiles_per_meter = constants.materials[instance.material].tiles_per_meter;
    result.uv = tiles_per_meter > 0.0 ? meters_on_face(vertex, instance) * tiles_per_meter
                                      : texture_position(vertex, instance);
    result.tint = instance.tint;
    result.material = instance.material;
    return result;
}

// Bends the normal by a texture that has green up. The directions in which the texture grows come from the pixels
// around (Mikkelsen, 2010), so meshes do not carry them.
float3 bend(float3 normal, float3 world, float2 uv, float2 texel)
{
    float3 world_x = ddx(world);
    float3 world_y = ddy(world);
    float2 uv_x = ddx(uv);
    float2 uv_y = ddy(uv);
    float3 across_y = cross(world_y, normal);
    float3 across_x = cross(normal, world_x);
    float flip = dot(world_x, across_y) < 0.0 ? -1.0 : 1.0; // the screen may run either way
    float3 right = (across_y * uv_x.x + across_x * uv_y.x) * flip;
    float3 down = (across_y * uv_x.y + across_x * uv_y.y) * flip;
    float largest = max(dot(right, right), dot(down, down));
    if (largest <= 0.0)
    {
        return normal; // no texture coordinates
    }
    float2 slope = texel * 2.0 - 1.0;
    float z = sqrt(saturate(1.0 - dot(slope, slope)));
    return normalize((right * slope.x - down * slope.y) * rsqrt(largest) + normal * z);
}

float3 sky(float3 direction)
{
    return constants.view.ambient.rgb * (0.75 + 0.25 * direction.y);
}

float4 sample(uint index, float2 uv)
{
    return textures[NonUniformResourceIndex(index)].Sample(texture_sampler, uv);
}

[shader("fragment")]
float4 fragment_main(Varyings varyings) : SV_Target
{
    SceneMaterial material = constants.materials[varyings.material];
    float3 color = material.base_color.rgb * varyings.tint.rgb;
    float occlusion = 1.0;
    float roughness = material.roughness;
    float metallic = material.metallic;
    float3 emission = material.emission * varyings.tint.rgb;
    float3 normal = normalize(varyings.normal);
    // Every pixel of a triangle has the same material, so sampling inside the branches is well defined.
    if (material.color_texture != 0)
    {
        color *= sample(material.color_texture, varyings.uv).rgb;
    }
    if (material.surface_texture != 0)
    {
        float3 texel = sample(material.surface_texture, varyings.uv).rgb;
        occlusion = texel.r;
        roughness *= texel.g;
        metallic *= texel.b;
    }
    if (material.normal_texture != 0)
    {
        normal = bend(normal, varyings.world, varyings.uv, sample(material.normal_texture, varyings.uv).rg);
    }
    if (material.emission_texture != 0)
    {
        emission *= sample(material.emission_texture, varyings.uv).rgb;
    }

    Surface surface = make_surface(color, metallic, roughness);
    float3 to_eye = constants.view.eye.xyz - varyings.world;
    float pixel = constants.view.lamps.pixel * length(to_eye);
    to_eye = normalize(to_eye);
    float3 light = float3(0.0);
    float3 to_sun = constants.view.to_sun.xyz;
    float facing_sun = dot(normalize(varyings.normal), to_sun);
    if (facing_sun > 0.0 && dot(normal, to_sun) > 0.0)
    {
        SunShadow sun = constants.view.sun_shadow;
        light = reflected(surface, normal, to_eye, to_sun) * constants.view.sun_color.rgb;
        light *= sunlit(sun, textures[sun.atlas], shadow_sampler, varyings.world, normalize(varyings.normal), facing_sun,
                        pixel);
    }

    LightList lamps = constants.view.lamps;
#ifdef NEAR_EVERY_LIGHT // tests/render/every_light.slang: the slow way, to compare
    for (uint i = 0; i < lamps.count; ++i)
    {
        SceneLight lamp = lamps.lights[i];
#else
    uint2 range = lights_near(lamps, varyings.position);
    for (uint i = 0; i < range.y; ++i)
    {
        SceneLight lamp = lamps.lights[lamps.indices[range.x + i]];
#endif
        float3 to_lamp;
        float3 arrives = arriving(lamp, varyings.world, to_lamp);
        // Most lamps of a cluster do not reach every pixel of it, and asking for the shadow costs the most.
        if (any(arrives > 0.0) && dot(normal, to_lamp) > 0.0)
        {
            arrives *= lit(lamps, textures[lamps.atlas], shadow_sampler, lamp, varyings.world,
                           varyings.world - lamp.position, normalize(varyings.normal), pixel);
            light += reflected(surface, normal, to_eye, to_lamp) * arrives;
        }
    }

    // The sky: a rough surface mirrors a wide part of it, which is close to what comes from above the surface.
    float3 share = mirrored_share(surface, saturate(dot(normal, to_eye)));
    float3 mirrored = sky(normalize(lerp(reflect(-to_eye, normal), normal, surface.roughness * surface.roughness)));
    light += (share * mirrored + (1.0 - share) * surface.diffuse * sky(normal)) * occlusion;
    return float4(light + emission, 1.0);
}
