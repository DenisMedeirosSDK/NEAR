#pragma once

#include "assets/model.h"
#include "assets/picture.h"
#include "core/error.h"

#include <filesystem>
#include <string>
#include <vector>

namespace nr::cook {

struct ImportedPart {
    assets::MeshData mesh;
    uint32_t material = assets::kNone; // index in ImportedModel::materials
};

// A model before cooking: the pictures become textures, in the same order.
struct ImportedModel {
    std::vector<ImportedPart> parts; // one per material
    std::vector<assets::ModelMaterial> materials;
    std::vector<assets::Picture> pictures;
};

// Reads .gltf or .glb. Both sides use meters, +Y up and counterclockwise triangles, so nothing is converted;
// an entity faces -Z, so build models with their front to -Z.
//
// The nodes of the default scene are applied to the vertices, and everything with the same material becomes
// one part. Read: positions, normals (flat when missing), the texture coordinates of the base color, its
// factor and its PNG or JPEG. Not read yet: skins, animations, other textures, transparency, vertex colors,
// samplers.
Result<ImportedModel> read_gltf(const std::filesystem::path& path);

// The other files it is made of, relative to its folder: buffers and pictures next to a .gltf.
Result<std::vector<std::string>> gltf_files(const std::filesystem::path& path);

} // namespace nr::cook
