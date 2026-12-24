// Opaque meshes with one directional light. Everything is read by address or by index: no per-draw bindings.
// The structures mirror the ones in engine/render/scene.cpp.

#include "mesh.slang"

struct SceneMaterial
{
    float4 base_color;
    uint base_texture;
    uint3 unused;
};

struct SceneView
{
    float4x4 world_to_clip;
    float4 to_sun;
    float4 sun_color;
    float4 ambient;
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

struct Varyings
{
    float4 position : SV_Position;
    float3 normal;
    float2 uv;
    float4 tint;
    nointerpolation uint material;
};

[shader("vertex")]
Varyings vertex_main(uint vertex_index : SV_VulkanVertexID, uint instance_index : SV_VulkanInstanceID)
{
    MeshVertex vertex = constants.vertices[vertex_index];
    MeshInstance instance = constants.instances[constants.visible[instance_index]];

    Varyings result;
    result.position = mul(constants.view.world_to_clip, float4(world_position(vertex, instance), 1.0));
    result.normal = world_normal(vertex, instance);
    result.uv = texture_position(vertex, instance);
    result.tint = instance.tint;
    result.material = instance.material;
    return result;
}

[shader("fragment")]
float4 fragment_main(Varyings varyings) : SV_Target
{
    SceneMaterial material = constants.materials[varyings.material];
    float4 texel = textures[NonUniformResourceIndex(material.base_texture)].Sample(texture_sampler, varyings.uv);
    float3 albedo = texel.rgb * material.base_color.rgb * varyings.tint.rgb;
    float3 normal = normalize(varyings.normal);
    float sun = max(0.0, dot(normal, constants.view.to_sun.xyz));
    float sky = 0.5 + 0.5 * normal.y; // less light from below
    float3 light = constants.view.sun_color.rgb * sun / 3.14159265 + constants.view.ambient.rgb * lerp(0.5, 1.0, sky);
    return float4(albedo * light, 1.0);
}
