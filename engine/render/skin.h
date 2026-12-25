#pragma once

// Internal to engine/render: the pass that moves the vertices of meshes with a skin (shaders/skin.slang).

#include "assets/mesh.h"
#include "rhi/device.h"

#include <cstdint>
#include <memory>
#include <span>

namespace nr::render {

// One mesh in one pose. The addresses are of its first vertex.
struct SkinJob {
    VkDeviceAddress source = 0;
    VkDeviceAddress skins = 0;
    VkDeviceAddress joints = 0; // three rows for each
    VkDeviceAddress moved = 0;
    assets::Cube source_cube;
    assets::Cube moved_cube;
    uint32_t vertex_count = 0;
};

class SkinPass {
public:
    static Result<std::unique_ptr<SkinPass>> create(rhi::Device& device);

    SkinPass(const SkinPass&) = delete;
    SkinPass& operator=(const SkinPass&) = delete;
    ~SkinPass();

    Result<void> set_shader(std::span<const uint32_t> code);

    // Between passes. Waits for the frame before, which may still be drawing the vertices of these places,
    // and makes the next draws wait for the new ones.
    void run(VkCommandBuffer commands, std::span<const SkinJob> jobs) const;

private:
    explicit SkinPass(rhi::Device& device)
        : device_(device) {}

    rhi::Device& device_;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
};

} // namespace nr::render
