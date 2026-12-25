// Moves the vertices of one mesh to a pose, once per frame: every view and every shadow draws the result as if the
// mesh had been made that way. The structures mirror the ones in engine/render/skin.cpp and assets::VertexSkin.

#include "mesh.slang"

struct VertexSkin
{
    uint joints; // four of 8 bits
    uint weights; // the same, fractions of 255
};

struct Joint
{
    float4 rows[3];
};

struct Constants
{
    MeshVertex* source;
    VertexSkin* skins;
    Joint* joints;
    MeshVertex* moved;
    // Lowest corner, then size: positions are kept as fractions of it (assets::Cube).
    float4 source_cube;
    float4 moved_cube; // holds every pose
    uint count;
};

[[vk::push_constant]] ConstantBuffer<Constants> constants;

uint pair(float2 fractions)
{
    uint2 steps = uint2(saturate(fractions) * 65535.0 + 0.5);
    return steps.x | steps.y << 16;
}

// The sphere of directions folded into a square, as in engine/assets/mesh.cpp.
float2 fold(float3 direction)
{
    float3 n = direction / (abs(direction.x) + abs(direction.y) + abs(direction.z));
    return n.z >= 0.0 ? n.xy : (1.0 - abs(n.yx)) * select(n.xy >= 0.0, float2(1.0), float2(-1.0));
}

[shader("compute")]
[numthreads(64, 1, 1)]
void compute_main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= constants.count)
    {
        return;
    }
    MeshVertex vertex = constants.source[id.x];
    VertexSkin skin = constants.skins[id.x];
    float4 rows[3] = { float4(0.0), float4(0.0), float4(0.0) };
    for (uint i = 0; i < 4; ++i)
    {
        float weight = float(skin.weights >> (8 * i) & 0xff) / 255.0;
        if (weight > 0.0)
        {
            Joint joint = constants.joints[skin.joints >> (8 * i) & 0xff];
            for (uint row = 0; row < 3; ++row)
            {
                rows[row] += joint.rows[row] * weight;
            }
        }
    }
    float3 packed = float3(fractions(vertex.position_xy), fractions(vertex.position_z).x);
    float4 position = float4(constants.source_cube.xyz + packed * constants.source_cube.w, 1.0);
    float3 moved = float3(dot(rows[0], position), dot(rows[1], position), dot(rows[2], position));
    float3 inside = (moved - constants.moved_cube.xyz) / constants.moved_cube.w;
    // Right while the joints turn and scale the same in every direction.
    float3 normal = local_normal(vertex);
    normal = float3(dot(rows[0].xyz, normal), dot(rows[1].xyz, normal), dot(rows[2].xyz, normal));

    MeshVertex result;
    result.position_xy = pair(inside.xy);
    result.position_z = pair(float2(inside.z, 0.0));
    result.normal = pair(fold(normal) * 0.5 + 0.5);
    result.uv = vertex.uv;
    constants.moved[id.x] = result;
}
