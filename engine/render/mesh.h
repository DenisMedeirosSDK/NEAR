#pragma once

// Triangle meshes in main memory, and the ones made by code.

#include "core/math.h"

#include <cstdint>
#include <vector>

namespace nr::render {

// Laid out as the shaders read it (shaders/scene.slang).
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
};

struct Sphere {
    Vec3 center{0.f};
    float radius = 0.f;
};

// Contains every vertex. Centered on the box around them, so not the smallest one.
Sphere bounding_sphere(const MeshData& mesh);

MeshData make_box(const Vec3& half_extents);
MeshData make_sphere(float radius, uint32_t segments = 32, uint32_t rings = 16);
// Along Y; half_height is half the length of the straight part, as in physics::Collider.
MeshData make_capsule(float radius, float half_height, uint32_t segments = 32, uint32_t rings = 16);

} // namespace nr::render
