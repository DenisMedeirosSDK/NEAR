#include "rhi/gpu_timer.h"

#include "core/assert.h"
#include "rhi/device.h"

#include <format>

namespace nr::rhi {

namespace {

// Two per zone.
constexpr uint32_t kMaxMarks = 64;

} // namespace

Result<std::unique_ptr<GpuTimer>> GpuTimer::create(Device& device, uint32_t slots) {
    std::unique_ptr<GpuTimer> timer(new GpuTimer(device));
    timer->slots_.resize(slots);
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(device.physical_device(), &properties);
    uint32_t count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(device.physical_device(), &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(device.physical_device(), &count, families.data());
    const uint32_t bits = families[device.queue_family()].timestampValidBits;
    if (bits == 0) {
        return timer;
    }
    timer->valid_ = bits >= 64 ? ~uint64_t{0} : (uint64_t{1} << bits) - 1;
    timer->nanoseconds_per_tick_ = properties.limits.timestampPeriod;
    for (uint32_t i = 0; i < slots; ++i) {
        const VkQueryPoolCreateInfo info{.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
                                         .queryType = VK_QUERY_TYPE_TIMESTAMP,
                                         .queryCount = kMaxMarks};
        if (const VkResult result =
                vkCreateQueryPool(device.device(), &info, nullptr, &timer->slots_[i].queries);
            result != VK_SUCCESS) {
            return fail("cannot create a query pool: {}", to_string(result));
        }
        device.set_name(timer->slots_[i].queries, std::format("frame_{}_timestamps", i));
    }
    return timer;
}

GpuTimer::~GpuTimer() {
    for (const Slot& slot : slots_) {
        vkDestroyQueryPool(device_.device(), slot.queries, nullptr);
    }
}

void GpuTimer::start(VkCommandBuffer commands, uint32_t slot_index) {
    slot_ = slot_index;
    Slot& slot = slots_[slot_];
    // A frame that was recorded but never submitted has nothing to read.
    if (slot.submitted) {
        read(slot);
    }
    slot.submitted = false;
    slot.marks.clear();
    if (valid_ != 0) {
        vkCmdResetQueryPool(commands, slot.queries, 0, kMaxMarks);
    }
}

void GpuTimer::write(VkCommandBuffer commands, const char* name) {
    Slot& slot = slots_[slot_];
    if (valid_ == 0) {
        return;
    }
    NR_ASSERT(slot.marks.size() < kMaxMarks, "more than {} GPU zones in a frame (engine/rhi/gpu_timer.cpp)",
              kMaxMarks / 2);
    // After everything before it finished, so zones in a row do not overlap.
    vkCmdWriteTimestamp2(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, slot.queries,
                         static_cast<uint32_t>(slot.marks.size()));
    slot.marks.push_back({.name = name});
}

void GpuTimer::begin(VkCommandBuffer commands, const char* name) {
    device_.begin_label(commands, name);
    write(commands, name);
}

void GpuTimer::end(VkCommandBuffer commands) {
    write(commands, nullptr);
    device_.end_label(commands);
}

void GpuTimer::read(Slot& slot) {
    if (slot.marks.empty()) {
        return;
    }
    std::array<uint64_t, kMaxMarks> ticks{};
    const auto count = static_cast<uint32_t>(slot.marks.size());
    if (vkGetQueryPoolResults(device_.device(), slot.queries, 0, count, count * sizeof(uint64_t),
                              ticks.data(), sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) != VK_SUCCESS) {
        return;
    }
    times_.clear();
    std::vector<size_t> open; // where each zone's start is
    std::vector<size_t> place;
    for (size_t i = 0; i < slot.marks.size(); ++i) {
        slot.marks[i].ticks = ticks[i] & valid_;
        if (slot.marks[i].name != nullptr) {
            open.push_back(i);
            place.push_back(times_.size());
            times_.push_back({.name = slot.marks[i].name});
            continue;
        }
        NR_ASSERT(!open.empty(), "a GPU zone ended without having begun");
        const uint64_t passed = (slot.marks[i].ticks - slot.marks[open.back()].ticks) & valid_;
        times_[place.back()].milliseconds =
            static_cast<double>(passed) * static_cast<double>(nanoseconds_per_tick_) * 1e-6;
        open.pop_back();
        place.pop_back();
    }
    profiler::gpu_marks(slot.marks, nanoseconds_per_tick_);
}

} // namespace nr::rhi
