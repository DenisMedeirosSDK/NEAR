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
    assets::Skeleton skeleton; // empty when nothing moves
    std::vector<assets::Clip> clips;
};

// Reads .gltf or .glb. Both sides use meters, +Y up and counterclockwise triangles, so nothing is converted;
// an entity faces -Z, so build models with their front to -Z.
//
// The nodes of the default scene are applied to the vertices, and everything with the same material becomes
// one part. Read: positions, normals (flat when missing), the texture coordinates of the base color, which
// all textures use, and materials with their PNG or JPEG pictures: base color, metallic, roughness,
// occlusion, normals and emission. Not read yet: transparency, vertex colors, samplers, and the scale of
// normals and occlusion.
//
// A model with a skin moves: its joints, with the nodes above them, become the skeleton, and its animations,
// the clips, by name. Then every mesh needs the skin, which is one for the whole file, with up to four joints
// for each vertex. Tools may write curves as cubic splines; export them sampled, as straight lines. Without a
// skin, animations are ignored.
Result<ImportedModel> read_gltf(const std::filesystem::path& path);

// The other files it is made of, relative to its folder: buffers and pictures next to a .gltf.
Result<std::vector<std::string>> gltf_files(const std::filesystem::path& path);

} // namespace nr::cook
