#include "render/mesh.h"

#include "core/assert.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace nr::render {

Sphere bounding_sphere(const MeshData& mesh) {
    if (mesh.vertices.empty()) {
        return {};
    }
    Vec3 low = mesh.vertices.front().position;
    Vec3 high = low;
    for (const Vertex& vertex : mesh.vertices) {
        low = glm::min(low, vertex.position);
        high = glm::max(high, vertex.position);
    }
    Sphere sphere{.center = (low + high) * 0.5f};
    for (const Vertex& vertex : mesh.vertices) {
        sphere.radius = std::max(sphere.radius, glm::distance(sphere.center, vertex.position));
    }
    return sphere;
}

MeshData make_box(const Vec3& half_extents) {
    MeshData mesh;

    // Each face by its normal and the directions its texture's u and v grow in; u x -v is the normal.
    struct Face {
        Vec3 normal;
        Vec3 u;
    };

    constexpr std::array<Face, 6> kFaces{Face{{1, 0, 0}, {0, 0, -1}}, Face{{-1, 0, 0}, {0, 0, 1}},
                                         Face{{0, 1, 0}, {1, 0, 0}},  Face{{0, -1, 0}, {1, 0, 0}},
                                         Face{{0, 0, 1}, {1, 0, 0}},  Face{{0, 0, -1}, {-1, 0, 0}}};
    for (const Face& face : kFaces) {
        const Vec3 up = glm::cross(face.normal, face.u);
        const auto first = static_cast<uint32_t>(mesh.vertices.size());
        for (const Vec2 corner : {Vec2{-1, -1}, Vec2{1, -1}, Vec2{1, 1}, Vec2{-1, 1}}) {
            mesh.vertices.push_back(
                {.position = (face.normal + face.u * corner.x + up * corner.y) * half_extents,
                 .u = corner.x * 0.5f + 0.5f,
                 .normal = face.normal,
                 .v = 0.5f - corner.y * 0.5f});
        }
        for (const uint32_t index : {0u, 1u, 2u, 0u, 2u, 3u}) {
            mesh.indices.push_back(first + index);
        }
    }
    return mesh;
}

MeshData make_sphere(float radius, uint32_t segments, uint32_t rings) {
    return make_capsule(radius, 0.f, segments, rings);
}

MeshData make_capsule(float radius, float half_height, uint32_t segments, uint32_t rings) {
    NR_ASSERT(segments >= 3 && rings >= 2 && rings % 2 == 0,
              "a round mesh needs 3 segments and an even number of rings, got {} and {}", segments, rings);
    MeshData mesh;
    const float total = kPi * radius + 2.f * half_height; // along the outline, for v
    // From the top. The equator appears twice, once per half, so the straight part gets its own triangles;
    // for a sphere it has no length and the extra ring is left out.
    const uint32_t rows = half_height > 0.f ? rings + 2 : rings + 1;
    for (uint32_t row = 0; row < rows; ++row) {
        const bool top = row <= rings / 2;
        const uint32_t ring = top || half_height <= 0.f ? row : row - 1;
        const float polar = kPi * static_cast<float>(ring) / static_cast<float>(rings);
        const float shift = top ? half_height : -half_height;
        const float along = radius * polar + (top ? 0.f : 2.f * half_height);
        for (uint32_t segment = 0; segment <= segments; ++segment) {
            const float turn = static_cast<float>(segment) / static_cast<float>(segments);
            const float angle = turn * 2.f * kPi;
            const Vec3 normal{std::sin(polar) * std::sin(angle), std::cos(polar),
                              std::sin(polar) * std::cos(angle)};
            mesh.vertices.push_back({.position = normal * radius + Vec3{0.f, shift, 0.f},
                                     .u = turn,
                                     .normal = normal,
                                     .v = along / total});
        }
    }
    const uint32_t stride = segments + 1;
    for (uint32_t row = 0; row + 1 < rows; ++row) {
        for (uint32_t segment = 0; segment < segments; ++segment) {
            const uint32_t a = row * stride + segment;
            const uint32_t b = a + stride;
            if (row > 0) { // at the poles one of the two triangles has no area
                mesh.indices.insert(mesh.indices.end(), {a, b, a + 1});
            }
            if (row + 2 < rows) {
                mesh.indices.insert(mesh.indices.end(), {a + 1, b, b + 1});
            }
        }
    }
    return mesh;
}

} // namespace nr::render
