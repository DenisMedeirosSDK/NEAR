#include "render/renderer.h"

#include "rhi/commands.h"
#include "rhi/device.h"
#include "rhi/frames.h"
#include "rhi/swapchain.h"

#include <optional>
#include <utility>

namespace nr::render {

// In the order of creation: the members are destroyed in reverse, and the device goes last.
struct Renderer::Impl {
    std::unique_ptr<rhi::Device> device;
    std::unique_ptr<rhi::Swapchain> swapchain;
    std::unique_ptr<rhi::Frames> frames;
};

Renderer::Renderer(std::unique_ptr<Impl> impl)
    : impl_(std::move(impl)) {}

Renderer::Renderer(Renderer&&) noexcept = default;
Renderer& Renderer::operator=(Renderer&&) noexcept = default;
Renderer::~Renderer() = default;

Result<Renderer> Renderer::create(const platform::Platform& platform, const platform::Window& window) {
    auto impl = std::make_unique<Impl>();
    Result<std::unique_ptr<rhi::Device>> device = rhi::Device::create(
        {.instance_extensions = platform.vulkan_instance_extensions(), .presentation = true});
    if (!device) {
        return std::unexpected(std::move(device).error());
    }
    impl->device = std::move(*device);

    const Result<uint64_t> surface = window.create_vulkan_surface(impl->device->instance());
    if (!surface) {
        return std::unexpected(surface.error());
    }
    const platform::Extent size = window.pixel_size();
    Result<std::unique_ptr<rhi::Swapchain>> swapchain =
        rhi::Swapchain::create(*impl->device, rhi::handle_from<VkSurfaceKHR>(*surface),
                               {.width = size.width, .height = size.height});
    if (!swapchain) {
        return std::unexpected(std::move(swapchain).error());
    }
    impl->swapchain = std::move(*swapchain);

    Result<std::unique_ptr<rhi::Frames>> frames = rhi::Frames::create(*impl->device);
    if (!frames) {
        return std::unexpected(std::move(frames).error());
    }
    impl->frames = std::move(*frames);
    return Renderer(std::move(impl));
}

void Renderer::resize(platform::Extent size) {
    impl_->swapchain->resize({.width = size.width, .height = size.height});
}

bool Renderer::draw() {
    rhi::Frames& frames = *impl_->frames;
    VkCommandBuffer commands = frames.begin();
    const std::optional<rhi::Swapchain::Target> target = impl_->swapchain->acquire(frames.acquired());
    if (!target) {
        return false;
    }
    rhi::barrier(commands, target->image, rhi::use::kAcquired, rhi::use::kColorTarget);
    const VkRenderingAttachmentInfo color{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                                          .imageView = target->view,
                                          .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                          .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                                          .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
                                          .clearValue = {.color = {.float32 = {0.02f, 0.03f, 0.05f, 1.f}}}};
    const VkRenderingInfo rendering{.sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                                    .renderArea = {.extent = target->extent},
                                    .layerCount = 1,
                                    .colorAttachmentCount = 1,
                                    .pColorAttachments = &color};
    vkCmdBeginRendering(commands, &rendering);
    vkCmdEndRendering(commands);
    rhi::barrier(commands, target->image, rhi::use::kColorTarget, rhi::use::kPresent);
    frames.end({.wait = frames.acquired(), .signal = target->drawn});
    impl_->swapchain->present(*target);
    return true;
}

} // namespace nr::render
