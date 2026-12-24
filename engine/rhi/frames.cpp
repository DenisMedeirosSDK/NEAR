#include "rhi/frames.h"

#include <format>
#include <utility>

namespace nr::rhi {

Result<std::unique_ptr<Frames>> Frames::create(Device& device) {
    std::unique_ptr<Frames> frames(new Frames(device));
    for (uint32_t i = 0; i < kFramesInFlight; ++i) {
        Slot& slot = frames->slots_[i];
        const VkCommandPoolCreateInfo pool{.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                           .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
                                           .queueFamilyIndex = device.queue_family()};
        if (const VkResult result = vkCreateCommandPool(device.device(), &pool, nullptr, &slot.pool);
            result != VK_SUCCESS) {
            return fail("cannot create a command pool: {}", to_string(result));
        }
        device.set_name(slot.pool, std::format("frame_{}_pool", i));
        const VkCommandBufferAllocateInfo commands{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                                   .commandPool = slot.pool,
                                                   .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
                                                   .commandBufferCount = 1};
        if (const VkResult result = vkAllocateCommandBuffers(device.device(), &commands, &slot.commands);
            result != VK_SUCCESS) {
            return fail("cannot allocate a command buffer: {}", to_string(result));
        }
        device.set_name(slot.commands, std::format("frame_{}_commands", i));
        const VkSemaphoreCreateInfo semaphore{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        if (const VkResult result = vkCreateSemaphore(device.device(), &semaphore, nullptr, &slot.acquired);
            result != VK_SUCCESS) {
            return fail("cannot create a semaphore: {}", to_string(result));
        }
        device.set_name(slot.acquired, std::format("frame_{}_acquired", i));
    }
    Result<std::unique_ptr<GpuTimer>> timer = GpuTimer::create(device, kFramesInFlight);
    if (!timer) {
        return std::unexpected(std::move(timer).error());
    }
    frames->timer_ = std::move(*timer);
    return frames;
}

Frames::~Frames() {
    device_.wait_idle();
    for (const Slot& slot : slots_) {
        vkDestroySemaphore(device_.device(), slot.acquired, nullptr);
        vkDestroyCommandPool(device_.device(), slot.pool, nullptr);
    }
}

VkCommandBuffer Frames::begin() {
    const Slot& slot = slots_[slot_];
    device_.wait(slot.done);
    device_.collect();
    require(vkResetCommandPool(device_.device(), slot.pool, 0), "vkResetCommandPool");
    const VkCommandBufferBeginInfo info{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    require(vkBeginCommandBuffer(slot.commands, &info), "vkBeginCommandBuffer");
    timer_->start(slot.commands, slot_);
    return slot.commands;
}

uint64_t Frames::end(const SubmitSync& sync) {
    Slot& slot = slots_[slot_];
    require(vkEndCommandBuffer(slot.commands), "vkEndCommandBuffer");
    slot.done = device_.submit(slot.commands, sync);
    timer_->submitted();
    slot_ = (slot_ + 1) % kFramesInFlight;
    return slot.done;
}

} // namespace nr::rhi
