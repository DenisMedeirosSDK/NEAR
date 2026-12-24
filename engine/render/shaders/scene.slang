// Opaque meshes with one directional light. Everything is read by address or by index: no per-draw bindings.
// The structures mirror the ones in engine/render/scene.cpp.

struct SceneVertex
{
    float4 position_u;
    float4 normal_v;
};

struct SceneInstance
{
    float4x4 to_world;
    float4 tint;
    uint material;
    uint3 unused;
};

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
    SceneVertex* vertices;
    SceneInstance* instances;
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
    SceneVertex vertex = constants.vertices[vertex_index];
    SceneInstance instance = constants.instances[constants.visible[instance_index]];
    float3x3 basis = float3x3(instance.to_world);
    // The cofactors turn normals right under any scale, also a different one per axis.
    float3 x = float3(basis[0][0], basis[1][0], basis[2][0]);
    float3 y = float3(basis[0][1], basis[1][1], basis[2][1]);
    float3 z = float3(basis[0][2], basis[1][2], basis[2][2]);
    float3 n = vertex.normal_v.xyz;

    Varyings result;
    float4 world = mul(instance.to_world, float4(vertex.position_u.xyz, 1.0));
    result.position = mul(constants.view.world_to_clip, world);
    result.normal = cross(y, z) * n.x + cross(z, x) * n.y + cross(x, y) * n.z;
    result.uv = float2(vertex.position_u.w, vertex.normal_v.w);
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
