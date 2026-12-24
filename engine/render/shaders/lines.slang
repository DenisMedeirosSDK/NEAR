// Debug lines. The structures mirror the ones in engine/render/lines.cpp.

struct LineVertex
{
    float4 position;
    float4 color;
};

struct Constants
{
    float4x4 world_to_clip;
    LineVertex* vertices;
    float brightness;
};

[[vk::push_constant]] ConstantBuffer<Constants> constants;

struct Varyings
{
    float4 position : SV_Position;
    float3 color;
};

[shader("vertex")]
Varyings vertex_main(uint vertex_index : SV_VulkanVertexID)
{
    LineVertex vertex = constants.vertices[vertex_index];
    Varyings result;
    result.position = mul(constants.world_to_clip, float4(vertex.position.xyz, 1.0));
    // Nearer by a thousandth of the distance (reverse-Z), so a line on a surface wins over the surface.
    result.position.z *= 1.001;
    result.color = vertex.color.rgb * constants.brightness;
    return result;
}

[shader("fragment")]
float4 fragment_main(Varyings varyings) : SV_Target
{
    return float4(varyings.color, 1.0);
}
