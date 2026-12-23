#pragma once

// Internal to engine/render: what the passes share to send a frame's data to the GPU.

#include "render/frame.h"
#include "rhi/device.h"
#include "rhi/frames.h"

#include <array>
#include <string>
#include <string_view>

namespace nr::render {

// One buffer per frame in flight, written by the CPU and read by address or as draw commands. It grows
// to the largest frame seen.
class FrameMemory {
public:
    FrameMemory(rhi::Device& device, std::string_view name)
        : device_(device)
        , name_(name) {}

    // The copy that belongs to `slot` (Frames::slot), with room for `bytes`; what was in it is lost.
    Result<rhi::Buffer> reserve(uint32_t slot, VkDeviceSize bytes);

private:
    rhi::Device& device_;
    std::string name_;
    std::array<rhi::BufferHandle, rhi::kFramesInFlight> buffers_;
};

constexpr VkDeviceSize kFrameDataAlignment = 16;

constexpr VkDeviceSize aligned(VkDeviceSize size) {
    return (size + kFrameDataAlignment - 1) & ~(kFrameDataAlignment - 1);
}

// A view's rectangle on a target of this size.
VkRect2D pixels(const Rect& rect, VkExtent2D extent);

inline float aspect_of(const VkRect2D& rect) {
    return static_cast<float>(rect.extent.width) / static_cast<float>(rect.extent.height);
}

} // namespace nr::render
