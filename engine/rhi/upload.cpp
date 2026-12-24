// The part of Device that sends data to the GPU while loading.

#include "core/assert.h"
#include "rhi/commands.h"
#include "rhi/device.h"

#include <algorithm>
#include <cstring>

namespace nr::rhi {

template <class Record>
Result<void> Device::run_now(Record&& record) {
    const VkCommandPoolCreateInfo pool_info{.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                            .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
                                            .queueFamilyIndex = queue_family_};
    VkCommandPool pool = VK_NULL_HANDLE;
    if (const VkResult result = vkCreateCommandPool(device_, &pool_info, nullptr, &pool);
        result != VK_SUCCESS) {
        return fail("cannot create a command pool to load data: {}", to_string(result));
    }
    set_name(pool, "upload_pool");
    const VkCommandBufferAllocateInfo allocate{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                               .commandPool = pool,
                                               .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
                                               .commandBufferCount = 1};
    VkCommandBuffer commands = VK_NULL_HANDLE;
    require(vkAllocateCommandBuffers(device_, &allocate, &commands), "vkAllocateCommandBuffers");
    const VkCommandBufferBeginInfo begin{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                         .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    require(vkBeginCommandBuffer(commands, &begin), "vkBeginCommandBuffer");
    record(commands);
    require(vkEndCommandBuffer(commands), "vkEndCommandBuffer");
    wait(submit(commands));
    vkDestroyCommandPool(device_, pool, nullptr);
    return {};
}

Result<BufferHandle> Device::staging(std::span<const std::byte> bytes) {
    Result<BufferHandle> buffer = create_buffer({.name = "staging",
                                                 .size = bytes.size(),
                                                 .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                                 .memory = Memory::Upload});
    if (buffer) {
        std::memcpy(get(*buffer).mapped, bytes.data(), bytes.size());
    }
    return buffer;
}

Result<void> Device::upload(BufferHandle buffer, VkDeviceSize offset, std::span<const std::byte> bytes) {
    if (bytes.empty()) {
        return {};
    }
    const Buffer target = get(buffer);
    NR_ASSERT(offset + bytes.size() <= target.size, "{} bytes at {} do not fit in a buffer of {}",
              bytes.size(), offset, target.size);
    const Result<BufferHandle> source = staging(bytes);
    if (!source) {
        return std::unexpected(source.error());
    }
    Result<void> done = run_now([&](VkCommandBuffer commands) {
        const VkBufferCopy region{.dstOffset = offset, .size = bytes.size()};
        vkCmdCopyBuffer(commands, get(*source).buffer, target.buffer, 1, &region);
        // Read from anywhere in the next submission.
        barrier(commands, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT);
    });
    destroy(*source);
    return done;
}

Result<void> Device::upload(ImageHandle image, std::span<const std::byte> texels) {
    const Image target = get(image);
    const Result<BufferHandle> source = staging(texels);
    if (!source) {
        return std::unexpected(source.error());
    }
    Result<void> done = run_now([&](VkCommandBuffer commands) {
        barrier(commands, target.image, use::kNothing, use::kCopyTarget);
        const VkBufferImageCopy region{
            .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
            .imageExtent = {.width = target.extent.width, .height = target.extent.height, .depth = 1}};
        vkCmdCopyBufferToImage(commands, get(*source).buffer, target.image, use::kCopyTarget.layout, 1,
                               &region);
        const auto corner = [&](uint32_t mip) {
            return VkOffset3D{.x = static_cast<int32_t>(std::max(1u, target.extent.width >> mip)),
                              .y = static_cast<int32_t>(std::max(1u, target.extent.height >> mip)),
                              .z = 1};
        };
        for (uint32_t mip = 1; mip < target.mips; ++mip) {
            barrier(commands, target.image, use::kCopyTarget, use::kCopySource, VK_IMAGE_ASPECT_COLOR_BIT,
                    {.first = mip - 1, .count = 1});
            const VkImageBlit blit{
                .srcSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                                   .mipLevel = mip - 1,
                                   .layerCount = 1},
                .srcOffsets = {{}, corner(mip - 1)},
                .dstSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = mip, .layerCount = 1},
                .dstOffsets = {{}, corner(mip)}};
            vkCmdBlitImage(commands, target.image, use::kCopySource.layout, target.image,
                           use::kCopyTarget.layout, 1, &blit, VK_FILTER_LINEAR);
        }
        if (target.mips > 1) {
            barrier(commands, target.image, use::kCopySource, use::kSampled, VK_IMAGE_ASPECT_COLOR_BIT,
                    {.first = 0, .count = target.mips - 1});
        }
        barrier(commands, target.image, use::kCopyTarget, use::kSampled, VK_IMAGE_ASPECT_COLOR_BIT,
                {.first = target.mips - 1, .count = 1});
    });
    destroy(*source);
    return done;
}

Result<void> Device::upload(ImageHandle image, std::span<const std::span<const std::byte>> mips) {
    const Image target = get(image);
    NR_ASSERT(mips.size() == target.mips, "{} mips for an image of {}", mips.size(), target.mips);
    std::vector<std::byte> bytes;
    std::vector<VkBufferImageCopy> regions;
    regions.reserve(mips.size());
    for (uint32_t mip = 0; mip < target.mips; ++mip) {
        regions.push_back(
            {.bufferOffset = bytes.size(),
             .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = mip, .layerCount = 1},
             .imageExtent = {.width = std::max(1u, target.extent.width >> mip),
                             .height = std::max(1u, target.extent.height >> mip),
                             .depth = 1}});
        bytes.insert(bytes.end(), mips[mip].begin(), mips[mip].end());
    }
    const Result<BufferHandle> source = staging(bytes);
    if (!source) {
        return std::unexpected(source.error());
    }
    Result<void> done = run_now([&](VkCommandBuffer commands) {
        barrier(commands, target.image, use::kNothing, use::kCopyTarget);
        vkCmdCopyBufferToImage(commands, get(*source).buffer, target.image, use::kCopyTarget.layout,
                               static_cast<uint32_t>(regions.size()), regions.data());
        barrier(commands, target.image, use::kCopyTarget, use::kSampled);
    });
    destroy(*source);
    return done;
}

} // namespace nr::rhi
