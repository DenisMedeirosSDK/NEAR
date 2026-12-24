#include "cook/gltf.h"

#include "core/file.h"

#include <fastgltf/core.hpp>
#include <fastgltf/tools.hpp>

#include <algorithm>
#include <cstddef>
#include <format>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <variant>

namespace nr::cook {

using namespace assets;

namespace {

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

Result<ImportedModel> convert(const fastgltf::Asset& asset) {
    if (asset.scenes.empty()) {
        return fail("it has no scene");
    }
    ImportedModel model;
    std::vector<uint32_t> picture_of_image(asset.images.size(), kNone);
    for (const fastgltf::Material& source : asset.materials) {
        const auto& factor = source.pbrData.baseColorFactor;
        ModelMaterial material{.name = std::string(source.name),
                               .base_color = {static_cast<float>(factor.x()), static_cast<float>(factor.y()),
                                              static_cast<float>(factor.z()),
                                              static_cast<float>(factor.w())}};
        if (const auto& texture = source.pbrData.baseColorTexture) {
            const auto& image = asset.textures[texture->textureIndex].imageIndex;
            if (!image) {
                return fail("the base color of material '{}' has no PNG or JPEG", material.name);
            }
            uint32_t& picture = picture_of_image[*image];
            if (picture == kNone) {
                Result<Picture> read =
                    read_image(asset, asset.images[*image],
                               std::format("image {} of material '{}'", *image, material.name));
                if (!read) {
                    return std::unexpected(std::move(read).error());
                }
                picture = static_cast<uint32_t>(model.pictures.size());
                model.pictures.push_back(std::move(*read));
            }
            material.texture = picture;
        }
        model.materials.push_back(std::move(material));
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
    fastgltf::Parser parser(fastgltf::Extensions::KHR_mesh_quantization);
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
