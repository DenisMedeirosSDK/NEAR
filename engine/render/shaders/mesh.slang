// What every shader that draws meshes reads: included, never compiled alone. The structures mirror the ones in
// engine/render/scene.cpp and assets::PackedVertex.

// Pairs of 16 bits, each a fraction of 65535.
struct MeshVertex
{
    uint position_xy;
    uint position_z; // and 16 bits not used yet
    uint normal;
    uint uv;
};

struct MeshInstance
{
    float4 to_world[3]; // rows; from the mesh's cube, so it also undoes the packing
    float4 tint;
    float4 uv_range; // lowest, then size
    uint material;
    uint vertex_shift; // from the vertex of the mesh to the one in this instance's pose; 0 without a skin
    uint2 unused;
};

float2 fractions(uint pair)
{
    return float2(pair & 0xffff, pair >> 16) / 65535.0;
}

float3 world_position(MeshVertex vertex, MeshInstance instance)
{
    float4 local = float4(fractions(vertex.position_xy), fractions(vertex.position_z).x, 1.0);
    return float3(dot(instance.to_world[0], local), dot(instance.to_world[1], local), dot(instance.to_world[2], local));
}

// Not normalized.
float3 local_normal(MeshVertex vertex)
{
    float2 square = fractions(vertex.normal) * 2.0 - 1.0;
    float3 n = float3(square, 1.0 - abs(square.x) - abs(square.y));
    if (n.z < 0.0)
    {
        n.xy = (1.0 - abs(square.yx)) * select(square >= 0.0, float2(1.0), float2(-1.0));
    }
    return n;
}

// Not normalized.
float3 world_normal(MeshVertex vertex, MeshInstance instance)
{
    float3 n = local_normal(vertex);
    // The cofactors turn normals right under any scale, also a different one per axis.
    float3 x = float3(instance.to_world[0].x, instance.to_world[1].x, instance.to_world[2].x);
    float3 y = float3(instance.to_world[0].y, instance.to_world[1].y, instance.to_world[2].y);
    float3 z = float3(instance.to_world[0].z, instance.to_world[1].z, instance.to_world[2].z);
    return cross(y, z) * n.x + cross(z, x) * n.y + cross(x, y) * n.z;
}

float2 texture_position(MeshVertex vertex, MeshInstance instance)
{
    return instance.uv_range.xy + instance.uv_range.zw * fractions(vertex.uv);
}

// Where the vertex is on its face of a box, in meters from the lower corner: to the side, and down from it.
float2 meters_on_face(MeshVertex vertex, MeshInstance instance)
{
    float3 x = float3(instance.to_world[0].x, instance.to_world[1].x, instance.to_world[2].x);
    float3 y = float3(instance.to_world[0].y, instance.to_world[1].y, instance.to_world[2].y);
    float3 z = float3(instance.to_world[0].z, instance.to_world[1].z, instance.to_world[2].z);
    float3 at = float3(fractions(vertex.position_xy), fractions(vertex.position_z).x);
    at *= float3(length(x), length(y), length(z));
    float3 facing = abs(local_normal(vertex));
    if (facing.y >= max(facing.x, facing.z))
    {
        return at.xz;
    }
    return facing.x > facing.z ? float2(at.z, -at.y) : float2(at.x, -at.y);
}
