#include "render/renderer.h"

#include "core/assert.h"
#include "core/time.h"
#include "render/debug_ui.h"
#include "render/lines.h"
#include "render/scene.h"
#include "rhi/commands.h"
#include "rhi/device.h"
#include "rhi/frames.h"
#include "rhi/swapchain.h"

#include <cstring>
#include <format>
#include <optional>
#include <utility>

namespace nr::render {

namespace {

constexpr VkFormat kColorFormat = VK_FORMAT_R8G8B8A8_SRGB;
constexpr VkFormat kDepthFormat = VK_FORMAT_D32_SFLOAT;
// First use of a swapchain image as the target of a copy.
constexpr rhi::ImageUse kAcquiredForCopy{.stage = VK_PIPELINE_STAGE_2_TRANSFER_BIT};

VkImageSubresourceLayers color_layer() {
    return {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1};
}

} // namespace

// In the order of creation: the members are destroyed in reverse, and the device goes last.
struct Renderer::Impl {
    std::unique_ptr<rhi::Device> device;
    std::unique_ptr<rhi::Swapchain> swapchain; // null without a window
    std::unique_ptr<rhi::Frames> frames;
    std::unique_ptr<Scene> scene;
    std::unique_ptr<Lines> lines;
    std::unique_ptr<DebugUi> ui;
    // What every view is drawn to, at the size of the last frame.
    rhi::ImageHandle color;
    rhi::ImageHandle depth;
    VkExtent2D extent{};
    double record_milliseconds = 0.0;

