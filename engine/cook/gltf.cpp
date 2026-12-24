#include "cook/gltf.h"

#include "core/file.h"

#include <fastgltf/core.hpp>
#include <fastgltf/tools.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <variant>

namespace nr::cook {

using namespace assets;

namespace {

constexpr fastgltf::Extensions kExtensions =
    fastgltf::Extensions::KHR_mesh_quantization | fastgltf::Extensions::KHR_materials_emissive_strength;

// The accessor, when it can be read as `type` without leaving its buffer.
Result<const fastgltf::Accessor*> checked_accessor(const fastgltf::Asset& asset, size_t index,
                                                   fastgltf::AccessorType type, std::string_view what) {
    if (index >= asset.accessors.size()) {
        return fail("{} uses accessor {} of {}", what, index, asset.accessors.size());
    }
    const fastgltf::Accessor& accessor = asset.accessors[index];
    if (accessor.type != type) {
        return fail("{} has {} numbers per element, expected {}", what,
                    fastgltf::getNumComponents(accessor.type), fastgltf::getNumComponents(type));
    }
    if (const fastgltf::Error error = fastgltf::validateAccessorBounds(asset, accessor);
        error != fastgltf::Error::None) {
        return fail("{} reads outside its buffer", what);
    }
    return &accessor;
}

Result<const fastgltf::Accessor*> attribute(const fastgltf::Asset& asset,
                                            const fastgltf::Primitive& primitive, std::string_view name,
                                            fastgltf::AccessorType type, size_t vertex_count) {
    const auto found = primitive.findAttribute(name);
    if (found == primitive.attributes.end()) {
        return nullptr;
    }
    Result<const fastgltf::Accessor*> accessor = checked_accessor(asset, found->accessorIndex, type, name);
    if (accessor && (*accessor)->count != vertex_count) {
        return fail("{} has {} elements for {} vertices", name, (*accessor)->count, vertex_count);
    }
    return accessor;
}

// One vertex per corner, with the normal of its triangle: what the format asks for when a mesh has no
// normals.
MeshData flat_shaded(const MeshData& mesh) {
    MeshData flat;
    flat.vertices.reserve(mesh.indices.size());
    flat.indices.reserve(mesh.indices.size());
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const Vertex& a = mesh.vertices[mesh.indices[i]];
        const Vertex& b = mesh.vertices[mesh.indices[i + 1]];
        const Vertex& c = mesh.vertices[mesh.indices[i + 2]];
        const Vec3 across = glm::cross(b.position - a.position, c.position - a.position);
        const float length = glm::length(across);
        for (Vertex corner : {a, b, c}) {
            corner.normal = length > 0.f ? across / length : kUp;
            flat.indices.push_back(static_cast<uint32_t>(flat.vertices.size()));
            flat.vertices.push_back(corner);
        }
    }
    return flat;
}

Result<MeshData> read_primitive(const fastgltf::Asset& asset, const fastgltf::Primitive& primitive) {
    if (primitive.type != fastgltf::PrimitiveType::Triangles) {
        return fail("only triangle lists are supported; export the mesh as triangles");
    }
    const auto position = primitive.findAttribute("POSITION");
    if (position == primitive.attributes.end()) {
        return fail("it has no POSITION");
    }
    const Result<const fastgltf::Accessor*> positions =
        checked_accessor(asset, position->accessorIndex, fastgltf::AccessorType::Vec3, "POSITION");
    if (!positions) {
        return std::unexpected(positions.error());
    }
    const size_t count = (*positions)->count;
    const Result<const fastgltf::Accessor*> normals =
        attribute(asset, primitive, "NORMAL", fastgltf::AccessorType::Vec3, count);
    if (!normals) {
        return std::unexpected(normals.error());
    }
    size_t uv_set = 0;
    if (primitive.materialIndex && *primitive.materialIndex < asset.materials.size()) {
        const auto& texture = asset.materials[*primitive.materialIndex].pbrData.baseColorTexture;
        uv_set = texture ? texture->texCoordIndex : 0;
    }
    const Result<const fastgltf::Accessor*> uvs =
        attribute(asset, primitive, std::format("TEXCOORD_{}", uv_set), fastgltf::AccessorType::Vec2, count);
    if (!uvs) {
        return std::unexpected(uvs.error());
    }

    MeshData mesh;
    mesh.vertices.resize(count);
    fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(
        asset, **positions,
        [&](const fastgltf::math::fvec3& p, size_t i) { mesh.vertices[i].position = {p.x(), p.y(), p.z()}; });
    if (*normals != nullptr) {
        fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec3>(
            asset, **normals, [&](const fastgltf::math::fvec3& n, size_t i) {
                mesh.vertices[i].normal = {n.x(), n.y(), n.z()};
            });
    }
    if (*uvs != nullptr) {
        fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec2>(
            asset, **uvs, [&](const fastgltf::math::fvec2& uv, size_t i) {
                mesh.vertices[i].u = uv.x();
                mesh.vertices[i].v = uv.y();
            });
    }
    if (primitive.indicesAccessor) {
        const Result<const fastgltf::Accessor*> indices =
            checked_accessor(asset, *primitive.indicesAccessor, fastgltf::AccessorType::Scalar, "indices");
        if (!indices) {
            return std::unexpected(indices.error());
        }
        mesh.indices.reserve((*indices)->count);
        fastgltf::iterateAccessor<uint32_t>(asset, **indices,
                                            [&](uint32_t index) { mesh.indices.push_back(index); });
    } else {
        mesh.indices.resize(count);
        for (size_t i = 0; i < count; ++i) {
            mesh.indices[i] = static_cast<uint32_t>(i);
        }
    }
    if (mesh.indices.empty() || mesh.indices.size() % 3 != 0) {
        return fail("{} indices do not make whole triangles", mesh.indices.size());
    }
    if (const uint32_t last = *std::ranges::max_element(mesh.indices); last >= count) {
        return fail("an index points at vertex {} of {}", last, count);
    }
    return *normals != nullptr ? std::move(mesh) : flat_shaded(mesh);
}

void append(MeshData& to, const MeshData& mesh, const Mat4& transform) {
    const auto first = static_cast<uint32_t>(to.vertices.size());
    const Mat3 basis(transform);
    const float determinant = glm::determinant(basis);
    // A node without volume has no inverse, and nothing to light either.
    const Mat3 to_normal = determinant != 0.f ? glm::transpose(glm::inverse(basis)) : basis;
    to.vertices.reserve(to.vertices.size() + mesh.vertices.size());
    for (Vertex vertex : mesh.vertices) {
        vertex.position = Vec3(transform * Vec4(vertex.position, 1.f));
        const Vec3 normal = to_normal * vertex.normal;
        const float length = glm::length(normal);
        vertex.normal = length > 0.f ? normal / length : kUp;
        to.vertices.push_back(vertex);
    }
    to.indices.reserve(to.indices.size() + mesh.indices.size());
    for (size_t i = 0; i < mesh.indices.size(); i += 3) {
        // A mirrored node turns its triangles inside out.
        const size_t second = determinant < 0.f ? 2 : 1;
        to.indices.push_back(first + mesh.indices[i]);
        to.indices.push_back(first + mesh.indices[i + second]);
        to.indices.push_back(first + mesh.indices[i + 3 - second]);
    }
}

Result<Picture> read_image(const fastgltf::Asset& asset, const fastgltf::Image& image,
                           std::string_view name) {
    std::span<const std::byte> bytes;
    if (const auto* view = std::get_if<fastgltf::sources::BufferView>(&image.data)) {
        bytes = fastgltf::DefaultBufferDataAdapter{}(asset, view->bufferViewIndex);
    } else if (const auto* array = std::get_if<fastgltf::sources::Array>(&image.data)) {
        bytes = {array->bytes.data(), array->bytes.size()};
    } else {
        return fail("{} is not inside the file nor next to it", name);
    }
    return decode_picture(bytes, name);
}

// Reads the pictures that materials use, each once.
class PictureReader {
public:
    PictureReader(const fastgltf::Asset& asset, ImportedModel& model)
        : asset_(asset)
        , model_(model) {}

