#include "render/scene.h"

#include "core/assert.h"
#include "render/shaders.h"
#include "rhi/commands.h"
#include "rhi/pipeline.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <optional>
#include <tuple>

namespace nr::render {

namespace {

// Mirrors of the structures in shaders/mesh.slang, shaders/scene.slang and shaders/view.slang.
struct GpuInstance {
    std::array<Vec4, 3> to_world; // rows
    Vec4 tint;
    Vec4 uv_range;
    uint32_t material;
    uint32_t vertex_shift;
    std::array<uint32_t, 2> unused;
};

static_assert(sizeof(GpuInstance) == 96);

struct GpuJoint {
    std::array<Vec4, 3> rows;
};

static_assert(sizeof(GpuJoint) == 48);

struct GpuMaterial {
    Vec4 base_color;
    Vec3 emission;
    float metallic;
    float roughness;
    uint32_t color_texture;
    uint32_t surface_texture;
    uint32_t normal_texture;
    uint32_t emission_texture;
    float tiles_per_meter;
    std::array<uint32_t, 2> unused;
};

static_assert(sizeof(GpuMaterial) == 64);

struct GpuView {
    Mat4 world_to_clip;
    Vec4 to_sun;
    Vec4 sun_color;
    Vec4 ambient;
    Vec4 eye;
    VkDeviceAddress lights;
    VkDeviceAddress clusters;
    VkDeviceAddress light_indices;
    VkDeviceAddress shadow_tiles;
    Vec2 corner;
    Vec2 cells_per_pixel;
    float z_near;
    uint32_t light_count;
    uint32_t atlas;
    float pixel;
    VkDeviceAddress cascades;
    Vec2 sun_atlas_texel;
    uint32_t cascade_count;
    uint32_t sun_atlas;
};

static_assert(sizeof(GpuView) == 216);

struct GpuLight {
    Vec3 position;
    float range;
    Vec3 color;
    float cos_outer;
    Vec3 direction;
    float cos_inner;
    uint32_t first_tile;
    uint32_t tiles;
    std::array<uint32_t, 2> unused;
};

static_assert(sizeof(GpuLight) == 64);

struct GpuShadowTile {
    Mat4 world_to_clip;
    Vec2 corner;
    float size;
    float texel;
};

static_assert(sizeof(GpuShadowTile) == 80);

struct GpuCascade {
    Mat4 world_to_clip;
    Vec2 corner;
    Vec2 size;
    float texel;
    Vec3 unused;
};

static_assert(sizeof(GpuCascade) == 96);

struct Constants {
    VkDeviceAddress view;
    VkDeviceAddress vertices;
    VkDeviceAddress instances;
    VkDeviceAddress visible;
    VkDeviceAddress materials;
};

static_assert(sizeof(Constants) <= rhi::kPushConstantBytes);

// Running out of any of these is a visible error.
constexpr uint32_t kMaxVertices = 1'000'000;
constexpr uint32_t kMaxSkins = 200'000;         // vertices that follow joints
constexpr uint32_t kMaxPosedVertices = 500'000; // of every instance in a pose; after the others in vertices_
constexpr uint32_t kMaxIndices = 4'000'000;
constexpr uint32_t kMaxMaterials = 4096;
constexpr uint32_t kMaxLods = 16'384; // of all meshes together
constexpr uint32_t kNotVisible = UINT32_MAX;

VkRect2D place_of(const ShadowTile& tile) {
    constexpr uint32_t kPerRow = kShadowAtlasSize / kShadowTileSize;
    return {.offset = {.x = static_cast<int32_t>(tile.place % kPerRow * kShadowTileSize),
                       .y = static_cast<int32_t>(tile.place / kPerRow * kShadowTileSize)},
            .extent = {.width = kShadowTileSize, .height = kShadowTileSize}};
}

// Around every pose, as the bounds are.
assets::Cube cube_of(const assets::Sphere& sphere) {
    return {.origin = sphere.center - sphere.radius, .size = 2.f * sphere.radius};
}

Mat4 from_cube(const assets::Cube& cube) {
    return glm::scale(glm::translate(Mat4(1.f), cube.origin), Vec3(cube.size));
}

VkFormat format_of(assets::TextureFormat format) {
    switch (format) {
    case assets::TextureFormat::Color:
        return VK_FORMAT_BC7_SRGB_BLOCK;
    case assets::TextureFormat::Data:
        return VK_FORMAT_BC7_UNORM_BLOCK;
    case assets::TextureFormat::Normal:
        return VK_FORMAT_BC5_UNORM_BLOCK;
    }
    return VK_FORMAT_UNDEFINED;
}

} // namespace

Scene::Scene(rhi::Device& device)
    : device_(device)
    , skin_ranges_(kMaxSkins)
    , vertex_ranges_(kMaxVertices)
    , index_ranges_(kMaxIndices)
    , material_ranges_(kMaxMaterials)
    , lod_ranges_(kMaxLods)
    , memory_(device, "scene_frame_data") {}

Result<void> Scene::set_shader(std::span<const uint32_t> code) {
    // The same vertex shader in both, so the depths are the same to the last bit.
    Result<Pipelines> depth_only = Pipelines::create(
        device_, {.name = "scene_depth", .code = code, .fragment = nullptr, .depth = depth_});
    if (!depth_only) {
        return std::unexpected(std::move(depth_only).error());
    }
    Result<Pipelines> opaque = Pipelines::create(device_, {.name = "scene",
                                                           .code = code,
                                                           .color = color_,
                                                           .depth = depth_,
                                                           .depth_write = false,
                                                           .depth_compare = VK_COMPARE_OP_EQUAL});
    if (!opaque) {
        return std::unexpected(std::move(opaque).error());
    }
    depth_only_ = std::move(*depth_only);
    opaque_ = std::move(*opaque);
    ++geometry_;
    return {};
}

Result<std::unique_ptr<Scene>> Scene::create(rhi::Device& device, VkFormat color, VkFormat depth) {
    std::unique_ptr<Scene> scene(new Scene(device));
    scene->color_ = color;
    scene->depth_ = depth;
    if (Result<void> set = scene->set_shader(shaders::scene()); !set) {
        return std::unexpected(std::move(set).error());
    }

    struct Wanted {
        rhi::BufferHandle& handle;
        rhi::BufferDesc desc;
    };

    constexpr VkBufferUsageFlags kByAddress = VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    for (const Wanted& wanted :
         {Wanted{
              scene->vertices_,
              {.name = "vertices",
               .size = VkDeviceSize{kMaxVertices + kMaxPosedVertices} * sizeof(assets::PackedVertex),
               .usage = kByAddress | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT}},
          Wanted{
              scene->skins_,
              {.name = "skins",
               .size = VkDeviceSize{kMaxSkins} * sizeof(assets::VertexSkin),
               .usage = kByAddress | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT}},
          Wanted{scene->indices_,
                 {.name = "indices",
                  .size = VkDeviceSize{kMaxIndices} * sizeof(uint32_t),
                  .usage = VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT}},
          Wanted{scene->materials_,
                 {.name = "materials",
                  .size = VkDeviceSize{kMaxMaterials} * sizeof(GpuMaterial),
                  .usage =
                      kByAddress | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT}}}) {
        const Result<rhi::BufferHandle> buffer = device.create_buffer(wanted.desc);
        if (!buffer) {
            return std::unexpected(buffer.error());
        }
        wanted.handle = *buffer;
    }

    // Texture 0 is what an index of 0 means, none, and is white. Material 0 is plain white.
    const Result<TextureId> white =
        scene->add_texture("white", {.width = 1, .height = 1, .rgba = {255, 255, 255, 255}});
    if (!white) {
        return std::unexpected(white.error());
    }
    const Result<MaterialId> plain = scene->add_material({});
    if (!plain) {
        return std::unexpected(plain.error());
    }
    return scene;
}

Scene::~Scene() = default;

Result<MeshId> Scene::add_mesh(std::string_view name, const assets::Mesh& mesh) {
    ++geometry_;
    if (mesh.vertices.empty() || mesh.indices.empty() || mesh.lods.empty() || mesh.indices.size() % 3 != 0) {
        return fail("the mesh '{}' has {} vertices and {} indices; it needs whole triangles", name,
                    mesh.vertices.size(), mesh.indices.size());
    }
    if (const uint32_t last = *std::ranges::max_element(mesh.indices); last >= mesh.vertices.size()) {
        return fail("the mesh '{}' uses vertex {} of {}", name, last, mesh.vertices.size());
    }
    if (!mesh.skin.empty() && mesh.skin.size() != mesh.vertices.size()) {
        return fail("the mesh '{}' has a skin for {} vertices of {}", name, mesh.skin.size(),
                    mesh.vertices.size());
    }
    for (const assets::Lod& lod : mesh.lods) {
        if (lod.first_index > mesh.indices.size() ||
            lod.index_count > mesh.indices.size() - lod.first_index) {
            return fail("a detail of the mesh '{}' ends at index {} of {}", name,
                        uint64_t{lod.first_index} + lod.index_count, mesh.indices.size());
        }
    }
    const auto vertex_count = static_cast<uint32_t>(mesh.vertices.size());
    const auto index_count = static_cast<uint32_t>(mesh.indices.size());
    const auto lod_count = static_cast<uint32_t>(mesh.lods.size());
    const auto skin_count = static_cast<uint32_t>(mesh.skin.size());
    const std::optional<uint32_t> first_skin = skin_count > 0 ? skin_ranges_.take(skin_count) : 0;
    const std::optional<uint32_t> first_vertex = vertex_ranges_.take(vertex_count);
    const std::optional<uint32_t> first_index = index_ranges_.take(index_count);
    const std::optional<uint32_t> first_lod = lod_ranges_.take(lod_count);
    const auto give_back = [&] {
        for (const auto& [ranges, first, count] : {std::tuple(&vertex_ranges_, first_vertex, vertex_count),
                                                   std::tuple(&index_ranges_, first_index, index_count),
                                                   std::tuple(&lod_ranges_, first_lod, lod_count),
                                                   std::tuple(&skin_ranges_, first_skin, skin_count)}) {
            if (first && count > 0) {
                ranges->give_back(*first, count);
            }
        }
    };
    if (!first_vertex || !first_index || !first_lod || !first_skin) {
        give_back();
        return fail(
            "no room for the mesh '{}' ({} vertices, {} indices): {} of {} vertices, {} of {} indices "
            "and {} of {} vertices with a skin are taken (engine/render/scene.cpp)",
            name, vertex_count, index_count, vertex_ranges_.taken(), kMaxVertices, index_ranges_.taken(),
            kMaxIndices, skin_ranges_.taken(), kMaxSkins);
    }
    Result<void> sent = device_.upload(vertices_, VkDeviceSize{*first_vertex} * sizeof(assets::PackedVertex),
                                       std::as_bytes(std::span(mesh.vertices)));
    if (sent) {
        sent = device_.upload(indices_, VkDeviceSize{*first_index} * sizeof(uint32_t),
                              std::as_bytes(std::span(mesh.indices)));
    }
    if (sent && skin_count > 0) {
        sent = device_.upload(skins_, VkDeviceSize{*first_skin} * sizeof(assets::VertexSkin),
                              std::as_bytes(std::span(mesh.skin)));
    }
    if (!sent) {
        give_back();
        return std::unexpected(std::move(sent).error());
    }
    lods_.resize(std::max<size_t>(lods_.size(), size_t{*first_lod} + lod_count));
    for (uint32_t i = 0; i < lod_count; ++i) {
        lods_[*first_lod + i] = mesh.lods[i];
        lods_[*first_lod + i].first_index += *first_index;
    }
    const Mesh added{.first_lod = *first_lod,
                     .lod_count = lod_count,
                     .first_index = *first_index,
                     .index_count = index_count,
                     .vertex_count = vertex_count,
                     .first_vertex = static_cast<int32_t>(*first_vertex),
                     .first_skin = *first_skin,
                     .skin_count = skin_count,
                     .cube = mesh.cube,
                     .bounds = mesh.bounds,
                     .from_cube = from_cube(mesh.cube),
                     .uv_range = Vec4(mesh.uv_low, mesh.uv_high - mesh.uv_low)};
    if (free_meshes_.empty()) {
        meshes_.push_back(added);
        return MeshId{static_cast<uint32_t>(meshes_.size() - 1)};
    }
    const MeshId id{free_meshes_.back()};
    free_meshes_.pop_back();
    meshes_[id.index] = added;
    return id;
}

Result<TextureId> Scene::add_texture(std::string_view name, const assets::Picture& picture) {
    const Result<rhi::ImageHandle> image = device_.create_image(
        {.name = name,
         .extent = {.width = picture.width, .height = picture.height},
         .format = VK_FORMAT_R8G8B8A8_SRGB,
         .usage =
             VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
         .mips = static_cast<uint32_t>(std::bit_width(std::max(picture.width, picture.height)))});
    if (!image) {
        return std::unexpected(image.error());
    }
    if (Result<void> sent = device_.upload(*image, std::as_bytes(std::span(picture.rgba))); !sent) {
        return std::unexpected(std::move(sent).error());
    }
    return bind(*image);
}

Result<rhi::ImageHandle> Scene::make_image(std::string_view name, const assets::Texture& texture) {
    const Result<rhi::ImageHandle> image =
        device_.create_image({.name = name,
                              .extent = {.width = texture.width, .height = texture.height},
                              .format = format_of(texture.format),
                              .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                              .mips = texture.mips});
    if (!image) {
        return image;
    }
    if (Result<void> sent = device_.upload(*image, assets::mips_of(texture)); !sent) {
        device_.destroy(*image);
        return std::unexpected(std::move(sent).error());
    }
    return image;
}

Result<TextureId> Scene::bind(rhi::ImageHandle image) {
    const Result<uint32_t> index = device_.bind_texture(image);
    if (!index) {
        device_.destroy(image);
        return std::unexpected(index.error());
    }
    images_.resize(std::max<size_t>(images_.size(), size_t{*index} + 1));
    images_[*index] = image;
    return TextureId{*index};
}

Result<TextureId> Scene::add_texture(std::string_view name, const assets::Texture& texture) {
    const Result<rhi::ImageHandle> image = make_image(name, texture);
    if (!image) {
        return std::unexpected(image.error());
    }
    return bind(*image);
}

Result<void> Scene::replace_texture(TextureId id, std::string_view name, const assets::Texture& texture) {
    NR_ASSERT(id.index != 0 && id.index < images_.size(), "there is no texture {}", id.index);
    const Result<rhi::ImageHandle> image = make_image(name, texture);
    if (!image) {
        return std::unexpected(image.error());
    }
    device_.rebind_texture(id.index, *image);
    device_.destroy(images_[id.index]);
    images_[id.index] = *image;
    return {};
}

Result<void> Scene::write_material(uint32_t index, const Material& material) {
    const GpuMaterial gpu{.base_color = material.base_color,
                          .emission = material.emission,
                          .metallic = material.metallic,
                          .roughness = material.roughness,
                          .color_texture = material.color_texture.index,
                          .surface_texture = material.surface_texture.index,
                          .normal_texture = material.normal_texture.index,
                          .emission_texture = material.emission_texture.index,
                          .tiles_per_meter = material.tile_meters > 0.f ? 1.f / material.tile_meters : 0.f,
                          .unused = {}};
    if (Result<void> sent = device_.upload(materials_, VkDeviceSize{index} * sizeof(GpuMaterial),
                                           std::as_bytes(std::span(&gpu, 1)));
        !sent) {
        return sent;
    }
    material_list_.resize(std::max<size_t>(material_list_.size(), size_t{index} + 1));
    material_list_[index] = material;
    return {};
}

Result<MaterialId> Scene::add_material(const Material& material) {
    const std::optional<uint32_t> index = material_ranges_.take(1);
    if (!index) {
        return fail("the engine holds {} materials and all are taken", kMaxMaterials);
    }
    if (Result<void> written = write_material(*index, material); !written) {
        material_ranges_.give_back(*index, 1);
        return std::unexpected(std::move(written).error());
    }
    return MaterialId{*index};
}

Result<void> Scene::replace_material(MaterialId id, const Material& material) {
    NR_ASSERT(id.index < material_list_.size(), "there is no material {}", id.index);
    device_.wait_idle();
    return write_material(id.index, material);
}

void Scene::remove(std::span<const Part> parts) {
    ++geometry_;
    device_.wait_idle();
    // Parts may share a material, and materials a texture. 0 is everybody's.
    std::vector<uint32_t> materials;
    std::vector<uint32_t> textures;
    const auto add = [](std::vector<uint32_t>& to, uint32_t index) {
        if (index != 0 && std::ranges::find(to, index) == to.end()) {
            to.push_back(index);
        }
    };
    for (const Part& part : parts) {
        Mesh& mesh = meshes_[part.mesh.index];
        NR_ASSERT(mesh.lod_count > 0, "the mesh {} was already removed", part.mesh.index);
        vertex_ranges_.give_back(static_cast<uint32_t>(mesh.first_vertex), mesh.vertex_count);
        index_ranges_.give_back(mesh.first_index, mesh.index_count);
        lod_ranges_.give_back(mesh.first_lod, mesh.lod_count);
        if (mesh.skin_count > 0) {
            skin_ranges_.give_back(mesh.first_skin, mesh.skin_count);
        }
        mesh = {};
        free_meshes_.push_back(part.mesh.index);
        add(materials, part.material.index);
    }
    for (const uint32_t index : materials) {
        const Material& material = material_list_[index];
        for (const TextureId& texture : {material.color_texture, material.surface_texture,
                                         material.normal_texture, material.emission_texture}) {
            add(textures, texture.index);
        }
        material_ranges_.give_back(index, 1);
    }
    for (const uint32_t index : textures) {
        remove_texture({index});
    }
}

void Scene::remove_texture(TextureId id) {
    NR_ASSERT(id.index != 0 && id.index < images_.size() && images_[id.index].valid(),
              "there is no texture {}", id.index);
    device_.unbind_texture(id.index);
    device_.destroy(images_[id.index]);
    images_[id.index] = {};
}

Result<void> Scene::prepare(const Frame& frame, uint32_t slot, VkExtent2D extent) {
    const size_t instance_count = frame.instances.size();
    if (frame.lights.size() > kMaxLights) {
        return fail("the scene has {} lights, and the engine takes {} (engine/render/clusters.h)",
                    frame.lights.size(), kMaxLights);
    }
    bounds_.clear();
    for (size_t i = 0; i < instance_count; ++i) {
        const Instance& instance = frame.instances[i];
        NR_ASSERT(instance.mesh.index < meshes_.size() && meshes_[instance.mesh.index].lod_count > 0,
                  "instance {} uses mesh {}, which does not exist", i, instance.mesh.index);
        bounds_.push_back(transformed(meshes_[instance.mesh.index].bounds, instance.transform));
    }
    if (Result<void> planned = shadows_.plan(frame, bounds_, geometry_); !planned) {
        return planned;
    }
    const std::span<const ShadowTile> tiles = shadows_.tiles();
    const auto redrawn = static_cast<size_t>(std::ranges::count_if(tiles, &ShadowTile::redraw));

    // First, because their size is only known when they are done. Without lights, the shader does not read
    // them.
    clusters_.resize(std::max(clusters_.size(), frame.views.size()));
    VkDeviceSize cluster_bytes = 0;
    for (size_t i = 0; i < frame.views.size() && !frame.lights.empty(); ++i) {
        const VkRect2D rect = pixels(frame.views[i].rect, extent);
        if (rect.extent.width > 0 && rect.extent.height > 0) {
            clusters_[i].build(frame.views[i].camera, aspect_of(rect), frame.lights);
            cluster_bytes +=
                aligned(clusters_[i].clusters().size_bytes()) + aligned(clusters_[i].indices().size_bytes());
        }
    }
    const VkDeviceSize light_bytes = aligned(frame.lights.size() * sizeof(GpuLight));
    const VkDeviceSize tile_bytes = aligned(tiles.size() * sizeof(GpuShadowTile));
    const VkDeviceSize instance_bytes = aligned(instance_count * sizeof(GpuInstance));
    const VkDeviceSize joint_bytes = aligned(frame.joints.size() * sizeof(GpuJoint));
    const VkDeviceSize visible_bytes = aligned(instance_count * sizeof(uint32_t));
    const VkDeviceSize command_bytes = aligned(lods_.size() * sizeof(VkDrawIndexedIndirectCommand));
    const VkDeviceSize view_bytes = aligned(sizeof(GpuView)) + visible_bytes + command_bytes;
    sky_ = {.float32 = {frame.sky.x, frame.sky.y, frame.sky.z, 1.f}};
    // Without sunlight there is nothing to hide.
    const uint32_t cascade_count = frame.sun.color == Vec3(0.f) ? 0 : frame.quality.sun_cascades;
    const VkDeviceSize all_views = view_bytes * (frame.views.size() * (size_t{1} + cascade_count) + redrawn);
    const VkDeviceSize cascade_bytes = aligned(cascade_count * sizeof(GpuCascade)) * frame.views.size();
    const Result<rhi::Buffer> buffer =
        memory_.reserve(slot, instance_bytes + all_views + light_bytes + tile_bytes + cluster_bytes +
                                  cascade_bytes + joint_bytes);
    if (!buffer) {
        return std::unexpected(buffer.error());
    }
    auto* memory = static_cast<std::byte*>(buffer->mapped);
    frame_buffer_ = buffer->buffer;
    instances_ = buffer->address;

    // After the views, which are written below.
    VkDeviceSize extra = instance_bytes + all_views;
    const VkDeviceAddress joints = buffer->address + extra;
    for (size_t i = 0; i < frame.joints.size(); ++i) {
        const Mat4 rows = glm::transpose(frame.joints[i]);
        const GpuJoint gpu{.rows = {rows[0], rows[1], rows[2]}};
        std::memcpy(memory + extra + i * sizeof(gpu), &gpu, sizeof(gpu));
    }
    extra += joint_bytes;

    // The memory may be slow to read back, so it is only written, in order.
    skin_jobs_.clear();
    posed_.clear();
    uint32_t posed_vertices = 0;
    auto* instances = reinterpret_cast<GpuInstance*>(memory);
    for (size_t i = 0; i < instance_count; ++i) {
        const Instance& instance = frame.instances[i];
        NR_ASSERT(instance.material.index < material_list_.size(), "instance {} uses material {} of {}", i,
                  instance.material.index, material_list_.size());
        const Mesh& mesh = meshes_[instance.mesh.index];
        Mat4 from = mesh.from_cube;
        uint32_t shift = 0;
        if (instance.joint_count > 0) {
            NR_ASSERT(mesh.skin_count > 0 &&
                          size_t{instance.first_joint} + instance.joint_count <= frame.joints.size(),
                      "instance {} has joints {} to {} of {}, and its mesh {} vertices with a skin", i,
                      instance.first_joint, instance.first_joint + instance.joint_count, frame.joints.size(),
                      mesh.skin_count);
            if (mesh.vertex_count > kMaxPosedVertices - posed_vertices) {
                return fail("the models in a pose have more than {} vertices (engine/render/scene.cpp)",
                            kMaxPosedVertices);
            }
            const uint32_t moved = kMaxVertices + posed_vertices;
            posed_vertices += mesh.vertex_count;
            shift = moved - static_cast<uint32_t>(mesh.first_vertex);
            const VkDeviceAddress vertices = device_.get(vertices_).address;
            const assets::Cube around = cube_of(mesh.bounds);
            from = from_cube(around);
            skin_jobs_.push_back({.source = vertices + static_cast<VkDeviceSize>(mesh.first_vertex) *
                                                           sizeof(assets::PackedVertex),
                                  .skins = device_.get(skins_).address +
                                           VkDeviceSize{mesh.first_skin} * sizeof(assets::VertexSkin),
                                  .joints = joints + VkDeviceSize{instance.first_joint} * sizeof(GpuJoint),
                                  .moved = vertices + VkDeviceSize{moved} * sizeof(assets::PackedVertex),
                                  .source_cube = mesh.cube,
                                  .moved_cube = around,
                                  .vertex_count = mesh.vertex_count});
            posed_.push_back(static_cast<uint32_t>(i));
        }
        const Mat4 rows = glm::transpose(instance.transform * from);
        instances[i] = {.to_world = {rows[0], rows[1], rows[2]},
                        .tint = instance.tint,
                        .uv_range = mesh.uv_range,
                        .material = instance.material.index,
                        .vertex_shift = shift,
                        .unused = {}};
    }

    const auto append = [&](const void* data, size_t bytes) {
        const VkDeviceAddress address = buffer->address + extra;
        std::memcpy(memory + extra, data, bytes);
        extra += aligned(bytes);
        return address;
    };
    const VkDeviceAddress lights = buffer->address + extra;
    for (size_t i = 0; i < frame.lights.size(); ++i) {
        const Light& light = frame.lights[i];
        const GpuLight gpu{.position = light.position,
                           .range = light.range,
                           .color = light.color,
                           .cos_outer = light.cos_outer,
                           .direction = light.direction,
                           .cos_inner = std::max(light.cos_inner, light.cos_outer + 1e-4f),
                           .first_tile = shadows_.of_lights()[i].first,
                           .tiles = shadows_.of_lights()[i].count,
                           .unused = {}};
        std::memcpy(memory + extra + i * sizeof(gpu), &gpu, sizeof(gpu));
    }
    extra += light_bytes;
    const VkDeviceAddress shadow_tiles = buffer->address + extra;
    for (size_t i = 0; i < tiles.size(); ++i) {
        const ShadowTile& tile = tiles[i];
        constexpr float kTile = static_cast<float>(kShadowTileSize) / static_cast<float>(kShadowAtlasSize);
        const VkRect2D place = place_of(tile);
        const GpuShadowTile gpu{
            .world_to_clip = world_to_clip(tile.camera, 1.f),
            .corner = Vec2(static_cast<float>(place.offset.x), static_cast<float>(place.offset.y)) /
                      static_cast<float>(kShadowAtlasSize),
            .size = kTile,
            .texel = 2.f * std::tan(tile.camera.fov_y * 0.5f) / static_cast<float>(kShadowTileSize)};
        std::memcpy(memory + extra + i * sizeof(gpu), &gpu, sizeof(gpu));
    }
    extra += tile_bytes;

    seen_.assign(instance_count, false);
    views_.clear();
    sun_views_.clear();
    // The cameras, then the sun for each of them, then the lamps.
    VkDeviceSize offset = instance_bytes;
    VkDeviceSize sun_offset = offset + view_bytes * frame.views.size();
    for (size_t view_index = 0; view_index < frame.views.size(); ++view_index) {
        const View& view = frame.views[view_index];
        const VkRect2D rect = pixels(view.rect, extent);
        if (rect.extent.width == 0 || rect.extent.height == 0) {
            continue;
        }
        VkDeviceAddress cascades = 0;
        if (cascade_count > 0) {
            sun_cascades(view.camera, aspect_of(rect), frame.sun.direction, frame.quality, cascades_);
            cascades =
                write_cascades(frame, static_cast<uint32_t>(views_.size()), *buffer, extra, sun_offset);
            extra += aligned(cascade_count * sizeof(GpuCascade));
            sun_offset += view_bytes * cascade_count;
        }
        VkDeviceAddress clusters = 0;
        VkDeviceAddress light_indices = 0;
        if (!frame.lights.empty()) {
            const LightClusters& near_lights = clusters_[view_index];
            clusters = append(near_lights.clusters().data(), near_lights.clusters().size_bytes());
            light_indices = append(near_lights.indices().data(), near_lights.indices().size_bytes());
        }
        const GpuView gpu{
            .world_to_clip = world_to_clip(view.camera, aspect_of(rect)),
            .to_sun = Vec4(-glm::normalize(frame.sun.direction), 0.f),
            .sun_color = Vec4(frame.sun.color, 0.f),
            .ambient = Vec4(frame.sun.ambient, 0.f),
            .eye = Vec4(view.camera.position, 1.f),
            .lights = lights,
            .clusters = clusters,
            .light_indices = light_indices,
            .shadow_tiles = shadow_tiles,
            .corner = {static_cast<float>(rect.offset.x), static_cast<float>(rect.offset.y)},
            .cells_per_pixel = {static_cast<float>(kClusterColumns) / static_cast<float>(rect.extent.width),
                                static_cast<float>(kClusterRows) / static_cast<float>(rect.extent.height)},
            .z_near = view.camera.z_near,
            .light_count = static_cast<uint32_t>(frame.lights.size()),
            .atlas = atlas_,
            .pixel = 2.f * std::tan(view.camera.fov_y * 0.5f) / static_cast<float>(rect.extent.height),
            .cascades = cascades,
            .sun_atlas_texel =
                1.f / glm::max(Vec2(sun_atlas_extent(frame.views.size(), frame.quality)), Vec2(1.f)),
            .cascade_count = cascade_count,
            .sun_atlas = sun_atlas_};
        std::memcpy(memory + offset, &gpu, sizeof(gpu));
        views_.push_back(
            write_view(frame, {.to_clip = gpu.world_to_clip, .camera = &view.camera}, rect, *buffer, offset));
        offset += view_bytes;
    }

    shadow_views_.clear();
    offset = sun_offset;
    for (const ShadowTile& tile : tiles) {
        if (tile.redraw) {
            const Mat4 to_clip = world_to_clip(tile.camera, 1.f);
            const GpuView gpu{.world_to_clip = to_clip};
            std::memcpy(memory + offset, &gpu, sizeof(gpu));
            shadow_views_.push_back(write_view(
                frame, {.to_clip = to_clip, .camera = &tile.camera, .reach = &tile.reach, .shadow = true},
                place_of(tile), *buffer, offset));
            offset += view_bytes;
        }
    }

    // What nobody shows stays as it was.
    size_t kept = 0;
    for (size_t i = 0; i < skin_jobs_.size(); ++i) {
        if (seen_[posed_[i]]) {
            skin_jobs_[kept++] = skin_jobs_[i];
        }
    }
    skin_jobs_.resize(kept);
    return {};
}

VkDeviceAddress Scene::write_cascades(const Frame& frame, uint32_t row, const rhi::Buffer& buffer,
                                      VkDeviceSize table, VkDeviceSize offset) {
    auto* memory = static_cast<std::byte*>(buffer.mapped);
    const Vec2 atlas(sun_atlas_extent(frame.views.size(), frame.quality));
    const uint32_t size = frame.quality.sun_shadow_size;
    const VkDeviceSize view_bytes = aligned(sizeof(GpuView)) +
                                    aligned(frame.instances.size() * sizeof(uint32_t)) +
                                    aligned(lods_.size() * sizeof(VkDrawIndexedIndirectCommand));
    for (uint32_t i = 0; i < cascades_.size(); ++i) {
        const Cascade& cascade = cascades_[i];
        const VkRect2D rect{
            .offset = {.x = static_cast<int32_t>(i * size), .y = static_cast<int32_t>(row * size)},
            .extent = {.width = size, .height = size}};
        const GpuCascade gpu{
            .world_to_clip = cascade.world_to_clip,
            .corner = Vec2(static_cast<float>(rect.offset.x), static_cast<float>(rect.offset.y)) / atlas,
            .size = Vec2(static_cast<float>(size)) / atlas,
            .texel = cascade.texel,
            .unused = {}};
        std::memcpy(memory + table + i * sizeof(gpu), &gpu, sizeof(gpu));
        const GpuView view{.world_to_clip = cascade.world_to_clip};
        std::memcpy(memory + offset, &view, sizeof(view));
        sun_views_.push_back(write_view(
            frame,
            {.to_clip = cascade.world_to_clip, .pixels_per_meter = 1.f / cascade.texel, .shadow = true}, rect,
            buffer, offset));
        offset += view_bytes;
    }
    return buffer.address + table;
}

Scene::ViewDraw Scene::write_view(const Frame& frame, const Eye& eye, const VkRect2D& rect,
                                  const rhi::Buffer& buffer, VkDeviceSize offset) {
    const size_t instance_count = frame.instances.size();
    auto* memory = static_cast<std::byte*>(buffer.mapped);
    const VkDeviceSize visible_at = offset + aligned(sizeof(GpuView));
    ViewDraw draw{.rect = rect,
                  .view = buffer.address + offset,
                  .visible = buffer.address + visible_at,
                  .commands = visible_at + aligned(instance_count * sizeof(uint32_t))};
    auto* visible = reinterpret_cast<uint32_t*>(memory + visible_at);
    auto* commands = reinterpret_cast<VkDrawIndexedIndirectCommand*>(memory + draw.commands);

    // Choose the detail of what this view shows and count each, then give each its part of the list: one
    // command per detail in use.
    const Frustum frustum(eye.to_clip);
    lod_of_instance_.assign(instance_count, kNotVisible);
    visible_per_lod_.assign(lods_.size(), 0);
    for (size_t i = 0; i < instance_count; ++i) {
        if (!frustum.touches(bounds_[i])) {
            continue;
        }
        if (eye.shadow && !frame.instances[i].shadow) {
            continue;
        }
        if (eye.reach != nullptr) {
            const float touching = eye.reach->radius + bounds_[i].radius;
            const Vec3 apart = bounds_[i].center - eye.reach->center;
            if (glm::dot(apart, apart) >= touching * touching) {
                continue;
            }
        }
        const Mesh& mesh = meshes_[frame.instances[i].mesh.index];
        uint32_t lod = mesh.first_lod;
        if (mesh.lod_count > 1) {
            const float scale = bounds_[i].radius / mesh.bounds.radius;
            const float per_meter =
                eye.camera != nullptr
                    ? pixels_per_meter(*eye.camera, static_cast<float>(rect.extent.height), bounds_[i])
                    : eye.pixels_per_meter;
            const float pixels = per_meter * scale;
            lod += static_cast<uint32_t>(
                choose_lod(std::span(lods_).subspan(mesh.first_lod, mesh.lod_count), pixels));
        }
        lod_of_instance_[i] = lod;
        seen_[i] = true;
        ++visible_per_lod_[lod];
    }
    uint32_t first = 0;
    for (const Mesh& mesh : meshes_) {
        for (uint32_t lod = mesh.first_lod; lod < mesh.first_lod + mesh.lod_count; ++lod) {
            const uint32_t count = visible_per_lod_[lod];
            visible_per_lod_[lod] = first; // from here on, where its next instance goes
            if (count > 0) {
                commands[draw.command_count++] = {.indexCount = lods_[lod].index_count,
                                                  .instanceCount = count,
                                                  .firstIndex = lods_[lod].first_index,
                                                  .vertexOffset = mesh.first_vertex,
                                                  .firstInstance = first};
                draw.stats.triangles += uint64_t{lods_[lod].index_count / 3} * count;
            }
            first += count;
        }
    }
    draw.stats.instances = first;
    draw.stats.draws = draw.command_count;
    for (size_t i = 0; i < instance_count; ++i) {
        if (lod_of_instance_[i] != kNotVisible) {
            visible[visible_per_lod_[lod_of_instance_[i]]++] = static_cast<uint32_t>(i);
        }
    }
    return draw;
}

std::vector<ViewStats> Scene::stats() const {
    std::vector<ViewStats> stats;
    stats.reserve(views_.size());
    for (const ViewDraw& view : views_) {
        stats.push_back(view.stats);
    }
    return stats;
}

VkClearColorValue Scene::background() const {
    return views_.size() > 1 ? VkClearColorValue{.float32 = {0.f, 0.f, 0.f, 1.f}} : sky_;
}

void Scene::draw_shadows(VkCommandBuffer commands) const {
    const VkClearAttachment nothing{.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT,
                                    .clearValue = {.depthStencil = {.depth = 0.f}}};
    for (const ViewDraw& view : shadow_views_) {
        const VkClearRect area{.rect = view.rect, .layerCount = 1};
        vkCmdClearAttachments(commands, 1, &nothing, 1, &area);
    }
    draw_views(commands, depth_only_.get(VK_SAMPLE_COUNT_1_BIT), shadow_views_);
}

void Scene::draw_sun(VkCommandBuffer commands) const {
    draw_views(commands, depth_only_.get(VK_SAMPLE_COUNT_1_BIT), sun_views_);
}

void Scene::draw_depth(VkCommandBuffer commands, VkSampleCountFlagBits samples) const {
    draw_views(commands, depth_only_.get(samples), views_);
}

std::vector<VkDeviceAddress> Scene::view_addresses() const {
    std::vector<VkDeviceAddress> addresses;
    addresses.reserve(views_.size());
    for (const ViewDraw& view : views_) {
        addresses.push_back(view.view);
    }
    return addresses;
}

void Scene::draw(VkCommandBuffer commands, VkSampleCountFlagBits samples) const {
    if (views_.size() > 1) {
        const VkClearAttachment sky{.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .clearValue = {.color = sky_}};
        for (const ViewDraw& view : views_) {
            const VkClearRect area{.rect = view.rect, .layerCount = 1};
            vkCmdClearAttachments(commands, 1, &sky, 1, &area);
        }
    }
    draw_views(commands, opaque_.get(samples), views_);
}

void Scene::draw_views(VkCommandBuffer commands, VkPipeline pipeline, std::span<const ViewDraw> views) const {
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    device_.bind_globals(commands);
    vkCmdBindIndexBuffer(commands, device_.get(indices_).buffer, 0, VK_INDEX_TYPE_UINT32);
    for (const ViewDraw& view : views) {
        if (view.command_count == 0) {
            continue;
        }
        rhi::set_view_rect(commands, view.rect);
        const Constants constants{.view = view.view,
                                  .vertices = device_.get(vertices_).address,
                                  .instances = instances_,
                                  .visible = view.visible,
                                  .materials = device_.get(materials_).address};
        vkCmdPushConstants(commands, device_.pipeline_layout(), VK_SHADER_STAGE_ALL, 0, sizeof(constants),
                           &constants);
        vkCmdDrawIndexedIndirect(commands, frame_buffer_, view.commands, view.command_count,
                                 sizeof(VkDrawIndexedIndirectCommand));
    }
}

} // namespace nr::render
