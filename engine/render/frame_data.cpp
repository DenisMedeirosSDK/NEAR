#include "render/frame_data.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace nr::render {

namespace {

constexpr VkDeviceSize kFirstBytes = VkDeviceSize{1} << 20;

} // namespace

Result<rhi::Buffer> FrameMemory::reserve(uint32_t slot, VkDeviceSize bytes) {
    rhi::BufferHandle& buffer = buffers_[slot];
    if (buffer.valid() && device_.get(buffer).size >= bytes) {
        return device_.get(buffer);
    }
    const Result<rhi::BufferHandle> larger = device_.create_buffer(
        {.name = name_,
         .size = std::max(kFirstBytes, std::bit_ceil(bytes)),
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
    return device_.get(buffer);
}

VkRect2D pixels(const Rect& rect, VkExtent2D extent) {
    // Each edge is rounded by itself, so neighbors agree on where it is. Inside the picture, each gives up
    // one pixel for the line between them.
    const auto edge = [](float fraction, uint32_t size, int32_t inwards) {
        const auto whole = static_cast<int32_t>(size);
        const auto at = static_cast<int32_t>(std::lround(fraction * static_cast<float>(size)));
        return at <= 0 ? 0 : at >= whole ? whole : at + inwards;
    };
    const int32_t left = edge(rect.x, extent.width, 1);
    const int32_t top = edge(rect.y, extent.height, 1);
    const int32_t right = edge(rect.x + rect.width, extent.width, -1);
    const int32_t bottom = edge(rect.y + rect.height, extent.height, -1);
    return {.offset = {.x = left, .y = top},
            .extent = {.width = static_cast<uint32_t>(std::max(0, right - left)),
                       .height = static_cast<uint32_t>(std::max(0, bottom - top))}};
}

} // namespace nr::render
