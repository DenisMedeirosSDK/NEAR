#pragma once

// A model as the renderer needs it: triangles already in place, with their materials and pictures.

#include "assets/mesh.h"
#include "assets/picture.h"
#include "core/math.h"

#include <cstdint>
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

} // namespace nr::assets
