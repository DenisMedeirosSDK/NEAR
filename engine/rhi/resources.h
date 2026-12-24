#pragma once

// Buffers and images, named by handles with a generation: using one after its destruction is caught instead
// of reading whatever took its place. The Device owns the resources (rhi/device.h).

#include "core/assert.h"
#include "rhi/vulkan.h"

#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

// The same declarations as in vk_mem_alloc.h, which stays inside engine/rhi's .cpp files.
VK_DEFINE_HANDLE(VmaAllocator)
VK_DEFINE_HANDLE(VmaAllocation)

namespace nr::rhi {

enum class Memory : uint8_t {
    Gpu,      // fast for the GPU, not visible to the CPU
    Upload,   // written by the CPU in order, read by the GPU
    Readback, // written by the GPU, read by the CPU
};

struct BufferDesc {
    std::string_view name;
    VkDeviceSize size = 0;
    VkBufferUsageFlags usage = 0;
    Memory memory = Memory::Gpu;
};

struct Buffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation allocation = VK_NULL_HANDLE;
    VkDeviceSize size = 0;
    void* mapped = nullptr;      // null for Memory::Gpu
    VkDeviceAddress address = 0; // 0 without VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT
};

struct ImageDesc {
    std::string_view name;
    VkExtent2D extent{};
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkImageUsageFlags usage = 0;
    uint32_t mips = 1;
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
};

struct Image {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE; // every mip
    VmaAllocation allocation = VK_NULL_HANDLE;
    VkExtent2D extent{};
    VkFormat format = VK_FORMAT_UNDEFINED;
    uint32_t mips = 1;
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
};

template <class T>
struct Handle {
    uint32_t index = 0;
    uint32_t generation = 0; // 0: names nothing

    bool valid() const { return generation != 0; }

    bool operator==(const Handle&) const = default;
};

using BufferHandle = Handle<Buffer>;
using ImageHandle = Handle<Image>;

// Slots reused after removal, each time under a new generation.
template <class T>
class Pool {
public:
    Handle<T> add(T value) {
        uint32_t index = static_cast<uint32_t>(slots_.size());
        if (free_.empty()) {
            slots_.emplace_back();
        } else {
            index = free_.back();
            free_.pop_back();
        }
        slots_[index].value = std::move(value);
        return {.index = index, .generation = slots_[index].generation};
    }

    bool contains(Handle<T> handle) const {
        return handle.valid() && handle.index < slots_.size() &&
               slots_[handle.index].generation == handle.generation && slots_[handle.index].value.has_value();
    }

    const T& get(Handle<T> handle) const {
        NR_ASSERT(contains(handle), "handle {}:{} names a destroyed or missing resource", handle.index,
                  handle.generation);
        return *slots_[handle.index].value;
    }

    T take(Handle<T> handle) {
        T value = get(handle);
        Slot& slot = slots_[handle.index];
        slot.value.reset();
        ++slot.generation;
        free_.push_back(handle.index);
        return value;
    }

    // Empties the pool, handing over what was in it.
    std::vector<T> take_all() {
        std::vector<T> values;
        for (uint32_t i = 0; i < slots_.size(); ++i) {
            if (slots_[i].value) {
                values.push_back(take({.index = i, .generation = slots_[i].generation}));
            }
        }
        return values;
    }

    size_t size() const { return slots_.size() - free_.size(); }

private:
    struct Slot {
        std::optional<T> value;
        uint32_t generation = 1;
    };

    std::vector<Slot> slots_;
    std::vector<uint32_t> free_;
};

} // namespace nr::rhi
