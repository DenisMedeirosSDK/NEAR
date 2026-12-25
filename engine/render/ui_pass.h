#pragma once

// Internal to engine/render: draws layers of flat triangles (render/ui.h) over the frame.

#include "render/frame_data.h"
#include "render/ui.h"

#include <memory>
#include <span>
#include <vector>

namespace nr::render {

class UiPass {
public:
    static Result<std::unique_ptr<UiPass>> create(rhi::Device& device, VkFormat color);

    UiPass(const UiPass&) = delete;
    UiPass& operator=(const UiPass&) = delete;
    ~UiPass();

    // Its own when created, and another one when it is reloaded. On failure the old one stays.
    Result<void> set_shader(std::span<const uint32_t> code);

    // Copies the layers to where the GPU reads them; the last one is on top.
    Result<void> prepare(std::span<const UiLayer* const> layers, uint32_t slot, VkExtent2D extent);
    void draw(VkCommandBuffer commands, VkExtent2D extent) const;

    bool empty() const { return draws_.empty(); }

private:
    struct Draw {
        VkRect2D clip{};
        uint32_t first_index = 0;
        uint32_t index_count = 0;
        uint32_t texture = 0;
    };

    explicit UiPass(rhi::Device& device)
        : device_(device)
        , memory_(device, "ui_frame_data") {}

    rhi::Device& device_;
    FrameMemory memory_;
    VkFormat color_ = VK_FORMAT_UNDEFINED;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
    std::vector<Draw> draws_;
    VkDeviceAddress vertices_ = 0;
    VkDeviceAddress indices_ = 0;
};

} // namespace nr::render
