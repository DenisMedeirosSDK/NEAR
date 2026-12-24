#pragma once

// The only way into Vulkan's API: volk loads it from the driver at run time, so nothing links to the Vulkan
// loader. Included by engine/rhi and engine/render only (tools/nearlib/layers.py).

#include <volk.h>

#include <cstdint>
#include <string_view>

namespace nr::rhi {

// "VK_ERROR_DEVICE_LOST" instead of -4.
std::string_view to_string(VkResult result);

// A handle that travelled as an integer: Vulkan's debug calls and platform::Window pass them that way.
template <class T>
T handle_from(uint64_t value) {
    return reinterpret_cast<T>(value); // NOLINT(performance-no-int-to-ptr)
}

// For calls that only fail when the engine is wrong or the GPU is lost: ends the process, like NR_ASSERT, in
// every preset. Failures with a way out return nr::Result instead.
void require(VkResult result, const char* what);

} // namespace nr::rhi
