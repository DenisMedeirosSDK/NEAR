#include "render/scene.h"

#include "core/assert.h"
#include "render/shaders.h"
#include "rhi/commands.h"
#include "rhi/pipeline.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

namespace nr::render {

namespace {

// Mirrors of the structures in shaders/scene.slang.
struct GpuInstance {
    Mat4 to_world;
    Vec4 tint;
    uint32_t material;
    std::array<uint32_t, 3> unused;
};

static_assert(sizeof(GpuInstance) == 96);

struct GpuMaterial {
    Vec4 base_color;
    uint32_t base_texture;
    std::array<uint32_t, 3> unused;
};

static_assert(sizeof(GpuMaterial) == 32);

struct GpuView {
    Mat4 world_to_clip;
    Vec4 to_sun;
    Vec4 sun_color;
    Vec4 ambient;
};

static_assert(sizeof(GpuView) == 112);

struct Constants {
    VkDeviceAddress view;
    VkDeviceAddress vertices;
    VkDeviceAddress instances;
    VkDeviceAddress visible;
    VkDeviceAddress materials;
};

static_assert(sizeof(Constants) <= rhi::kPushConstantBytes);

// Fixed until the asset pipeline (phase 4) knows what a level needs. Running out is a visible error.
constexpr uint32_t kMaxVertices = 1'000'000;
constexpr uint32_t kMaxIndices = 4'000'000;
constexpr uint32_t kMaxMaterials = 4096;
constexpr VkDeviceSize kFirstFrameBytes = VkDeviceSize{1} << 20;
constexpr VkDeviceSize kAlignment = 16;

constexpr VkDeviceSize aligned(VkDeviceSize size) {
    return (size + kAlignment - 1) & ~(kAlignment - 1);
}

VkRect2D pixels(const Rect& rect, VkExtent2D extent) {
    // Each edge is rounded by itself, so neighbors share it and no pixel is left between them.
    const auto edge = [](float fraction, uint32_t size) {
        return std::clamp(static_cast<int32_t>(std::lround(fraction * static_cast<float>(size))), 0,
                          static_cast<int32_t>(size));
    };
    const int32_t left = edge(rect.x, extent.width);
    const int32_t top = edge(rect.y, extent.height);
    const int32_t right = edge(rect.x + rect.width, extent.width);
    const int32_t bottom = edge(rect.y + rect.height, extent.height);
    return {.offset = {.x = left, .y = top},
            .extent = {.width = static_cast<uint32_t>(std::max(0, right - left)),
                       .height = static_cast<uint32_t>(std::max(0, bottom - top))}};
}

} // namespace

Result<std::unique_ptr<Scene>> Scene::create(rhi::Device& device, VkFormat color, VkFormat depth) {
    std::unique_ptr<Scene> scene(new Scene(device));
    const Result<VkPipeline> pipeline =
        device.create_pipeline({.name = "scene", .code = shaders::scene(), .color = color, .depth = depth});
    if (!pipeline) {
        return std::unexpected(pipeline.error());
    }
    scene->pipeline_ = *pipeline;

    struct Wanted {
        rhi::BufferHandle& handle;
        rhi::BufferDesc desc;
    };

    constexpr VkBufferUsageFlags kByAddress = VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    for (const Wanted& wanted :
         {Wanted{
              scene->vertices_,
              {.name = "vertices",
               .size = VkDeviceSize{kMaxVertices} * sizeof(assets::Vertex),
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

    // Texture 0 and material 0: plain white.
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

Scene::~Scene() {
    if (pipeline_ != VK_NULL_HANDLE) {
        device_.destroy(pipeline_);
    }
}

Result<MeshId> Scene::add_mesh(std::string_view name, const assets::MeshData& mesh) {
    if (mesh.vertices.empty() || mesh.indices.empty() || mesh.indices.size() % 3 != 0) {
        return fail("the mesh '{}' has {} vertices and {} indices; it needs whole triangles", name,
                    mesh.vertices.size(), mesh.indices.size());
    }
    if (const uint32_t last = *std::ranges::max_element(mesh.indices); last >= mesh.vertices.size()) {
        return fail("the mesh '{}' uses vertex {} of {}", name, last, mesh.vertices.size());
    }
    if (mesh.vertices.size() > kMaxVertices - vertex_count_ ||
        mesh.indices.size() > kMaxIndices - index_count_) {
        return fail(
            "no room for the mesh '{}' ({} vertices, {} indices): {} of {} vertices and {} of {} indices "
            "are taken (engine/render/scene.cpp)",
            name, mesh.vertices.size(), mesh.indices.size(), vertex_count_, kMaxVertices, index_count_,
            kMaxIndices);
    }
    if (Result<void> sent = device_.upload(vertices_, VkDeviceSize{vertex_count_} * sizeof(assets::Vertex),
                                           std::as_bytes(std::span(mesh.vertices)));
        !sent) {
        return std::unexpected(std::move(sent).error());
    }
    if (Result<void> sent = device_.upload(indices_, VkDeviceSize{index_count_} * sizeof(uint32_t),
                                           std::as_bytes(std::span(mesh.indices)));
        !sent) {
        return std::unexpected(std::move(sent).error());
    }
    meshes_.push_back({.first_index = index_count_,
                       .index_count = static_cast<uint32_t>(mesh.indices.size()),
                       .first_vertex = static_cast<int32_t>(vertex_count_),
                       .bounds = assets::bounding_sphere(mesh)});
    vertex_count_ += static_cast<uint32_t>(mesh.vertices.size());
    index_count_ += static_cast<uint32_t>(mesh.indices.size());
    return MeshId{static_cast<uint32_t>(meshes_.size() - 1)};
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
    const Result<uint32_t> index = device_.bind_texture(*image);
    if (!index) {
        return std::unexpected(index.error());
    }
    return TextureId{*index};
}

Result<MaterialId> Scene::add_material(const Material& material) {
    if (material_count_ == kMaxMaterials) {
        return fail("the engine holds {} materials and all are taken", kMaxMaterials);
    }
    const GpuMaterial gpu{
        .base_color = material.base_color, .base_texture = material.base_texture.index, .unused = {}};
    if (Result<void> sent = device_.upload(materials_, VkDeviceSize{material_count_} * sizeof(GpuMaterial),
                                           std::as_bytes(std::span(&gpu, 1)));
        !sent) {
        return std::unexpected(std::move(sent).error());
    }
    return MaterialId{material_count_++};
}

Result<void> Scene::reserve(uint32_t slot, VkDeviceSize bytes) {
    rhi::BufferHandle& buffer = frames_[slot];
    if (buffer.valid() && device_.get(buffer).size >= bytes) {
        return {};
    }
    const Result<rhi::BufferHandle> larger = device_.create_buffer(
        {.name = "frame_data",
         .size = std::max(kFirstFrameBytes, std::bit_ceil(bytes)),
         .usage = VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                  VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
         .memory = rhi::Memory::Upload});
    if (!larger) {
        return std::unexpected(larger.error());
    }
    if (buffer.valid()) {
        device_.destroy(buffer);
    }
    buffer = *larger;
    return {};
}

Result<void> Scene::prepare(const Frame& frame, uint32_t slot, VkExtent2D extent) {
    const size_t instance_count = frame.instances.size();
    const VkDeviceSize instance_bytes = aligned(instance_count * sizeof(GpuInstance));
    const VkDeviceSize visible_bytes = aligned(instance_count * sizeof(uint32_t));
    const VkDeviceSize command_bytes = aligned(meshes_.size() * sizeof(VkDrawIndexedIndirectCommand));
    const VkDeviceSize view_bytes = aligned(sizeof(GpuView)) + visible_bytes + command_bytes;
    if (Result<void> ready = reserve(slot, instance_bytes + view_bytes * frame.views.size()); !ready) {
        return ready;
    }
    const rhi::Buffer& buffer = device_.get(frames_[slot]);
    auto* memory = static_cast<std::byte*>(buffer.mapped);
    frame_buffer_ = buffer.buffer;
    instances_ = buffer.address;

    // The memory may be slow to read back, so it is only written, in order.
    bounds_.clear();
    auto* instances = reinterpret_cast<GpuInstance*>(memory);
    for (size_t i = 0; i < instance_count; ++i) {
        const Instance& instance = frame.instances[i];
        NR_ASSERT(instance.mesh.index < meshes_.size(), "instance {} uses mesh {} of {}", i,
                  instance.mesh.index, meshes_.size());
        NR_ASSERT(instance.material.index < material_count_, "instance {} uses material {} of {}", i,
                  instance.material.index, material_count_);
        instances[i] = {.to_world = instance.transform,
                        .tint = instance.tint,
                        .material = instance.material.index,
                        .unused = {}};
        bounds_.push_back(transformed(meshes_[instance.mesh.index].bounds, instance.transform));
    }

    views_.clear();
    VkDeviceSize offset = instance_bytes;
    for (const View& view : frame.views) {
        const VkRect2D rect = pixels(view.rect, extent);
        if (rect.extent.width == 0 || rect.extent.height == 0) {
            continue;
        }
        const float aspect = static_cast<float>(rect.extent.width) / static_cast<float>(rect.extent.height);
        const GpuView gpu{.world_to_clip = world_to_clip(view.camera, aspect),
                          .to_sun = Vec4(-glm::normalize(frame.sun.direction), 0.f),
                          .sun_color = Vec4(frame.sun.color, 0.f),
                          .ambient = Vec4(frame.sun.ambient, 0.f)};
        std::memcpy(memory + offset, &gpu, sizeof(gpu));
        ViewDraw draw{.rect = rect,
                      .view = buffer.address + offset,
                      .visible = buffer.address + offset + aligned(sizeof(GpuView)),
                      .commands = offset + aligned(sizeof(GpuView)) + visible_bytes};
        auto* visible = reinterpret_cast<uint32_t*>(memory + offset + aligned(sizeof(GpuView)));
        auto* commands = reinterpret_cast<VkDrawIndexedIndirectCommand*>(memory + draw.commands);
        offset += view_bytes;

        // Count what each mesh shows, then give each its part of the list: one command per mesh in use.
        const Frustum frustum(gpu.world_to_clip);
        visible_per_mesh_.assign(meshes_.size(), 0);
        for (size_t i = 0; i < instance_count; ++i) {
            visible_per_mesh_[frame.instances[i].mesh.index] += frustum.touches(bounds_[i]) ? 1 : 0;
        }
        uint32_t first = 0;
        for (size_t m = 0; m < meshes_.size(); ++m) {
            const uint32_t count = visible_per_mesh_[m];
            visible_per_mesh_[m] = first; // from here on, where the mesh's next instance goes
            if (count > 0) {
                commands[draw.command_count++] = {.indexCount = meshes_[m].index_count,
                                                  .instanceCount = count,
                                                  .firstIndex = meshes_[m].first_index,
                                                  .vertexOffset = meshes_[m].first_vertex,
                                                  .firstInstance = first};
            }
            first += count;
        }
        for (size_t i = 0; i < instance_count; ++i) {
            if (frustum.touches(bounds_[i])) {
                visible[visible_per_mesh_[frame.instances[i].mesh.index]++] = static_cast<uint32_t>(i);
            }
        }
        views_.push_back(draw);
    }
    return {};
}

void Scene::draw(VkCommandBuffer commands) const {
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    device_.bind_globals(commands);
    vkCmdBindIndexBuffer(commands, device_.get(indices_).buffer, 0, VK_INDEX_TYPE_UINT32);
    for (const ViewDraw& view : views_) {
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
