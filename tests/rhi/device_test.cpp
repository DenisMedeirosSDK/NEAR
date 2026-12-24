#include "rhi/device.h"
#include "support/death.h"
#include "support/gpu.h"

#include <doctest/doctest.h>

#include <memory>
#include <ostream>
#include <string>

using namespace nr::rhi;

namespace {

FeatureSupport everything() {
    return {.api_version = VK_API_VERSION_1_3,
            .dynamic_rendering = true,
            .synchronization2 = true,
            .maintenance4 = true,
            .timeline_semaphore = true,
            .buffer_device_address = true,
            .descriptor_indexing = true,
            .runtime_descriptor_array = true,
            .partially_bound = true,
            .variable_descriptor_count = true,
            .update_after_bind_sampled_image = true,
            .update_after_bind_storage_buffer = true,
            .update_unused_while_pending = true,
            .nonuniform_sampled_image_indexing = true,
            .draw_indirect_count = true,
            .multi_draw_indirect = true,
            .draw_indirect_first_instance = true,
            .sampler_anisotropy = true,
            .texture_compression_bc = true,
            .shader_draw_parameters = true,
            .swapchain = true};
}

} // namespace

TEST_CASE("rhi: a GPU with every base feature qualifies") {
    CHECK(missing_features(everything(), true).empty());
}

TEST_CASE("rhi: each missing feature is named") {
    FeatureSupport support = everything();
    support.dynamic_rendering = false;
    support.buffer_device_address = false;
    support.swapchain = false;
    CHECK(missing_features(support, false) ==
          std::vector<std::string>{"dynamicRendering", "bufferDeviceAddress"});
    CHECK(missing_features(support, true) ==
          std::vector<std::string>{"dynamicRendering", "bufferDeviceAddress", "VK_KHR_swapchain"});
}

TEST_CASE("rhi: an old driver is reported with its version") {
    FeatureSupport support = everything();
    support.api_version = VK_MAKE_API_VERSION(0, 1, 2, 198);
    const std::vector<std::string> missing = missing_features(support, false);
    REQUIRE(missing.size() == 1);
    CHECK(missing[0] == "Vulkan 1.3 (the driver offers 1.2.198)");
}

TEST_CASE("rhi: the device starts with validation and names objects") {
    const std::unique_ptr<Device> device = gpu::device_or_skip();
    if (!device) {
        return;
    }
#if NR_ASSERTS // like the device, whose validation is off in ship
    CHECK(device->validation());
#endif
    CHECK(device->queue() != VK_NULL_HANDLE);
    CHECK_FALSE(device->gpu().name.empty());
    VkFence fence = VK_NULL_HANDLE;
    const VkFenceCreateInfo info{.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    REQUIRE(vkCreateFence(device->device(), &info, nullptr, &fence) == VK_SUCCESS);
    device->set_name(fence, "test_fence");
    vkDestroyFence(device->device(), fence, nullptr);
    CHECK(device->validation_errors() == 0);
}

TEST_CASE("rhi: a GPU name that matches nothing lists the GPUs") {
    if (!gpu::device_or_skip()) {
        return;
    }
    const nr::Result<std::unique_ptr<Device>> device = Device::create({.gpu = "no such gpu"});
    REQUIRE_FALSE(device);
    CHECK(device.error().message.find("name does not contain 'no such gpu'") != std::string::npos);
}

TEST_CASE("rhi: a validation error ends the process and names the object") {
    const death::Outcome outcome = death::run("vulkan_validation_error");
    if (outcome.exit_code == 0 && outcome.output.find("no gpu") != std::string::npos && !gpu::required()) {
        MESSAGE("skipped, no usable GPU");
        return;
    }
    CHECK(outcome.exit_code != 0);
    CHECK(outcome.output.find("VUID-VkBufferViewCreateInfo") != std::string::npos);
    CHECK(outcome.output.find("planted_buffer") != std::string::npos);
}

TEST_CASE("rhi: the number of samples is the nearest one the GPU has") {
    constexpr VkSampleCountFlags kAll = VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_2_BIT | VK_SAMPLE_COUNT_4_BIT;
    constexpr VkSampleCountFlags kSoftware = VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_4_BIT; // lavapipe
    CHECK(nearest_samples(kAll, 2) == VK_SAMPLE_COUNT_2_BIT);
    CHECK(nearest_samples(kSoftware, 2) == VK_SAMPLE_COUNT_4_BIT);
    CHECK(nearest_samples(kAll, 8) == VK_SAMPLE_COUNT_4_BIT);
    CHECK(nearest_samples(kAll, 1) == VK_SAMPLE_COUNT_1_BIT);
}
