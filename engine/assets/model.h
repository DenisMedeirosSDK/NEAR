#pragma once

// A model as the renderer needs it: triangles already in place, with their materials and textures.

#include "assets/mesh.h"
#include "assets/skeleton.h"
#include "assets/texture.h"
#include "core/math.h"

#include <cstdint>
#include <string>
#include <vector>

namespace nr::assets {

inline constexpr uint32_t kNone = UINT32_MAX;

// Metal and roughness as in glTF. The textures multiply the numbers next to them.
struct ModelMaterial {
    std::string name;
    Vec4 base_color{1.f}; // linear; multiplies the texture
    float metallic = 1.f;
    float roughness = 1.f;
    Vec3 emission{0.f}; // linear, and may be above 1
    // Indices in Model::textures.
    uint32_t color_texture = kNone;
    uint32_t surface_texture = kNone; // red: occlusion; green: roughness; blue: metallic
    uint32_t normal_texture = kNone;
    uint32_t emission_texture = kNone;
};

struct ModelPart {
    Mesh mesh;
    uint32_t material = kNone; // index in Model::materials; kNone is plain white
};

struct Model {
    std::vector<ModelPart> parts; // one per material
    std::vector<ModelMaterial> materials;
    std::vector<Texture> textures;
    // Of a model that moves. Then every part has a skin.
    Skeleton skeleton;
    std::vector<Clip> clips;
};

} // namespace nr::assets
