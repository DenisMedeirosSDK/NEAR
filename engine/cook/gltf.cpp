#include "cook/gltf.h"

#include "core/file.h"

#include <fastgltf/core.hpp>
#include <fastgltf/tools.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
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
    flat.skin.reserve(mesh.skin.empty() ? 0 : mesh.indices.size());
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
        for (size_t corner = i; corner < i + 3 && !mesh.skin.empty(); ++corner) {
            flat.skin.push_back(mesh.skin[mesh.indices[corner]]);
        }
    }
    return flat;
}

// Whole numbers that add up to 255, the largest taking what is left of the rounding.
std::array<uint8_t, 4> to_weights(const Vec4& weights) {
    const float sum = weights.x + weights.y + weights.z + weights.w;
    std::array<uint8_t, 4> result{};
    int left = 255;
    size_t largest = 0;
    for (size_t i = 0; i < 4; ++i) {
        const float weight = weights[static_cast<int>(i)];
        result[i] = static_cast<uint8_t>(std::floor(std::clamp(weight / sum, 0.f, 1.f) * 255.f));
        left -= result[i];
        largest = weight > weights[static_cast<int>(largest)] ? i : largest;
    }
    result[largest] = static_cast<uint8_t>(result[largest] + left);
    return result;
}

// `joints` has the place in the skeleton of each joint of the skin.
Result<std::vector<VertexSkin>> read_skin(const fastgltf::Asset& asset, const fastgltf::Primitive& primitive,
                                          std::span<const uint32_t> joints, size_t count) {
    if (primitive.findAttribute("JOINTS_1") != primitive.attributes.end()) {
        return fail("more than 4 joints move a vertex; export with at most 4");
    }
    const Result<const fastgltf::Accessor*> which =
        attribute(asset, primitive, "JOINTS_0", fastgltf::AccessorType::Vec4, count);
    const Result<const fastgltf::Accessor*> weights =
        attribute(asset, primitive, "WEIGHTS_0", fastgltf::AccessorType::Vec4, count);
    if (!which || !weights) {
        return std::unexpected(which ? weights.error() : which.error());
    }
    if (*which == nullptr || *weights == nullptr) {
        return fail("it has no JOINTS_0 and WEIGHTS_0, though its node has a skin");
    }
    std::vector<VertexSkin> skin(count);
    std::optional<Error> failure;
    fastgltf::iterateAccessorWithIndex<fastgltf::math::u16vec4>(
        asset, **which, [&](const fastgltf::math::u16vec4& vertex, size_t i) {
            for (size_t k = 0; k < 4; ++k) {
                if (vertex[k] < joints.size()) {
                    skin[i].joints[k] = static_cast<uint8_t>(joints[vertex[k]]);
                } else {
                    failure =
                        Error{std::format("vertex {} uses joint {} of {}", i, vertex[k], joints.size()), {}};
                }
            }
        });
    fastgltf::iterateAccessorWithIndex<fastgltf::math::fvec4>(
        asset, **weights, [&](const fastgltf::math::fvec4& w, size_t i) {
            const Vec4 vertex{w.x(), w.y(), w.z(), w.w()};
            if (vertex.x + vertex.y + vertex.z + vertex.w > 0.f) {
                skin[i].weights = to_weights(vertex);
            } else {
                failure = Error{std::format("no joint moves vertex {}", i), {}};
            }
        });
    if (failure) {
        return std::unexpected(std::move(*failure));
    }
    for (VertexSkin& vertex : skin) {
        for (size_t k = 0; k < 4; ++k) {
            vertex.joints[k] =
                vertex.weights[k] == 0 ? uint8_t{0} : vertex.joints[k]; // equal ones look equal
        }
    }
    return skin;
}

