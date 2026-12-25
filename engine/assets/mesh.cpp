#include "assets/mesh.h"

#include "core/assert.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace nr::assets {
namespace {

constexpr float kSteps = 65535.f;

uint16_t to_steps(float fraction) {
    return static_cast<uint16_t>(std::lround(std::clamp(fraction, 0.f, 1.f) * kSteps));
}

float from_steps(uint16_t steps) {
    return static_cast<float>(steps) / kSteps;
}

float sign(float value) {
    return value < 0.f ? -1.f : 1.f;
}

// The sphere of directions folded into a square, x and y in -1..1.
Vec2 fold(const Vec3& direction) {
    const Vec3 n = direction / (std::abs(direction.x) + std::abs(direction.y) + std::abs(direction.z));
    if (n.z >= 0.f) {
        return {n.x, n.y};
    }
    return {(1.f - std::abs(n.y)) * sign(n.x), (1.f - std::abs(n.x)) * sign(n.y)};
}

Vec3 unfold(const Vec2& square) {
    Vec3 n{square.x, square.y, 1.f - std::abs(square.x) - std::abs(square.y)};
    if (n.z < 0.f) {
        n.x = (1.f - std::abs(square.y)) * sign(square.x);
        n.y = (1.f - std::abs(square.x)) * sign(square.y);
    }
    return glm::normalize(n);
}

// Where a value is between two others that may be the same.
float fraction(float value, float low, float high) {
    return high > low ? (value - low) / (high - low) : 0.f;
}

} // namespace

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

Cube cube_around(const MeshData& mesh) {
    if (mesh.vertices.empty()) {
        return {};
    }
    Vec3 low = mesh.vertices.front().position;
    Vec3 high = low;
    for (const Vertex& vertex : mesh.vertices) {
        low = glm::min(low, vertex.position);
        high = glm::max(high, vertex.position);
    }
    const Vec3 size = high - low;
    return {.origin = low, .size = std::max({size.x, size.y, size.z})};
}

Cube cube_around(const Cube& a, const Cube& b) {
    const Vec3 low = glm::min(a.origin, b.origin);
    const Vec3 size = glm::max(a.origin + a.size, b.origin + b.size) - low;
    return {.origin = low, .size = std::max({size.x, size.y, size.z})};
}

Mesh pack(const MeshData& mesh, const Cube& cube, std::vector<Lod> lods) {
    Mesh packed{.vertices = {},
                .indices = mesh.indices,
                .lods = std::move(lods),
                .skin = mesh.skin,
                .cube = cube,
                .bounds = bounding_sphere(mesh)};
    if (packed.lods.empty()) {
        packed.lods.push_back({.first_index = 0, .index_count = static_cast<uint32_t>(mesh.indices.size())});
    }
    if (mesh.vertices.empty()) {
        return packed;
    }
    packed.uv_low = packed.uv_high = {mesh.vertices.front().u, mesh.vertices.front().v};
    for (const Vertex& vertex : mesh.vertices) {
        packed.uv_low = glm::min(packed.uv_low, {vertex.u, vertex.v});
        packed.uv_high = glm::max(packed.uv_high, {vertex.u, vertex.v});
    }
    packed.vertices.reserve(mesh.vertices.size());
    for (const Vertex& vertex : mesh.vertices) {
        PackedVertex& out = packed.vertices.emplace_back();
        for (int i = 0; i < 3; ++i) {
            out.position[static_cast<size_t>(i)] =
                to_steps(fraction(vertex.position[i], cube.origin[i], cube.origin[i] + cube.size));
        }
        const Vec2 normal = fold(vertex.normal) * 0.5f + 0.5f;
        out.normal = {to_steps(normal.x), to_steps(normal.y)};
        out.uv = {to_steps(fraction(vertex.u, packed.uv_low.x, packed.uv_high.x)),
                  to_steps(fraction(vertex.v, packed.uv_low.y, packed.uv_high.y))};
    }
    return packed;
}

Mesh pack(const MeshData& mesh) {
    return pack(mesh, cube_around(mesh));
}

Vertex unpack(const Mesh& mesh, uint32_t vertex) {
    const PackedVertex& in = mesh.vertices[vertex];
    Vertex out;
    for (int i = 0; i < 3; ++i) {
        out.position[i] =
            mesh.cube.origin[i] + mesh.cube.size * from_steps(in.position[static_cast<size_t>(i)]);
    }
    out.normal = unfold(Vec2(from_steps(in.normal[0]), from_steps(in.normal[1])) * 2.f - 1.f);
    out.u = std::lerp(mesh.uv_low.x, mesh.uv_high.x, from_steps(in.uv[0]));
    out.v = std::lerp(mesh.uv_low.y, mesh.uv_high.y, from_steps(in.uv[1]));
    return out;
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

Mesh make_round(float radius, float half_height) {
    MeshData all;
    std::vector<Lod> lods;
    for (const uint32_t segments : {32u, 16u, 8u}) {
        const MeshData mesh = make_capsule(radius, half_height, segments, segments / 2);
        // The middle of a flat piece is below the round surface in both directions.
        const float inside = std::cos(kPi / static_cast<float>(segments));
        lods.push_back({.first_index = static_cast<uint32_t>(all.indices.size()),
                        .index_count = static_cast<uint32_t>(mesh.indices.size()),
                        .error = lods.empty() ? 0.f : radius * (1.f - inside * inside)});
        const auto first = static_cast<uint32_t>(all.vertices.size());
        all.vertices.insert(all.vertices.end(), mesh.vertices.begin(), mesh.vertices.end());
        for (const uint32_t index : mesh.indices) {
            all.indices.push_back(first + index);
        }
    }
    return pack(all, cube_around(all), std::move(lods));
}

} // namespace nr::assets
