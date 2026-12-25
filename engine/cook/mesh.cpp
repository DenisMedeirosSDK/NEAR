#include "cook/mesh.h"

#include <meshoptimizer.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>
#include <vector>

namespace nr::cook {

using namespace assets;

namespace {

constexpr size_t kMaxLods = 6;
constexpr size_t kSmallest = size_t{3} * 32; // indices; simpler than this saves nothing
constexpr float kLargestError = 0.05f;       // of the size of the mesh

MeshData without_repeats(const MeshData& mesh) {
    std::vector<unsigned int> remap(mesh.vertices.size());
    const std::array streams{meshopt_Stream{mesh.vertices.data(), sizeof(Vertex), sizeof(Vertex)},
                             meshopt_Stream{mesh.skin.data(), sizeof(VertexSkin), sizeof(VertexSkin)}};
    const size_t count =
        meshopt_generateVertexRemapMulti(remap.data(), mesh.indices.data(), mesh.indices.size(),
                                         mesh.vertices.size(), streams.data(), mesh.skin.empty() ? 1 : 2);
    MeshData result;
    result.vertices.resize(count);
    result.indices.resize(mesh.indices.size());
    meshopt_remapVertexBuffer(result.vertices.data(), mesh.vertices.data(), mesh.vertices.size(),
                              sizeof(Vertex), remap.data());
    if (!mesh.skin.empty()) {
        result.skin.resize(count);
        meshopt_remapVertexBuffer(result.skin.data(), mesh.skin.data(), mesh.skin.size(), sizeof(VertexSkin),
                                  remap.data());
    }
    meshopt_remapIndexBuffer(result.indices.data(), mesh.indices.data(), mesh.indices.size(), remap.data());
    return result;
}

} // namespace

Mesh make_mesh(const MeshData& source, const Cube& cube) {
    const MeshData mesh = without_repeats(source);
    const float* positions = &mesh.vertices[0].position.x;
    const float scale = meshopt_simplifyScale(positions, mesh.vertices.size(), sizeof(Vertex));

    // What follows the position in a Vertex: u, the normal and v. They hold back what would bend the light or
    // the texture.
    static_assert(offsetof(Vertex, u) == 12 && offsetof(Vertex, normal) == 16 && offsetof(Vertex, v) == 28);
    constexpr float kWeights[5] = {0.5f, 0.5f, 0.5f, 0.5f, 0.5f};

    MeshData all{.vertices = mesh.vertices, .indices = {}};
    std::vector<Lod> lods;
    std::vector<uint32_t> indices = mesh.indices;
    float error = 0.f;
    while (true) {
        meshopt_optimizeVertexCache(indices.data(), indices.data(), indices.size(), mesh.vertices.size());
        meshopt_optimizeOverdraw(indices.data(), indices.data(), indices.size(), positions,
                                 mesh.vertices.size(), sizeof(Vertex), 1.05f);
        lods.push_back({.first_index = static_cast<uint32_t>(all.indices.size()),
                        .index_count = static_cast<uint32_t>(indices.size()),
                        .error = error * scale});
        all.indices.insert(all.indices.end(), indices.begin(), indices.end());
        if (lods.size() == kMaxLods || indices.size() / 2 < kSmallest) {
            break;
        }
        std::vector<uint32_t> simpler(mesh.indices.size());
        float simpler_error = 0.f;
        simpler.resize(meshopt_simplifyWithAttributes(
            simpler.data(), mesh.indices.data(), mesh.indices.size(), positions, mesh.vertices.size(),
            sizeof(Vertex), positions + 3, sizeof(Vertex), kWeights, std::size(kWeights), nullptr,
            indices.size() / 6 * 3, kLargestError, meshopt_SimplifyLockBorder, &simpler_error));
        // Not worth its memory.
        if (simpler.empty() || simpler.size() * 5 > indices.size() * 4) {
            break;
        }
        error = std::max(error, simpler_error);
        indices = std::move(simpler);
    }
    // Vertices in the order in which they are used. None is left out: the first detail uses all.
    std::vector<unsigned int> order(mesh.vertices.size());
    all.vertices.resize(meshopt_optimizeVertexFetchRemap(order.data(), all.indices.data(), all.indices.size(),
                                                         mesh.vertices.size()));
    meshopt_remapIndexBuffer(all.indices.data(), all.indices.data(), all.indices.size(), order.data());
    meshopt_remapVertexBuffer(all.vertices.data(), mesh.vertices.data(), mesh.vertices.size(), sizeof(Vertex),
                              order.data());
    if (!mesh.skin.empty()) {
        all.skin.resize(all.vertices.size());
        meshopt_remapVertexBuffer(all.skin.data(), mesh.skin.data(), mesh.skin.size(), sizeof(VertexSkin),
                                  order.data());
    }
    return pack(all, cube, std::move(lods));
}

} // namespace nr::cook
