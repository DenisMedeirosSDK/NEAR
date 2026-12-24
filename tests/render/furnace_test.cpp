#include "core/math.h"
#include "rhi/commands.h"
#include "rhi/frames.h"
#include "rhi/pipeline.h"
#include "support/gpu.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <ostream>
#include <span>
#include <vector>

namespace nr::render::shaders {
std::span<const uint32_t> furnace(); // tests/render/furnace.slang
}

using namespace nr;
using namespace nr::rhi;

TEST_CASE("render: no material returns more light than it gets") {
    const std::unique_ptr<Device> device = gpu::device_or_skip();
    if (!device) {
        return;
    }
    constexpr VkExtent2D kSize{.width = 32, .height = 16};
    constexpr VkFormat kFormat = VK_FORMAT_R32G32B32A32_SFLOAT;
    Result<std::unique_ptr<Frames>> frames = Frames::create(*device);
    const Result<VkPipeline> pipeline = device->create_pipeline(
        {.name = "furnace", .code = render::shaders::furnace(), .color = kFormat, .cull = VK_CULL_MODE_NONE});
    const Result<ImageHandle> image = device->create_image(
        {.name = "furnace",
         .extent = kSize,
         .format = kFormat,
         .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT});
    const Result<BufferHandle> readback =
        device->create_buffer({.name = "furnace_readback",
                               .size = VkDeviceSize{kSize.width} * kSize.height * sizeof(Vec4),
                               .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                               .memory = Memory::Readback});
    REQUIRE(frames);
    REQUIRE(pipeline);
    REQUIRE(image);
    REQUIRE(readback);

    VkCommandBuffer commands = (*frames)->begin();
    const Image& target = device->get(*image);
    barrier(commands, target.image, use::kNothing, use::kColorTarget);
    const VkRenderingAttachmentInfo color{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                                          .imageView = target.view,
                                          .imageLayout = use::kColorTarget.layout,
                                          .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                                          .storeOp = VK_ATTACHMENT_STORE_OP_STORE};
    const VkRenderingInfo rendering{.sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                                    .renderArea = {.extent = kSize},
                                    .layerCount = 1,
                                    .colorAttachmentCount = 1,
                                    .pColorAttachments = &color};
    vkCmdBeginRendering(commands, &rendering);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, *pipeline);
    set_view_rect(commands, {.extent = kSize});
    vkCmdDraw(commands, 3, 1, 0, 0);
    vkCmdEndRendering(commands);
    barrier(commands, target.image, use::kColorTarget, use::kCopySource);
    const VkBufferImageCopy region{
        .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
        .imageExtent = {.width = kSize.width, .height = kSize.height, .depth = 1}};
    vkCmdCopyImageToBuffer(commands, target.image, use::kCopySource.layout, device->get(*readback).buffer, 1,
                           &region);
    barrier(commands, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT);
    device->wait((*frames)->end());

    std::vector<Vec4> returned(size_t{kSize.width} * kSize.height);
    std::memcpy(returned.data(), device->get(*readback).mapped, returned.size() * sizeof(Vec4));
    float brightest = 0.f;
    float darkest_smooth_metal = 1.f;
    float darkest_plastic = 1.f;
    float approximation = 0.f;
    for (size_t i = 0; i < returned.size(); ++i) {
        const Vec4& pixel = returned[i];
        brightest = std::max({brightest, pixel.x, pixel.y});
        // From the side a rough surface loses the light that would bounce twice in it; from above it must
        // not.
        if (i / kSize.width < kSize.height / 2) { // the top row looks from above
            darkest_plastic = std::min(darkest_plastic, pixel.x);
        }
        if (i % kSize.width < 4) {
            darkest_smooth_metal = std::min(darkest_smooth_metal, pixel.y);
        }
        approximation = std::max(approximation, std::abs(pixel.z - pixel.w));
    }
    CAPTURE(darkest_plastic);
    CAPTURE(darkest_smooth_metal);
    CAPTURE(approximation);
    CHECK(brightest <= 1.005f); // the sum is an estimate
    CHECK(darkest_smooth_metal > 0.9f);
    CHECK(darkest_plastic > 0.8f);
    CHECK(approximation < 0.1f); // the sky mirrors as much as the sun would from everywhere
    device->destroy(*pipeline);
    CHECK(device->validation_errors() == 0);
}
