#pragma once

// A model as the renderer needs it: triangles already in place, with their materials and pictures.

#include "assets/mesh.h"
#include "assets/picture.h"
#include "core/error.h"
#include "core/math.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace nr::assets {

inline constexpr uint32_t kNone = UINT32_MAX;

struct ModelMaterial {
    std::string name;
    Vec4 base_color{1.f};     // linear; multiplies the picture
    uint32_t picture = kNone; // index in Model::pictures
};

struct ModelPart {
    MeshData mesh;
    uint32_t material = kNone; // index in Model::materials; kNone is plain white
};

struct Model {
    std::vector<ModelPart> parts; // one per material
    std::vector<ModelMaterial> materials;
    std::vector<Picture> pictures;
};

// Reads .gltf or .glb. Both sides use meters, +Y up and counterclockwise triangles, so nothing is converted;
// an entity faces -Z, so build models with their front to -Z.
//
// The nodes of the default scene are applied to the vertices, and everything with the same material becomes
// one part. Read: positions, normals (flat when missing), the texture coordinates of the base color, its
// factor and its PNG or JPEG. Not read yet: skins, animations, other textures, transparency, vertex colors,
// samplers.
Result<Model> read_gltf(const std::filesystem::path& path);

} // namespace nr::assets
