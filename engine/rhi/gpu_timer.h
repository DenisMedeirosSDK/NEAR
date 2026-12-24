#pragma once

// How long the GPU takes in each pass. Frames owns one: the times of a frame are known when its slot comes
// around again, two frames later. They also go to Tracy, when it is on.
//
//   {
//       const rhi::GpuZone zone(frames.timer(), commands, "shadows");
//       ...record...
//   }

#include "core/error.h"
#include "core/profile.h"
#include "rhi/vulkan.h"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace nr::rhi {

class Device;

struct GpuTime {
    const char* name = nullptr;
    double milliseconds = 0.0;
};

class GpuTimer {
public:
    static Result<std::unique_ptr<GpuTimer>> create(Device& device, uint32_t slots);

    GpuTimer(const GpuTimer&) = delete;
    GpuTimer& operator=(const GpuTimer&) = delete;
    ~GpuTimer();

    // Names are kept as pointers: use literals. Zones nest.
    void begin(VkCommandBuffer commands, const char* name);
    void end(VkCommandBuffer commands);

    // The last frame known, in the order the zones began. Empty on a GPU without timestamps.
    std::span<const GpuTime> times() const { return times_; }

    // For Frames: the slot's last frame is done and `commands` starts a new one; and it was submitted.
    void start(VkCommandBuffer commands, uint32_t slot);

    void submitted() { slots_[slot_].submitted = true; }

private:
    struct Slot {
        VkQueryPool queries = VK_NULL_HANDLE;
        std::vector<profiler::GpuMark> marks;
        bool submitted = false;
    };

    explicit GpuTimer(Device& device)
        : device_(device) {}

    void write(VkCommandBuffer commands, const char* name);
    void read(Slot& slot);

    Device& device_;
    std::vector<Slot> slots_;
    std::vector<GpuTime> times_;
    float nanoseconds_per_tick_ = 0.f;
    uint64_t valid_ = 0; // bits of a timestamp that count; 0 when the queue has none
    uint32_t slot_ = 0;
};

class GpuZone {
public:
    GpuZone(GpuTimer& timer, VkCommandBuffer commands, const char* name)
        : timer_(timer)
        , commands_(commands) {
        timer_.begin(commands_, name);
    }

    GpuZone(const GpuZone&) = delete;
    GpuZone& operator=(const GpuZone&) = delete;

    ~GpuZone() { timer_.end(commands_); }

private:
    GpuTimer& timer_;
    VkCommandBuffer commands_;
};

} // namespace nr::rhi
