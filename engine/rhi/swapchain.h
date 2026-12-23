#pragma once

// The images a window shows. Rebuilt by itself when the window changes size; while the window is minimized
// there is nothing to draw to, and acquire() says so.

#include "rhi/device.h"

#include <optional>
#include <vector>

namespace nr::rhi {

class Swapchain {
public:
    struct Target {
        VkImage image = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VkExtent2D extent{};
        // The submission that draws the frame signals it, and present() waits for it.
        VkSemaphore drawn = VK_NULL_HANDLE;
        uint32_t index = 0;
    };

    // Takes the surface (platform::Window::create_vulkan_surface) and destroys it at the end, even on
    // failure. The device must have been created with DeviceDesc::presentation.
    static Result<std::unique_ptr<Swapchain>> create(Device& device, VkSurfaceKHR surface, VkExtent2D size);

    Swapchain(const Swapchain&) = delete;
    Swapchain& operator=(const Swapchain&) = delete;
    ~Swapchain();

    // The window's size in pixels changed. The images are rebuilt in the next acquire().
    void resize(VkExtent2D size);

    // The image to draw this frame, ready once `acquired` is signaled. Empty when there is none, such as in a
    // minimized window: skip the frame, and `acquired` stays unsignaled. The driver may still give one image
    // right after the window is minimized.
    std::optional<Target> acquire(VkSemaphore acquired);

    void present(const Target& target);

    // The images can be drawn to and copied to.
    VkFormat format() const { return format_.format; }

    VkPresentModeKHR present_mode() const { return present_mode_; }

private:
    Swapchain(Device& device, VkSurfaceKHR surface, VkExtent2D size)
        : device_(device)
        , surface_(surface)
        , size_(size) {}

    Result<void> choose_format();
    // False when the surface has no area.
    bool rebuild();
    void destroy_images();

    struct Image {
        VkImage image = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        // One per image, not per frame: only acquiring the image again proves that its present is over.
        VkSemaphore drawn = VK_NULL_HANDLE;
    };

    Device& device_;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    std::vector<Image> images_;
    VkSurfaceFormatKHR format_{};
    VkPresentModeKHR present_mode_ = VK_PRESENT_MODE_FIFO_KHR;
    VkExtent2D size_{};
    VkExtent2D extent_{};
    bool stale_ = true;
};

} // namespace nr::rhi