    Result<void> size_targets(VkExtent2D size);
    // Writes the frame's data where the GPU reads it.
    Result<void> prepare(const Frame& frame, VkExtent2D size);
    // Leaves `color` ready to be copied from.
    void draw_scene(VkCommandBuffer commands);
};

Result<void> Renderer::Impl::size_targets(VkExtent2D size) {
    if (color.valid() && size.width == extent.width && size.height == extent.height) {
        return {};
    }
    Result<rhi::ImageHandle> new_color = device->create_image(
        {.name = "scene_color",
         .extent = size,
         .format = kColorFormat,
         .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT});
    if (!new_color) {
        return std::unexpected(std::move(new_color).error());
    }
    Result<rhi::ImageHandle> new_depth =
        device->create_image({.name = "scene_depth",
                              .extent = size,
                              .format = kDepthFormat,
                              .usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT});
    if (!new_depth) {
        device->destroy(*new_color);
        return std::unexpected(std::move(new_depth).error());
    }
    if (color.valid()) {
        device->destroy(color);
        device->destroy(depth);
    }
    color = *new_color;
    depth = *new_depth;
    extent = size;
    return {};
}

Result<void> Renderer::Impl::prepare(const Frame& frame, VkExtent2D size) {
    if (Result<void> ready = scene->prepare(frame, frames->slot(), size); !ready) {
        return ready;
    }
    if (Result<void> ready = lines->prepare(frame, frames->slot(), size); !ready) {
        return ready;
    }
    return ui->prepare(frames->slot(), size);
}

void Renderer::Impl::draw_scene(VkCommandBuffer commands) {
    const rhi::Image& color_image = device->get(color);
    const rhi::Image& depth_image = device->get(depth);
    // The previous frame may still be copying the color or testing the depth: its contents are dropped, but
    // not before it is done.
    rhi::barrier(commands, color_image.image, {.stage = VK_PIPELINE_STAGE_2_TRANSFER_BIT},
                 rhi::use::kColorTarget);
    rhi::barrier(commands, depth_image.image,
                 {.stage = rhi::use::kDepthTarget.stage, .access = rhi::use::kDepthTarget.access},
                 rhi::use::kDepthTarget, VK_IMAGE_ASPECT_DEPTH_BIT);

    const VkRenderingAttachmentInfo color_target{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                                                 .imageView = color_image.view,
                                                 .imageLayout = rhi::use::kColorTarget.layout,
                                                 .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                                                 .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
                                                 .clearValue = {.color = scene->background()}};
    // Reverse-Z: the far plane is 0.
    const VkRenderingAttachmentInfo depth_target{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                                                 .imageView = depth_image.view,
                                                 .imageLayout = rhi::use::kDepthTarget.layout,
                                                 .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                                                 .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                                                 .clearValue = {.depthStencil = {.depth = 0.f}}};
    const VkRenderingInfo rendering{.sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                                    .renderArea = {.extent = extent},
                                    .layerCount = 1,
                                    .colorAttachmentCount = 1,
                                    .pColorAttachments = &color_target,
                                    .pDepthAttachment = &depth_target};
    vkCmdBeginRendering(commands, &rendering);
    {
        const rhi::GpuZone zone(frames->timer(), commands, "scene");
        scene->draw(commands);
    }
    if (!lines->empty()) {
        const rhi::GpuZone zone(frames->timer(), commands, "lines");
        lines->draw(commands);
    }
    if (!ui->empty()) {
        const rhi::GpuZone zone(frames->timer(), commands, "ui");
        ui->draw(commands, extent);
    }
    vkCmdEndRendering(commands);
    rhi::barrier(commands, color_image.image, rhi::use::kColorTarget, rhi::use::kCopySource);
}

Renderer::Renderer(std::unique_ptr<Impl> impl)
    : impl_(std::move(impl)) {}

Renderer::Renderer(Renderer&&) noexcept = default;
Renderer& Renderer::operator=(Renderer&&) noexcept = default;
Renderer::~Renderer() = default;

Result<Renderer> Renderer::create(const RendererDesc& desc) {
    NR_ASSERT((desc.platform == nullptr) == (desc.window == nullptr),
              "RendererDesc needs both the platform and the window, or neither");
    const bool windowed = desc.window != nullptr;
    auto impl = std::make_unique<Impl>();
    rhi::DeviceDesc device_desc{.presentation = windowed, .pipeline_cache = desc.pipeline_cache};
    if (windowed) {
        device_desc.instance_extensions = desc.platform->vulkan_instance_extensions();
    }
    Result<std::unique_ptr<rhi::Device>> device = rhi::Device::create(device_desc);
    if (!device) {
        return std::unexpected(std::move(device).error());
    }
    impl->device = std::move(*device);

    if (windowed) {
        const Result<uint64_t> surface = desc.window->create_vulkan_surface(impl->device->instance());
        if (!surface) {
            return std::unexpected(surface.error());
        }
        const platform::Extent size = desc.window->pixel_size();
        Result<std::unique_ptr<rhi::Swapchain>> swapchain =
            rhi::Swapchain::create(*impl->device, rhi::handle_from<VkSurfaceKHR>(*surface),
                                   {.width = size.width, .height = size.height});
        if (!swapchain) {
            return std::unexpected(std::move(swapchain).error());
        }
        impl->swapchain = std::move(*swapchain);
    }

    Result<std::unique_ptr<rhi::Frames>> frames = rhi::Frames::create(*impl->device);
    if (!frames) {
        return std::unexpected(std::move(frames).error());
    }
    impl->frames = std::move(*frames);
    Result<std::unique_ptr<Scene>> scene = Scene::create(*impl->device, kColorFormat, kDepthFormat);
    if (!scene) {
        return std::unexpected(std::move(scene).error());
    }
    impl->scene = std::move(*scene);
    Result<std::unique_ptr<Lines>> lines = Lines::create(*impl->device, kColorFormat, kDepthFormat);
    if (!lines) {
        return std::unexpected(std::move(lines).error());
    }
    impl->lines = std::move(*lines);
    Result<std::unique_ptr<DebugUi>> ui =
        DebugUi::create(*impl->device, *impl->scene, kColorFormat, kDepthFormat);
    if (!ui) {
        return std::unexpected(std::move(ui).error());
    }
    impl->ui = std::move(*ui);
    impl->device->end_loading();
    return Renderer(std::move(impl));
}

std::string_view Renderer::gpu() const {
    return impl_->device->gpu().name;
}

Result<MeshId> Renderer::add_mesh(std::string_view name, const assets::Mesh& mesh) {
    return impl_->scene->add_mesh(name, mesh);
}

Result<TextureId> Renderer::add_texture(std::string_view name, const assets::Picture& picture) {
    return impl_->scene->add_texture(name, picture);
}

Result<TextureId> Renderer::add_texture(std::string_view name, const assets::Texture& texture) {
    return impl_->scene->add_texture(name, texture);
}

Result<MaterialId> Renderer::add_material(const Material& material) {
    return impl_->scene->add_material(material);
}

Result<std::vector<Part>> Renderer::add_model(std::string_view name, const assets::Model& model) {
    std::vector<TextureId> textures;
    textures.reserve(model.textures.size());
    for (const assets::Texture& source : model.textures) {
        const Result<TextureId> texture =
            add_texture(std::format("{} texture {}", name, textures.size()), source);
        if (!texture) {
            return std::unexpected(texture.error());
        }
        textures.push_back(*texture);
    }
    std::vector<MaterialId> materials;
    materials.reserve(model.materials.size());
    for (const assets::ModelMaterial& source : model.materials) {
        Material material{.base_color = source.base_color, .base_texture = {}};
        if (source.texture != assets::kNone) {
            material.base_texture = textures[source.texture];
        }
        const Result<MaterialId> id = add_material(material);
        if (!id) {
            return std::unexpected(id.error());
        }
        materials.push_back(*id);
    }
    std::vector<Part> parts;
    parts.reserve(model.parts.size());
    for (const assets::ModelPart& source : model.parts) {
        const Result<MeshId> mesh = add_mesh(name, source.mesh);
        if (!mesh) {
            return std::unexpected(mesh.error());
        }
        parts.push_back(
            {.mesh = *mesh,
             .material = source.material != assets::kNone ? materials[source.material] : MaterialId{}});
    }
    return parts;
}

void Renderer::resize(platform::Extent size) {
    NR_ASSERT(impl_->swapchain != nullptr, "this renderer has no window");
    impl_->swapchain->resize({.width = size.width, .height = size.height});
}

void Renderer::begin_ui(const platform::Mouse& mouse, platform::Extent size, float seconds) {
    impl_->ui->begin(mouse, size, seconds);
}

std::vector<GpuTime> Renderer::gpu_times() const {
    std::vector<GpuTime> times;
    for (const rhi::GpuTime& time : impl_->frames->timer().times()) {
        times.push_back({.pass = time.name, .milliseconds = time.milliseconds});
    }
    return times;
}

std::vector<ViewStats> Renderer::view_stats() const {
    return impl_->scene->stats();
}

uint64_t Renderer::gpu_memory_bytes() const {
    return impl_->device->gpu_memory_bytes();
}

double Renderer::record_milliseconds() const {
    return impl_->record_milliseconds;
}

Result<bool> Renderer::draw(const Frame& frame) {
    NR_ASSERT(impl_->swapchain != nullptr, "this renderer has no window; use capture()");
    rhi::Frames& frames = *impl_->frames;
    VkCommandBuffer commands = frames.begin();
    const std::optional<rhi::Swapchain::Target> target = impl_->swapchain->acquire(frames.acquired());
    if (!target) {
        return false;
    }
    if (Result<void> sized = impl_->size_targets(target->extent); !sized) {
        return std::unexpected(std::move(sized).error());
    }
    const Stopwatch recording;
    if (Result<void> ready = impl_->prepare(frame, target->extent); !ready) {
        return std::unexpected(std::move(ready).error());
    }
    frames.timer().begin(commands, "frame");
    impl_->draw_scene(commands);
    impl_->record_milliseconds = recording.milliseconds();

    frames.timer().begin(commands, "copy");
    rhi::barrier(commands, target->image, kAcquiredForCopy, rhi::use::kCopyTarget);
    const VkOffset3D corner{.x = static_cast<int32_t>(target->extent.width),
                            .y = static_cast<int32_t>(target->extent.height),
                            .z = 1};
    // A blit, not a copy: the window's channels may be in another order.
    const VkImageBlit region{.srcSubresource = color_layer(),
                             .srcOffsets = {{}, corner},
                             .dstSubresource = color_layer(),
                             .dstOffsets = {{}, corner}};
    vkCmdBlitImage(commands, impl_->device->get(impl_->color).image, rhi::use::kCopySource.layout,
                   target->image, rhi::use::kCopyTarget.layout, 1, &region, VK_FILTER_NEAREST);
    rhi::barrier(commands, target->image, rhi::use::kCopyTarget, rhi::use::kPresent);
    frames.timer().end(commands);
    frames.timer().end(commands);
    frames.end(
        {.wait = frames.acquired(), .signal = target->drawn, .wait_stage = VK_PIPELINE_STAGE_2_TRANSFER_BIT});
    impl_->swapchain->present(*target);
    return true;
}

Result<assets::Picture> Renderer::capture(const Frame& frame, platform::Extent size) {
    const VkExtent2D extent{.width = size.width, .height = size.height};
    if (Result<void> sized = impl_->size_targets(extent); !sized) {
        return std::unexpected(std::move(sized).error());
    }
    assets::Picture picture{.width = size.width, .height = size.height, .rgba = {}};
    picture.rgba.resize(static_cast<size_t>(size.width) * size.height * 4);
    rhi::Device& device = *impl_->device;
    const Result<rhi::BufferHandle> readback =
        device.create_buffer({.name = "capture",
                              .size = picture.rgba.size(),
                              .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                              .memory = rhi::Memory::Readback});
    if (!readback) {
        return std::unexpected(readback.error());
    }
    VkCommandBuffer commands = impl_->frames->begin();
    const Stopwatch recording;
    if (Result<void> ready = impl_->prepare(frame, extent); !ready) {
        return std::unexpected(std::move(ready).error());
    }
    impl_->frames->timer().begin(commands, "frame");
    impl_->draw_scene(commands);
    impl_->record_milliseconds = recording.milliseconds();
    impl_->frames->timer().end(commands);
    const VkBufferImageCopy region{.imageSubresource = color_layer(),
                                   .imageExtent = {.width = size.width, .height = size.height, .depth = 1}};
    vkCmdCopyImageToBuffer(commands, device.get(impl_->color).image, rhi::use::kCopySource.layout,
                           device.get(*readback).buffer, 1, &region);
    rhi::barrier(commands, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT);
    device.wait(impl_->frames->end());
    std::memcpy(picture.rgba.data(), device.get(*readback).mapped, picture.rgba.size());
    device.destroy(*readback);
    return picture;
}

} // namespace nr::render
