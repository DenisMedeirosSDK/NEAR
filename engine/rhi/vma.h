#pragma once

// Vulkan Memory Allocator, for engine/rhi's .cpp files only. Its functions come from volk.

#include "rhi/vulkan.h"

#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 0
#include <vk_mem_alloc.h>