// `joints` is empty when the mesh has no skin.
Result<MeshData> read_primitive(const fastgltf::Asset& asset, const fastgltf::Primitive& primitive,
                                std::span<const uint32_t> joints) {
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
    if (!joints.empty()) {
        Result<std::vector<VertexSkin>> skin = read_skin(asset, primitive, joints, count);
        if (!skin) {
            return std::unexpected(std::move(skin).error());
        }
        mesh.skin = std::move(*skin);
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
    to.skin.insert(to.skin.end(), mesh.skin.begin(), mesh.skin.end());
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

JointPose pose_of(const fastgltf::Node& node) {
    const auto& trs = std::get<fastgltf::TRS>(node.transform); // DecomposeNodeMatrices
    const auto number = [](auto value) { return static_cast<float>(value); };
    return {.translation = {number(trs.translation.x()), number(trs.translation.y()),
                            number(trs.translation.z())},
            .rotation = glm::normalize(quat_from_xyzw(number(trs.rotation.x()), number(trs.rotation.y()),
                                                      number(trs.rotation.z()), number(trs.rotation.w()))),
            .scale = {number(trs.scale.x()), number(trs.scale.y()), number(trs.scale.z())}};
}

// The skeleton of the file, and the place in it of what the file numbers.
struct Rig {
    Skeleton skeleton;
    std::vector<uint32_t> of_node;  // kNoJoint for a node that is not in the skeleton
    std::vector<uint32_t> of_joint; // by the numbers of the skin
};

Result<Rig> read_rig(const fastgltf::Asset& asset) {
    Rig rig;
    rig.of_node.assign(asset.nodes.size(), kNoJoint);
    if (asset.skins.empty()) {
        return rig;
    }
    if (asset.skins.size() > 1) {
        return fail("it has {} skins; join them into one", asset.skins.size());
    }
    const fastgltf::Skin& skin = asset.skins.front();
    std::vector<size_t> above(asset.nodes.size(), SIZE_MAX);
    for (size_t i = 0; i < asset.nodes.size(); ++i) {
        for (const size_t child : asset.nodes[i].children) {
            above[child] = i;
        }
    }
    // The nodes above the joints also place them, and may move. In the order of the scene, parents first.
    std::vector<bool> wanted(asset.nodes.size(), false);
    for (const size_t joint : skin.joints) {
        for (size_t node = joint; node != SIZE_MAX && !wanted[node]; node = above[node]) {
            wanted[node] = true;
        }
    }
    std::vector<size_t> waiting;
    for (size_t i = asset.nodes.size(); i-- > 0;) {
        if (wanted[i] && above[i] == SIZE_MAX) {
            waiting.push_back(i);
        }
    }
    while (!waiting.empty()) {
        const size_t node = waiting.back();
        waiting.pop_back();
        rig.of_node[node] = static_cast<uint32_t>(rig.skeleton.joints.size());
        rig.skeleton.joints.push_back(
            {.name = std::string(asset.nodes[node].name),
             .parent = above[node] == SIZE_MAX ? kNoJoint : rig.of_node[above[node]],
             .rest = pose_of(asset.nodes[node])});
        const auto& children = asset.nodes[node].children;
        for (size_t i = children.size(); i-- > 0;) {
            if (wanted[children[i]]) {
                waiting.push_back(children[i]);
            }
        }
    }
    if (rig.skeleton.joints.size() > kMaxJoints) {
        return fail(
            "its skeleton has {} joints, counting the nodes above them, and the engine takes up to {}",
            rig.skeleton.joints.size(), kMaxJoints);
    }
    rig.of_joint.reserve(skin.joints.size());
    for (const size_t joint : skin.joints) {
        rig.of_joint.push_back(rig.of_node[joint]);
    }
    if (skin.inverseBindMatrices) {
        const Result<const fastgltf::Accessor*> matrices = checked_accessor(
            asset, *skin.inverseBindMatrices, fastgltf::AccessorType::Mat4, "inverseBindMatrices");
        if (!matrices) {
            return std::unexpected(matrices.error());
        }
        if ((*matrices)->count < skin.joints.size()) {
            return fail("inverseBindMatrices has {} elements for {} joints", (*matrices)->count,
                        skin.joints.size());
        }
        fastgltf::iterateAccessorWithIndex<fastgltf::math::fmat4x4>(
            asset, **matrices, [&](const fastgltf::math::fmat4x4& matrix, size_t i) {
                if (i < rig.of_joint.size()) {
                    Mat4& out = rig.skeleton.joints[rig.of_joint[i]].inverse_bind;
                    for (int column = 0; column < 4; ++column) {
                        for (int row = 0; row < 4; ++row) {
                            out[column][row] =
                                matrix.col(static_cast<size_t>(column))[static_cast<size_t>(row)];
                        }
                    }
                }
            });
    }
    return rig;
}

template <class From, class T, class Convert>
Result<void> read_track(const fastgltf::Asset& asset, const fastgltf::AnimationSampler& sampler,
                        fastgltf::AccessorType type, Track<T>& track, Convert convert) {
    if (sampler.interpolation == fastgltf::AnimationInterpolation::CubicSpline) {
        return fail("its curves are cubic splines; export them sampled, as linear");
    }
    const Result<const fastgltf::Accessor*> times =
        checked_accessor(asset, sampler.inputAccessor, fastgltf::AccessorType::Scalar, "the times");
    const Result<const fastgltf::Accessor*> values =
        checked_accessor(asset, sampler.outputAccessor, type, "the values");
    if (!times || !values) {
        return std::unexpected(times ? values.error() : times.error());
    }
    if ((*times)->count != (*values)->count || (*times)->count == 0) {
        return fail("it has {} times for {} values", (*times)->count, (*values)->count);
    }
    track.steps = sampler.interpolation == fastgltf::AnimationInterpolation::Step;
    track.times.reserve((*times)->count);
    track.values.reserve((*values)->count);
    fastgltf::iterateAccessor<float>(asset, **times, [&](float time) { track.times.push_back(time); });
    fastgltf::iterateAccessor<From>(asset, **values,
                                    [&](const From& value) { track.values.push_back(convert(value)); });
    if (std::ranges::adjacent_find(track.times, std::greater_equal{}) != track.times.end()) {
        return fail("its times do not grow");
    }
    return {};
}

Result<Clip> read_clip(const fastgltf::Asset& asset, const fastgltf::Animation& animation, const Rig& rig) {
    Clip clip{.name = std::string(animation.name)};
    clip.joints.resize(rig.skeleton.joints.size());
    const auto vector = [](const fastgltf::math::fvec3& v) { return Vec3(v.x(), v.y(), v.z()); };
    const auto rotation = [](const fastgltf::math::fvec4& q) {
        return glm::normalize(quat_from_xyzw(q.x(), q.y(), q.z(), q.w()));
    };
    for (const fastgltf::AnimationChannel& channel : animation.channels) {
        const uint32_t joint = channel.nodeIndex ? rig.of_node[*channel.nodeIndex] : kNoJoint;
        if (joint == kNoJoint) {
            continue; // a camera, a lamp or a mesh that the skeleton does not hold
        }
        JointTracks& tracks = clip.joints[joint];
        const fastgltf::AnimationSampler& sampler = animation.samplers[channel.samplerIndex];
        Result<void> read;
        if (channel.path == fastgltf::AnimationPath::Translation) {
            read = read_track<fastgltf::math::fvec3>(asset, sampler, fastgltf::AccessorType::Vec3,
                                                     tracks.translation, vector);
        } else if (channel.path == fastgltf::AnimationPath::Rotation) {
            read = read_track<fastgltf::math::fvec4>(asset, sampler, fastgltf::AccessorType::Vec4,
                                                     tracks.rotation, rotation);
        } else if (channel.path == fastgltf::AnimationPath::Scale) {
            read = read_track<fastgltf::math::fvec3>(asset, sampler, fastgltf::AccessorType::Vec3,
                                                     tracks.scale, vector);
        }
        if (!read) {
            return forward_error(std::move(read), "in animation '{}', joint '{}'", clip.name,
                                 rig.skeleton.joints[joint].name);
        }
        for (const float last : {tracks.translation.times.empty() ? 0.f : tracks.translation.times.back(),
                                 tracks.rotation.times.empty() ? 0.f : tracks.rotation.times.back(),
                                 tracks.scale.times.empty() ? 0.f : tracks.scale.times.back()}) {
            clip.seconds = std::max(clip.seconds, last);
        }
    }
    return clip;
}

Result<ImportedModel> convert(const fastgltf::Asset& asset) {
    if (asset.scenes.empty()) {
        return fail("it has no scene");
    }
    ImportedModel model;
    Result<Rig> rig = read_rig(asset);
    if (!rig) {
        return std::unexpected(std::move(rig).error());
    }
    if (!asset.skins.empty()) {
        for (const fastgltf::Animation& animation : asset.animations) {
            Result<Clip> clip = read_clip(asset, animation, *rig);
            if (!clip) {
                return std::unexpected(std::move(clip).error());
            }
            if (std::ranges::contains(model.clips, clip->name, &Clip::name)) {
                return fail("two animations are called '{}'", clip->name);
            }
            model.clips.push_back(std::move(*clip));
        }
    }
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
        if (!asset.skins.empty()) {
            if (!node.skinIndex) {
                failure =
                    Error{std::format("mesh '{}' has no skin, and the model has one; give it to a joint",
                                      std::string_view(asset.meshes[*node.meshIndex].name)),
                          {}};
                return;
            }
            transform = Mat4(1.f); // the joints alone place it
        }
        for (const fastgltf::Primitive& primitive : asset.meshes[*node.meshIndex].primitives) {
            Result<MeshData> mesh = read_primitive(asset, primitive, rig->of_joint);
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
    model.skeleton = std::move(rig->skeleton);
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
    fastgltf::Parser parser(fastgltf::Extensions::KHR_mesh_quantization |
                            fastgltf::Extensions::KHR_materials_emissive_strength);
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
                                       std::to_underlying(fastgltf::Options::LoadExternalImages) |
                                       std::to_underlying(fastgltf::Options::DecomposeNodeMatrices));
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
