#pragma once

// Materials written by hand: assets/materials/*.json, named by an entity's visual.material.
//
//   {"version": 1, "color": [0.9, 0.7, 0.3], "metallic": 1, "roughness": 0.35}

#include "assets/texture.h"
#include "core/error.h"
#include "core/math.h"
#include "data/reflect.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace nr::assets {

// Textures are logical paths of pictures ("textures/wood.png"), or empty. Each multiplies the numbers next to
// it, and the end of its name says what it holds (texture_format).
struct MaterialFile {
    uint32_t version = 0;
    Vec3 color{1.f}; // sRGB, 0..1
    std::string color_texture;
    float metallic = 0.f;          // 0 or 1; in between only where dirt or rust mixes both
    float roughness = 0.6f;        // 0 is a mirror
    std::string surface_texture;   // name_surface.png: red occlusion, green roughness, blue metallic
    std::string normal_texture;    // name_normal.png: green up, as in glTF
    Vec3 emission{0.f};            // sRGB, 0..1
    float emission_strength = 1.f; // above 1 is brighter than a white wall in the sun
    std::string emission_texture;
    // For boxes: the textures repeat every so many meters on each face, whatever its size. 0 lays them as the
    // model says, once on each face of a box.
    float tile_meters = 0.f;
};
NR_REFLECT(MaterialFile, version, color, color_texture, metallic, roughness, surface_texture, normal_texture,
           emission, emission_strength, emission_texture, tile_meters)
Result<void> nr_validate(const MaterialFile& material);

// `assets` is the folder where the textures must exist. Errors say the line and what is accepted.
Result<MaterialFile> read_material(const std::filesystem::path& assets, std::string_view text,
                                   std::string_view source);
Result<MaterialFile> load_material(const std::filesystem::path& assets, std::string_view path);

// The same material in canonical form.
Result<std::string> format_material(const std::filesystem::path& assets, std::string_view text,
                                    std::string_view source);

} // namespace nr::assets
