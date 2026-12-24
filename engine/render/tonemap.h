#pragma once

// Internal to engine/render: the pass that turns light into the colors of a screen.

#include "rhi/device.h"

#include <memory>
#include <span>

namespace nr::render {

class Tonemap {
public:
    static Result<std::unique_ptr<Tonemap>> create(rhi::Device& device, VkFormat color);

    Tonemap(const Tonemap&) = delete;
    Tonemap& operator=(const Tonemap&) = delete;
    ~Tonemap();

    // Its own when created, and another one when it is reloaded. On failure the old one stays.
    Result<void> set_shader(std::span<const uint32_t> code);

    // `light` is the index of the image in the array of textures. Its samples become one pixel here.
    void draw(VkCommandBuffer commands, VkExtent2D extent, uint32_t light, VkSampleCountFlagBits samples,
              float exposure) const;

private:
    explicit Tonemap(rhi::Device& device)
        : device_(device) {}

    rhi::Device& device_;
    VkFormat color_ = VK_FORMAT_UNDEFINED;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
};

} // namespace nr::render
