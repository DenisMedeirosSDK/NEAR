#pragma once

// What passes need around their draws: barriers written as "from this use to that one", and the viewport that
// gives the engine's clip space (Y up) in Vulkan.

#include "rhi/vulkan.h"

#include <cstdint>
#include <span>

namespace nr::rhi {

// One way of using an image: which stage touches it, how, and in which layout.
struct ImageUse {
    VkPipelineStageFlags2 stage = VK_PIPELINE_STAGE_2_NONE;
    VkAccessFlags2 access = VK_ACCESS_2_NONE;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
};

namespace use {

// Contents are discarded.
constexpr ImageUse kNothing{};
constexpr ImageUse kColorTarget{.stage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                .access = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT |
                                          VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT,
                                .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
constexpr ImageUse kDepthTarget{
    .stage = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
    .access = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
    .layout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL};
constexpr ImageUse kCopySource{.stage = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                               .access = VK_ACCESS_2_TRANSFER_READ_BIT,
                               .layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL};
constexpr ImageUse kCopyTarget{.stage = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                               .access = VK_ACCESS_2_TRANSFER_WRITE_BIT,
                               .layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL};
constexpr ImageUse kSampled{.stage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                            .access = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                            .layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
constexpr ImageUse kSampledByVertices{.stage = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT,
                                      .access = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                                      .layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
// The semaphore given to vkQueuePresentKHR makes the writes visible, so no access is needed.
constexpr ImageUse kPresent{
    .stage = VK_PIPELINE_STAGE_2_NONE, .access = VK_ACCESS_2_NONE, .layout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR};
// First use of a swapchain image: starts after the stage in which the submission waits for it.
constexpr ImageUse kAcquired{.stage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT};

} // namespace use

struct MipRange {
    uint32_t first = 0;
    uint32_t count = VK_REMAINING_MIP_LEVELS;
};

VkImageMemoryBarrier2 image_barrier(VkImage image, const ImageUse& from, const ImageUse& to,
                                    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT,
                                    MipRange mips = {});

// Several at once cost the GPU one wait instead of one each.
void barriers(VkCommandBuffer commands, std::span<const VkImageMemoryBarrier2> images);

void barrier(VkCommandBuffer commands, VkImage image, const ImageUse& from, const ImageUse& to,
             VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT, MipRange mips = {});

// Buffer writes of one stage made visible to another.
void barrier(VkCommandBuffer commands, VkPipelineStageFlags2 from_stage, VkAccessFlags2 from_access,
             VkPipelineStageFlags2 to_stage, VkAccessFlags2 to_access);

// Viewport and scissor on a rectangle of the target, in pixels from its top left. The viewport has negative
// height, which turns Vulkan's clip space (Y down) into the engine's; no shader flips Y.
void set_view_rect(VkCommandBuffer commands, const VkRect2D& rect);

} // namespace nr::rhi
