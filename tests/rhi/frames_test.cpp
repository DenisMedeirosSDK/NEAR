#include "platform/platform.h"
#include "rhi/commands.h"
#include "rhi/frames.h"
#include "rhi/swapchain.h"
#include "support/gpu.h"

#include <doctest/doctest.h>

#include <cstring>
#include <memory>
#include <optional>
#include <ostream>
#include <utility>

using namespace nr::rhi;

namespace {

// Clears the window's image and shows it. False when there was nothing to draw to.
bool show_frame(Frames& frames, Swapchain& swapchain) {
    VkCommandBuffer commands = frames.begin();
    const std::optional<Swapchain::Target> target = swapchain.acquire(frames.acquired());
    if (!target) {
        return false;
    }
    barrier(commands, target->image, use::kAcquired, use::kColorTarget);
    const VkRenderingAttachmentInfo color{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                                          .imageView = target->view,
                                          .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                          .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                                          .storeOp = VK_ATTACHMENT_STORE_OP_STORE};
    const VkRenderingInfo rendering{.sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                                    .renderArea = {.extent = target->extent},
                                    .layerCount = 1,
                                    .colorAttachmentCount = 1,
                                    .pColorAttachments = &color};
    vkCmdBeginRendering(commands, &rendering);
    vkCmdEndRendering(commands);
    barrier(commands, target->image, use::kColorTarget, use::kPresent);
    frames.end({.wait = frames.acquired(), .signal = target->drawn});
    swapchain.present(*target);
    return true;
}

} // namespace

TEST_CASE("rhi: a pool's handle dies with its resource, even when the slot is reused") {
    Pool<int> pool;
    const Handle<int> first = pool.add(1);
    CHECK(pool.get(first) == 1);
    CHECK(pool.take(first) == 1);
    CHECK_FALSE(pool.contains(first));
    const Handle<int> second = pool.add(2);
    CHECK(second.index == first.index);
    CHECK_FALSE(pool.contains(first));
    CHECK(pool.get(second) == 2);
    CHECK_FALSE(pool.contains(Handle<int>{}));
    CHECK(pool.size() == 1);
}

TEST_CASE("rhi: the GPU copies through buffers, and destruction waits for it") {
    const std::unique_ptr<Device> device = gpu::device_or_skip();
    if (!device) {
        return;
    }
    nr::Result<std::unique_ptr<Frames>> frames = Frames::create(*device);
    REQUIRE(frames);
    constexpr uint32_t kValue = 0x4e454152;
    const auto make = [&](const char* name, VkBufferUsageFlags usage, Memory memory) {
        nr::Result<BufferHandle> buffer =
            device->create_buffer({.name = name, .size = sizeof(kValue), .usage = usage, .memory = memory});
        REQUIRE_MESSAGE(buffer, (buffer ? "" : buffer.error().to_string()));
        return *buffer;
    };
    const BufferHandle upload = make("upload", VK_BUFFER_USAGE_TRANSFER_SRC_BIT, Memory::Upload);
    const BufferHandle readback = make("readback", VK_BUFFER_USAGE_TRANSFER_DST_BIT, Memory::Readback);
    std::memcpy(device->get(upload).mapped, &kValue, sizeof(kValue));

    VkCommandBuffer commands = (*frames)->begin();
    const VkBufferCopy copy{.size = sizeof(kValue)};
    vkCmdCopyBuffer(commands, device->get(upload).buffer, device->get(readback).buffer, 1, &copy);
    barrier(commands, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT);
    // Destroyed while the commands that read it are still being recorded.
    device->destroy(upload);
    device->collect();
    CHECK(device->pending_destruction() == 1);
    device->wait((*frames)->end());
    device->collect();
    CHECK(device->pending_destruction() == 0);

    uint32_t copied = 0;
    std::memcpy(&copied, device->get(readback).mapped, sizeof(copied));
    CHECK(copied == kValue);
    CHECK(device->validation_errors() == 0);
}

// A real window, because this GPU's driver has no headless surface: it shows up for an instant.
TEST_CASE("rhi: a window is drawn to while it is resized, minimized and restored") {
    using nr::platform::Extent;
    using nr::platform::Platform;
    using nr::platform::Window;

    nr::Result<Platform> platform = Platform::create({.gamepads = false});
    if (!platform) {
        MESSAGE("skipped, no display: " << platform.error().to_string());
        return;
    }
    nr::Result<Window> window = Window::create(
        *platform, {.title = "near_tests", .size = {.width = 320, .height = 200}, .vulkan = true});
    if (!window) {
        MESSAGE("skipped, no window for Vulkan: " << window.error().to_string());
        return;
    }
    const std::unique_ptr<Device> device = gpu::device_or_skip(
        {.instance_extensions = platform->vulkan_instance_extensions(), .presentation = true});
    if (!device) {
        return;
    }
    const nr::Result<uint64_t> surface = window->create_vulkan_surface(device->instance());
    REQUIRE_MESSAGE(surface, (surface ? "" : surface.error().to_string()));
    nr::Result<std::unique_ptr<Swapchain>> created =
        Swapchain::create(*device, handle_from<VkSurfaceKHR>(*surface), {.width = 320, .height = 200});
    REQUIRE_MESSAGE(created, (created ? "" : created.error().to_string()));
    Swapchain& swapchain = **created;
    nr::Result<std::unique_ptr<Frames>> frames = Frames::create(*device);
    REQUIRE(frames);

    const auto show = [&](int count) {
        int shown = 0;
        for (int i = 0; i < count; ++i) {
            if (platform->poll().resized) {
                const Extent size = window->pixel_size();
                swapchain.resize({.width = size.width, .height = size.height});
            }
            shown += show_frame(**frames, swapchain) ? 1 : 0;
        }
        return shown;
    };
    CHECK(show(5) == 5);
    for (const Extent size : {Extent{.width = 640, .height = 360}, Extent{.width = 200, .height = 150}}) {
        window->set_size(size);
        CHECK(show(5) == 5);
        VkCommandBuffer commands = (*frames)->begin();
        const std::optional<Swapchain::Target> target = swapchain.acquire((*frames)->acquired());
        if (!target) {
            FAIL("no image after resizing the window");
            return;
        }
        CHECK(target->extent.width == window->pixel_size().width);
        CHECK(target->extent.height == window->pixel_size().height);
        barrier(commands, target->image, use::kAcquired, use::kPresent);
        (*frames)->end({.wait = (*frames)->acquired(), .signal = target->drawn});
        swapchain.present(*target);
    }

    window->minimize();
    if (window->minimized()) {
        // The driver may hand out one more image before it reports that the surface is gone.
        show(1);
        CHECK(show(5) == 0);
    } else {
        MESSAGE("this window system did not minimize the window");
    }
    window->restore();
    CHECK(show(5) == 5);
    CHECK(device->validation_errors() == 0);
}
