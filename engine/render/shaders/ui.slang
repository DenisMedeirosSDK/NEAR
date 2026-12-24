// Dear ImGui's triangles: positions in pixels, sRGB colors, one texture. Mirrors engine/render/debug_ui.cpp.

static const uint kVertexWords = 5; // ImDrawVert: position, uv and packed color, without padding

struct Constants
{
    uint* vertices;
    uint* indices;
    float2 to_clip; // 2 / size of the target
    uint texture_index;
};

[[vk::push_constant]] ConstantBuffer<Constants> constants;
[[vk::binding(0, 0)]] Texture2D textures[];
[[vk::binding(1, 0)]] SamplerState texture_sampler;

struct Varyings
{
    float4 position : SV_Position;
    float2 uv;
    float4 color;
};

float3 to_linear(float3 srgb)
{
    return select(srgb <= 0.04045, srgb / 12.92, pow((srgb + 0.055) / 1.055, 2.4));
}

[shader("vertex")]
Varyings vertex_main(uint vertex_index : SV_VulkanVertexID)
{
    uint* vertex = constants.vertices + constants.indices[vertex_index] * kVertexWords;
    float2 position = float2(asfloat(vertex[0]), asfloat(vertex[1]));
    uint packed = vertex[4];
    float4 color = float4(packed & 0xff, (packed >> 8) & 0xff, (packed >> 16) & 0xff, packed >> 24) / 255.0;

    Varyings result;
    // Y down in pixels, up in the engine's clip space.
    result.position = float4(position.x * constants.to_clip.x - 1.0, 1.0 - position.y * constants.to_clip.y, 0.0, 1.0);
    result.uv = float2(asfloat(vertex[2]), asfloat(vertex[3]));
    result.color = float4(to_linear(color.rgb), color.a);
    return result;
}

[shader("fragment")]
float4 fragment_main(Varyings varyings) : SV_Target
{
    return varyings.color * textures[constants.texture_index].Sample(texture_sampler, varyings.uv);
}
