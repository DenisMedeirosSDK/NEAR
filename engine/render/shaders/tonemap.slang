// From light, without a limit, to the colors of a screen. Mirrors engine/render/tonemap.cpp.

struct Constants
{
    uint light; // index in textures
    float exposure;
};

[[vk::push_constant]] ConstantBuffer<Constants> constants;
[[vk::binding(0, 0)]] Texture2D textures[];

struct Varyings
{
    float4 position : SV_Position;
};

// One triangle that covers the screen.
[shader("vertex")]
Varyings vertex_main(uint vertex_index : SV_VulkanVertexID)
{
    Varyings result;
    result.position = float4(vertex_index == 1 ? 3.0 : -1.0, vertex_index == 2 ? 3.0 : -1.0, 0.0, 1.0);
    return result;
}

// Khronos PBR Neutral: a color lit by white light comes out as it is in the material, and only what is brighter than
// 0.8 is compressed, turning white little by little. The 4% taken from every channel is what any surface reflects of
// the light, which would wash the colors out.
float3 tonemap(float3 color)
{
    const float start = 0.8 - 0.04;
    const float desaturation = 0.15;
    float lowest = min(color.r, min(color.g, color.b));
    color -= lowest < 0.08 ? lowest - 6.25 * lowest * lowest : 0.04;
    float peak = max(color.r, max(color.g, color.b));
    if (peak < start)
    {
        return color;
    }
    const float room = 1.0 - start;
    float compressed = 1.0 - room * room / (peak + room - start);
    color *= compressed / peak;
    float white = 1.0 - 1.0 / (desaturation * (peak - compressed) + 1.0);
    return lerp(color, float3(compressed), white);
}

[shader("fragment")]
float4 fragment_main(Varyings varyings) : SV_Target
{
    float3 light = textures[constants.light].Load(int3(int2(varyings.position.xy), 0)).rgb;
    // The target is sRGB, so the GPU encodes the result.
    return float4(tonemap(max(light, 0.0) * constants.exposure), 1.0);
}
