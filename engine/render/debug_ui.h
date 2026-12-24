#pragma once

// Internal to engine/render: Dear ImGui's state and how its triangles are drawn. The rest of the engine calls
// Renderer::begin_ui and then ImGui directly.

#include "platform/platform.h"
#include "render/frame_data.h"
#include "render/scene.h"

#include <memory>
#include <vector>

struct ImGuiContext;

namespace nr::render {

class DebugUi {
public:
    static Result<std::unique_ptr<DebugUi>> create(rhi::Device& device, Scene& scene, VkFormat color,
                                                   VkFormat depth);

    DebugUi(const DebugUi&) = delete;
    DebugUi& operator=(const DebugUi&) = delete;
    ~DebugUi();

    void begin(const platform::Mouse& mouse, platform::Extent size, float seconds);

    // Closes what begin() opened. Nothing is drawn when it was not called for this frame.
    Result<void> prepare(uint32_t slot, VkExtent2D extent);
    void draw(VkCommandBuffer commands, VkExtent2D extent) const;

    bool empty() const { return draws_.empty(); }

private:
    struct Draw {
        VkRect2D clip{};
        uint32_t first_index = 0;
        uint32_t index_count = 0;
        uint32_t texture = 0;
    };

    explicit DebugUi(rhi::Device& device)
        : device_(device)
        , memory_(device, "ui_frame_data") {}

    rhi::Device& device_;
    FrameMemory memory_;
    ImGuiContext* context_ = nullptr;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
    bool open_ = false;
    std::vector<Draw> draws_;
    VkDeviceAddress vertices_ = 0;
    VkDeviceAddress indices_ = 0;
};

} // namespace nr::render
