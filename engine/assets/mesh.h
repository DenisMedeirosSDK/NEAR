#pragma once

// Triangle meshes in main memory: as importers and code make them (MeshData), and as the renderer takes them
// (Mesh), with small vertices and less detailed versions for when it is far.

#include "assets/skeleton.h"
#include "core/math.h"

#include <array>
#include <cstdint>
#include <vector>

namespace nr::assets {

// Without gaps, so that vertices can be compared and simplified as plain numbers (cook/mesh.cpp).
struct Vertex {
    Vec3 position{0.f};
    float u = 0.f;
    Vec3 normal{0.f};
    float v = 0.f;
};

static_assert(sizeof(Vertex) == 32);

// Counterclockwise triangles, seen from outside.
struct MeshData {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<VertexSkin> skin{}; // empty, or one for each vertex
};

struct Sphere {
    Vec3 center{0.f};
    float radius = 0.f;
};

// Positions are kept as fractions of a cube. Parts of a model share it, so that where they meet they still
// do.
struct Cube {
    Vec3 origin{0.f}; // the lowest corner
    float size = 1.f;
};

// Half the size of Vertex, laid out as the shaders read it (shaders/mesh.slang). Fractions of 65535.
struct PackedVertex {
    std::array<uint16_t, 3> position{}; // in Mesh::cube
    uint16_t unused = 0;
    std::array<uint16_t, 2> normal{}; // folded octahedron
    std::array<uint16_t, 2> uv{};     // between Mesh::uv_low and uv_high
};

static_assert(sizeof(PackedVertex) == 16);

// A range of Mesh::indices that draws the whole mesh.
struct Lod {
    uint32_t first_index = 0;
    uint32_t index_count = 0;
    float error = 0.f; // how far its surface is from the one of the first, in the mesh's units
};

struct Mesh {
    std::vector<PackedVertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<Lod> lods;        // from the most detailed on
    std::vector<VertexSkin> skin; // empty, or one for each vertex
    Cube cube;
    Vec2 uv_low{0.f};
    Vec2 uv_high{1.f};
    Sphere bounds; // of every pose of every clip, when it has a skin
};

// The smallest one around every vertex, from the lowest corner.
Cube cube_around(const MeshData& mesh);
Cube cube_around(const Cube& a, const Cube& b);

// `lods` are ranges of mesh.indices; without them, the mesh has one detail. Every vertex must be in the cube.
Mesh pack(const MeshData& mesh, const Cube& cube, std::vector<Lod> lods = {});
Mesh pack(const MeshData& mesh);
Vertex unpack(const Mesh& mesh, uint32_t vertex);

// Contains every vertex. Centered on the box around them, so not the smallest one.
Sphere bounding_sphere(const MeshData& mesh);

MeshData make_box(const Vec3& half_extents);
MeshData make_sphere(float radius, uint32_t segments = 32, uint32_t rings = 16);
// Along Y; half_height is half the length of the straight part, as in physics::Collider.
MeshData make_capsule(float radius, float half_height, uint32_t segments = 32, uint32_t rings = 16);

// The capsule, or the sphere when half_height is 0, in several details.
Mesh make_round(float radius, float half_height);

} // namespace nr::assets
