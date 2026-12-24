#include "support/gpu.h"

#include <doctest/doctest.h>

#include <cstdlib>
#include <ostream>
#include <string>
#include <utility>

namespace gpu {

bool required() {
    const char* value = std::getenv("NEAR_REQUIRE_GPU");
    return value != nullptr && *value != '\0' && std::string(value) != "0";
}

std::unique_ptr<nr::rhi::Device> device_or_skip(const nr::rhi::DeviceDesc& desc) {
    nr::Result<std::unique_ptr<nr::rhi::Device>> device = nr::rhi::Device::create(desc);
    if (!device) {
        if (required()) {
            FAIL(device.error().to_string());
        }
        MESSAGE("skipped, no usable GPU: " << device.error().to_string());
        return nullptr;
    }
    return std::move(*device);
}

std::optional<nr::render::Renderer> renderer_or_skip(const nr::render::RendererDesc& desc) {
    nr::Result<nr::render::Renderer> renderer = nr::render::Renderer::create(desc);
    if (!renderer) {
        if (required()) {
            FAIL(renderer.error().to_string());
        }
        MESSAGE("skipped, no usable GPU: " << renderer.error().to_string());
        return std::nullopt;
    }
    return std::move(*renderer);
}

} // namespace gpu
