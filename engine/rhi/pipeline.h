#pragma once

// Graphics pipelines for dynamic rendering. All of them share the Device's layout, so binding one never
// disturbs what is bound. Create them while loading (Device::create_pipeline), never during a frame.

#include "rhi/vulkan.h"

#include <cstdint>
#include <span>
#include <string_view>

namespace nr::rhi {

// Bytes of push constants in the shared layout: the minimum every Vulkan driver offers.
constexpr uint32_t kPushConstantBytes = 128;

// How what is drawn mixes with what is there.
enum class Blend : uint8_t {
    None,          // replaces it
    Straight,      // the color still has to be multiplied by its alpha
    Premultiplied, // it already was, so alpha 0 only adds light
};

struct PipelineDesc {
    std::string_view name;
    std::span<const uint32_t> code; // one SPIR-V module with every entry point
    const char* vertex = "vertex_main";
    const char* fragment = "fragment_main"; // null: depth only
    // Formats of the targets; UNDEFINED when there is none.
    VkFormat color = VK_FORMAT_UNDEFINED;
    VkFormat depth = VK_FORMAT_UNDEFINED;
    VkPrimitiveTopology topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    // Front faces are counterclockwise, as in glTF.
    VkCullModeFlags cull = VK_CULL_MODE_BACK_BIT;
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
    bool depth_write = true;
    // Reverse-Z: nearer is greater.
    VkCompareOp depth_compare = VK_COMPARE_OP_GREATER_OR_EQUAL;
    Blend blend = Blend::None;
};

} // namespace nr::rhi
