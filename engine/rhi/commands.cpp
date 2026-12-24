#include "rhi/commands.h"

namespace nr::rhi {

VkImageMemoryBarrier2 image_barrier(VkImage image, const ImageUse& from, const ImageUse& to,
                                    VkImageAspectFlags aspect, MipRange mips) {
    return {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
            .srcStageMask = from.stage,
            .srcAccessMask = from.access,
            .dstStageMask = to.stage,
            .dstAccessMask = to.access,
            .oldLayout = from.layout,
            .newLayout = to.layout,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image,
            .subresourceRange = {.aspectMask = aspect,
                                 .baseMipLevel = mips.first,
                                 .levelCount = mips.count,
                                 .layerCount = VK_REMAINING_ARRAY_LAYERS}};
}

void barriers(VkCommandBuffer commands, std::span<const VkImageMemoryBarrier2> images) {
    if (images.empty()) {
        return;
    }
    const VkDependencyInfo dependency{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                                      .imageMemoryBarrierCount = static_cast<uint32_t>(images.size()),
                                      .pImageMemoryBarriers = images.data()};
    vkCmdPipelineBarrier2(commands, &dependency);
}

void barrier(VkCommandBuffer commands, VkImage image, const ImageUse& from, const ImageUse& to,
             VkImageAspectFlags aspect, MipRange mips) {
    const VkImageMemoryBarrier2 one = image_barrier(image, from, to, aspect, mips);
    barriers(commands, {&one, 1});
}

void barrier(VkCommandBuffer commands, VkPipelineStageFlags2 from_stage, VkAccessFlags2 from_access,
             VkPipelineStageFlags2 to_stage, VkAccessFlags2 to_access) {
    const VkMemoryBarrier2 info{.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                                .srcStageMask = from_stage,
                                .srcAccessMask = from_access,
                                .dstStageMask = to_stage,
                                .dstAccessMask = to_access};
    const VkDependencyInfo dependency{
        .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &info};
    vkCmdPipelineBarrier2(commands, &dependency);
}

void set_view_rect(VkCommandBuffer commands, const VkRect2D& rect) {
    const auto height = static_cast<float>(rect.extent.height);
    const VkViewport viewport{.x = static_cast<float>(rect.offset.x),
                              .y = static_cast<float>(rect.offset.y) + height,
                              .width = static_cast<float>(rect.extent.width),
                              .height = -height,
                              .minDepth = 0.f,
                              .maxDepth = 1.f};
    vkCmdSetViewport(commands, 0, 1, &viewport);
    vkCmdSetScissor(commands, 0, 1, &rect);
}

} // namespace nr::rhi