    // The index in ImportedModel::pictures of the image behind a texture.
    Result<uint32_t> add(size_t texture, TextureFormat format, std::string_view what) {
        const Result<size_t> image = image_of(texture, what);
        if (!image) {
            return std::unexpected(image.error());
        }
        const Key key{.first = *image, .second = kNoImage, .format = format};
        if (const auto known = std::ranges::find(keys_, key); known != keys_.end()) {
            return static_cast<uint32_t>(known - keys_.begin());
        }
        Result<Picture> picture = read_image(asset_, asset_.images[*image], what);
        if (!picture) {
            return std::unexpected(std::move(picture).error());
        }
        return keep(key, std::move(*picture));
    }

    // glTF has occlusion and metallic-roughness apart, though often in the same image. Here they are one.
    Result<uint32_t> add_surface(std::optional<size_t> occlusion, std::optional<size_t> metallic_roughness,
                                 std::string_view what) {
        Key key{.first = kNoImage, .second = kNoImage, .format = TextureFormat::Data};
        for (const auto& [texture, image] :
             {std::pair{occlusion, &key.first}, std::pair{metallic_roughness, &key.second}}) {
            if (texture) {
                const Result<size_t> found = image_of(*texture, what);
                if (!found) {
                    return std::unexpected(found.error());
                }
                *image = *found;
            }
        }
        if (const auto known = std::ranges::find(keys_, key); known != keys_.end()) {
            return static_cast<uint32_t>(known - keys_.begin());
        }
        Picture first;
        Picture second;
        for (const auto& [image, picture] : {std::pair{key.first, &first}, std::pair{key.second, &second}}) {
            if (image != kNoImage) {
                Result<Picture> read = read_image(asset_, asset_.images[image], what);
                if (!read) {
                    return std::unexpected(std::move(read).error());
                }
                *picture = std::move(*read);
            }
        }
        const Picture& larger = first.width > second.width ? first : second;
        Picture both{.width = larger.width, .height = larger.height, .rgba = {}};
        both.rgba.reserve(size_t{both.width} * both.height * 4);
        const auto sample = [&](const Picture& from, uint32_t x, uint32_t y) {
            return from.width == 0 ? std::array<uint8_t, 4>{255, 255, 255, 255}
                                   : from.at(x * from.width / both.width, y * from.height / both.height);
        };
        for (uint32_t y = 0; y < both.height; ++y) {
            for (uint32_t x = 0; x < both.width; ++x) {
                const std::array<uint8_t, 4> of_metal = sample(second, x, y);
                both.rgba.insert(both.rgba.end(), {sample(first, x, y)[0], of_metal[1], of_metal[2], 255});
            }
        }
        return keep(key, std::move(both));
    }

private:
    static constexpr size_t kNoImage = SIZE_MAX;

