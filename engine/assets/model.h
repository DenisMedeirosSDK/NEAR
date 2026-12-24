#pragma once

// A model as the renderer needs it: triangles already in place, with their materials and textures.

#include "assets/mesh.h"
#include "assets/texture.h"
#include "core/math.h"

#include <cstdint>
#include <string>
#include <vector>

namespace nr::assets {

inline constexpr uint32_t kNone = UINT32_MAX;

struct ModelMaterial {
    std::string name;
    Vec4 base_color{1.f};     // linear; multiplies the texture
    uint32_t texture = kNone; // index in Model::textures
};

struct ModelPart {
    MeshData mesh;
    uint32_t material = kNone; // index in Model::materials; kNone is plain white
};

struct Model {
    std::vector<ModelPart> parts; // one per material
    std::vector<ModelMaterial> materials;
    std::vector<Texture> textures;
};

} // namespace nr::assets
