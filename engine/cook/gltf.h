#pragma once

#include "assets/model.h"
#include "assets/picture.h"
#include "core/error.h"

#include <filesystem>
#include <string>
#include <vector>

namespace nr::cook {

struct ImportedPicture {
    assets::Picture picture;
    assets::TextureFormat format = assets::TextureFormat::Color; // what the materials use it as
};

struct ImportedPart {
    assets::MeshData mesh;
    uint32_t material = assets::kNone; // index in ImportedModel::materials
};

// A model before cooking: the pictures become textures, in the same order.
struct ImportedModel {
    std::vector<ImportedPart> parts; // one per material
    std::vector<assets::ModelMaterial> materials;
    std::vector<ImportedPicture> pictures;
};

// Reads .gltf or .glb. Both sides use meters, +Y up and counterclockwise triangles, so nothing is converted;
// an entity faces -Z, so build models with their front to -Z.
//
// The nodes of the default scene are applied to the vertices, and everything with the same material becomes
// one part. Read: positions, normals (flat when missing), the texture coordinates of the base color, which
// all textures use, and materials with their PNG or JPEG pictures: base color, metallic, roughness,
// occlusion, normals and emission. Not read yet: skins, animations, transparency, vertex colors, samplers,
// and the scale of normals and occlusion.
Result<ImportedModel> read_gltf(const std::filesystem::path& path);

// The other files it is made of, relative to its folder: buffers and pictures next to a .gltf.
Result<std::vector<std::string>> gltf_files(const std::filesystem::path& path);

} // namespace nr::cook