    struct Key {
        size_t first = kNoImage;
        size_t second = kNoImage;
        TextureFormat format = TextureFormat::Color;

        bool operator==(const Key&) const = default;
    };

    Result<size_t> image_of(size_t texture, std::string_view what) const {
        const auto& image = asset_.textures[texture].imageIndex;
        if (!image) {
            return fail("the {} has no PNG or JPEG", what);
        }
        return *image;
    }

    uint32_t keep(const Key& key, Picture picture) {
        keys_.push_back(key);
        model_.pictures.push_back({.picture = std::move(picture), .format = key.format});
        return static_cast<uint32_t>(keys_.size() - 1);
    }

    const fastgltf::Asset& asset_;
    ImportedModel& model_;
    std::vector<Key> keys_; // of ImportedModel::pictures
};

template <class Texture>
std::optional<size_t> index_of(const Texture& texture) {
    return texture ? std::optional(texture->textureIndex) : std::nullopt;
}

Result<ModelMaterial> read_material(const fastgltf::Material& source, PictureReader& pictures) {
    const auto& factor = source.pbrData.baseColorFactor;
    const auto& emission = source.emissiveFactor;
    ModelMaterial material{.name = std::string(source.name),
                           .base_color = {static_cast<float>(factor.x()), static_cast<float>(factor.y()),
                                          static_cast<float>(factor.z()), static_cast<float>(factor.w())},
                           .metallic = static_cast<float>(source.pbrData.metallicFactor),
                           .roughness = static_cast<float>(source.pbrData.roughnessFactor),
                           .emission = Vec3(emission.x(), emission.y(), emission.z()) *
                                       static_cast<float>(source.emissiveStrength)};

    struct Slot {
        const char* what;
        std::optional<size_t> texture;
        TextureFormat format;
        uint32_t& out;
    };

    for (const Slot& slot :
         {Slot{"base color", index_of(source.pbrData.baseColorTexture), TextureFormat::Color,
               material.color_texture},
          Slot{"normal", index_of(source.normalTexture), TextureFormat::Normal, material.normal_texture},
          Slot{"emission", index_of(source.emissiveTexture), TextureFormat::Color,
               material.emission_texture}}) {
        if (slot.texture) {
            const Result<uint32_t> index = pictures.add(
                *slot.texture, slot.format, std::format("{} of material '{}'", slot.what, material.name));
            if (!index) {
                return std::unexpected(index.error());
            }
            slot.out = *index;
        }
    }
    const std::optional<size_t> occlusion = index_of(source.occlusionTexture);
    const std::optional<size_t> metallic_roughness = index_of(source.pbrData.metallicRoughnessTexture);
    if (occlusion || metallic_roughness) {
        const Result<uint32_t> index = pictures.add_surface(
            occlusion, metallic_roughness, std::format("surface of material '{}'", material.name));
        if (!index) {
            return std::unexpected(index.error());
        }
        material.surface_texture = *index;
    }
    return material;
}

Result<ImportedModel> convert(const fastgltf::Asset& asset) {
    if (asset.scenes.empty()) {
        return fail("it has no scene");
    }
    ImportedModel model;
    PictureReader pictures(asset, model);
    for (const fastgltf::Material& source : asset.materials) {
        Result<ModelMaterial> material = read_material(source, pictures);
        if (!material) {
            return std::unexpected(std::move(material).error());
        }
        model.materials.push_back(std::move(*material));
    }

    std::optional<Error> failure;
    const auto add_node = [&](const fastgltf::Node& node, const fastgltf::math::nmat4x4& to_scene) {
        if (failure || !node.meshIndex) {
            return;
        }
        Mat4 transform;
        for (int column = 0; column < 4; ++column) {
            for (int row = 0; row < 4; ++row) {
                transform[column][row] =
                    static_cast<float>(to_scene.col(static_cast<size_t>(column))[static_cast<size_t>(row)]);
            }
        }
        for (const fastgltf::Primitive& primitive : asset.meshes[*node.meshIndex].primitives) {
            Result<MeshData> mesh = read_primitive(asset, primitive);
            if (!mesh) {
                failure = std::move(mesh).error().with(
                    std::format("in mesh '{}'", std::string_view(asset.meshes[*node.meshIndex].name)));
                return;
            }
            const uint32_t material =
                primitive.materialIndex ? static_cast<uint32_t>(*primitive.materialIndex) : kNone;
            auto part = std::ranges::find(model.parts, material, &ImportedPart::material);
            if (part == model.parts.end()) {
                part = model.parts.insert(part, {.mesh = {}, .material = material});
            }
            append(part->mesh, *mesh, transform);
        }
    };
    fastgltf::iterateSceneNodes(asset, asset.defaultScene.value_or(0), fastgltf::math::nmat4x4(), add_node);
    if (failure) {
        return std::unexpected(std::move(*failure));
    }
    if (model.parts.empty()) {
        return fail("its scene has no mesh");
    }
    return model;
}

// Checked, so that the indices between objects can be followed without looking again.
Result<fastgltf::Asset> parse(const std::filesystem::path& path, fastgltf::Options options) {
    const Result<std::vector<std::byte>> file = read_bytes(path);
    if (!file) {
        return std::unexpected(file.error());
    }
    const std::string shown = path_to_utf8(path);
    const std::string_view text(reinterpret_cast<const char*>(file->data()), file->size());
    if (text.starts_with("version https://git-lfs")) {
        return fail("{} was not downloaded; run: git lfs pull", shown);
    }
    auto data = fastgltf::GltfDataBuffer::FromBytes(file->data(), file->size());
    if (data.error() != fastgltf::Error::None) {
        return fail("{}: {}", shown, fastgltf::getErrorMessage(data.error()));
    }
    fastgltf::Parser parser(kExtensions);
    auto asset = parser.loadGltf(data.get(), path.parent_path(), options);
    if (asset.error() != fastgltf::Error::None) {
        return fail("{}: {}", shown, fastgltf::getErrorMessage(asset.error()));
    }
    if (const fastgltf::Error error = fastgltf::validate(asset.get()); error != fastgltf::Error::None) {
        return fail("{}: {}", shown, fastgltf::getErrorMessage(error));
    }
    return std::move(asset.get());
}

} // namespace

