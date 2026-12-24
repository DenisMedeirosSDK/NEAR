#include "assets/material.h"

#include "core/file.h"
#include "data/serialize.h"

#include <initializer_list>

namespace nr::assets {
namespace {

Result<void> check_texture(const std::filesystem::path& assets, std::string_view field, std::string_view path,
                           TextureFormat expected) {
    if (path.empty()) {
        return {};
    }
    if (texture_format(path) != expected) {
        switch (expected) {
        case TextureFormat::Normal:
            return fail("{} is '{}'; the name of a texture of normals ends with _normal, as in "
                        "\"textures/wood_normal.png\"",
                        field, path);
        case TextureFormat::Data:
            return fail("{} is '{}'; the name of a texture of occlusion, roughness and metallic ends with "
                        "_surface, as in \"textures/wood_surface.png\"",
                        field, path);
        case TextureFormat::Color:
            return fail("{} is '{}', whose name says that it is not a color", field, path);
        }
    }
    if (!std::filesystem::is_regular_file(assets / path_from_utf8(path))) {
        return fail("{}: asset '{}' not found in {}", field, path, path_to_utf8(assets));
    }
    return {};
}

} // namespace

TextureFormat texture_format(std::string_view path) {
    const std::string_view stem = path.substr(0, path.find_last_of('.'));
    if (stem.ends_with("_normal")) {
        return TextureFormat::Normal;
    }
    return stem.ends_with("_surface") ? TextureFormat::Data : TextureFormat::Color;
}

Result<void> nr_validate(const MaterialFile& material) {
    if (material.version != 1) {
        return fail("version is {}; this build reads version 1", material.version);
    }
    for (int i = 0; i < 3; ++i) {
        if (!(material.color[i] >= 0.f && material.color[i] <= 1.f) ||
            !(material.emission[i] >= 0.f && material.emission[i] <= 1.f)) {
            return fail("color and emission go from 0 to 1 in each channel; use emission_strength for more");
        }
    }
    if (!(material.metallic >= 0.f && material.metallic <= 1.f)) {
        return fail("metallic goes from 0 to 1, got {}", material.metallic);
    }
    if (!(material.roughness >= 0.f && material.roughness <= 1.f)) {
        return fail("roughness goes from 0 to 1, got {}", material.roughness);
    }
    if (!(material.tile_meters >= 0.f && material.tile_meters <= 1000.f)) {
        return fail("tile_meters goes from 0 to 1000, got {}", material.tile_meters);
    }
    if (!(material.emission_strength >= 0.f && material.emission_strength <= 1000.f)) {
        return fail("emission_strength goes from 0 to 1000, got {}", material.emission_strength);
    }
    return {};
}

Result<MaterialFile> read_material(const std::filesystem::path& assets, std::string_view text,
                                   std::string_view source) {
    MaterialFile material;
    if (Result<void> read = data::read_text(text, source, material); !read) {
        return std::unexpected(std::move(read).error());
    }

    struct Slot {
        std::string_view field;
        const std::string& path;
        TextureFormat format;
    };

    for (const Slot& slot : {Slot{"color_texture", material.color_texture, TextureFormat::Color},
                             Slot{"surface_texture", material.surface_texture, TextureFormat::Data},
                             Slot{"normal_texture", material.normal_texture, TextureFormat::Normal},
                             Slot{"emission_texture", material.emission_texture, TextureFormat::Color}}) {
        if (Result<void> valid = check_texture(assets, slot.field, slot.path, slot.format); !valid) {
            return fail("{}: {}", source, valid.error().message);
        }
    }
    return material;
}

Result<MaterialFile> load_material(const std::filesystem::path& assets, std::string_view path) {
    const Result<std::string> text = read_text(assets / path_from_utf8(path));
    if (!text) {
        return std::unexpected(text.error());
    }
    return read_material(assets, *text, path);
}

Result<std::string> format_material(const std::filesystem::path& assets, std::string_view text,
                                    std::string_view source) {
    const Result<MaterialFile> material = read_material(assets, text, source);
    if (!material) {
        return std::unexpected(material.error());
    }
    // Only what differs from the defaults, as in scenes.
    const MaterialFile defaults;
    return json::write(data::write(*material, &defaults));
}

} // namespace nr::assets
