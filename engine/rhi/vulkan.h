#pragma once

// The only way into Vulkan's API: volk loads it from the driver at run time, so nothing links to the Vulkan
// loader. Included by engine/rhi and engine/render only (tools/nearlib/layers.py).

#include <volk.h>

#include <string_view>

namespace nr::rhi {

// "VK_ERROR_DEVICE_LOST" instead of -4.
std::string_view to_string(VkResult result);

} // namespace nr::rhi
