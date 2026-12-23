#pragma once

// Internal to engine/render: draws Frame::lines in every view, over the opaque scene.

#include "render/frame.h"
#include "render/frame_data.h"

#include <memory>
#include <vector>

namespace nr::render {

class Lines {
public:
    static Result<std::unique_ptr<Lines>> create(rhi::Device& device, VkFormat color, VkFormat depth);

    Lines(const Lines&) = delete;
    Lines& operator=(const Lines&) = delete;
    ~Lines();

    Result<void> prepare(const Frame& frame, uint32_t slot, VkExtent2D extent);
    void draw(VkCommandBuffer commands) const;

    bool empty() const { return vertex_count_ == 0; }

private:
    struct ViewDraw {
        VkRect2D rect{};
        Mat4 world_to_clip{1.f};
    };

    explicit Lines(rhi::Device& device)
        : device_(device)
        , memory_(device, "lines_frame_data") {}

    rhi::Device& device_;
    FrameMemory memory_;
    VkPipeline visible_ = VK_NULL_HANDLE;
    VkPipeline hidden_ = VK_NULL_HANDLE;
    std::vector<ViewDraw> views_;
    VkDeviceAddress vertices_ = 0;
    uint32_t vertex_count_ = 0;
};

} // namespace nr::render
