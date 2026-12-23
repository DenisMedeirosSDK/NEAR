// One triangle that needs no buffers: proof that shaders, pipelines and the engine's clip space work.

struct Vertex
{
    float4 position : SV_Position;
    float3 color;
};

[shader("vertex")]
Vertex vertex_main(uint index : SV_VertexID)
{
    static const float2 kPositions[3] = { float2(0.0, 0.5), float2(-0.5, -0.5), float2(0.5, -0.5) };
    static const float3 kColors[3] = { float3(1, 0, 0), float3(0, 1, 0), float3(0, 0, 1) };
    Vertex vertex;
    vertex.position = float4(kPositions[index], 0.5, 1.0);
    vertex.color = kColors[index];
    return vertex;
}

[shader("fragment")]
float4 fragment_main(Vertex vertex) : SV_Target
{
    return float4(vertex.color, 1.0);
}
