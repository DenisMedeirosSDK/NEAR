// The part of Device that creates resources and frees them once the GPU is done with them.

#include "core/assert.h"
#include "rhi/device.h"
#include "rhi/vma.h"

#include <array>
#include <format>

namespace nr::rhi {

namespace {

VkImageAspectFlags aspect_of(VkFormat format) {
    return format == VK_FORMAT_D32_SFLOAT ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
}

} // namespace

Result<void> Device::create_allocator() {
    const VmaAllocatorCreateInfo base{.flags = VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT,
                                      .physicalDevice = physical_device_,
                                      .device = device_,
                                      .instance = instance_,
                                      .vulkanApiVersion = VK_API_VERSION_1_3};
    VmaAllocatorCreateInfo info = base;
    VmaVulkanFunctions functions{};
    if (const VkResult result = vmaImportVulkanFunctionsFromVolk(&base, &functions); result != VK_SUCCESS) {
        return fail("cannot give Vulkan's functions to the memory allocator: {}", to_string(result));
    }
    info.pVulkanFunctions = &functions;
    if (const VkResult result = vmaCreateAllocator(&info, &allocator_); result != VK_SUCCESS) {
        return fail("cannot create the GPU memory allocator: {}", to_string(result));
    }

    const VkSemaphoreTypeCreateInfo type{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
                                         .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE};
    const VkSemaphoreCreateInfo semaphore{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, .pNext = &type};
    if (const VkResult result = vkCreateSemaphore(device_, &semaphore, nullptr, &timeline_);
        result != VK_SUCCESS) {
        return fail("cannot create the timeline semaphore: {}", to_string(result));
    }
    set_name(timeline_, "timeline");
    return {};
}

Result<BufferHandle> Device::create_buffer(const BufferDesc& desc) {
    const VkBufferCreateInfo info{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                                  .size = desc.size,
                                  .usage = desc.usage,
                                  .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
    VmaAllocationCreateInfo memory{.usage = VMA_MEMORY_USAGE_AUTO};
    if (desc.memory == Memory::Upload) {
        memory.flags =
            VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        // Coherent: no flush to forget.
        memory.requiredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    } else if (desc.memory == Memory::Readback) {
        memory.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        memory.requiredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    }
    Buffer buffer{.size = desc.size};
    VmaAllocationInfo allocated{};
    if (const VkResult result =
            vmaCreateBuffer(allocator_, &info, &memory, &buffer.buffer, &buffer.allocation, &allocated);
        result != VK_SUCCESS) {
        return fail("cannot create the buffer '{}' of {} bytes: {}", desc.name, desc.size, to_string(result));
    }
    buffer.mapped = allocated.pMappedData;
    if ((desc.usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) != 0) {
        const VkBufferDeviceAddressInfo address{.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO,
                                                .buffer = buffer.buffer};
        buffer.address = vkGetBufferDeviceAddress(device_, &address);
    }
    set_name(buffer.buffer, desc.name);
    return buffers_.add(buffer);
}

uint64_t Device::gpu_memory_bytes() const {
    const VkPhysicalDeviceMemoryProperties* properties = nullptr;
    vmaGetMemoryProperties(allocator_, &properties);
    std::array<VmaBudget, VK_MAX_MEMORY_HEAPS> budgets{};
    vmaGetHeapBudgets(allocator_, budgets.data());
    uint64_t bytes = 0;
    for (uint32_t i = 0; i < properties->memoryHeapCount; ++i) {
        if ((properties->memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0) {
            bytes += budgets[i].statistics.allocationBytes;
        }
    }
    return bytes;
}

Result<ImageHandle> Device::create_image(const ImageDesc& desc) {
    const VkImageCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = desc.format,
        .extent = {.width = desc.extent.width, .height = desc.extent.height, .depth = 1},
        .mipLevels = desc.mips,
        .arrayLayers = 1,
        .samples = desc.samples,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = desc.usage,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
    constexpr VkImageUsageFlags kTarget =
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    const VmaAllocationCreateInfo memory{
        // Render targets get memory of their own (docs/OTIMIZACOES.md, section 5).
        .flags = (desc.usage & kTarget) != 0
                     ? VmaAllocationCreateFlags{VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT}
                     : VmaAllocationCreateFlags{0},
        .usage = VMA_MEMORY_USAGE_AUTO};
    Image image{.extent = desc.extent, .format = desc.format, .mips = desc.mips, .samples = desc.samples};
    if (const VkResult result =
            vmaCreateImage(allocator_, &info, &memory, &image.image, &image.allocation, nullptr);
        result != VK_SUCCESS) {
        return fail("cannot create the image '{}' of {}x{}: {}", desc.name, desc.extent.width,
                    desc.extent.height, to_string(result));
    }
    set_name(image.image, desc.name);
    const VkImageViewCreateInfo view{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = image.image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = desc.format,
        .subresourceRange = {.aspectMask = aspect_of(desc.format), .levelCount = desc.mips, .layerCount = 1}};
    if (const VkResult result = vkCreateImageView(device_, &view, nullptr, &image.view);
        result != VK_SUCCESS) {
        vmaDestroyImage(allocator_, image.image, image.allocation);
        return fail("cannot create a view of the image '{}': {}", desc.name, to_string(result));
    }
    set_name(image.view, desc.name);
    return images_.add(image);
}

void Device::destroy(BufferHandle handle) {
    const Buffer buffer = buffers_.take(handle);
    retire({.type = VK_OBJECT_TYPE_BUFFER,
            .object = reinterpret_cast<uint64_t>(buffer.buffer),
            .allocation = buffer.allocation});
}

void Device::destroy(ImageHandle handle) {
    const Image image = images_.take(handle);
    retire({.type = VK_OBJECT_TYPE_IMAGE_VIEW, .object = reinterpret_cast<uint64_t>(image.view)});
    retire({.type = VK_OBJECT_TYPE_IMAGE,
            .object = reinterpret_cast<uint64_t>(image.image),
            .allocation = image.allocation});
}

void Device::retire(Retired retired) {
    // The commands being recorded may still use it, so it waits for the next submission, not for the last.
    retired.after = submitted_ + 1;
    retired_.push_back(retired);
}

void Device::release(const Retired& retired) {
    switch (retired.type) {
    case VK_OBJECT_TYPE_BUFFER:
        vmaDestroyBuffer(allocator_, handle_from<VkBuffer>(retired.object), retired.allocation);
        break;
    case VK_OBJECT_TYPE_IMAGE:
        vmaDestroyImage(allocator_, handle_from<VkImage>(retired.object), retired.allocation);
        break;
    case VK_OBJECT_TYPE_IMAGE_VIEW:
        vkDestroyImageView(device_, handle_from<VkImageView>(retired.object), nullptr);
        break;
    case VK_OBJECT_TYPE_PIPELINE:
        vkDestroyPipeline(device_, handle_from<VkPipeline>(retired.object), nullptr);
        break;
    case VK_OBJECT_TYPE_SAMPLER: // not an object: an index in the array of textures
        free_textures_.push_back(static_cast<uint32_t>(retired.object));
        break;
    default:
        NR_ASSERT(false, "Device::release does not know object type {}", static_cast<int>(retired.type));
    }
}

void Device::destroy(VkPipeline pipeline) {
    retire({.type = VK_OBJECT_TYPE_PIPELINE, .object = reinterpret_cast<uint64_t>(pipeline)});
}

void Device::collect() {
    const uint64_t done = completed();
    while (!retired_.empty() && retired_.front().after <= done) {
        release(retired_.front());
        retired_.pop_front();
    }
}

void Device::release_everything() {
    for (const Retired& retired : retired_) {
        release(retired);
    }
    retired_.clear();
    for (const Buffer& buffer : buffers_.take_all()) {
        vmaDestroyBuffer(allocator_, buffer.buffer, buffer.allocation);
    }
    for (const Image& image : images_.take_all()) {
        vkDestroyImageView(device_, image.view, nullptr);
        vmaDestroyImage(allocator_, image.image, image.allocation);
    }
    vkDestroySemaphore(device_, timeline_, nullptr);
    vmaDestroyAllocator(allocator_);
}

uint64_t Device::submit(VkCommandBuffer commands, const SubmitSync& sync) {
    const uint64_t value = ++submitted_;
    const VkCommandBufferSubmitInfo buffer{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
                                           .commandBuffer = commands};
    const VkSemaphoreSubmitInfo wait{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
                                     .semaphore = sync.wait,
                                     .stageMask = sync.wait_stage};
    const std::array signals{VkSemaphoreSubmitInfo{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
                                                   .semaphore = timeline_,
                                                   .value = value,
                                                   .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT},
                             VkSemaphoreSubmitInfo{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
                                                   .semaphore = sync.signal,
                                                   .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT}};
    const VkSubmitInfo2 info{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
                             .waitSemaphoreInfoCount = sync.wait != VK_NULL_HANDLE ? 1u : 0u,
                             .pWaitSemaphoreInfos = &wait,
                             .commandBufferInfoCount = 1,
                             .pCommandBufferInfos = &buffer,
                             .signalSemaphoreInfoCount = sync.signal != VK_NULL_HANDLE ? 2u : 1u,
                             .pSignalSemaphoreInfos = signals.data()};
    require(vkQueueSubmit2(queue_, 1, &info, VK_NULL_HANDLE), "vkQueueSubmit2");
    return value;
}

uint64_t Device::completed() const {
    uint64_t value = 0;
    require(vkGetSemaphoreCounterValue(device_, timeline_, &value), "vkGetSemaphoreCounterValue");
    return value;
}

void Device::wait(uint64_t value) const {
    // A GPU that takes this long is stuck, and hanging is a failure too (docs/FERRAMENTAL.md, section 4).
    constexpr uint64_t kTimeout = 10'000'000'000; // ns
    const VkSemaphoreWaitInfo info{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO,
                                   .semaphoreCount = 1,
                                   .pSemaphores = &timeline_,
                                   .pValues = &value};
    require(vkWaitSemaphores(device_, &info, kTimeout), "waiting 10 s for the GPU");
}

void Device::wait_idle() {
    require(vkDeviceWaitIdle(device_), "vkDeviceWaitIdle");
    collect();
}

void require(VkResult result, const char* what) {
    if (result != VK_SUCCESS) {
        assert_failed(what, std::format("Vulkan returned {}", to_string(result)));
    }
}

} // namespace nr::rhi