Result<ImportedModel> read_gltf(const std::filesystem::path& path) {
    // The library's operator| does the same, where the analyzer's complaint about flags could not be
    // silenced.
    constexpr auto kLoadExternal =
        // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
        static_cast<fastgltf::Options>(std::to_underlying(fastgltf::Options::LoadExternalBuffers) |
                                       std::to_underlying(fastgltf::Options::LoadExternalImages));
    const Result<fastgltf::Asset> asset = parse(path, kLoadExternal);
    if (!asset) {
        return std::unexpected(asset.error());
    }
    Result<ImportedModel> model = convert(*asset);
    if (!model) {
        return forward_error(std::move(model), "in {}", path_to_utf8(path));
    }
    return model;
}

Result<std::vector<std::string>> gltf_files(const std::filesystem::path& path) {
    const Result<fastgltf::Asset> asset = parse(path, fastgltf::Options::None);
    if (!asset) {
        return std::unexpected(asset.error());
    }
    std::vector<std::string> files;
    const auto add = [&](const fastgltf::DataSource& data) {
        if (const auto* source = std::get_if<fastgltf::sources::URI>(&data)) {
            files.push_back(fastgltf::decodePercents(source->uri->path()));
        }
    };
    for (const fastgltf::Buffer& buffer : asset->buffers) {
        add(buffer.data);
    }
    for (const fastgltf::Image& image : asset->images) {
        add(image.data);
    }
    return files;
}

} // namespace nr::cook
