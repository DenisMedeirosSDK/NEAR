#pragma once

// Tests that need a GPU skip themselves when Vulkan has no usable device, unless NEAR_REQUIRE_GPU is set (the
// CI sets it where lavapipe is installed).

#include "render/renderer.h"
#include "rhi/device.h"

#include <memory>
#include <optional>

namespace gpu {

bool required();

// Null, after saying why, when the test should skip itself.
std::unique_ptr<nr::rhi::Device> device_or_skip(const nr::rhi::DeviceDesc& desc = {});
std::optional<nr::render::Renderer> renderer_or_skip(const nr::render::RendererDesc& desc = {});

} // namespace gpu
