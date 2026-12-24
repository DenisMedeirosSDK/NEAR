#pragma once

// Internal to engine/render: the pass that turns light into the colors of a screen.

#include "rhi/device.h"

#include <memory>

namespace nr::render {

class Tonemap {
public:
    static Result<std::unique_ptr<Tonemap>> create(rhi::Device& device, VkFormat color);

    Tonemap(const Tonemap&) = delete;
    Tonemap& operator=(const Tonemap&) = delete;
    ~Tonemap();

    // `light` is the index of the image in the array of textures.
    void draw(VkCommandBuffer commands, VkExtent2D extent, uint32_t light, float exposure) const;

private:
    explicit Tonemap(rhi::Device& device)
        : device_(device) {}

    rhi::Device& device_;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
};

} // namespace nr::render
