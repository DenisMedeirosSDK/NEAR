#pragma once

// Frames in flight: while the GPU draws one frame, the CPU records the next. Each has its own command pool,
// reset whole when the frame comes around again.
//
//   VkCommandBuffer commands = frames.begin();
//   std::optional<Swapchain::Target> target = swapchain.acquire(frames.acquired());
//   if (target) { ...record...; frames.end(...); }     // without end(), the next begin() starts over

#include "rhi/device.h"
#include "rhi/gpu_timer.h"

#include <array>
#include <memory>

namespace nr::rhi {

// Three would add a frame of latency (docs/OTIMIZACOES.md, section 5).
constexpr uint32_t kFramesInFlight = 2;

class Frames {
public:
    static Result<std::unique_ptr<Frames>> create(Device& device);

    Frames(const Frames&) = delete;
    Frames& operator=(const Frames&) = delete;
    ~Frames();

    // Waits until the GPU finished this slot's last frame, frees what waited for it, and starts recording.
    VkCommandBuffer begin();

    // Submits what was recorded and moves to the next slot. Returns the point of the GPU's timeline at which
    // it will be done.
    uint64_t end(const SubmitSync& sync = {});

    // For Swapchain::acquire in the current frame.
    VkSemaphore acquired() const { return slots_[slot_].acquired; }

    // Times passes; begin() and end() feed it.
    GpuTimer& timer() { return *timer_; }

    const GpuTimer& timer() const { return *timer_; }

    // 0..kFramesInFlight-1: which copy of per-frame data the CPU may write now.
    uint32_t slot() const { return slot_; }

private:
    struct Slot {
        VkCommandPool pool = VK_NULL_HANDLE;
        VkCommandBuffer commands = VK_NULL_HANDLE;
        VkSemaphore acquired = VK_NULL_HANDLE;
        uint64_t done = 0;
    };

    explicit Frames(Device& device)
        : device_(device) {}

    Device& device_;
    std::array<Slot, kFramesInFlight> slots_;
    std::unique_ptr<GpuTimer> timer_;
    uint32_t slot_ = 0;
};

} // namespace nr::rhi
