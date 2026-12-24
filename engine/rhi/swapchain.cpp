#include "rhi/swapchain.h"

#include "core/log.h"

#include <algorithm>
#include <array>
#include <format>
#include <limits>

namespace nr::rhi {

Result<std::unique_ptr<Swapchain>> Swapchain::create(Device& device, VkSurfaceKHR surface, VkExtent2D size) {
    std::unique_ptr<Swapchain> swapchain(new Swapchain(device, surface, size));
    VkBool32 supported = VK_FALSE;
    vkGetPhysicalDeviceSurfaceSupportKHR(device.physical_device(), device.queue_family(), surface,
                                         &supported);
    if (supported == VK_FALSE) {
        return fail("{} cannot present to this window; it is probably connected to another GPU",
                    device.gpu().name);
    }
    VkSurfaceCapabilitiesKHR capabilities{};
    require(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device.physical_device(), surface, &capabilities),
            "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
    if ((capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) == 0) {
        return fail("the window's images cannot be copied to, and the engine draws to its own image first");
    }
    if (Result<void> chosen = swapchain->choose_format(); !chosen) {
        return std::unexpected(std::move(chosen).error());
    }
    swapchain->rebuild();
    return swapchain;
}

Swapchain::~Swapchain() {
    device_.wait_idle();
    destroy_images();
    vkDestroySwapchainKHR(device_.device(), swapchain_, nullptr);
    vkDestroySurfaceKHR(device_.instance(), surface_, nullptr);
}

Result<void> Swapchain::choose_format() {
    uint32_t count = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(device_.physical_device(), surface_, &count, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(count);
    vkGetPhysicalDeviceSurfaceFormatsKHR(device_.physical_device(), surface_, &count, formats.data());
    // sRGB: shaders write linear light and the GPU encodes it.
    constexpr std::array kWanted{VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_SRGB};
    for (const VkFormat wanted : kWanted) {
        for (const VkSurfaceFormatKHR& format : formats) {
            if (format.format == wanted && format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                format_ = format;
                break;
            }
        }
        if (format_.format != VK_FORMAT_UNDEFINED) {
            break;
        }
    }
    if (format_.format == VK_FORMAT_UNDEFINED) {
        return fail(
            "the window offers none of the formats the engine draws to (8-bit sRGB, BGRA or RGBA); it "
            "lists {} others",
            count);
    }

    vkGetPhysicalDeviceSurfacePresentModesKHR(device_.physical_device(), surface_, &count, nullptr);
    std::vector<VkPresentModeKHR> modes(count);
    vkGetPhysicalDeviceSurfacePresentModesKHR(device_.physical_device(), surface_, &count, modes.data());
    // Mailbox shows the newest frame without tearing; FIFO always exists.
    present_mode_ = std::ranges::find(modes, VK_PRESENT_MODE_MAILBOX_KHR) != modes.end()
                        ? VK_PRESENT_MODE_MAILBOX_KHR
                        : VK_PRESENT_MODE_FIFO_KHR;
    return {};
}

void Swapchain::resize(VkExtent2D size) {
    size_ = size;
    stale_ = true;
}

void Swapchain::destroy_images() {
    for (const Image& image : images_) {
        vkDestroyImageView(device_.device(), image.view, nullptr);
        vkDestroySemaphore(device_.device(), image.drawn, nullptr);
    }
    images_.clear();
}

bool Swapchain::rebuild() {
    VkSurfaceCapabilitiesKHR surface{};
    require(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device_.physical_device(), surface_, &surface),
            "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
    VkExtent2D extent = surface.currentExtent;
    if (extent.width == std::numeric_limits<uint32_t>::max()) {
        // The surface takes the swapchain's size (Wayland, headless).
        extent = {.width = std::min(size_.width, surface.maxImageExtent.width),
                  .height = std::min(size_.height, surface.maxImageExtent.height)};
    }
    if (extent.width == 0 || extent.height == 0) {
        return false; // minimized; stays stale, so the next acquire() looks again
    }

    // Presents are not on the timeline, so the only simple proof that the old images are free is an idle GPU.
    // Resizing is rare enough to pay for it.
    device_.wait_idle();
    destroy_images();
    uint32_t count = surface.minImageCount + 1;
    if (surface.maxImageCount != 0) {
        count = std::min(count, surface.maxImageCount);
    }
    const VkSwapchainKHR old = swapchain_;
    const VkSwapchainCreateInfoKHR info{
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
        .surface = surface_,
        .minImageCount = count,
        .imageFormat = format_.format,
        .imageColorSpace = format_.colorSpace,
        .imageExtent = extent,
        .imageArrayLayers = 1,
        .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .preTransform = surface.currentTransform,
        .compositeAlpha = (surface.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) != 0
                              ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                              : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
        .presentMode = present_mode_,
        .clipped = VK_TRUE,
        .oldSwapchain = old};
    require(vkCreateSwapchainKHR(device_.device(), &info, nullptr, &swapchain_), "vkCreateSwapchainKHR");
    vkDestroySwapchainKHR(device_.device(), old, nullptr);
    device_.set_name(swapchain_, "swapchain");

    vkGetSwapchainImagesKHR(device_.device(), swapchain_, &count, nullptr);
    std::vector<VkImage> images(count);
    vkGetSwapchainImagesKHR(device_.device(), swapchain_, &count, images.data());
    for (uint32_t i = 0; i < count; ++i) {
        Image& image = images_.emplace_back(Image{.image = images[i]});
        device_.set_name(image.image, std::format("swapchain_image_{}", i));
        const VkImageViewCreateInfo view{
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = image.image,
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = format_.format,
            .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1}};
        require(vkCreateImageView(device_.device(), &view, nullptr, &image.view), "vkCreateImageView");
        const VkSemaphoreCreateInfo semaphore{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        require(vkCreateSemaphore(device_.device(), &semaphore, nullptr, &image.drawn), "vkCreateSemaphore");
        device_.set_name(image.drawn, std::format("swapchain_drawn_{}", i));
    }
    extent_ = extent;
    stale_ = false;
    log::debug("rhi", "swapchain {}x{}, {} images, {}", extent.width, extent.height, count,
               present_mode_ == VK_PRESENT_MODE_MAILBOX_KHR ? "mailbox" : "fifo");
    return true;
}

std::optional<Swapchain::Target> Swapchain::acquire(VkSemaphore acquired) {
    // Twice: the window can change between the rebuild and the acquisition.
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (stale_ && !rebuild()) {
            return std::nullopt;
        }
        uint32_t index = 0;
        const VkResult result =
            vkAcquireNextImageKHR(device_.device(), swapchain_, std::numeric_limits<uint64_t>::max(),
                                  acquired, VK_NULL_HANDLE, &index);
        if (result == VK_ERROR_OUT_OF_DATE_KHR) {
            stale_ = true;
            continue;
        }
        if (result == VK_SUBOPTIMAL_KHR) {
            stale_ = true; // this image can still be drawn; rebuild for the next one
        } else {
            require(result, "vkAcquireNextImageKHR");
        }
        const Image& image = images_[index];
        return Target{.image = image.image,
                      .view = image.view,
                      .extent = extent_,
                      .drawn = image.drawn,
                      .index = index};
    }
    return std::nullopt;
}

void Swapchain::present(const Target& target) {
    const VkPresentInfoKHR info{.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
                                .waitSemaphoreCount = 1,
                                .pWaitSemaphores = &target.drawn,
                                .swapchainCount = 1,
                                .pSwapchains = &swapchain_,
                                .pImageIndices = &target.index};
    const VkResult result = vkQueuePresentKHR(device_.queue(), &info);
    if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) {
        stale_ = true;
    } else {
        require(result, "vkQueuePresentKHR");
    }
}

} // namespace nr::rhi
