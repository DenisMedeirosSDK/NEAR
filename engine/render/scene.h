#pragma once

// Internal to engine/render: what is loaded on the GPU, and how a Frame is drawn with it.

#include "assets/mesh.h"
#include "assets/picture.h"
#include "assets/texture.h"
#include "render/frame.h"
#include "render/frame_data.h"
#include "rhi/device.h"

#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace nr::render {

class Scene {
public:
    // `color` and `depth` are the formats of the targets.
    static Result<std::unique_ptr<Scene>> create(rhi::Device& device, VkFormat color, VkFormat depth);

    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;
    ~Scene();

    Result<MeshId> add_mesh(std::string_view name, const assets::MeshData& mesh);
    Result<TextureId> add_texture(std::string_view name, const assets::Picture& picture);
    Result<TextureId> add_texture(std::string_view name, const assets::Texture& texture);
    Result<MaterialId> add_material(const Material& material);

    // Writes the frame's data to the copy that belongs to `slot` (Frames::slot), and decides what each view
    // draws.
    Result<void> prepare(const Frame& frame, uint32_t slot, VkExtent2D extent);

    // Inside vkCmdBeginRendering: every view, each on its own rectangle.
    // What the target must be cleared to: with several views, the black line between them.
    VkClearColorValue background() const;
    void draw(VkCommandBuffer commands) const;

private:
    struct Mesh {
        uint32_t first_index = 0;
        uint32_t index_count = 0;
        int32_t first_vertex = 0;
        assets::Sphere bounds;
    };

    struct ViewDraw {
        VkRect2D rect{};
        VkDeviceAddress view = 0;
        VkDeviceAddress visible = 0;
        VkDeviceSize commands = 0; // offset in the frame's buffer
        uint32_t command_count = 0;
    };

    explicit Scene(rhi::Device& device)
        : device_(device)
        , memory_(device, "scene_frame_data") {}

    rhi::Device& device_;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
    rhi::BufferHandle vertices_;
    rhi::BufferHandle indices_;
    rhi::BufferHandle materials_;
    uint32_t vertex_count_ = 0;
    uint32_t index_count_ = 0;
    uint32_t material_count_ = 0;
    std::vector<Mesh> meshes_;

    // Instances, and per view its constants, visible list and commands.
    FrameMemory memory_;
    // What prepare() left for draw().
    std::vector<ViewDraw> views_;
    VkBuffer frame_buffer_ = VK_NULL_HANDLE;
    VkDeviceAddress instances_ = 0;
    // Reused between frames.
    std::vector<assets::Sphere> bounds_;
    std::vector<uint32_t> visible_per_mesh_;
};

} // namespace nr::render
